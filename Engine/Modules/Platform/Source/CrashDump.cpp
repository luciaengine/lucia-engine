#include "Platform/CrashDump.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif (defined(__APPLE__) || defined(__linux__) || defined(__unix__)) && !defined(__EMSCRIPTEN__)
#define GE_PLATFORM_POSIX_CRASH_HANDLER 1
#include <cerrno>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#if defined(__APPLE__)
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif
#include <time.h>
#include <unistd.h>
#include <vector>
#endif

namespace GameEngine::Platform
{

namespace
{

constexpr std::size_t kMaxPathBytes = 1024u;
constexpr std::size_t kMaxAppNameBytes = 128u;
constexpr std::size_t kReportBufferBytes = 8192u;
constexpr std::string_view kHexChars = "0123456789abcdef";

// Async-signal-safe bounded writer over a caller-provided char span.
class FixedTextWriter
{
  public:
    explicit FixedTextWriter(std::span<char> buffer) noexcept : m_Buffer(buffer) {}

    void AppendChar(char ch) noexcept
    {
        if (m_Buffer.empty() || m_Length + 1u >= m_Buffer.size())
            return;
        m_Buffer[m_Length++] = ch;
    }

    void Append(std::string_view text) noexcept
    {
        if (m_Buffer.empty())
            return;
        const std::size_t available = m_Buffer.size() > m_Length + 1u ? m_Buffer.size() - m_Length - 1u : 0u;
        const std::size_t count = std::min(text.size(), available);
        if (count > 0u)
        {
            std::memcpy(m_Buffer.data() + m_Length, text.data(), count);
            m_Length += count;
        }
    }

    void AppendCStr(const char* text) noexcept
    {
        if (text == nullptr)
            return;
        std::size_t len = 0u;
        while (text[len] != '\0')
            ++len;
        Append(std::string_view(text, len));
    }

    void AppendSanitizedToken(std::string_view text) noexcept
    {
        for (const char ch : text)
        {
            const bool safe = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                              ch == '-' || ch == '_' || ch == '.';
            AppendChar(safe ? ch : '_');
        }
    }

    void AppendUInt64(std::uint64_t value, int minWidth = 0) noexcept
    {
        std::array<char, 24> digits{};
        std::size_t count = 0u;
        if (value == 0u)
        {
            digits[count++] = '0';
        }
        else
        {
            while (value > 0u && count < digits.size())
            {
                digits[count++] = static_cast<char>('0' + (value % 10u));
                value /= 10u;
            }
        }
        while (static_cast<int>(count) < minWidth && count < digits.size())
            digits[count++] = '0';
        while (count > 0u)
            AppendChar(digits[--count]);
    }

    void AppendInt(int value) noexcept
    {
        if (value < 0)
        {
            AppendChar('-');
            const std::uint64_t magnitude = static_cast<std::uint64_t>(-(static_cast<std::int64_t>(value)));
            AppendUInt64(magnitude);
        }
        else
        {
            AppendUInt64(static_cast<std::uint64_t>(value));
        }
    }

    void AppendHex64(std::uint64_t value) noexcept
    {
        Append("0x");
        std::array<char, 16> digits{};
        for (int i = 15; i >= 0; --i)
        {
            digits[static_cast<std::size_t>(i)] = kHexChars[value & 0xFu];
            value >>= 4u;
        }
        Append(std::string_view(digits.data(), digits.size()));
    }

