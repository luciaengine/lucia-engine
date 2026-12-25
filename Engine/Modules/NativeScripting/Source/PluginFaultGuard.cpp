#include "NativeScripting/PluginFaultGuard.h"

#include <array>
#include <cstring>
#include <mutex>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <csetjmp>
#include <csignal>
#endif

namespace GameEngine::NativeScripting
{
namespace
{

#ifdef _WIN32

FaultKind TranslateExceptionCode(unsigned long code) noexcept
{
    switch (code)
    {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_IN_PAGE_ERROR:
        return FaultKind::AccessViolation;
    case EXCEPTION_DATATYPE_MISALIGNMENT:
        return FaultKind::BusError;
    case EXCEPTION_FLT_DENORMAL_OPERAND:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_INEXACT_RESULT:
    case EXCEPTION_FLT_INVALID_OPERATION:
    case EXCEPTION_FLT_OVERFLOW:
    case EXCEPTION_FLT_STACK_CHECK:
    case EXCEPTION_FLT_UNDERFLOW:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
        return FaultKind::FloatingPointError;
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
        return FaultKind::IllegalInstruction;
    default:
        return FaultKind::UnknownFault;
    }
}

#else

constexpr std::array<int, 4> kGuardedSignals = {SIGSEGV, SIGBUS, SIGFPE, SIGILL};

std::mutex g_SignalMutex;
uint32 g_SignalInstallRefCount = 0;
std::array<struct sigaction, kGuardedSignals.size()> g_PreviousActions{};

thread_local sigjmp_buf t_JumpBuffer;
thread_local volatile sig_atomic_t t_GuardActive = 0;
thread_local volatile sig_atomic_t t_LastSignal = 0;

FaultKind TranslateSignalNumber(int signalNumber) noexcept
{
    switch (signalNumber)
    {
    case SIGSEGV:
        return FaultKind::AccessViolation;
    case SIGBUS:
        return FaultKind::BusError;
    case SIGFPE:
        return FaultKind::FloatingPointError;
    case SIGILL:
        return FaultKind::IllegalInstruction;
    default:
        return FaultKind::UnknownFault;
    }
}

void ForwardToPreviousHandler(int signalNumber, siginfo_t* info, void* ucontext) noexcept
{
    for (std::size_t i = 0; i < kGuardedSignals.size(); ++i)
    {
        if (kGuardedSignals[i] != signalNumber)
        {
            continue;
        }
        const struct sigaction& previous = g_PreviousActions[i];
        if ((previous.sa_flags & SA_SIGINFO) != 0 && previous.sa_sigaction != nullptr)
        {
            previous.sa_sigaction(signalNumber, info, ucontext);
            return;
        }
        if (previous.sa_handler == SIG_IGN)
        {
            return;
        }
        if (previous.sa_handler != SIG_DFL && previous.sa_handler != nullptr)
        {
            previous.sa_handler(signalNumber);
            return;
        }
        break;
    }

    struct sigaction defaultAction{};
    defaultAction.sa_handler = SIG_DFL;
    sigemptyset(&defaultAction.sa_mask);
    sigaction(signalNumber, &defaultAction, nullptr);
    raise(signalNumber);
}

void FaultSignalHandler(int signalNumber, siginfo_t* info, void* ucontext) noexcept
{
    if (t_GuardActive != 0)
    {
        t_LastSignal = signalNumber;
        siglongjmp(t_JumpBuffer, 1);
    }
    ForwardToPreviousHandler(signalNumber, info, ucontext);
}

void AcquireSignalHandlers() noexcept
{
    std::lock_guard<std::mutex> lock(g_SignalMutex);
    if (g_SignalInstallRefCount == 0)
    {
        struct sigaction action{};
        action.sa_sigaction = &FaultSignalHandler;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_SIGINFO;

        for (std::size_t i = 0; i < kGuardedSignals.size(); ++i)
        {
            sigaction(kGuardedSignals[i], &action, &g_PreviousActions[i]);
        }
    }
    ++g_SignalInstallRefCount;
}

void ReleaseSignalHandlers() noexcept
{
    std::lock_guard<std::mutex> lock(g_SignalMutex);
    if (g_SignalInstallRefCount == 0)
    {
        return;
    }
    --g_SignalInstallRefCount;
    if (g_SignalInstallRefCount == 0)
    {
        for (std::size_t i = 0; i < kGuardedSignals.size(); ++i)
        {
            sigaction(kGuardedSignals[i], &g_PreviousActions[i], nullptr);
        }
    }
}

#endif

} // namespace

const char* FaultKindToString(FaultKind kind)
{
    switch (kind)
    {
    case FaultKind::None:
        return "None";
    case FaultKind::AccessViolation:
        return "AccessViolation";
    case FaultKind::BusError:
        return "BusError";
    case FaultKind::FloatingPointError:
        return "FloatingPointError";
    case FaultKind::IllegalInstruction:
        return "IllegalInstruction";
    case FaultKind::CppException:
        return "CppException";
    case FaultKind::UnknownFault:
        return "UnknownFault";
    }
    return "UnknownFault";
}

bool InvokeWithFaultGuardRaw(FaultGuardThunk thunk, void* context, FaultKind& outKind) noexcept
{
    outKind = FaultKind::None;
    if (thunk == nullptr)
    {
        return true;
    }

#ifdef _WIN32
    unsigned long exceptionCode = 0;
    __try
    {
        thunk(context);
        return true;
    }
    __except (exceptionCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER)
    {
        outKind = TranslateExceptionCode(exceptionCode);
        return false;
    }
#else
    AcquireSignalHandlers();

    sigjmp_buf previousBuffer;
    const volatile sig_atomic_t previousActive = t_GuardActive;
    const volatile sig_atomic_t previousSignal = t_LastSignal;
    if (previousActive != 0)
    {
        std::memcpy(&previousBuffer, &t_JumpBuffer, sizeof(sigjmp_buf));
    }

    volatile bool faulted = false;
    t_LastSignal = 0;
    t_GuardActive = 1;

    if (sigsetjmp(t_JumpBuffer, 1) == 0)
    {
        thunk(context);
    }
    else
    {
        faulted = true;
    }

    const int trappedSignal = static_cast<int>(t_LastSignal);
    t_GuardActive = previousActive;
    t_LastSignal = previousSignal;
    if (previousActive != 0)
    {
        std::memcpy(&t_JumpBuffer, &previousBuffer, sizeof(sigjmp_buf));
    }

    ReleaseSignalHandlers();

    if (faulted)
    {
        outKind = TranslateSignalNumber(trappedSignal);
        return false;
    }
    return true;
#endif
}

void PluginRollbackManager::SetReloadCallback(ReloadCallback callback)
{
    m_ReloadCallback = std::move(callback);
}

void PluginRollbackManager::SetRestoreStateCallback(RestoreStateCallback callback)
{
    m_RestoreStateCallback = std::move(callback);
}

void PluginRollbackManager::RegisterKnownGoodVersion(uint32 version,
                                                     String binaryPath,
                                                     std::span<const uint8> stateSnapshot)
{
    m_ActiveVersion = version;
    m_ActiveBinaryPath = std::move(binaryPath);
    m_ActiveState.assign(stateSnapshot.begin(), stateSnapshot.end());
    m_HasActive = true;
}

void PluginRollbackManager::PromoteVersion(uint32 newVersion,
                                           String newBinaryPath,
                                           std::span<const uint8> checkpointedState)
{
    if (m_HasActive)
    {
        m_PreviousVersion = m_ActiveVersion;
        m_PreviousBinaryPath = std::move(m_ActiveBinaryPath);
        m_PreviousState = std::move(m_ActiveState);
        m_HasPrevious = true;
    }

    m_ActiveVersion = newVersion;
    m_ActiveBinaryPath = std::move(newBinaryPath);
    m_ActiveState.assign(checkpointedState.begin(), checkpointedState.end());
    m_HasActive = true;
}

void PluginRollbackManager::CheckpointActiveState(std::span<const uint8> stateSnapshot)
{
    m_ActiveState.assign(stateSnapshot.begin(), stateSnapshot.end());
}

bool PluginRollbackManager::TriggerRollback(uint32& outFallbackVersion)
{
    outFallbackVersion = 0;
    if (!m_HasPrevious)
    {
        return false;
    }

    const uint32 fallbackVersion = m_PreviousVersion;
    const String fallbackPath = m_PreviousBinaryPath;
    const Vector<uint8> fallbackState = m_PreviousState;

    bool reloadOk = true;
    if (m_ReloadCallback)
    {
        reloadOk = m_ReloadCallback(fallbackVersion, fallbackPath);
    }

    bool restoreOk = true;
    if (reloadOk && m_RestoreStateCallback)
    {
        restoreOk = m_RestoreStateCallback(fallbackVersion, fallbackState);
    }

    if (!reloadOk || !restoreOk)
    {
        return false;
    }

    m_ActiveVersion = fallbackVersion;
    m_ActiveBinaryPath = fallbackPath;
    m_ActiveState = fallbackState;
    m_HasActive = true;

    m_PreviousVersion = 0;
    m_PreviousBinaryPath.clear();
    m_PreviousState.clear();
    m_HasPrevious = false;

    ++m_RollbackCount;
    outFallbackVersion = fallbackVersion;
    return true;
}

void PluginRollbackManager::HandleFault(FaultGuardResult& result)
{
    ++m_FaultCount;
    m_LastFault = result.Kind;

    uint32 fallbackVersion = 0;
    if (TriggerRollback(fallbackVersion))
    {
        result.FallbackVersion = fallbackVersion;
    }
}

} // namespace GameEngine::NativeScripting
