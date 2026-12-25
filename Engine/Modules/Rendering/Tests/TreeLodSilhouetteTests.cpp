// Trunk-stable tree LOD silhouette blending (Includes/tree_lod_silhouette.glsl), compiled via GlslShim.h.

#include "GlslShim.h"

#include <gtest/gtest.h>

#include <cstring>

namespace TreeLodSilhouetteShader
{
using namespace GameEngine::GlslShim;
#include "TreeLodSilhouetteExtracted.h"
} // namespace TreeLodSilhouetteShader

namespace
{
namespace T = TreeLodSilhouetteShader;

bool SameBits(float a, float b)
{
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

TEST(TreeLodSilhouette, TrunkRemainsLockedAtAllDistances)
{
    for (float footprint : {0.0f, 0.01f, 0.05f, 0.25f, 2.0f, 20.0f})
    {
        EXPECT_TRUE(SameBits(T::GE_TreeSilhouetteCoverage(0.0f, footprint, 0.28f, 0.015f, 0.06f), 1.0f));
        EXPECT_TRUE(SameBits(T::GE_TreeSilhouetteCoverage(0.28f, footprint, 0.28f, 0.015f, 0.06f), 1.0f));
    }
}

TEST(TreeLodSilhouette, CloseUpPreservesAllBranches)
{
    for (float fineness : {0.0f, 0.3f, 0.6f, 0.9f, 1.0f})
    {
        EXPECT_TRUE(SameBits(T::GE_TreeSilhouetteCoverage(fineness, 0.0f, 0.28f, 0.015f, 0.06f), 1.0f));
        EXPECT_TRUE(SameBits(T::GE_TreeSilhouetteCoverage(fineness, 0.015f, 0.28f, 0.015f, 0.06f), 1.0f));
    }
}

TEST(TreeLodSilhouette, FinerOuterBranchesFadeBeforeInnerBranchesAndAreMonotonic)
{
    const float inner = T::GE_TreeSilhouetteCoverage(0.45f, 0.052f, 0.28f, 0.015f, 0.06f);
    const float mid = T::GE_TreeSilhouetteCoverage(0.70f, 0.052f, 0.28f, 0.015f, 0.06f);
    const float twig = T::GE_TreeSilhouetteCoverage(0.95f, 0.052f, 0.28f, 0.015f, 0.06f);
    EXPECT_GT(inner, mid);
    EXPECT_GT(mid, twig);

    float prev = 1.0f;
    for (int step = 0; step <= 20; ++step)
    {
        const float footprint = float(step) * 0.005f;
        const float cov = T::GE_TreeSilhouetteCoverage(0.85f, footprint, 0.28f, 0.015f, 0.06f);
        EXPECT_LE(cov, prev);
        prev = cov;
    }
}

TEST(TreeLodSilhouette, BranchFinenessSeparatesTrunkFromCanopyTips)
{
    const float trunk = T::GE_TreeBranchFineness(0.10f, 0.05f, 0.0f);
    const float twig = T::GE_TreeBranchFineness(0.85f, 0.90f, 0.80f);
    EXPECT_LT(trunk, 0.28f);
    EXPECT_GT(twig, 0.75f);
}

TEST(TreeLodSilhouette, StochasticOpacityMatchesCoverageThreshold)
{
    const float cov = T::GE_TreeSilhouetteCoverage(0.80f, 0.050f, 0.28f, 0.015f, 0.06f);
    ASSERT_GT(cov, 0.0f);
    ASSERT_LT(cov, 1.0f);
    EXPECT_FLOAT_EQ(T::GE_TreeSilhouetteOpacity(0.9f, 0.80f, 0.050f, 0.28f, 0.015f, 0.06f, cov * 0.5f), 0.9f);
    EXPECT_FLOAT_EQ(T::GE_TreeSilhouetteOpacity(0.9f, 0.80f, 0.050f, 0.28f, 0.015f, 0.06f, (cov + 1.0f) * 0.5f), 0.0f);
}

} // namespace
