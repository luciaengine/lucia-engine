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
} // namespace GameEngine::Editor