    // Howard Hinnant's civil-from-days integer algorithm; avoids gmtime/localtime inside signal context.
    void AppendUtcTimestamp(std::uint64_t unixSeconds, bool compact) noexcept
    {
        const std::int64_t totalDays = static_cast<std::int64_t>(unixSeconds / 86400u);
        const std::uint64_t daySeconds = unixSeconds % 86400u;
        const std::int64_t z = totalDays + 719468;
        const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
        const std::uint64_t doe = static_cast<std::uint64_t>(z - era * 146097);
        const std::uint64_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
        std::int64_t year = static_cast<std::int64_t>(yoe) + era * 400;
        const std::uint64_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
        const std::uint64_t mp = (5u * doy + 2u) / 153u;
        const std::uint64_t day = doy - (153u * mp + 2u) / 5u + 1u;
        const std::uint64_t month = mp < 10u ? mp + 3u : mp - 9u;
        year += (month <= 2u) ? 1 : 0;

        const std::uint64_t hour = daySeconds / 3600u;
        const std::uint64_t minute = (daySeconds % 3600u) / 60u;
        const std::uint64_t second = daySeconds % 60u;

        AppendUInt64(year >= 0 ? static_cast<std::uint64_t>(year) : 0u, 4);
        if (!compact)
            AppendChar('-');
        AppendUInt64(month, 2);
        if (!compact)
            AppendChar('-');
        AppendUInt64(day, 2);
        AppendChar('T');
        AppendUInt64(hour, 2);
        if (!compact)
            AppendChar(':');
        AppendUInt64(minute, 2);
        if (!compact)
            AppendChar(':');
        AppendUInt64(second, 2);
        AppendChar('Z');
    }

    std::size_t Finish() noexcept
    {
        if (!m_Buffer.empty())
            m_Buffer[m_Length] = '\0';
        return m_Length;
    }

