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

TEST(PlayerCrashHandlerDeathTest, TerminationWritesTheExceptionBeforeExit)
{
    const GameEngine::TestUtils::ScopedTempDir directory(
        GameEngine::TestUtils::MakeUniqueTempDirectory("ge_player_terminate"));
    const auto filename = directory.Path() / "Player.log";
    ASSERT_DEATH({ ConfigureChild(filename); TerminateWithException(); }, "");
    EXPECT_NE(ReadLog(filename).find("Unhandled exception at terminate: Player termination test"), std::string::npos);
}

TEST(PlayerCrashHandlerDeathTest, SignalWritesTheCrashRecordBeforeExit)
{
    const GameEngine::TestUtils::ScopedTempDir directory(
        GameEngine::TestUtils::MakeUniqueTempDirectory("ge_player_signal"));
    const auto filename = directory.Path() / "Player.log";
    ASSERT_DEATH({ ConfigureChild(filename); std::raise(SIGABRT); }, "");
    EXPECT_NE(ReadLog(filename).find("Caught signal:"), std::string::npos);
}
