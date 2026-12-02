#include "PlayerCrashHandlers.h"

#include "Logger/Logger.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>

#ifdef _WIN32
#include <windows.h>
#endif

namespace GameEngine
{
namespace
{
void FlushLogsBeforeExit() noexcept
{
    try
    {
        if (Logger::Log::FlushForCrash(Logger::Log::kCrashFlushTimeout))
            return;
    }
    catch (...) {}
    std::fputs("Player crash log flush did not complete\n", stderr);
}

#if defined(__ANDROID__)
struct sigaction s_PreviousSignals[NSIG]{};
#endif

void RestorePlatformSignal(int signal)
{
#if defined(__ANDROID__)
    sigaction(signal, &s_PreviousSignals[signal], nullptr);
#else
    std::signal(signal, SIG_DFL);
#endif
}

void TerminateHandler() noexcept
{
    Logger::Log::SuppressBacktraceCapture();
    Logger::Log::Error("std::terminate called");
    try
    {
        auto eptr = std::current_exception();
        if (eptr)
            std::rethrow_exception(eptr);
    }
    catch (const std::exception& e)
    {
        Logger::Log::Error("Unhandled exception at terminate: {}", e.what());
    }
    catch (...)
    {
        Logger::Log::Error("Unhandled non-std exception at terminate");
    }
    FlushLogsBeforeExit();
    RestorePlatformSignal(SIGABRT);
    std::abort();
}

#ifdef _WIN32
LONG WINAPI UnhandledSEHFilter(EXCEPTION_POINTERS* info)
{
    Logger::Log::SuppressBacktraceCapture();
    const unsigned code = info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionCode : 0;
    Logger::Log::Error("Unhandled SEH exception: 0x{:08X}", code);
    FlushLogsBeforeExit();
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

volatile std::sig_atomic_t s_HandlingSignal = 0;

void SignalHandler(int sig)
{
    if (!s_HandlingSignal)
    {
        s_HandlingSignal = 1;
        Logger::Log::SuppressBacktraceCapture();
        Logger::Log::Error("Caught signal: {}", sig);
        FlushLogsBeforeExit();
    }
    RestorePlatformSignal(sig);
    std::raise(sig);
}
}

namespace
{
void InstallSignalHandler(int signal)
{
#if defined(__ANDROID__)
    struct sigaction action{};
    action.sa_handler = SignalHandler;
    sigemptyset(&action.sa_mask);
    sigaction(signal, &action, &s_PreviousSignals[signal]);
#else
    std::signal(signal, SignalHandler);
#endif
}
}

void InstallPlayerCrashHandlers()
{
    std::set_terminate(TerminateHandler);
#ifdef _WIN32
    SetUnhandledExceptionFilter(UnhandledSEHFilter);
#endif
    InstallSignalHandler(SIGABRT);
#ifdef SIGSEGV
    InstallSignalHandler(SIGSEGV);
#endif
#ifdef SIGTRAP
    // A failed libc++ check in DebugFast traps (SIGTRAP on arm64).
    InstallSignalHandler(SIGTRAP);
#endif
}
}