  private:
    std::span<char> m_Buffer;
    std::size_t m_Length = 0u;
};

void CopyTruncated(std::string_view src, std::span<char> dst) noexcept
{
    if (dst.empty())
        return;
    const std::size_t count = std::min(src.size(), dst.size() - 1u);
    if (count > 0u)
        std::memcpy(dst.data(), src.data(), count);
    dst[count] = '\0';
}

struct HandlerState
{
    std::mutex ControlMutex;
    std::atomic<bool> Installed{false};
    std::atomic<bool> InCrashHandler{false};
    std::atomic<bool> ChainPreviousHandler{false};
    std::atomic<bool> WriteToStderr{true};
    std::array<char, kMaxPathBytes> CrashDirUtf8{};
    std::array<char, kMaxAppNameBytes> AppName{};
#if defined(_WIN32)
    std::array<wchar_t, kMaxPathBytes> CrashDirWide{};
    LPTOP_LEVEL_EXCEPTION_FILTER PreviousFilter = nullptr;
#elif defined(GE_PLATFORM_POSIX_CRASH_HANDLER)
    static constexpr std::array<int, 5> kSignals = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL};
    std::array<struct sigaction, kSignals.size()> PreviousActions{};
    std::vector<std::byte> AltStackStorage;
    stack_t PreviousAltStack{};
    bool HasAltStack = false;
#endif
};

HandlerState& GetHandlerState() noexcept
{
    static HandlerState s_State;
    return s_State;
}

#if defined(GE_PLATFORM_POSIX_CRASH_HANDLER)

void WriteAllFd(int fd, std::span<const char> bytes) noexcept
{
    std::size_t offset = 0u;
    while (offset < bytes.size())
    {
        const ssize_t written = ::write(fd, bytes.data() + offset, bytes.size() - offset);
        if (written < 0)
        {
            if (errno == EINTR)
                continue;
            return;
        }
        offset += static_cast<std::size_t>(written);
    }
}

void AppendRegister(CrashReportInfo& info, const char* name, std::uint64_t value) noexcept
{
    if (info.RegisterCount >= info.Registers.size())
        return;
    info.Registers[info.RegisterCount++] = CrashRegisterEntry{name, value};
}

void PopulatePosixRegisters(CrashReportInfo& info, const void* rawContext) noexcept
{
    if (rawContext == nullptr)
        return;
    const auto* uc = static_cast<const ucontext_t*>(rawContext);
#if defined(__APPLE__) && defined(__aarch64__)
    if (uc->uc_mcontext == nullptr)
        return;
    const auto& ss = uc->uc_mcontext->__ss;
    const auto& es = uc->uc_mcontext->__es;
    AppendRegister(info, "pc", ss.__pc);
    AppendRegister(info, "sp", ss.__sp);
    AppendRegister(info, "lr", ss.__lr);
    AppendRegister(info, "fp", ss.__fp);
    AppendRegister(info, "cpsr", static_cast<std::uint64_t>(ss.__cpsr));
    AppendRegister(info, "far", es.__far);
    constexpr std::array<const char*, 26> kNames = {
        "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
        "x13", "x14", "x15", "x16", "x17", "x18", "x19", "x20", "x21", "x22", "x23", "x24", "x25"};
    for (std::size_t i = 0u; i < kNames.size(); ++i)
        AppendRegister(info, kNames[i], ss.__x[i]);
#elif defined(__APPLE__) && defined(__x86_64__)
    if (uc->uc_mcontext == nullptr)
        return;
    const auto& ss = uc->uc_mcontext->__ss;
    AppendRegister(info, "rip", ss.__rip);
    AppendRegister(info, "rsp", ss.__rsp);
    AppendRegister(info, "rbp", ss.__rbp);
    AppendRegister(info, "rax", ss.__rax);
    AppendRegister(info, "rbx", ss.__rbx);
    AppendRegister(info, "rcx", ss.__rcx);
    AppendRegister(info, "rdx", ss.__rdx);
    AppendRegister(info, "rsi", ss.__rsi);
    AppendRegister(info, "rdi", ss.__rdi);
    AppendRegister(info, "r8", ss.__r8);
    AppendRegister(info, "r9", ss.__r9);
    AppendRegister(info, "r10", ss.__r10);
    AppendRegister(info, "r11", ss.__r11);
    AppendRegister(info, "r12", ss.__r12);
    AppendRegister(info, "r13", ss.__r13);
    AppendRegister(info, "r14", ss.__r14);
    AppendRegister(info, "r15", ss.__r15);
    AppendRegister(info, "rflags", ss.__rflags);
#elif defined(__linux__) && defined(__x86_64__)
    const auto& gregs = uc->uc_mcontext.gregs;
    AppendRegister(info, "rip", static_cast<std::uint64_t>(gregs[REG_RIP]));
    AppendRegister(info, "rsp", static_cast<std::uint64_t>(gregs[REG_RSP]));
    AppendRegister(info, "rbp", static_cast<std::uint64_t>(gregs[REG_RBP]));
    AppendRegister(info, "rax", static_cast<std::uint64_t>(gregs[REG_RAX]));
    AppendRegister(info, "rbx", static_cast<std::uint64_t>(gregs[REG_RBX]));
    AppendRegister(info, "rcx", static_cast<std::uint64_t>(gregs[REG_RCX]));
    AppendRegister(info, "rdx", static_cast<std::uint64_t>(gregs[REG_RDX]));
    AppendRegister(info, "rsi", static_cast<std::uint64_t>(gregs[REG_RSI]));
    AppendRegister(info, "rdi", static_cast<std::uint64_t>(gregs[REG_RDI]));
    AppendRegister(info, "r8", static_cast<std::uint64_t>(gregs[REG_R8]));
    AppendRegister(info, "r9", static_cast<std::uint64_t>(gregs[REG_R9]));
    AppendRegister(info, "r10", static_cast<std::uint64_t>(gregs[REG_R10]));
    AppendRegister(info, "r11", static_cast<std::uint64_t>(gregs[REG_R11]));
    AppendRegister(info, "r12", static_cast<std::uint64_t>(gregs[REG_R12]));
    AppendRegister(info, "r13", static_cast<std::uint64_t>(gregs[REG_R13]));
    AppendRegister(info, "r14", static_cast<std::uint64_t>(gregs[REG_R14]));
    AppendRegister(info, "r15", static_cast<std::uint64_t>(gregs[REG_R15]));
    AppendRegister(info, "efl", static_cast<std::uint64_t>(gregs[REG_EFL]));
#elif defined(__linux__) && defined(__aarch64__)
    const auto& mc = uc->uc_mcontext;
    AppendRegister(info, "pc", static_cast<std::uint64_t>(mc.pc));
    AppendRegister(info, "sp", static_cast<std::uint64_t>(mc.sp));
    AppendRegister(info, "pstate", static_cast<std::uint64_t>(mc.pstate));
    AppendRegister(info, "fp", static_cast<std::uint64_t>(mc.regs[29]));
    AppendRegister(info, "lr", static_cast<std::uint64_t>(mc.regs[30]));
    constexpr std::array<const char*, 27> kNames = {
        "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13",
        "x14", "x15", "x16", "x17", "x18", "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26"};
    for (std::size_t i = 0u; i < kNames.size(); ++i)
        AppendRegister(info, kNames[i], static_cast<std::uint64_t>(mc.regs[i]));
#else
    (void)uc;
#endif
}

const struct sigaction* FindPreviousAction(const HandlerState& state, int signalNumber) noexcept
{
    for (std::size_t i = 0u; i < HandlerState::kSignals.size(); ++i)
    {
        if (HandlerState::kSignals[i] == signalNumber)
            return &state.PreviousActions[i];
    }
    return nullptr;
}

void PosixSignalHandler(int signalNumber, siginfo_t* sigInfo, void* rawContext) noexcept
{
    HandlerState& state = GetHandlerState();
    if (state.InCrashHandler.exchange(true, std::memory_order_acq_rel))
        ::_exit(128 + signalNumber);

    CrashReportInfo info;
    info.SignalName = SignalNumberToName(signalNumber);
    info.SignalNumber = signalNumber;
    info.SignalCode = sigInfo != nullptr ? sigInfo->si_code : 0;
    info.FaultAddress = sigInfo != nullptr ? reinterpret_cast<std::uintptr_t>(sigInfo->si_addr) : 0u;
    const time_t now = ::time(nullptr);
    info.TimestampUnixSeconds = now > 0 ? static_cast<std::uint64_t>(now) : 0u;
    info.ProcessId = static_cast<std::uint64_t>(::getpid());
    info.ThreadId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(::pthread_self()));
    info.ApplicationName = state.AppName.data();
    PopulatePosixRegisters(info, rawContext);

