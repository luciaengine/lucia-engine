#include "Platform/CrashDump.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#if (defined(__APPLE__) || defined(__linux__) || defined(__unix__)) && !defined(__EMSCRIPTEN__)
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{

using GameEngine::Platform::BuildCrashReportFilename;
using GameEngine::Platform::CrashHandlerConfig;
using GameEngine::Platform::CrashRegisterEntry;
using GameEngine::Platform::CrashReportInfo;
using GameEngine::Platform::FormatCrashReport;
using GameEngine::Platform::GetCrashDirectory;
using GameEngine::Platform::InstallCrashHandler;
using GameEngine::Platform::IsCrashHandlerInstalled;
using GameEngine::Platform::SignalNumberToName;
using GameEngine::Platform::UninstallCrashHandler;

class ScopedTempDir
{
  public:
    explicit ScopedTempDir(const std::string& prefix)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        m_Path = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
        std::filesystem::create_directories(m_Path);
    }

    ~ScopedTempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(m_Path, ec);
    }

    const std::filesystem::path& Path() const noexcept { return m_Path; }

  private:
    std::filesystem::path m_Path;
};

TEST(PlatformCrashDumpTests, MapsKnownSignalNumbersToNames)
{
    EXPECT_STREQ(SignalNumberToName(SIGSEGV), "SIGSEGV");
    EXPECT_STREQ(SignalNumberToName(SIGABRT), "SIGABRT");
    EXPECT_STREQ(SignalNumberToName(SIGFPE), "SIGFPE");
    EXPECT_STREQ(SignalNumberToName(SIGILL), "SIGILL");
#if defined(SIGBUS)
    EXPECT_STREQ(SignalNumberToName(SIGBUS), "SIGBUS");
#endif
    EXPECT_STREQ(SignalNumberToName(-999), "UNKNOWN");
}

TEST(PlatformCrashDumpTests, FormatsCrashReportWithMetadataRegistersAndFrames)
{
    CrashReportInfo info;
    info.ApplicationName = "TestApp";
    info.SignalName = "SIGSEGV";
    info.SignalNumber = SIGSEGV;
    info.SignalCode = 1;
    info.FaultAddress = 0xDEADBEEF12345678ull;
    info.TimestampUnixSeconds = 1700000000ull; // 2023-11-14T22:13:20Z
    info.ProcessId = 4242u;
    info.ThreadId = 77u;
    info.Registers[0] = CrashRegisterEntry{"pc", 0x0000000100001234ull};
    info.Registers[1] = CrashRegisterEntry{"sp", 0x000000016FDFF000ull};
    info.RegisterCount = 2u;
    info.StackFrames[0] = 0x0000000100001234u;
    info.StackFrames[1] = 0x0000000100005678u;
    info.StackFrameCount = 2u;

    const std::string report = FormatCrashReport(info);
    EXPECT_NE(report.find("=== CRASH REPORT ==="), std::string::npos);
    EXPECT_NE(report.find("Application: TestApp"), std::string::npos);
    EXPECT_NE(report.find("2023-11-14T22:13:20Z"), std::string::npos);
    EXPECT_NE(report.find("ProcessId: 4242 ThreadId: 77"), std::string::npos);
    EXPECT_NE(report.find("Signal: SIGSEGV"), std::string::npos);
    EXPECT_NE(report.find("FaultAddress: 0xdeadbeef12345678"), std::string::npos);
    EXPECT_NE(report.find("pc=0x0000000100001234"), std::string::npos);
    EXPECT_NE(report.find("sp=0x000000016fdff000"), std::string::npos);
    EXPECT_NE(report.find("Frames: 2"), std::string::npos);
    EXPECT_NE(report.find("#00 0x0000000100001234"), std::string::npos);
    EXPECT_NE(report.find("#01 0x0000000100005678"), std::string::npos);

    // Small buffer truncation must remain null-terminated and stay strictly in bounds.
    std::array<char, 16> tiny{};
    const std::size_t written = FormatCrashReport(info, tiny);
    EXPECT_EQ(written, 15u);
    EXPECT_EQ(tiny[15], '\0');
}

