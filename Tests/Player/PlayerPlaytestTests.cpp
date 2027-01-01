#include "PlayerPlaytest.h"
#include "PlayerRunOptions.h"

#include "ECS/Entity.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <fstream>

namespace GameEngine
{
namespace
{
class PlayerPlaytestTest : public ::testing::Test
{
protected:
    PlayerPlaytestTest()
    {
        Options.PlaytestPath = Directory.Path() / "quest.json";
        Options.PlaytestOutputPath = Directory.Path() / "report.json";
        Options.Headless = true;
        std::ofstream(Options.PlaytestPath) << R"({"steps":[{"action":"expect_entity","name":"Door","count":0}]})";
    }

    TestUtils::ScopedTempDir Directory{TestUtils::MakeUniqueTempDirectory("PlayerEncounter")};
    PlayerRunOptions Options;
};

TEST_F(PlayerPlaytestTest, RejectsInvalidUnreadableAndHudOnlyPlansBeforeStarting)
{
    std::ofstream(Options.PlaytestPath) << R"({"steps":[{"action":"expect_text","id":"keys","value":"1"}]})";
    EXPECT_FALSE(PlayerPlaytest().Load(Options));
    Options.Headless = false;
    EXPECT_TRUE(PlayerPlaytest().Load(Options));
    std::ofstream(Options.PlaytestPath) << "not a plan";
    EXPECT_FALSE(PlayerPlaytest().Load(Options));
    Options.PlaytestPath = Directory.Path() / "missing.json";
    EXPECT_FALSE(PlayerPlaytest().Load(Options));
}

TEST_F(PlayerPlaytestTest, WritesOneResultBoundToThePlanAndNeverReplacesAReport)
{
    ECS::World world;
    PlayerPlaytest first;
    PlayerPlaytest second;
    ASSERT_TRUE(first.Load(Options));
    ASSERT_TRUE(second.Load(Options));
    first.Update(nullptr, nullptr);
    EXPECT_FALSE(first.Finished());
    first.Update(&world, nullptr);
    ASSERT_TRUE(first.Passed());
    ASSERT_TRUE(first.WriteReport(0, true));
    EXPECT_FALSE(second.WriteReport(1, false));
    EXPECT_FALSE(PlayerPlaytest().Load(Options));
    const auto report = nlohmann::json::parse(std::ifstream(Options.PlaytestOutputPath));
    EXPECT_EQ(report.at("checksPassed"), 1);
    EXPECT_EQ(report.at("passed"), true);
    EXPECT_EQ(report.at("fixedFps"), 60.0);
    EXPECT_EQ(report.at("planSha256").get<std::string>().size(), 64u);
}

TEST_F(PlayerPlaytestTest, MissingCaptureAndEarlyExitCannotPass)
{
    ECS::World world;
    PlayerPlaytest run;
    ASSERT_TRUE(run.Load(Options));
    run.Update(&world, nullptr);
    ASSERT_TRUE(run.Passed());
    EXPECT_FALSE(run.WriteReport(0, false));
    EXPECT_FALSE(run.Passed());
    EXPECT_EQ(nlohmann::json::parse(std::ifstream(Options.PlaytestOutputPath)).at("passed"), false);

    Options.PlaytestOutputPath = Directory.Path() / "early.json";
    std::ofstream(Options.PlaytestPath) << R"({"steps":[{"action":"expect_entity","name":"Door"}]})";
    PlayerPlaytest early;
    ASSERT_TRUE(early.Load(Options));
    early.Update(&world, nullptr);
    EXPECT_FALSE(early.WriteReport(0, true));
    const auto report = nlohmann::json::parse(std::ifstream(Options.PlaytestOutputPath));
    EXPECT_EQ(report.at("passed"), false);
    EXPECT_EQ(report.at("observed"), 0);
    EXPECT_EQ(report.at("failedStep").at("name"), "Door");
}
} // namespace
} // namespace GameEngine
