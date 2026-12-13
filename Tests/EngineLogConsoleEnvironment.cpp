#include <gtest/gtest.h>

#include "Core/EngineLoggerBridge.h"
#include "Logger/Logger.h"

// A logger that no one starts has the level Off and drops every record, so an engine
// error does not show in the test output. An example is a control layout that is not
// staged: the test then fails only on a wrong assertion.
//
// Linking this file into a test executable registers the environment. It starts the
// engine's logger with its console sink at Warning, before the first test.
namespace
{

class EngineLogConsoleEnvironment : public ::testing::Environment
{
  public:
    void SetUp() override
    {
        Logger::Log::RedirectToSharedState(GameEngine::GetEngineLoggerState());
        Logger::Log::Initialize({Logger::LogLevel::Warning, false});
    }

    void TearDown() override { Logger::Log::Flush(); }
};

const bool g_EngineLogConsoleEnvironmentRegistered = []
{
    ::testing::AddGlobalTestEnvironment(new EngineLogConsoleEnvironment());
    return true;
}();

} // namespace
