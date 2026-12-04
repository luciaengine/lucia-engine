// get_build_status is the record of a game build, so it stays short however much the
// build reported: the errors are counted and the first unique ones listed, the warnings
// counted and listed only on request.

#include "DebugServer/BuildStatusReport.h"

#include <gtest/gtest.h>

#include <string>

namespace
{

TEST(BuildStatusReport, CountsUniqueLinesAndListsTheFirstErrorsAndWarningsOnlyOnRequest)
{
    GameEngine::BuildPanel::StatusSnapshot status;
    status.generation = 3;
    status.outputDirectory = "C:/Out";
    auto& progress = status.progress;
    for (int i = 0; i < 25; ++i)
        progress.errors.push_back("error " + std::to_string(i));
    progress.errors.push_back("error 0");
    for (int i = 0; i < 40; ++i)
        progress.warnings.push_back("warning " + std::to_string(i));

    auto summary =
        GameEngine::Editor::DescribeBuildStatus(status, /*includeWarnings*/ false);
    EXPECT_EQ(summary["errors"], 25) << "a repeated line counts once";
    ASSERT_EQ(summary["errorLines"].size(), GameEngine::Editor::kBuildStatusMaxErrorLines);
    EXPECT_EQ(summary["errorLines"][0], "error 0");
    EXPECT_EQ(summary["warnings"], 40);
    EXPECT_FALSE(summary.contains("warningLines"));

    auto withWarnings =
        GameEngine::Editor::DescribeBuildStatus(status, /*includeWarnings*/ true);
    EXPECT_EQ(withWarnings["warningLines"].size(), GameEngine::Editor::kBuildStatusMaxWarningLines);
}

TEST(BuildStatusReport, ReportsEachPlatformInTheSameBuildGeneration)
{
    GameEngine::BuildPanel::StatusSnapshot status;
    status.generation = 4;
    status.running = true;
    auto& android = status.platforms.emplace_back();
    android.platform = "Android";
    android.running = false;
    android.succeeded = true;
    android.progress.progress = 1.0f;
    android.progress.statusMessage = "Android build complete";
    android.outputDirectory = "C:/Out/Android";
    auto& ios = status.platforms.emplace_back();
    ios.platform = "iOS";
    ios.progress.progress = 0.5f;
    ios.progress.statusMessage = "Compiling iOS game";
    ios.outputDirectory = "C:/Out/iOS";

    const auto report = GameEngine::Editor::DescribeBuildStatus(status, false);
    EXPECT_EQ(report["generation"], 4);
    EXPECT_EQ(report["running"], true);
    const auto& platforms = report.at("platforms");
    ASSERT_EQ(platforms.size(), 2);
    EXPECT_EQ(platforms[0]["platform"], "Android");
    EXPECT_EQ(platforms[0]["running"], false);
    EXPECT_EQ(platforms[0]["succeeded"], true);
    EXPECT_EQ(platforms[0]["progress"], 1.0f);
    EXPECT_EQ(platforms[0]["outputDirectory"], "C:/Out/Android");
    EXPECT_EQ(platforms[1]["platform"], "iOS");
    EXPECT_EQ(platforms[1]["running"], true);
    EXPECT_EQ(platforms[1]["succeeded"], false);
    EXPECT_EQ(platforms[1]["progress"], 0.5f);
    EXPECT_EQ(platforms[1]["message"], "Compiling iOS game");
    EXPECT_EQ(platforms[1]["outputDirectory"], "C:/Out/iOS");
}

} // namespace
