#include "LevelDesign/GeometryLint.h"

#include <gtest/gtest.h>

#include <array>
#include <vector>

namespace GameEngine::LevelDesign
{
namespace
{

using Mathematics::Vector3;

void AppendQuad(
    std::vector<LintTriangle>& out,
    const Vector3& p0,
    const Vector3& p1,
    const Vector3& p2,
    const Vector3& p3,
    uint32 sourceId,
    uint32 materialSlot = 0,
    uint32 colorRgba = 0xFFFFFFFFu)
{
    out.push_back({{p0, p1, p2}, materialSlot, colorRgba, sourceId});
    out.push_back({{p0, p2, p3}, materialSlot, colorRgba, sourceId});
}

// Appends a closed box whose face normals point outward (or inward when invert is true).
void AppendBox(
    std::vector<LintTriangle>& out,
    const Vector3& minP,
    const Vector3& maxP,
    uint32 sourceId,
    bool invert = false,
    uint32 materialSlot = 0)
{
    const std::array<Vector3, 8> c = {
        Vector3(minP.x, minP.y, minP.z), // 0
        Vector3(maxP.x, minP.y, minP.z), // 1
        Vector3(maxP.x, maxP.y, minP.z), // 2
        Vector3(minP.x, maxP.y, minP.z), // 3
        Vector3(minP.x, minP.y, maxP.z), // 4
        Vector3(maxP.x, minP.y, maxP.z), // 5
        Vector3(maxP.x, maxP.y, maxP.z), // 6
        Vector3(minP.x, maxP.y, maxP.z), // 7
    };
    const Vector3 center = (minP + maxP) * 0.5f;
    const std::array<std::array<int, 4>, 6> faces = {{
        {0, 1, 2, 3}, // -Z
        {4, 5, 6, 7}, // +Z
        {0, 4, 7, 3}, // -X
        {1, 5, 6, 2}, // +X
        {0, 1, 5, 4}, // -Y
        {3, 2, 6, 7}, // +Y
    }};

    for (const auto& f : faces)
    {
        Vector3 p0 = c[f[0]];
        Vector3 p1 = c[f[1]];
        Vector3 p2 = c[f[2]];
        Vector3 p3 = c[f[3]];
        const Vector3 n = Vector3::Cross(p1 - p0, p2 - p0);
        const Vector3 fc = (p0 + p1 + p2 + p3) * 0.25f;
        const bool pointsOut = Vector3::Dot(n, fc - center) > 0.0f;
        if (pointsOut == invert)
        {
            std::swap(p1, p3);
        }
        AppendQuad(out, p0, p1, p2, p3, sourceId, materialSlot);
    }
}

TEST(GeometryLint, ZFightingDetectsOverlapAndRespectsLiftAndSameLook)
{
    std::vector<LintTriangle> tris;
    // Floor facing +Y at y=0
    AppendQuad(tris, {-5, 0, -5}, {-5, 0, 5}, {5, 0, 5}, {5, 0, -5}, 1, 0, 0xFF888888u);
    // Rug coplanar with floor, different material
    AppendQuad(tris, {-1, 0, -1}, {-1, 0, 1}, {1, 0, 1}, {1, 0, -1}, 2, 1, 0xFFFF0000u);

    const auto result = FindZFighting(tris);
    EXPECT_FALSE(result.IsClean());
    EXPECT_GT(result.VisibleClashCount(), 0u);
    EXPECT_EQ(result.SameLookClashCount(), 0u);

    // Lifting the rug above MaxPlaneGap clears the clash.
    std::vector<LintTriangle> lifted;
    AppendQuad(lifted, {-5, 0, -5}, {-5, 0, 5}, {5, 0, 5}, {5, 0, -5}, 1, 0, 0xFF888888u);
    AppendQuad(lifted, {-1, 0.005f, -1}, {-1, 0.005f, 1}, {1, 0.005f, 1}, {1, 0.005f, -1}, 2, 1, 0xFFFF0000u);
    EXPECT_TRUE(FindZFighting(lifted).IsClean());

    // Identical material & color reports SameLook rather than visible flicker.
    std::vector<LintTriangle> sameLook;
    AppendQuad(sameLook, {-5, 0, -5}, {-5, 0, 5}, {5, 0, 5}, {5, 0, -5}, 1, 0, 0xFF888888u);
    AppendQuad(sameLook, {-1, 0, -1}, {-1, 0, 1}, {1, 0, 1}, {1, 0, -1}, 2, 0, 0xFF888888u);
    const auto sameResult = FindZFighting(sameLook);
    EXPECT_TRUE(sameResult.IsClean());
    EXPECT_GT(sameResult.SameLookClashCount(), 0u);
}

TEST(GeometryLint, ZFightingExcludesClashesBuriedInsideClosedSolid)
{
    std::vector<LintTriangle> tris;
    AppendBox(tris, {-2, -2, -2}, {2, 2, 2}, 1, false, 0);
    // Two coplanar overlapping quads entirely inside the closed box.
    AppendQuad(tris, {-0.5f, 0, -0.5f}, {-0.5f, 0, 0.5f}, {0.5f, 0, 0.5f}, {0.5f, 0, -0.5f}, 2, 1, 0xFFFF0000u);
    AppendQuad(tris, {-0.5f, 0, -0.5f}, {-0.5f, 0, 0.5f}, {0.5f, 0, 0.5f}, {0.5f, 0, -0.5f}, 3, 2, 0xFF00FF00u);

    ZFightLintOptions ignoreOpt{};
    ignoreOpt.IgnoreBuried = true;
    EXPECT_TRUE(FindZFighting(tris, ignoreOpt).IsClean());

    ZFightLintOptions includeOpt{};
    includeOpt.IgnoreBuried = false;
    EXPECT_FALSE(FindZFighting(tris, includeOpt).IsClean());
}

TEST(GeometryLint, InsideOutBodiesFlagsInvertedShellAndAllowsHollowCavity)
{
    std::vector<LintTriangle> goodBox;
    AppendBox(goodBox, {0, 0, 0}, {1, 1, 1}, 1, false);
    EXPECT_TRUE(FindInsideOutBodies(goodBox).IsClean());

    std::vector<LintTriangle> badBox;
    AppendBox(badBox, {0, 0, 0}, {1, 1, 1}, 1, true);
    const auto badResult = FindInsideOutBodies(badBox);
    EXPECT_FALSE(badResult.IsClean());
    ASSERT_EQ(badResult.Issues.size(), 1u);
    EXPECT_LT(badResult.Issues[0].SignedVolume, 0.0);

    // Inverted inner box enclosed inside valid outer box of the same source represents a hollow cavity.
    std::vector<LintTriangle> hollow;
    AppendBox(hollow, {-2, -2, -2}, {2, 2, 2}, 7, false);
    AppendBox(hollow, {-1, -1, -1}, {1, 1, 1}, 7, true);
    EXPECT_TRUE(FindInsideOutBodies(hollow).IsClean());
}

TEST(GeometryLint, TurnedOverSurfacesFlagsOpenDownwardQuadButNotClosedBox)
{
    std::vector<LintTriangle> box;
    AppendBox(box, {-1, 0, -1}, {1, 2, 1}, 1, false);
    EXPECT_TRUE(FindTurnedOverSurfaces(box).IsClean());

    // Open horizontal quad whose normal points strictly -Y with nothing above it.
    std::vector<LintTriangle> upsideDown;
    AppendQuad(upsideDown, {-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}, 2);
    // Ensure normal is strictly downward.
    const Vector3 n = Vector3::Cross(
        upsideDown[0].Positions[1] - upsideDown[0].Positions[0],
        upsideDown[0].Positions[2] - upsideDown[0].Positions[0]);
    if (n.y > 0.0f)
    {
        upsideDown.clear();
        AppendQuad(upsideDown, {-1, 0, -1}, {-1, 0, 1}, {1, 0, 1}, {1, 0, -1}, 2);
    }
    EXPECT_FALSE(FindTurnedOverSurfaces(upsideDown).IsClean());
}

TEST(GeometryLint, SeenFromBehindFlagsSingleSidedWallFromWrongSideOnly)
{
    std::vector<LintTriangle> wall;
    // Construct wall facing +Z.
    AppendQuad(wall, {-2, 0, 0}, {2, 0, 0}, {2, 3, 0}, {-2, 3, 0}, 1);
    const Vector3 n = Vector3::Cross(
        wall[0].Positions[1] - wall[0].Positions[0],
        wall[0].Positions[2] - wall[0].Positions[0]);
    if (n.z < 0.0f)
    {
        wall.clear();
        AppendQuad(wall, {-2, 0, 0}, {-2, 3, 0}, {2, 3, 0}, {2, 0, 0}, 1);
    }

    const Vector3 frontEye[] = {{0, 1.5f, 4}};
    const Vector3 backEye[] = {{0, 1.5f, -4}};
    EXPECT_TRUE(FindSeenFromBehind(wall, frontEye).IsClean());
    EXPECT_FALSE(FindSeenFromBehind(wall, backEye).IsClean());
}

} // namespace
} // namespace GameEngine::LevelDesign