    std::array<void*, 64> rawFrames{};
    const int frameCount = ::backtrace(rawFrames.data(), static_cast<int>(rawFrames.size()));
    const int safeFrameCount = frameCount > 0 ? frameCount : 0;
    info.StackFrameCount = static_cast<std::size_t>(safeFrameCount);
    for (std::size_t i = 0u; i < info.StackFrameCount; ++i)
        info.StackFrames[i] = reinterpret_cast<std::uintptr_t>(rawFrames[i]);

    std::array<char, kReportBufferBytes> reportBuffer{};
    const std::size_t reportLength = FormatCrashReport(info, reportBuffer);

    std::array<char, 256> filenameBuffer{};
    const std::size_t nameLength = BuildCrashReportFilename(
        state.AppName.data(), info.TimestampUnixSeconds, info.ProcessId, info.SignalName, filenameBuffer);

    std::array<char, kMaxPathBytes + 300u> fullPath{};
    FixedTextWriter pathWriter(fullPath);
    pathWriter.AppendCStr(state.CrashDirUtf8.data());
    pathWriter.AppendChar('/');
    pathWriter.Append(std::string_view(filenameBuffer.data(), nameLength));
    pathWriter.Finish();

    const int fd = ::open(fullPath.data(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0)
    {
        WriteAllFd(fd, std::span<const char>(reportBuffer.data(), reportLength));
        constexpr std::string_view kSymbolsHeader = "\n=== SYMBOLIC STACK TRACE ===\n";
        WriteAllFd(fd, kSymbolsHeader);
        if (safeFrameCount > 0)
            ::backtrace_symbols_fd(rawFrames.data(), safeFrameCount, fd);
        ::close(fd);
    }

    if (state.WriteToStderr.load(std::memory_order_acquire))
    {
        WriteAllFd(STDERR_FILENO, std::span<const char>(reportBuffer.data(), reportLength));
        constexpr std::string_view kSymbolsHeader = "\n=== SYMBOLIC STACK TRACE ===\n";
        WriteAllFd(STDERR_FILENO, kSymbolsHeader);
        if (safeFrameCount > 0)
            ::backtrace_symbols_fd(rawFrames.data(), safeFrameCount, STDERR_FILENO);
    }

    const struct sigaction* previous = state.ChainPreviousHandler.load(std::memory_order_acquire)
                                           ? FindPreviousAction(state, signalNumber)
                                           : nullptr;
    if (previous != nullptr && (previous->sa_flags & SA_SIGINFO) != 0 && previous->sa_sigaction != nullptr)
    {
        previous->sa_sigaction(signalNumber, sigInfo, rawContext);
        ::_exit(128 + signalNumber);
    }
    if (previous != nullptr && previous->sa_handler != SIG_DFL && previous->sa_handler != SIG_IGN &&
        previous->sa_handler != nullptr)
    {
        ::sigaction(signalNumber, previous, nullptr);
        ::raise(signalNumber);
        ::_exit(128 + signalNumber);
    }

    struct sigaction defaultAction{};
    defaultAction.sa_handler = SIG_DFL;
    sigemptyset(&defaultAction.sa_mask);
    ::sigaction(signalNumber, &defaultAction, nullptr);
    sigset_t unblock{};
    sigemptyset(&unblock);
    sigaddset(&unblock, signalNumber);
    ::sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
    ::raise(signalNumber);
    ::_exit(128 + signalNumber);
}

#elif defined(_WIN32)

const char* ExceptionCodeToName(DWORD code) noexcept
{
    switch (code)
    {
    case EXCEPTION_ACCESS_VIOLATION: return "SIGSEGV";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "SIGILL";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_INVALID_OPERATION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW: return "SIGFPE";
    case EXCEPTION_IN_PAGE_ERROR: return "SIGBUS";
    default: return "EXCEPTION";
    }
}

void AppendWinRegister(CrashReportInfo& info, const char* name, std::uint64_t value) noexcept
{
    if (info.RegisterCount >= info.Registers.size())
        return;
    info.Registers[info.RegisterCount++] = CrashRegisterEntry{name, value};
}

LONG WINAPI WindowsUnhandledExceptionFilter(EXCEPTION_POINTERS* exceptionPointers) noexcept
{
    HandlerState& state = GetHandlerState();
    if (state.InCrashHandler.exchange(true, std::memory_order_acq_rel))
        return EXCEPTION_EXECUTE_HANDLER;

    CrashReportInfo info;
    DWORD code = 0u;
    if (exceptionPointers != nullptr && exceptionPointers->ExceptionRecord != nullptr)
    {
        code = exceptionPointers->ExceptionRecord->ExceptionCode;
        info.FaultAddress = reinterpret_cast<std::uintptr_t>(exceptionPointers->ExceptionRecord->ExceptionAddress);
    }
    info.SignalName = ExceptionCodeToName(code);
    info.SignalNumber = static_cast<int>(code);

    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr std::uint64_t kWindowsToUnixEpochSeconds = 11644473600ull;
    const std::uint64_t seconds = uli.QuadPart / 10000000ull;
    info.TimestampUnixSeconds = seconds > kWindowsToUnixEpochSeconds ? seconds - kWindowsToUnixEpochSeconds : 0u;
    info.ProcessId = static_cast<std::uint64_t>(::GetCurrentProcessId());
    info.ThreadId = static_cast<std::uint64_t>(::GetCurrentThreadId());
    info.ApplicationName = state.AppName.data();

    if (exceptionPointers != nullptr && exceptionPointers->ContextRecord != nullptr)
    {
        const CONTEXT* ctx = exceptionPointers->ContextRecord;
#if defined(_M_X64)
        AppendWinRegister(info, "rip", ctx->Rip);
        AppendWinRegister(info, "rsp", ctx->Rsp);
        AppendWinRegister(info, "rbp", ctx->Rbp);
        AppendWinRegister(info, "rax", ctx->Rax);
        AppendWinRegister(info, "rbx", ctx->Rbx);
        AppendWinRegister(info, "rcx", ctx->Rcx);
        AppendWinRegister(info, "rdx", ctx->Rdx);
        AppendWinRegister(info, "rsi", ctx->Rsi);
        AppendWinRegister(info, "rdi", ctx->Rdi);
        AppendWinRegister(info, "r8", ctx->R8);
        AppendWinRegister(info, "r9", ctx->R9);
        AppendWinRegister(info, "r10", ctx->R10);
        AppendWinRegister(info, "r11", ctx->R11);
        AppendWinRegister(info, "r12", ctx->R12);
        AppendWinRegister(info, "r13", ctx->R13);
        AppendWinRegister(info, "r14", ctx->R14);
        AppendWinRegister(info, "r15", ctx->R15);
#elif defined(_M_ARM64)
        AppendWinRegister(info, "pc", ctx->Pc);
        AppendWinRegister(info, "sp", ctx->Sp);
        AppendWinRegister(info, "lr", ctx->Lr);
        AppendWinRegister(info, "fp", ctx->Fp);
#else
        (void)ctx;
#endif
    }

    std::array<void*, 64> rawFrames{};
    const USHORT frameCount = ::CaptureStackBackTrace(0u, static_cast<DWORD>(rawFrames.size()), rawFrames.data(), nullptr);
    info.StackFrameCount = static_cast<std::size_t>(frameCount);
    for (std::size_t i = 0u; i < info.StackFrameCount; ++i)
        info.StackFrames[i] = reinterpret_cast<std::uintptr_t>(rawFrames[i]);

    std::array<char, kReportBufferBytes> reportBuffer{};
    const std::size_t reportLength = FormatCrashReport(info, reportBuffer);

    std::array<char, 256> filenameBuffer{};
    const std::size_t nameLength = BuildCrashReportFilename(
        state.AppName.data(), info.TimestampUnixSeconds, info.ProcessId, info.SignalName, filenameBuffer);

    std::array<wchar_t, kMaxPathBytes + 300u> fullPath{};
    std::size_t len = 0u;
    while (len + 1u < fullPath.size() && state.CrashDirWide[len] != L'\0')
    {
        fullPath[len] = state.CrashDirWide[len];
        ++len;
    }
    if (len + 1u < fullPath.size())
        fullPath[len++] = std::filesystem::path::preferred_separator;
    for (std::size_t i = 0u; i < nameLength && len + 1u < fullPath.size(); ++i)
        fullPath[len++] = static_cast<wchar_t>(static_cast<unsigned char>(filenameBuffer[i]));
    fullPath[len] = L'\0';

    const HANDLE file = ::CreateFileW(
        fullPath.data(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        DWORD bytesWritten = 0u;
        ::WriteFile(file, reportBuffer.data(), static_cast<DWORD>(reportLength), &bytesWritten, nullptr);
        ::CloseHandle(file);
    }

    if (state.WriteToStderr.load(std::memory_order_acquire))
    {
        const HANDLE stderrHandle = ::GetStdHandle(STD_ERROR_HANDLE);
        if (stderrHandle != nullptr && stderrHandle != INVALID_HANDLE_VALUE)
        {
            DWORD bytesWritten = 0u;
            ::WriteFile(stderrHandle, reportBuffer.data(), static_cast<DWORD>(reportLength), &bytesWritten, nullptr);
        }
    }

    if (state.PreviousFilter != nullptr)
        return state.PreviousFilter(exceptionPointers);
    return EXCEPTION_CONTINUE_SEARCH;
}

#endif

} // namespace

const char* SignalNumberToName(int signalNumber) noexcept
{
    switch (signalNumber)
    {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGFPE: return "SIGFPE";
    case SIGILL: return "SIGILL";
#if defined(SIGBUS)
    case SIGBUS: return "SIGBUS";
#endif
#if defined(SIGTRAP)
    case SIGTRAP: return "SIGTRAP";
#endif
    default: return "UNKNOWN";
    }
}

std::size_t BuildCrashReportFilename(std::string_view appName,
                                     std::uint64_t timestampUnixSeconds,
                                     std::uint64_t processId,
                                     const char* signalName,
                                     std::span<char> outBuffer) noexcept
{
    FixedTextWriter writer(outBuffer);
    writer.AppendSanitizedToken(appName.empty() ? std::string_view("app") : appName);
    writer.AppendChar('-');
    writer.AppendUtcTimestamp(timestampUnixSeconds, true);
    writer.AppendChar('-');
    writer.AppendUInt64(processId);
    writer.AppendChar('-');
    writer.AppendSanitizedToken(signalName != nullptr ? std::string_view(signalName) : std::string_view("UNKNOWN"));
    writer.Append(".crash");
    return writer.Finish();
}

std::string BuildCrashReportFilename(std::string_view appName,
                                     std::uint64_t timestampUnixSeconds,
                                     std::uint64_t processId,
                                     const char* signalName)
{
    std::array<char, 256> buffer{};
    const std::size_t len = BuildCrashReportFilename(appName, timestampUnixSeconds, processId, signalName, buffer);
    return std::string(buffer.data(), len);
}

std::size_t FormatCrashReport(const CrashReportInfo& info, std::span<char> outBuffer) noexcept
{
    FixedTextWriter writer(outBuffer);
    writer.Append("=== CRASH REPORT ===\n");
    if (info.ApplicationName != nullptr && info.ApplicationName[0] != '\0')
    {
        writer.Append("Application: ");
        writer.AppendCStr(info.ApplicationName);
        writer.AppendChar('\n');
    }
    writer.Append("Timestamp: ");
    writer.AppendUtcTimestamp(info.TimestampUnixSeconds, false);
    writer.Append(" (");
    writer.AppendUInt64(info.TimestampUnixSeconds);
    writer.Append(")\n");

    writer.Append("ProcessId: ");
    writer.AppendUInt64(info.ProcessId);
    writer.Append(" ThreadId: ");
    writer.AppendUInt64(info.ThreadId);
    writer.AppendChar('\n');

    writer.Append("Signal: ");
    writer.AppendCStr(info.SignalName != nullptr ? info.SignalName : SignalNumberToName(info.SignalNumber));
    writer.Append(" (");
    writer.AppendInt(info.SignalNumber);
    writer.Append(") Code: ");
    writer.AppendInt(info.SignalCode);
    writer.AppendChar('\n');

    writer.Append("FaultAddress: ");
    writer.AppendHex64(info.FaultAddress);
    writer.AppendChar('\n');

    if (info.RegisterCount > 0u)
    {
        writer.Append("\n=== REGISTERS ===\n");
        const std::size_t count = std::min(info.RegisterCount, info.Registers.size());
        for (std::size_t i = 0u; i < count; ++i)
        {
            const CrashRegisterEntry& reg = info.Registers[i];
            if (reg.Name == nullptr)
                continue;
            writer.AppendCStr(reg.Name);
            writer.AppendChar('=');
            writer.AppendHex64(reg.Value);
            writer.AppendChar(((i + 1u) % 4u == 0u || i + 1u == count) ? '\n' : ' ');
        }
    }

    writer.Append("\n=== STACK TRACE ===\n");
    const std::size_t frameCount = std::min(info.StackFrameCount, info.StackFrames.size());
    writer.Append("Frames: ");
    writer.AppendUInt64(frameCount);
    writer.AppendChar('\n');
    for (std::size_t i = 0u; i < frameCount; ++i)
    {
        writer.Append("#");
        writer.AppendUInt64(i, 2);
        writer.Append(" ");
        writer.AppendHex64(static_cast<std::uint64_t>(info.StackFrames[i]));
        writer.AppendChar('\n');
    }

    return writer.Finish();
}

std::string FormatCrashReport(const CrashReportInfo& info)
{
    std::array<char, kReportBufferBytes> buffer{};
    const std::size_t len = FormatCrashReport(info, buffer);
    return std::string(buffer.data(), len);
}

bool InstallCrashHandler(const CrashHandlerConfig& config)
{
    if (config.CrashDirectory.empty())
        return false;

    std::error_code ec;
    std::filesystem::create_directories(config.CrashDirectory, ec);
    if (ec)
        return false;

    HandlerState& state = GetHandlerState();
    std::lock_guard<std::mutex> lock(state.ControlMutex);

    const std::string dirUtf8 = config.CrashDirectory.lexically_normal().generic_string();
    if (dirUtf8.size() + 1u > state.CrashDirUtf8.size())
        return false;

    CopyTruncated(dirUtf8, state.CrashDirUtf8);
    CopyTruncated(config.ApplicationName.empty() ? std::string_view("LuciaEngine")
                                                 : std::string_view(config.ApplicationName),
                  state.AppName);
    state.ChainPreviousHandler.store(config.ChainPreviousHandler, std::memory_order_release);
    state.WriteToStderr.store(config.WriteToStderr, std::memory_order_release);
    state.InCrashHandler.store(false, std::memory_order_release);

#if defined(_WIN32)
    const std::wstring dirWide = config.CrashDirectory.lexically_normal().wstring();
    if (dirWide.size() + 1u > state.CrashDirWide.size())
        return false;
    std::memcpy(state.CrashDirWide.data(), dirWide.data(), dirWide.size() * sizeof(wchar_t));
    state.CrashDirWide[dirWide.size()] = L'\0';
    if (!state.Installed.load(std::memory_order_acquire))
        state.PreviousFilter = ::SetUnhandledExceptionFilter(&WindowsUnhandledExceptionFilter);
    state.Installed.store(true, std::memory_order_release);
    return true;
#elif defined(GE_PLATFORM_POSIX_CRASH_HANDLER)
    // Warm up the stack-unwinder outside signal context so lazy shared-library initialization cannot run on crash.
    std::array<void*, 4> warmupFrames{};
    (void)::backtrace(warmupFrames.data(), static_cast<int>(warmupFrames.size()));

    if (config.UseAlternateStack && !state.HasAltStack)
    {
        const std::size_t altSize = std::max<std::size_t>(static_cast<std::size_t>(SIGSTKSZ), 65536u);
        state.AltStackStorage.resize(altSize);
        stack_t altStack{};
        altStack.ss_sp = state.AltStackStorage.data();
        altStack.ss_size = state.AltStackStorage.size();
        altStack.ss_flags = 0;
        if (::sigaltstack(&altStack, &state.PreviousAltStack) == 0)
            state.HasAltStack = true;
    }

    const bool savePrevious = !state.Installed.load(std::memory_order_acquire);
    struct sigaction action{};
    action.sa_sigaction = &PosixSignalHandler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO | (state.HasAltStack ? SA_ONSTACK : 0);

    for (std::size_t i = 0u; i < HandlerState::kSignals.size(); ++i)
    {
        struct sigaction* prevOut = savePrevious ? &state.PreviousActions[i] : nullptr;
        if (::sigaction(HandlerState::kSignals[i], &action, prevOut) != 0)
            return false;
    }

    state.Installed.store(true, std::memory_order_release);
    return true;
#else
    return false;
#endif
}

void UninstallCrashHandler()
{
    HandlerState& state = GetHandlerState();
    std::lock_guard<std::mutex> lock(state.ControlMutex);
    if (!state.Installed.load(std::memory_order_acquire))
        return;

#if defined(_WIN32)
    ::SetUnhandledExceptionFilter(state.PreviousFilter);
    state.PreviousFilter = nullptr;
#elif defined(GE_PLATFORM_POSIX_CRASH_HANDLER)
    for (std::size_t i = 0u; i < HandlerState::kSignals.size(); ++i)
        ::sigaction(HandlerState::kSignals[i], &state.PreviousActions[i], nullptr);
    if (state.HasAltStack)
    {
        ::sigaltstack(&state.PreviousAltStack, nullptr);
        state.AltStackStorage.clear();
        state.HasAltStack = false;
    }
#endif

    state.Installed.store(false, std::memory_order_release);
    state.InCrashHandler.store(false, std::memory_order_release);
    state.CrashDirUtf8[0] = '\0';
}

bool IsCrashHandlerInstalled() noexcept
{
    return GetHandlerState().Installed.load(std::memory_order_acquire);
}

std::filesystem::path GetCrashDirectory()
{
    HandlerState& state = GetHandlerState();
    std::lock_guard<std::mutex> lock(state.ControlMutex);
#if defined(_WIN32)
    if (state.CrashDirWide[0] == L'\0')
        return {};
    return std::filesystem::path(state.CrashDirWide.data());
#else
    if (state.CrashDirUtf8[0] == '\0')
        return {};
    return std::filesystem::path(state.CrashDirUtf8.data());
#endif
}

} // namespace GameEngine::Platform