TEST(PlatformCrashDumpTests, BuildsSanitizedTimestampedCrashFilename)
{
    const std::string filename = BuildCrashReportFilename("my/app:name", 1700000000ull, 1234u, "SIGABRT");
    EXPECT_EQ(filename, "my_app_name-20231114T221320Z-1234-SIGABRT.crash");
}

TEST(PlatformCrashDumpTests, InstallsAndUninstallsHandlerSafely)
{
    ScopedTempDir tempDir("ge_crash_install");
    UninstallCrashHandler();
    EXPECT_FALSE(IsCrashHandlerInstalled());

    CrashHandlerConfig emptyConfig;
    EXPECT_FALSE(InstallCrashHandler(emptyConfig));
    EXPECT_FALSE(IsCrashHandlerInstalled());

    CrashHandlerConfig config;
    config.CrashDirectory = tempDir.Path() / "crashes";
    config.ApplicationName = "CrashUnit";
    config.WriteToStderr = false;

    ASSERT_TRUE(InstallCrashHandler(config));
    EXPECT_TRUE(IsCrashHandlerInstalled());
    EXPECT_TRUE(std::filesystem::exists(config.CrashDirectory));
    EXPECT_EQ(GetCrashDirectory().lexically_normal(), config.CrashDirectory.lexically_normal());

    // Reinstalling updates configuration cleanly without crashing.
    config.ApplicationName = "CrashUnitUpdated";
    ASSERT_TRUE(InstallCrashHandler(config));
    EXPECT_TRUE(IsCrashHandlerInstalled());

    UninstallCrashHandler();
    EXPECT_FALSE(IsCrashHandlerInstalled());
    EXPECT_TRUE(GetCrashDirectory().empty());
}

#if (defined(__APPLE__) || defined(__linux__) || defined(__unix__)) && !defined(__EMSCRIPTEN__)
TEST(PlatformCrashDumpTests, PosixSignalHandlerWritesCrashFileAndBacktraceInChildProcess)
{
    ScopedTempDir tempDir("ge_crash_posix");
    const std::filesystem::path crashDir = tempDir.Path() / "reports";
    std::filesystem::create_directories(crashDir);

    const pid_t pid = ::fork();
    ASSERT_GE(pid, 0);
    if (pid == 0)
    {
        struct rlimit noCore{0, 0};
        ::setrlimit(RLIMIT_CORE, &noCore);

        CrashHandlerConfig config;
        config.CrashDirectory = crashDir;
        config.ApplicationName = "ChildCrashTest";
        config.WriteToStderr = false;
        config.ChainPreviousHandler = false;
        if (!InstallCrashHandler(config))
            ::_exit(2);
        ::raise(SIGABRT);
        ::_exit(3);
    }

    int status = 0;
    ASSERT_EQ(::waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFSIGNALED(status));
    EXPECT_EQ(WTERMSIG(status), SIGABRT);

    std::filesystem::path reportPath;
    for (const auto& entry : std::filesystem::directory_iterator(crashDir))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".crash")
        {
            reportPath = entry.path();
            break;
        }
    }
    ASSERT_FALSE(reportPath.empty()) << "expected a .crash file in " << crashDir;

    std::ifstream in(reportPath);
    ASSERT_TRUE(in.is_open());
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::string contents = buffer.str();
    EXPECT_NE(contents.find("=== CRASH REPORT ==="), std::string::npos);
    EXPECT_NE(contents.find("Application: ChildCrashTest"), std::string::npos);
    EXPECT_NE(contents.find("Signal: SIGABRT"), std::string::npos);
    EXPECT_NE(contents.find("=== STACK TRACE ==="), std::string::npos);
    EXPECT_NE(contents.find("=== SYMBOLIC STACK TRACE ==="), std::string::npos);
}
#endif

} // namespace
