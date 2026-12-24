#include "SceneView/Moss/MossDistribution.h"

#include <gtest/gtest.h>

namespace GameEngine::Editor
{
TEST(MossDistribution, GrowthFavorsUpwardSurfaces)
{
    for (unsigned seed = 1; seed <= 4; ++seed)
    {
        const float top = MossCoverage(1, 0, 0, 0, seed);
        const float wall = MossCoverage(0, 0, 0, 0, seed);
        EXPECT_GT(top, wall);
        EXPECT_GT(wall, MossCoverage(-1, 0, 0, 0, seed));
        EXPECT_LE(top, 1.0f);
        EXPECT_GE(wall, 0.0f);
    }
}

TEST(MossDistribution, SeededVariationIsRepeatableAndSpatiallyContinuous)
{
    const float top = MossCoverage(1, 2, 3, 4, 1);
    EXPECT_FLOAT_EQ(top, MossCoverage(1, 2, 3, 4, 1));
    EXPECT_NE(top, MossCoverage(1, 2, 3, 4, 2));
    EXPECT_NEAR(top, MossCoverage(1, 2.001f, 3, 4, 1), 0.001f);
}

TEST(MossDistribution, DensityScalesAutoPlacementSamplesAndSpacingMonotonically)
{
    EXPECT_FLOAT_EQ(ClampMossDensity(0.0f), kMossBrushMinDensity);
    EXPECT_FLOAT_EQ(ClampMossDensity(10.0f), kMossBrushMaxDensity);
    EXPECT_FLOAT_EQ(ClampMossDensity(1.0f), kMossBrushDefaultDensity);

    const int lowSamples = MossAutoSampleCount(0.4f);
    const int defaultSamples = MossAutoSampleCount(1.0f);
    const int highSamples = MossAutoSampleCount(2.0f);
    EXPECT_EQ(defaultSamples, 30);
    EXPECT_GT(lowSamples, 0);
    EXPECT_LT(lowSamples, defaultSamples);
    EXPECT_LT(defaultSamples, highSamples);

    const float lowSpacing = MossAutoPatchSpacing(0.25f, 0.4f);
    const float defaultSpacing = MossAutoPatchSpacing(0.25f, 1.0f);
    const float highSpacing = MossAutoPatchSpacing(0.25f, 2.0f);
    EXPECT_FLOAT_EQ(defaultSpacing, 0.125f);
    EXPECT_GT(lowSpacing, defaultSpacing);
    EXPECT_GT(defaultSpacing, highSpacing);
}
} // namespace GameEngine::Editor
