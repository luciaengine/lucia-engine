#include "PlayerCrashHandlers.h"

#include "DeathTestChild.h"
#include "Logger/CallbackSink.h"
#include "Logger/FileSink.h"
#include "Logger/Logger.h"
#include "TestTempDir.h"

#include <chrono>
#include <csignal>
#include <exception>
#include <fstream>
#include <future>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>

#include <gtest/gtest.h>

namespace
{
void ConfigureChild(const std::filesystem::path& filename)
{
    GameEngine::TestUtils::SuppressCrtDialogsInDeathTestChild();
    Logger::Log::Initialize({});
    Logger::Log::ClearSinks();
    Logger::FileSink::Config config;
    config.filename = filename.string();
    config.autoFlush = true;
    Logger::Log::AddSink(std::make_unique<Logger::FileSink>(config));
    GameEngine::InstallPlayerCrashHandlers();

    auto entered = std::make_shared<std::promise<void>>();
    auto drainIsBusy = entered->get_future();
    auto gate = std::make_unique<Logger::CallbackSink>();
    gate->RegisterCallback([entered](const Logger::LogMessage& message)
    {
        if (message.Message == "Player crash test drain gate")
        {
            entered->set_value();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    Logger::Log::AddSink(std::move(gate));
    Logger::Log::Info("Player crash test drain gate");
    drainIsBusy.wait();
}

[[noreturn]] void TerminateWithException()
{
    try { throw std::runtime_error("Player termination test"); }
    catch (...) { std::terminate(); }
}

std::string ReadLog(const std::filesystem::path& filename)
{
    std::ifstream input(filename);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
}

// A re-executed death-test child inherits the parent test temp root, but generating a unique
// subdirectory in each process would send the crash record to a different file.
TEST(PlayerCrashHandlerDeathTest, TerminationWritesTheExceptionBeforeExit)
{
    const auto filename = std::filesystem::temp_directory_path() / "Player-terminate.log";
    ASSERT_TRUE(GameEngine::TestUtils::ProcessIdOfTempRoot(filename.parent_path().filename().string()));
    std::filesystem::remove(filename);
    ASSERT_DEATH({ ConfigureChild(filename); TerminateWithException(); }, "");
    EXPECT_NE(ReadLog(filename).find("Unhandled exception at terminate: Player termination test"), std::string::npos);
}

TEST(PlayerCrashHandlerDeathTest, SignalWritesTheCrashRecordBeforeExit)
{
    const auto filename = std::filesystem::temp_directory_path() / "Player-signal.log";
    ASSERT_TRUE(GameEngine::TestUtils::ProcessIdOfTempRoot(filename.parent_path().filename().string()));
    std::filesystem::remove(filename);
    ASSERT_DEATH({ ConfigureChild(filename); std::raise(SIGABRT); }, "");
    EXPECT_NE(ReadLog(filename).find("Caught signal:"), std::string::npos);
}
