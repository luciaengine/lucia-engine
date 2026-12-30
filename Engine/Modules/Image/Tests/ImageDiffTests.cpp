#include "Image/ImageDiff.h"

#include <gtest/gtest.h>

using namespace GameEngine::Image;

TEST(ImageDiffTests, IdenticalIsHighPsnrAndDetectsDirtyRegion)
{
    std::vector<uint8_t> a(4 * 4 * 4, 128u);
    std::vector<uint8_t> b = a;

    const auto same = CompareRgba8(a, b, 4, 4, 2, false);
    EXPECT_TRUE(same.Compatible);
    EXPECT_GE(same.PsnrDb, 90.0);
    EXPECT_EQ(same.ChangedPixelPercent, 0.0);
    EXPECT_EQ(same.DirtyMinX, -1);

    // Mutate pixel (2, 1)
    const size_t idx = (1 * 4 + 2) * 4;
    b[idx + 0] = 228u;
    const auto diff = CompareRgba8(a, b, 4, 4, 2, true);
    EXPECT_EQ(diff.MaxChannelDiff, 100u);
    EXPECT_EQ(diff.DirtyMinX, 2);
    EXPECT_EQ(diff.DirtyMinY, 1);
    EXPECT_EQ(diff.DirtyMaxX, 2);
    EXPECT_EQ(diff.DirtyMaxY, 1);
    EXPECT_EQ(diff.HeatmapRgba8.size(), a.size());
}
