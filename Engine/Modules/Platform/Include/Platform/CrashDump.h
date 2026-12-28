#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::Platform
{

/// Single named register entry captured inside a crash report.
struct CrashRegisterEntry
{
    const char* Name = nullptr;
    std::uint64_t Value = 0u;
};

/// Plain-old-data snapshot formatted into a `.crash` report without heap allocation.
struct CrashReportInfo
{
    const char* SignalName = "UNKNOWN";
    int SignalNumber = 0;
    int SignalCode = 0;
    std::uint64_t FaultAddress = 0u;
    std::uint64_t TimestampUnixSeconds = 0u;
    std::uint64_t ProcessId = 0u;
    std::uint64_t ThreadId = 0u;
    const char* ApplicationName = nullptr;
    std::array<CrashRegisterEntry, 32> Registers{};
    std::size_t RegisterCount = 0u;
    std::array<std::uintptr_t, 64> StackFrames{};
    std::size_t StackFrameCount = 0u;
};

/// Configuration passed to InstallCrashHandler().
struct CrashHandlerConfig
{
    /// Directory receiving timestamped `.crash` files; created during InstallCrashHandler().
    std::filesystem::path CrashDirectory;
    /// Short application identifier included in crash report headers and filenames.
    std::string ApplicationName = "LuciaEngine";
    /// Installs an alternate signal stack on POSIX targets so stack-overflow faults can still log.
    bool UseAlternateStack = true;
    /// When true on POSIX targets, chains to the previously registered signal handler after writing.
    bool ChainPreviousHandler = false;
    /// Mirrors the formatted report and backtrace to stderr when true.
    bool WriteToStderr = true;
};

/// Async-signal-safe lookup mapping a POSIX signal number (or synthetic exception tag) to its name.
const char* SignalNumberToName(int signalNumber) noexcept;

/// Builds a sanitized timestamped `.crash` filename into `outBuffer` without heap allocation.
/// Returns the byte length written (excluding the trailing null terminator).
std::size_t BuildCrashReportFilename(std::string_view appName,
                                     std::uint64_t timestampUnixSeconds,
                                     std::uint64_t processId,
                                     const char* signalName,
                                     std::span<char> outBuffer) noexcept;

/// Returns a sanitized timestamped `.crash` filename string.
std::string BuildCrashReportFilename(std::string_view appName,
                                     std::uint64_t timestampUnixSeconds,
                                     std::uint64_t processId,
                                     const char* signalName);

/// Async-signal-safe crash report formatter writing directly into `outBuffer`.
/// Never allocates, never invokes stdio/locale formatters, and always null-terminates non-empty buffers.
/// Returns the number of bytes written (excluding the trailing null terminator).
std::size_t FormatCrashReport(const CrashReportInfo& info, std::span<char> outBuffer) noexcept;

/// Convenience overload returning the formatted crash report as a std::string (non-signal contexts).
std::string FormatCrashReport(const CrashReportInfo& info);

/// Installs the cross-platform crash handler (POSIX sigaction with alternate stack on macOS/Linux,
/// unhandled exception filter on Windows). Safe to call again to update configuration.
bool InstallCrashHandler(const CrashHandlerConfig& config);

/// Restores previously installed handlers and releases any alternate signal stack allocated at install time.
void UninstallCrashHandler();

/// Returns true while this module's crash handler is actively installed.
bool IsCrashHandlerInstalled() noexcept;

/// Returns the configured crash report output directory, or an empty path when uninstalled.
std::filesystem::path GetCrashDirectory();

} // namespace GameEngine::Platform
