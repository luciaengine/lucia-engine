#include "Platform/ThreadQos.h"

#include "Logger/Logger.h"
#if defined(__APPLE__)
#include "Platform/Thread.h"
#endif

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>

#if defined(__APPLE__)
#include <pthread.h>
#include <pthread/qos.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
#include <sys/mman.h>
#include <sys/prctl.h>
#include <unistd.h>
#endif

namespace GameEngine::Platform
{

namespace
{

constexpr std::size_t kFallbackPageSizeBytes = 4096u;

[[maybe_unused]] bool IsCriticalRole(ThreadRole role) noexcept
{
    return role == ThreadRole::Main || role == ThreadRole::Render;
}

#if defined(__APPLE__)

qos_class_t AppleQosClassForRole(ThreadRole role) noexcept
{
    switch (role)
    {
    case ThreadRole::Main:
    case ThreadRole::Render:
        return QOS_CLASS_USER_INTERACTIVE;
    case ThreadRole::Worker:
        return QOS_CLASS_USER_INITIATED;
    case ThreadRole::BackgroundIo:
        return QOS_CLASS_UTILITY;
    }
    return QOS_CLASS_DEFAULT;
}

#endif // __APPLE__

#if defined(_WIN32)

using AvSetMmThreadCharacteristicsWFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
using AvRevertMmThreadCharacteristicsFn = BOOL(WINAPI*)(HANDLE);

struct AvrtDispatch
{
    std::mutex Mutex;
    HMODULE Module = nullptr;
    AvSetMmThreadCharacteristicsWFn SetCharacteristics = nullptr;
    AvRevertMmThreadCharacteristicsFn RevertCharacteristics = nullptr;
    bool AttemptedLoad = false;
};

// Kept alive for the process lifetime to avoid FreeLibrary under loader-lock teardown.
AvrtDispatch& GetAvrtDispatch() noexcept
{
    static AvrtDispatch dispatch;
    return dispatch;
}

template <typename FnPtr>
FnPtr LoadProcAddress(HMODULE module, const char* symbolName) noexcept
{
    const FARPROC rawProc = ::GetProcAddress(module, symbolName);
    if (rawProc == nullptr)
        return nullptr;
    FnPtr target = nullptr;
    static_assert(sizeof(target) == sizeof(rawProc));
    std::memcpy(&target, &rawProc, sizeof(target));
    return target;
}

bool EnsureAvrtLoaded(AvrtDispatch& dispatch) noexcept
{
    if (dispatch.AttemptedLoad)
        return dispatch.SetCharacteristics != nullptr && dispatch.RevertCharacteristics != nullptr;

    dispatch.AttemptedLoad = true;
    dispatch.Module = ::LoadLibraryExW(L"avrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (dispatch.Module == nullptr)
        return false;

    dispatch.SetCharacteristics =
        LoadProcAddress<AvSetMmThreadCharacteristicsWFn>(dispatch.Module, "AvSetMmThreadCharacteristicsW");
    dispatch.RevertCharacteristics =
        LoadProcAddress<AvRevertMmThreadCharacteristicsFn>(dispatch.Module, "AvRevertMmThreadCharacteristics");
    return dispatch.SetCharacteristics != nullptr && dispatch.RevertCharacteristics != nullptr;
}

void* AcquireWindowsMmcssGames() noexcept
{
    AvrtDispatch& dispatch = GetAvrtDispatch();
    std::lock_guard<std::mutex> lock(dispatch.Mutex);
    if (!EnsureAvrtLoaded(dispatch))
        return nullptr;
    DWORD taskIndex = 0;
    return dispatch.SetCharacteristics(L"Games", &taskIndex);
}

void ReleaseWindowsMmcssGames(void* mmcssHandle) noexcept
{
    if (mmcssHandle == nullptr)
        return;
    AvrtDispatch& dispatch = GetAvrtDispatch();
    std::lock_guard<std::mutex> lock(dispatch.Mutex);
    if (dispatch.RevertCharacteristics != nullptr)
        dispatch.RevertCharacteristics(static_cast<HANDLE>(mmcssHandle));
}

#if defined(PROCESS_POWER_THROTTLING_CURRENT_VERSION) && defined(PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION)

struct WindowsHighResTimerState
{
    std::mutex Mutex;
    std::uint32_t RefCount = 0u;
    bool HasPreviousState = false;
    PROCESS_POWER_THROTTLING_STATE PreviousState{};
};

WindowsHighResTimerState& GetWindowsHighResTimerState() noexcept
{
    static WindowsHighResTimerState timerState;
    return timerState;
}

bool AcquireWindowsHighResTimer() noexcept
{
    WindowsHighResTimerState& timerState = GetWindowsHighResTimerState();
    std::lock_guard<std::mutex> lock(timerState.Mutex);
    if (timerState.RefCount > 0u)
    {
        ++timerState.RefCount;
        return true;
    }

    PROCESS_POWER_THROTTLING_STATE previous{};
    previous.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    const bool gotPrevious = ::GetProcessInformation(::GetCurrentProcess(), ProcessPowerThrottling,
                                                     &previous, sizeof(previous)) != FALSE;

    PROCESS_POWER_THROTTLING_STATE desired{};
    desired.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    desired.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    desired.StateMask = 0u;
    if (::SetProcessInformation(::GetCurrentProcess(), ProcessPowerThrottling, &desired, sizeof(desired)) == FALSE)
        return false;

    timerState.HasPreviousState = gotPrevious;
    timerState.PreviousState = previous;
    timerState.RefCount = 1u;
    return true;
}

void ReleaseWindowsHighResTimer() noexcept
{
    WindowsHighResTimerState& timerState = GetWindowsHighResTimerState();
    std::lock_guard<std::mutex> lock(timerState.Mutex);
    if (timerState.RefCount == 0u)
        return;
    --timerState.RefCount;
    if (timerState.RefCount > 0u)
        return;

    PROCESS_POWER_THROTTLING_STATE restore{};
    restore.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    if (timerState.HasPreviousState)
    {
        restore.ControlMask = timerState.PreviousState.ControlMask;
        restore.StateMask = timerState.PreviousState.StateMask;
    }
    ::SetProcessInformation(::GetCurrentProcess(), ProcessPowerThrottling, &restore, sizeof(restore));
    timerState.HasPreviousState = false;
    timerState.PreviousState = {};
}

#endif // PROCESS_POWER_THROTTLING_CURRENT_VERSION && PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION

QosApplyResult CombineResults(std::uint32_t requestedCount, std::uint32_t succeededCount) noexcept
{
    if (requestedCount == 0u)
        return QosApplyResult::Unsupported;
    if (succeededCount == requestedCount)
        return QosApplyResult::Applied;
    return succeededCount > 0u ? QosApplyResult::Partial : QosApplyResult::Failed;
}

#endif // _WIN32

} // namespace

ScopedThreadQos::~ScopedThreadQos() noexcept
{
    Release();
}

ScopedThreadQos::ScopedThreadQos(ScopedThreadQos&& other) noexcept
    : m_OwnerThreadId(other.m_OwnerThreadId),
      m_Role(other.m_Role),
      m_Result(other.m_Result),
      m_Active(other.m_Active),
      m_HasPreviousAppleQos(other.m_HasPreviousAppleQos),
      m_PreviousAppleQosClass(other.m_PreviousAppleQosClass),
      m_PreviousAppleRelativePriority(other.m_PreviousAppleRelativePriority),
      m_HasPreviousLinuxTimerSlack(other.m_HasPreviousLinuxTimerSlack),
      m_PreviousLinuxTimerSlackNs(other.m_PreviousLinuxTimerSlackNs),
      m_HasPreviousWindowsThrottling(other.m_HasPreviousWindowsThrottling),
      m_PreviousWindowsControlMask(other.m_PreviousWindowsControlMask),
      m_PreviousWindowsStateMask(other.m_PreviousWindowsStateMask),
      m_AcquiredWindowsHighResTimer(other.m_AcquiredWindowsHighResTimer),
      m_WindowsMmcssHandle(other.m_WindowsMmcssHandle)
{
    other.m_Active = false;
    other.m_Result = QosApplyResult::Unsupported;
    other.m_HasPreviousAppleQos = false;
    other.m_HasPreviousLinuxTimerSlack = false;
    other.m_HasPreviousWindowsThrottling = false;
    other.m_AcquiredWindowsHighResTimer = false;
    other.m_WindowsMmcssHandle = nullptr;
}

ScopedThreadQos& ScopedThreadQos::operator=(ScopedThreadQos&& other) noexcept
{
    if (this == &other)
        return *this;

    Release();

    m_OwnerThreadId = other.m_OwnerThreadId;
    m_Role = other.m_Role;
    m_Result = other.m_Result;
    m_Active = other.m_Active;
    m_HasPreviousAppleQos = other.m_HasPreviousAppleQos;
    m_PreviousAppleQosClass = other.m_PreviousAppleQosClass;
    m_PreviousAppleRelativePriority = other.m_PreviousAppleRelativePriority;
    m_HasPreviousLinuxTimerSlack = other.m_HasPreviousLinuxTimerSlack;
    m_PreviousLinuxTimerSlackNs = other.m_PreviousLinuxTimerSlackNs;
    m_HasPreviousWindowsThrottling = other.m_HasPreviousWindowsThrottling;
    m_PreviousWindowsControlMask = other.m_PreviousWindowsControlMask;
    m_PreviousWindowsStateMask = other.m_PreviousWindowsStateMask;
    m_AcquiredWindowsHighResTimer = other.m_AcquiredWindowsHighResTimer;
    m_WindowsMmcssHandle = other.m_WindowsMmcssHandle;

    other.m_Active = false;
    other.m_Result = QosApplyResult::Unsupported;
    other.m_HasPreviousAppleQos = false;
    other.m_HasPreviousLinuxTimerSlack = false;
    other.m_HasPreviousWindowsThrottling = false;
    other.m_AcquiredWindowsHighResTimer = false;
    other.m_WindowsMmcssHandle = nullptr;
    return *this;
}

ScopedThreadQos ScopedThreadQos::Apply(ThreadRole role,
                                       [[maybe_unused]] const ThreadQosOptions& options) noexcept
{
    ScopedThreadQos handle;
    handle.m_OwnerThreadId = std::this_thread::get_id();
    handle.m_Role = role;

#if defined(__APPLE__)
    qos_class_t previousClass = QOS_CLASS_UNSPECIFIED;
    int previousRelativePriority = 0;
    const bool capturedPrevious =
        ::pthread_get_qos_class_np(::pthread_self(), &previousClass, &previousRelativePriority) == 0 &&
        previousClass != QOS_CLASS_UNSPECIFIED;

    const qos_class_t targetClass = AppleQosClassForRole(role);
    if (SetCurrentThreadSchedulingClass(static_cast<int>(targetClass)))
    {
        handle.m_Result = QosApplyResult::Applied;
        handle.m_Active = capturedPrevious;
        handle.m_HasPreviousAppleQos = capturedPrevious;
        handle.m_PreviousAppleQosClass = static_cast<int>(previousClass);
        handle.m_PreviousAppleRelativePriority = previousRelativePriority;
    }
    else
    {
        handle.m_Result = QosApplyResult::Failed;
    }
    return handle;
#elif defined(_WIN32)
    std::uint32_t requestedCount = 0u;
    std::uint32_t succeededCount = 0u;

    const bool optOutPowerThrottling = options.DisableWindowsPowerThrottling && role != ThreadRole::BackgroundIo;
#if defined(THREAD_POWER_THROTTLING_CURRENT_VERSION)
    if (optOutPowerThrottling)
    {
        ++requestedCount;
        THREAD_POWER_THROTTLING_STATE previous{};
        previous.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
        const bool gotPrevious = ::GetThreadInformation(::GetCurrentThread(), ThreadPowerThrottling,
                                                        &previous, sizeof(previous)) != FALSE;

        THREAD_POWER_THROTTLING_STATE desired{};
        desired.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
        desired.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
        desired.StateMask = 0u;
        if (::SetThreadInformation(::GetCurrentThread(), ThreadPowerThrottling, &desired, sizeof(desired)) != FALSE)
        {
            ++succeededCount;
            handle.m_HasPreviousWindowsThrottling = true;
            handle.m_PreviousWindowsControlMask = gotPrevious ? previous.ControlMask : 0u;
            handle.m_PreviousWindowsStateMask = gotPrevious ? previous.StateMask : 0u;
            handle.m_Active = true;
        }
    }
#else
    (void)optOutPowerThrottling;
#endif

    if (options.EnableWindowsHighResTimer && IsCriticalRole(role))
    {
#if defined(PROCESS_POWER_THROTTLING_CURRENT_VERSION) && defined(PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION)
        ++requestedCount;
        if (AcquireWindowsHighResTimer())
        {
            ++succeededCount;
            handle.m_AcquiredWindowsHighResTimer = true;
            handle.m_Active = true;
        }
#endif
    }

    if (options.EnableWindowsMmcss && IsCriticalRole(role))
    {
        ++requestedCount;
        void* mmcssHandle = AcquireWindowsMmcssGames();
        if (mmcssHandle != nullptr)
        {
            ++succeededCount;
            handle.m_WindowsMmcssHandle = mmcssHandle;
            handle.m_Active = true;
        }
    }

    if (role == ThreadRole::BackgroundIo && requestedCount == 0u)
    {
        handle.m_Result = QosApplyResult::Applied;
        return handle;
    }

    handle.m_Result = CombineResults(requestedCount, succeededCount);
    return handle;
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
    if (!IsCriticalRole(role) || options.LinuxTimerSlackNs == 0u)
    {
        handle.m_Result = QosApplyResult::Applied;
        return handle;
    }

    const int previousSlack = ::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);
    const unsigned long clampedSlack = static_cast<unsigned long>(
        std::min<std::uint64_t>(options.LinuxTimerSlackNs,
                                static_cast<std::uint64_t>(std::numeric_limits<unsigned long>::max())));
    if (::prctl(PR_SET_TIMERSLACK, clampedSlack, 0, 0, 0) == 0)
    {
        handle.m_Result = QosApplyResult::Applied;
        if (previousSlack > 0)
        {
            handle.m_HasPreviousLinuxTimerSlack = true;
            handle.m_PreviousLinuxTimerSlackNs = static_cast<std::uint64_t>(previousSlack);
            handle.m_Active = true;
        }
    }
    else
    {
        handle.m_Result = QosApplyResult::Failed;
    }
    return handle;
#else
    handle.m_Result = QosApplyResult::Unsupported;
    return handle;
#endif
}

void ScopedThreadQos::Release() noexcept
{
    if (!m_Active)
        return;

    const bool sameThread = std::this_thread::get_id() == m_OwnerThreadId;
    if (!sameThread)
    {
        try
        {
            Logger::Log::Warning(
                "Platform::ScopedThreadQos released off its owning thread; skipping thread-local restore.");
        }
        catch (...)
        {
        }
    }

#if defined(__APPLE__)
    if (sameThread && m_HasPreviousAppleQos)
    {
        if (m_PreviousAppleRelativePriority == 0)
        {
            SetCurrentThreadSchedulingClass(m_PreviousAppleQosClass);
        }
        else
        {
            ::pthread_set_qos_class_self_np(static_cast<qos_class_t>(m_PreviousAppleQosClass),
                                            m_PreviousAppleRelativePriority);
        }
    }
#elif defined(_WIN32)
#if defined(THREAD_POWER_THROTTLING_CURRENT_VERSION)
    if (sameThread && m_HasPreviousWindowsThrottling)
    {
        THREAD_POWER_THROTTLING_STATE restore{};
        restore.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
        restore.ControlMask = m_PreviousWindowsControlMask;
        restore.StateMask = m_PreviousWindowsStateMask;
        ::SetThreadInformation(::GetCurrentThread(), ThreadPowerThrottling, &restore, sizeof(restore));
    }
#endif
    if (sameThread && m_WindowsMmcssHandle != nullptr)
        ReleaseWindowsMmcssGames(m_WindowsMmcssHandle);
#if defined(PROCESS_POWER_THROTTLING_CURRENT_VERSION) && defined(PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION)
    if (m_AcquiredWindowsHighResTimer)
        ReleaseWindowsHighResTimer();
#endif
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
    if (sameThread && m_HasPreviousLinuxTimerSlack)
    {
        const unsigned long previousSlack = static_cast<unsigned long>(m_PreviousLinuxTimerSlackNs);
        ::prctl(PR_SET_TIMERSLACK, previousSlack, 0, 0, 0);
    }
#endif

    m_Active = false;
    m_HasPreviousAppleQos = false;
    m_HasPreviousLinuxTimerSlack = false;
    m_HasPreviousWindowsThrottling = false;
    m_AcquiredWindowsHighResTimer = false;
    m_WindowsMmcssHandle = nullptr;
}

std::size_t GetSystemPageSize() noexcept
{
    static const std::size_t pageSize = []() noexcept -> std::size_t {
#if defined(_WIN32)
        SYSTEM_INFO systemInfo{};
        ::GetSystemInfo(&systemInfo);
        return systemInfo.dwPageSize > 0u ? static_cast<std::size_t>(systemInfo.dwPageSize)
                                          : kFallbackPageSizeBytes;
#elif (defined(__APPLE__) || defined(__linux__)) && !defined(__EMSCRIPTEN__)
        const long queried = ::sysconf(_SC_PAGESIZE);
        return queried > 0 ? static_cast<std::size_t>(queried) : kFallbackPageSizeBytes;
#else
        return kFallbackPageSizeBytes;
#endif
    }();
    return pageSize;
}

bool IsAlignedForHugePages(const void* addr, std::size_t size, std::size_t pageSize) noexcept
{
    if (addr == nullptr || size == 0u || pageSize == 0u)
        return false;
    if ((pageSize & (pageSize - 1u)) != 0u)
        return false;
    const std::size_t alignmentMask = pageSize - 1u;
    const std::uintptr_t addressValue = reinterpret_cast<std::uintptr_t>(addr);
    return (addressValue & alignmentMask) == 0u && (size & alignmentMask) == 0u;
}

QosApplyResult RequestTransparentHugePages(void* addr, std::size_t size) noexcept
{
    if (!IsAlignedForHugePages(addr, size, GetSystemPageSize()))
        return QosApplyResult::InvalidArgument;

#if defined(__linux__) && !defined(__EMSCRIPTEN__) && defined(MADV_HUGEPAGE)
    if (::madvise(addr, size, MADV_HUGEPAGE) == 0)
        return QosApplyResult::Applied;
    if (errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP)
        return QosApplyResult::Unsupported;
    return QosApplyResult::Failed;
#else
    return QosApplyResult::Unsupported;
#endif
}

} // namespace GameEngine::Platform
