#include "LevelDesign/PlacementView.h"

#include <gtest/gtest.h>

namespace GameEngine::LevelDesign
{
TEST(PlacementView, SeparatesHiddenFromOutOfFrameAndClipsNearOccluders)
{
    const PlacementObject objects[] = {
        {"back", {0, 0, 8}, {}, {1, 1, 1}},
        {"front", {0, 0, 4}, {}, {1, 1, 1}},
        {"offscreen", {20, 0, 4}, {}, {1, 1, 1}},
    };
    PlacementCamera camera{{}, {0, 0, 1}};
    const auto view = InspectPlacement(objects, camera);
    ASSERT_TRUE(view);
    EXPECT_GT(view->Projected[0], 0);
    EXPECT_EQ(view->Visible[0], 0);
    EXPECT_GT(view->Visible[1], 0);
    EXPECT_EQ(view->Projected[2], 0);
    camera.Near = 6;
    const auto clipped = InspectPlacement(objects, camera);
    ASSERT_TRUE(clipped);
    EXPECT_GT(clipped->Visible[0], 0);
    EXPECT_EQ(clipped->Visible[1], 0);
}

TEST(PlacementView, AcceptsOverheadAndRefusesDegenerateCamera)
{
    EXPECT_FALSE(InspectPlacement({}, {}));
    EXPECT_TRUE(InspectPlacement({}, {{0, 10, 0}, {}}));
    EXPECT_FALSE(InspectPlacement({}, {{0, 10, 0}, {}, 185}));
}
} // namespace GameEngine::LevelDesign
