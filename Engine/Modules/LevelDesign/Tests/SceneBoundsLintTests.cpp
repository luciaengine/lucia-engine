#include "LevelDesign/SceneBoundsLint.h"

#include <gtest/gtest.h>

namespace GameEngine::LevelDesign
{
namespace
{

TEST(SceneBoundsLint, DistinguishesContactFromOverlapAndMeasuresUnsupportedGap)
{
    const SceneLintBounds objects[] = {
        { "floor", {{ 0, 0, 0 }, { 4, 1, 4 }} },
        { "onFloor", {{ 0, 1, 0 }, { 1, 2, 1 }} },
        { "intersectingFloor", {{ 2, 0, 2 }, { 3, 0.25f, 3 }} },
        { "floating", {{ 0, 3, 0 }, { 1, 4, 1 }} }
    };
    const auto result = LintSceneBounds(objects, {});
    ASSERT_EQ(result.TotalIssues, 2u);
    ASSERT_EQ(result.Issues.size(), 2u);
    EXPECT_EQ(result.Issues[0].Kind, SceneBoundsIssueKind::Overlap);
    EXPECT_EQ(result.Issues[0].Object, 0u);
    EXPECT_EQ(result.Issues[0].Other, 2u);
    EXPECT_FLOAT_EQ(result.Issues[0].Measurement, 0.25f);
    EXPECT_EQ(result.Issues[1].Kind, SceneBoundsIssueKind::Unsupported);
    EXPECT_EQ(result.Issues[1].Object, 3u);
    EXPECT_FLOAT_EQ(result.Issues[1].Measurement, 1.0f);
}

TEST(SceneBoundsLint, CountsOmittedIssuesAndRespectsSupportSwitch)
{
    const SceneLintBounds objects[] = {
        { "a", {{ 0, 2, 0 }, { 2, 3, 2 }} },
        { "b", {{ 1, 2, 1 }, { 3, 3, 3 }} },
        { "c", {{ 2, 2, 2 }, { 4, 3, 4 }} }
    };
    SceneBoundsLintOptions options;
    options.CheckSupport = false;
    options.MaxIssues = 1;
    const auto result = LintSceneBounds(objects, options);
    EXPECT_EQ(result.TotalIssues, 2u);
    ASSERT_EQ(result.Issues.size(), 1u);
    EXPECT_EQ(result.Issues[0].Kind, SceneBoundsIssueKind::Overlap);
}

TEST(SceneBoundsLint, MeasuresCameraVisibilityAgainstCloserSceneBounds)
{
    const SceneLintBounds objects[] = {
        { "front", {{ -2, -2, 2 }, { 2, 2, 3 }} },
        { "behind", {{ -1, -1, 4 }, { 1, 1, 5 }} },
        { "offscreen", {{ 15, 15, 2 }, { 17, 17, 3 }} }
    };
    const auto view = InspectSceneBounds(objects, {{}, { 0, 0, 1 }});
    ASSERT_TRUE(view);
    EXPECT_GT(view->Visible[0], 0);
    EXPECT_GT(view->Projected[1], 0);
    EXPECT_EQ(view->Visible[1], 0);
    EXPECT_EQ(view->Projected[2], 0);
}

} // namespace
} // namespace GameEngine::LevelDesign
