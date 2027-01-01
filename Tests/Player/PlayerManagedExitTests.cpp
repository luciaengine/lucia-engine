#include "Engine/Build/CancellableShellProcess.h"
#include "Platform/Process.h"
#include "StagedTestPaths.h"
#include "TestTempDir.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace
{

namespace fs = std::filesystem;

constexpr std::chrono::minutes kShutdownTimeout{2};
constexpr const char* kUpdateLine = "EXIT_PROBE_UPDATE ";

struct ExitScenario
{
    const char* Mode;
    int ExitCode;
};

// Copies the exit probe game into `project` and fills `launch` to run it with the Player. `runFlags` come
// before the config and asset-root flags. The probe asks to quit on its third update.
void PrepareExitProbe(const fs::path& project, const char* mode, std::vector<std::string> runFlags,
                      GameEngine::ProcessLaunch& launch)
{
    const fs::path fixture = GameEngine::TestPaths::ExecutableDirectory() / "PlayerExitFixture";
    ASSERT_TRUE(fs::is_regular_file(fixture / "ScriptAssemblies/GameEngine.Scripts.dll"));
    fs::copy(fixture, project, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    fs::create_directories(project / "Profile");

    const nlohmann::json config{
        {"gameName", "PlayerManagedExitTests"},
        {"startupScene", "Main.scene"},
        {"scriptAssemblyPath", (project / "ScriptAssemblies/GameEngine.Scripts.dll").generic_string()}};
    std::ofstream(project / "game.config") << config.dump();

    launch.Executable = GE_TEST_PLAYER_EXECUTABLE;
    launch.WorkingDirectory = project;
    launch.Arguments = std::move(runFlags);
    launch.Arguments.insert(launch.Arguments.end(), {"--config", (project / "game.config").string(),
                                                     "--asset-root", (project / "Assets").string()});
    launch.Environment = {{"EXIT_PROBE_MODE", mode},
                          {"APPDATA", (project / "Profile").string()},
                          {"LOCALAPPDATA", (project / "Profile").string()},
                          {"XDG_CACHE_HOME", (project / "Profile/Cache").string()}};
}

TEST(PlayerPlaytest, HeadlessRunUsesASeparateProfileAndLeavesAnExistingReportAlone)
{
    const GameEngine::TestUtils::ScopedTempDir scratch(
        GameEngine::TestUtils::MakeUniqueTempDirectory("PlayerPlaytest"));
    const auto& project = scratch.Path();
    GameEngine::ProcessLaunch launch;
    ASSERT_NO_FATAL_FAILURE(PrepareExitProbe(
        project, "Playtest", {"--headless", "--unpaced", "--fixed-fps", "60", "--playtest", "plan.json",
                              "--playtest-output", "report.json"}, launch));
    std::ofstream(project / "plan.json") << R"({"steps":[{"action":"expect_entity","name":"Exit Probe"}]})";
    const auto deadline = std::chrono::steady_clock::now() + kShutdownTimeout;
    std::string output;
    const auto run = [&]
    {
        GameEngine::CancellableShellProcess process;
        return process.Run(launch,
            [deadline] { return std::chrono::steady_clock::now() >= deadline; },
            [&output](const std::string& line) { output += line + '\n'; });
    };

    const auto result = run();
    SCOPED_TRACE(output + result.stderrTail);
    ASSERT_FALSE(result.cancelled);
    ASSERT_EQ(result.exitCode, 0);
    const auto report = project / "report.json";
    const auto receipt = nlohmann::json::parse(std::ifstream(report), nullptr, false);
    ASSERT_TRUE(receipt.is_object());
    EXPECT_EQ(receipt.at("passed"), true);
    EXPECT_EQ(receipt.at("checksPassed"), 1);
    EXPECT_EQ(receipt.at("headless"), true);
    EXPECT_EQ(receipt.at("fixedFps"), 60);
    EXPECT_EQ(receipt.at("planSha256").get<std::string>().size(), 64u);
    EXPECT_TRUE(fs::is_directory(project / "PlaytestData/Saves"));
#if LOGGER_ENABLE_FILE_LOGGING
    EXPECT_TRUE(fs::is_directory(project / "PlaytestData/Data/PlayerManagedExitTests/Logs"));
#endif

    std::ofstream(report) << "original";
    EXPECT_NE(run().exitCode, 0);
    std::string contents;
    std::ifstream(report) >> contents;
    EXPECT_EQ(contents, "original");
}

TEST(PlayerPlaytest, ExitingBeforeTheLastAssertionDoesNotPass)
{
    const GameEngine::TestUtils::ScopedTempDir scratch(
        GameEngine::TestUtils::MakeUniqueTempDirectory("PlayerInterruptedPlaytest"));
    const auto& project = scratch.Path();
    GameEngine::ProcessLaunch launch;
    ASSERT_NO_FATAL_FAILURE(PrepareExitProbe(
        project, "Default", {"--headless", "--unpaced", "--fixed-fps", "60", "--playtest", "plan.json",
                              "--playtest-output", "report.json"}, launch));
    std::ofstream(project / "plan.json") << R"({"steps":[{"action":"expect_entity","name":"Unreachable"}]})";
    const auto deadline = std::chrono::steady_clock::now() + kShutdownTimeout;
    GameEngine::CancellableShellProcess process;
    const auto result = process.Run(launch,
        [deadline] { return std::chrono::steady_clock::now() >= deadline; },
        [](const std::string&) {});

    ASSERT_FALSE(result.cancelled);
    ASSERT_EQ(result.exitCode, 3);
    const auto receipt = nlohmann::json::parse(std::ifstream(project / "report.json"), nullptr, false);
    ASSERT_TRUE(receipt.is_object());
    EXPECT_EQ(receipt.at("passed"), false);
    EXPECT_EQ(receipt.at("gameExitCode"), 0);
    EXPECT_NE(receipt.at("reason").get<std::string>().find("exited"), std::string::npos);
}

class PlayerManagedExit : public ::testing::TestWithParam<ExitScenario>
{
};

TEST_P(PlayerManagedExit, RequestStopsPlayerAfterTheCurrentFrame)
{
    const auto& scenario = GetParam();
    const GameEngine::TestUtils::ScopedTempDir scratch(
        GameEngine::TestUtils::MakeUniqueTempDirectory("PlayerManagedExit"));
    const fs::path& project = scratch.Path();
    GameEngine::ProcessLaunch launch;
    // The guard ends a broken run; the assertions below require the script to end it at frame 3.
    ASSERT_NO_FATAL_FAILURE(
        PrepareExitProbe(project, scenario.Mode, {"--headless", "--fixed-fps", "60", "--quit-after", "120"}, launch));

    const auto deadline = std::chrono::steady_clock::now() + kShutdownTimeout;
    std::string output;
    int updateCalls = 0;
    GameEngine::CancellableShellProcess process;
    const auto result = process.Run(launch,
        [deadline] { return std::chrono::steady_clock::now() >= deadline; },
        [&output, &updateCalls](const std::string& line)
        {
            output += line + '\n';
            if (line.find(kUpdateLine) != std::string::npos)
                ++updateCalls;
        });

    SCOPED_TRACE(output + result.stderrTail);
    ASSERT_FALSE(result.cancelled);
    EXPECT_EQ(result.exitCode, scenario.ExitCode);
    EXPECT_EQ(updateCalls, 3);
    EXPECT_NE(output.find("EXIT_PROBE_AFTER_REQUEST"), std::string::npos);
    EXPECT_NE(output.find("EXIT_PROBE_DESTROY 3"), std::string::npos);
    EXPECT_EQ(output.find("EXIT_PROBE_UNEXPECTED_ACCEPT"), std::string::npos);
    if (std::string(scenario.Mode) == "Refused")
    {
        EXPECT_NE(output.find("EXIT_PROBE_REFUSED"), std::string::npos);
    }
}

std::string ScenarioName(const ::testing::TestParamInfo<ExitScenario>& scenario)
{
    return scenario.param.Mode;
}

INSTANTIATE_TEST_SUITE_P(CSharp, PlayerManagedExit,
    ::testing::Values(ExitScenario{"Direct", 23}, ExitScenario{"Default", 0},
                      ExitScenario{"Posted", 23}, ExitScenario{"Refused", 23}),
    ScenarioName);

// At a fixed 0.5 fps a paced run waits 2 s per frame, so its first and third updates are 4 s apart.
// --unpaced removes the wait, so the two updates arrive well within 1 s.
TEST(PlayerUnpaced, AnUnpacedHeadlessRunDoesNotWaitOutItsFixedStep)
{
    constexpr std::chrono::seconds kUnpacedBound{1};
    const GameEngine::TestUtils::ScopedTempDir scratch(
        GameEngine::TestUtils::MakeUniqueTempDirectory("PlayerUnpaced"));
    GameEngine::ProcessLaunch launch;
    ASSERT_NO_FATAL_FAILURE(PrepareExitProbe(
        scratch.Path(), "Default", {"--headless", "--fixed-fps", "0.5", "--unpaced", "--quit-after", "120"}, launch));

    const auto deadline = std::chrono::steady_clock::now() + kShutdownTimeout;
    std::string output;
    std::vector<std::chrono::steady_clock::time_point> updateArrivals;
    GameEngine::CancellableShellProcess process;
    const auto result = process.Run(launch,
        [deadline] { return std::chrono::steady_clock::now() >= deadline; },
        [&output, &updateArrivals](const std::string& line)
        {
            output += line + '\n';
            if (line.find(kUpdateLine) != std::string::npos)
                updateArrivals.push_back(std::chrono::steady_clock::now());
        });

    SCOPED_TRACE(output + result.stderrTail);
    ASSERT_FALSE(result.cancelled);
    EXPECT_EQ(result.exitCode, 0);
    ASSERT_EQ(updateArrivals.size(), 3u);
    const auto firstToThird = updateArrivals[2] - updateArrivals[0];
    const auto firstToThirdMs = std::chrono::duration_cast<std::chrono::milliseconds>(firstToThird).count();
    RecordProperty("updatesOneToThreeMs", std::to_string(firstToThirdMs));
    EXPECT_LT(firstToThird, kUnpacedBound)
        << "updates 1 to 3 took " << firstToThirdMs << " ms; a paced run at 0.5 fps takes 4000 ms";
}

} // namespace
