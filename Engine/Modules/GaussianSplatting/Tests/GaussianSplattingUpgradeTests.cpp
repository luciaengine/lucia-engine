#include <gtest/gtest.h>

#include "GaussianSplatting/MeshToSplatConverter.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatCollisionBaker.h"
#include "GaussianSplatting/SplatLodTree.h"
#include "GaussianSplatting/SplatSdfEditor.h"
#include "GaussianSplatting/SortlessSplatRaster.h"

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>
#include <string>
#include <vector>

namespace
{

using namespace GameEngine;
using namespace GameEngine::GaussianSplatting;
using Mathematics::Matrix4x4;
using Mathematics::Quaternion;
using Mathematics::Vector2;
using Mathematics::Vector3;
using Mathematics::Vector4;

constexpr float32 kShC0 = 0.28209479177387814f;

SplatGaussian MakeSplat(const Vector3& pos,
                        const Vector3& scale,
                        const Vector3& linearRgb,
                        float32 opacity = 0.95f,
                        const Quaternion& rot = Quaternion::Identity())
{
    SplatGaussian g{};
    g.Position = pos;
    g.Scale = scale;
    g.Rotation = rot;
    g.Opacity = opacity;
    g.ShDc = Vector3{
        (linearRgb.x - 0.5f) / kShC0,
        (linearRgb.y - 0.5f) / kShC0,
        (linearRgb.z - 0.5f) / kShC0};
    return g;
}

Vector3 LinearDc(const SplatGaussian& g)
{
    return Vector3{
        0.5f + g.ShDc.x * kShC0,
        0.5f + g.ShDc.y * kShC0,
        0.5f + g.ShDc.z * kShC0};
}

SplatCloud MakeGridCloud(int nx, int nz, float32 spacing)
{
    SplatCloud cloud;
    cloud.ShDegree = 0u;
    for (int z = 0; z < nz; ++z)
    {
        for (int x = 0; x < nx; ++x)
        {
            const float32 fx = static_cast<float32>(x) * spacing;
            const float32 fz = static_cast<float32>(z) * spacing;
            const float32 r = static_cast<float32>(x) / static_cast<float32>(std::max(nx - 1, 1));
            const float32 g = static_cast<float32>(z) / static_cast<float32>(std::max(nz - 1, 1));
            cloud.Splats.push_back(MakeSplat({fx, 0.0f, fz}, {0.1f, 0.04f, 0.1f}, {r, g, 0.2f}, 0.9f));
        }
    }
    cloud.RecomputeBounds();
    return cloud;
}

// ============================================================================
// 1. SplatLodTree Tests
// ============================================================================

TEST(SplatLodTreeTests, QualityPairMergeBuildsValidContiguousTree)
{
    const SplatCloud cloud = MakeGridCloud(8, 8, 0.25f);
    SplatLodTreeConfig config{};
    config.Mode = SplatLodBuildMode::QualityPairMerge;
    const SplatLodTree tree = BuildSplatLodTree(cloud, config);

    ASSERT_FALSE(tree.Empty());
    std::string error;
    EXPECT_TRUE(tree.ValidateContiguousLayout(&error)) << error;
    EXPECT_EQ(tree.RootIndex, 0u);
    EXPECT_EQ(tree.LeafCount, static_cast<uint32>(cloud.Size()));
    EXPECT_GT(tree.Nodes.size(), cloud.Size());
    EXPECT_GE(tree.MaxDepth, 1u);

    // Every internal node's opacity should be non-trivial and bounded.
    for (const SplatLodNode& node : tree.Nodes)
    {
        if (!node.IsLeaf())
        {
            const SplatGaussian& merged = tree.Cloud.Splats[node.SplatIndex];
            EXPECT_GT(merged.Opacity, 0.0f);
            EXPECT_LE(merged.Opacity, 1.0f);
            EXPECT_GT(node.Radius, 0.0f);
        }
    }
}

TEST(SplatLodTreeTests, FastGridCellBuildsValidContiguousTree)
{
    const SplatCloud cloud = MakeGridCloud(6, 6, 0.2f);
    SplatLodTreeConfig config{};
    config.Mode = SplatLodBuildMode::FastGridCell;
    config.InitialCellSizeMeters = 0.25f;
    const SplatLodTree tree = BuildSplatLodTree(cloud, config);

    ASSERT_FALSE(tree.Empty());
    std::string error;
    EXPECT_TRUE(tree.ValidateContiguousLayout(&error)) << error;
    EXPECT_EQ(tree.LeafCount, static_cast<uint32>(cloud.Size()));
}

TEST(SplatLodTreeTests, PrunesSingleChildHopsOnOddCount)
{
    // 5 splats produces unmatched carried-up nodes during pair merge.
    SplatCloud cloud;
    cloud.ShDegree = 0u;
    for (int i = 0; i < 5; ++i)
    {
        cloud.Splats.push_back(MakeSplat({static_cast<float32>(i) * 0.5f, 0.0f, 0.0f},
                                         {0.1f, 0.1f, 0.1f},
                                         {0.8f, 0.3f, 0.2f},
                                         0.9f));
    }
    cloud.RecomputeBounds();

    const SplatLodTree tree = BuildSplatLodTree(cloud);
    std::string error;
    EXPECT_TRUE(tree.ValidateContiguousLayout(&error)) << error;
    EXPECT_EQ(tree.LeafCount, 5u);
    for (const SplatLodNode& node : tree.Nodes)
    {
        EXPECT_NE(node.ChildCount, 1u);
    }
}

TEST(SplatLodTreeTests, FrontierRespectsHardBudgetAndDetailFloor)
{
    const SplatCloud cloud = MakeGridCloud(8, 8, 0.3f);
    const SplatLodTree tree = BuildSplatLodTree(cloud);

    SplatLodFrontierParams params{};
    params.CameraPosition = Vector3{1.0f, 1.5f, -3.0f};
    params.CameraForward = Vector3{0.0f, -0.3f, 1.0f}.Normalize();
    params.ViewportHeight = 1080u;
    params.HardSplatBudget = 12u;
    params.MinProjectedPixels = 0.5f;

    const SplatLodFrontierResult cut = SelectSplatLodFrontier(tree, params);
    EXPECT_FALSE(cut.SelectedNodeIndices.empty());
    EXPECT_LE(cut.SelectedNodeIndices.size(), params.HardSplatBudget);
    EXPECT_EQ(cut.SelectedNodeIndices.size(), cut.SelectedSplatIndices.size());
    EXPECT_GT(cut.StoppedByBudgetCount, 0u);

    // Very high detail floor should keep the root unexpanded.
    params.HardSplatBudget = 1000u;
    params.MinProjectedPixels = 1.0e6f;
    const SplatLodFrontierResult coarseCut = SelectSplatLodFrontier(tree, params);
    EXPECT_EQ(coarseCut.SelectedNodeIndices.size(), 1u);
    EXPECT_EQ(coarseCut.SelectedNodeIndices[0], tree.RootIndex);
    EXPECT_GT(coarseCut.StoppedByDetailFloorCount, 0u);
}

TEST(SplatLodTreeTests, FrontierKeepsParentWhenChildrenNotResident)
{
    const SplatCloud cloud = MakeGridCloud(4, 4, 0.4f);
    const SplatLodTree tree = BuildSplatLodTree(cloud);

    std::vector<uint8> residentMask(tree.Nodes.size(), 0u);
    residentMask[tree.RootIndex] = 1u;

    SplatLodFrontierParams params{};
    params.CameraPosition = Vector3{0.6f, 0.5f, -1.5f};
    params.CameraForward = Vector3{0.0f, 0.0f, 1.0f};
    params.HardSplatBudget = 64u;
    params.MinProjectedPixels = 0.1f;
    params.ResidentMask = residentMask;

    const SplatLodFrontierResult blocked = SelectSplatLodFrontier(tree, params);
    ASSERT_EQ(blocked.SelectedNodeIndices.size(), 1u);
    EXPECT_EQ(blocked.SelectedNodeIndices[0], tree.RootIndex);
    EXPECT_EQ(blocked.BlockedByResidencyCount, 1u);
    EXPECT_EQ(blocked.RequestedChildNodeIndices.size(), tree.Nodes[tree.RootIndex].ChildCount);

    // Mark root's direct children resident; root must now expand and stop at grandchildren.
    const SplatLodNode& root = tree.Nodes[tree.RootIndex];
    for (uint32 k = 0u; k < root.ChildCount; ++k)
    {
        residentMask[root.FirstChildIndex + k] = 1u;
    }

    const SplatLodFrontierResult partial = SelectSplatLodFrontier(tree, params);
    EXPECT_EQ(partial.ExpandedNodeCount, 1u);
    EXPECT_EQ(partial.SelectedNodeIndices.size(), root.ChildCount);
}

TEST(SplatLodTreeTests, FoveatedPriorityFavorsCenterGaze)
{
    SplatLodNode centerNode{};
    centerNode.Center = Vector3{0.0f, 0.0f, 10.0f};
    centerNode.Radius = 1.0f;
    centerNode.GeometricError = 0.5f;

    SplatLodNode peripheralNode = centerNode;
    peripheralNode.Center = Vector3{8.660254f, 0.0f, 5.0f}; // 60 deg off-axis, exact same distance (10m).

    SplatLodFrontierParams params{};
    params.CameraPosition = Vector3{0.0f, 0.0f, 0.0f};
    params.CameraForward = Vector3{0.0f, 0.0f, 1.0f};
    params.FoveationStrength = 1.0f;
    params.FoveationInnerAngleRadians = 0.15f;
    params.FoveationOuterAngleRadians = 0.8f;
    params.PeripheralPriorityFloor = 0.2f;

    const float32 pCenter = ComputeSplatLodNodePriority(centerNode, params);
    const float32 pPerip = ComputeSplatLodNodePriority(peripheralNode, params);
    EXPECT_GT(pCenter, pPerip * 3.0f);

    // Disabling foveation restores equal angular-size priority.
    params.FoveationStrength = 0.0f;
    EXPECT_NEAR(ComputeSplatLodNodePriority(centerNode, params),
                ComputeSplatLodNodePriority(peripheralNode, params),
                1.0e-4f);
}

TEST(SplatLodTreeTests, SharedFrontierSharesBudgetAcrossMultipleTrees)
{
    const SplatCloud nearCloud = MakeGridCloud(4, 4, 0.3f);
    SplatCloud farCloud = MakeGridCloud(4, 4, 0.3f);
    for (SplatGaussian& g : farCloud.Splats)
        g.Position.z += 40.0f;
    farCloud.RecomputeBounds();

    const SplatLodTree nearTree = BuildSplatLodTree(nearCloud);
    const SplatLodTree farTree = BuildSplatLodTree(farCloud);
    const std::array<const SplatLodTree*, 2> trees{&nearTree, &farTree};

    SplatLodFrontierParams params{};
    params.CameraPosition = Vector3{0.4f, 0.2f, -2.0f};
    params.CameraForward = Vector3{0.0f, 0.0f, 1.0f};
    params.HardSplatBudget = 10u;
    params.MinProjectedPixels = 0.01f;

    const SplatLodSharedFrontierResult shared = SelectSharedSplatLodFrontier(trees, params);
    EXPECT_LE(shared.SelectedNodes.size(), params.HardSplatBudget);

    uint32 nearCount = 0u;
    uint32 farCount = 0u;
    for (const auto& entry : shared.SelectedNodes)
    {
        if (entry.TreeIndex == 0u) ++nearCount;
        else ++farCount;
    }
    EXPECT_GT(nearCount, farCount);
}

// ============================================================================
// 2. SplatSdfEditor Tests
// ============================================================================

TEST(SplatSdfEditorTests, EvaluatesAllPrimitiveSignedDistances)
{
    SplatSdfEdit sphere{};
    sphere.Shape = SplatSdfShape::Sphere;
    sphere.Center = Vector3{1.0f, 2.0f, 3.0f};
    sphere.HalfExtents = Vector3{2.0f, 0.0f, 0.0f};
    EXPECT_NEAR(EvaluateSplatSdfDistance(sphere, {1.0f, 2.0f, 3.0f}), -2.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSplatSdfDistance(sphere, {3.0f, 2.0f, 3.0f}), 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSplatSdfDistance(sphere, {4.5f, 2.0f, 3.0f}), 1.5f, 1.0e-5f);

    SplatSdfEdit box{};
    box.Shape = SplatSdfShape::Box;
    box.Center = Vector3{0.0f, 0.0f, 0.0f};
    box.HalfExtents = Vector3{1.0f, 2.0f, 3.0f};
    EXPECT_NEAR(EvaluateSplatSdfDistance(box, {0.0f, 0.0f, 0.0f}), -1.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSplatSdfDistance(box, {2.5f, 0.0f, 0.0f}), 1.5f, 1.0e-5f);

    // Rotated 90 degrees about Y swaps local X and Z extents.
    box.Rotation = Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, 0.5f * std::numbers::pi_v<float32>);
    EXPECT_NEAR(EvaluateSplatSdfDistance(box, {3.0f, 0.0f, 0.0f}), 0.0f, 1.0e-4f);

    SplatSdfEdit capsule{};
    capsule.Shape = SplatSdfShape::Capsule;
    capsule.HalfExtents = Vector3{0.5f, 1.0f, 0.0f};
    EXPECT_NEAR(EvaluateSplatSdfDistance(capsule, {0.0f, 1.5f, 0.0f}), 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSplatSdfDistance(capsule, {0.5f, 0.5f, 0.0f}), 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSplatSdfDistance(capsule, {1.5f, 0.0f, 0.0f}), 1.0f, 1.0e-5f);

    SplatSdfEdit plane{};
    plane.Shape = SplatSdfShape::Plane;
    plane.Center = Vector3{0.0f, 1.0f, 0.0f};
    EXPECT_NEAR(EvaluateSplatSdfDistance(plane, {5.0f, 0.0f, -2.0f}), -1.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSplatSdfDistance(plane, {5.0f, 2.5f, -2.0f}), 1.5f, 1.0e-5f);
}

TEST(SplatSdfEditorTests, SmoothBlendAndInvertFlagWorkCorrectly)
{
    SplatSdfEdit edit{};
    edit.Shape = SplatSdfShape::Sphere;
    edit.HalfExtents = Vector3{1.0f, 0.0f, 0.0f};
    edit.BlendRadius = 1.0f;

    EXPECT_FLOAT_EQ(EvaluateSplatSdfInfluence(edit, {0.5f, 0.0f, 0.0f}), 1.0f);
    const float32 mid = EvaluateSplatSdfInfluence(edit, {1.5f, 0.0f, 0.0f});
    EXPECT_NEAR(mid, 0.5f, 1.0e-4f);
    EXPECT_FLOAT_EQ(EvaluateSplatSdfInfluence(edit, {2.5f, 0.0f, 0.0f}), 0.0f);

    edit.Flags = kSplatSdfFlagInvert;
    EXPECT_FLOAT_EQ(EvaluateSplatSdfInfluence(edit, {2.5f, 0.0f, 0.0f}), 1.0f);
    EXPECT_FLOAT_EQ(EvaluateSplatSdfInfluence(edit, {0.0f, 0.0f, 0.0f}), 0.0f);

    edit.Enabled = false;
    EXPECT_FLOAT_EQ(EvaluateSplatSdfInfluence(edit, {2.5f, 0.0f, 0.0f}), 0.0f);
}

TEST(SplatSdfEditorTests, OrderedStackAppliesOffsetRecolorAndDeleteDeterministically)
{
    SplatCloud cloud;
    cloud.ShDegree = 0u;
    cloud.Splats.push_back(MakeSplat({0.0f, 0.0f, 0.0f}, {0.1f, 0.1f, 0.1f}, {0.1f, 0.1f, 0.1f}, 1.0f));
    cloud.Splats.push_back(MakeSplat({10.0f, 0.0f, 0.0f}, {0.1f, 0.1f, 0.1f}, {0.2f, 0.8f, 0.2f}, 1.0f));
    cloud.RecomputeBounds();

    // Edit 0 shifts splat 0 from x=0 to x=5.
    SplatSdfEdit shift{};
    shift.Shape = SplatSdfShape::Sphere;
    shift.Center = Vector3{0.0f, 0.0f, 0.0f};
    shift.HalfExtents = Vector3{1.0f, 0.0f, 0.0f};
    shift.BlendRadius = 0.0f;
    shift.Offset = Vector3{5.0f, 0.0f, 0.0f};

    // Edit 1 recolors splats near x=5 (only catches splat 0 BECAUSE edit 0 moved it first!).
    SplatSdfEdit recolor{};
    recolor.Shape = SplatSdfShape::Sphere;
    recolor.Center = Vector3{5.0f, 0.0f, 0.0f};
    recolor.HalfExtents = Vector3{0.5f, 0.0f, 0.0f};
    recolor.BlendRadius = 0.0f;
    recolor.RecolorRgba = Vector4{1.0f, 0.2f, 0.0f, 1.0f};

    // Edit 2 deletes splat 1 at x=10.
    SplatSdfEdit erase{};
    erase.Shape = SplatSdfShape::Sphere;
    erase.Center = Vector3{10.0f, 0.0f, 0.0f};
    erase.HalfExtents = Vector3{0.5f, 0.0f, 0.0f};
    erase.BlendRadius = 0.0f;
    erase.DeleteInfluence = 1.0f;

    const std::array<SplatSdfEdit, 3> stack{shift, recolor, erase};
    SplatSdfApplyStats stats{};
    const SplatCloud out = ApplySplatSdfEdits(cloud, stack, 1.0e-3f, &stats);

    ASSERT_EQ(out.Size(), 1u);
    EXPECT_EQ(stats.InputSplatCount, 2u);
    EXPECT_EQ(stats.OutputSplatCount, 1u);
    EXPECT_EQ(stats.DeletedSplatCount, 1u);
    EXPECT_EQ(stats.OffsetSplatCount, 1u);
    EXPECT_EQ(stats.RecoloredSplatCount, 1u);

    EXPECT_NEAR(out.Splats[0].Position.x, 5.0f, 1.0e-4f);
    const Vector3 col = LinearDc(out.Splats[0]);
    EXPECT_NEAR(col.x, 1.0f, 1.0e-3f);
    EXPECT_NEAR(col.y, 0.2f, 1.0e-3f);
    EXPECT_NEAR(col.z, 0.0f, 1.0e-3f);

    // Reversing order (recolor before shift) must NOT recolor splat 0.
    const std::array<SplatSdfEdit, 2> reversed{recolor, shift};
    const SplatCloud revOut = ApplySplatSdfEdits(cloud, reversed);
    ASSERT_EQ(revOut.Size(), 2u);
    EXPECT_NEAR(LinearDc(revOut.Splats[0]).x, 0.1f, 1.0e-3f);
}

TEST(SplatSdfEditorTests, GpuTexelPackingRoundTrips)
{
    SplatSdfEdit edit{};
    edit.Shape = SplatSdfShape::Capsule;
    edit.Center = Vector3{1.5f, -2.25f, 3.75f};
    edit.Rotation = Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, 0.7f);
    edit.HalfExtents = Vector3{0.4f, 1.2f, 0.0f};
    edit.BlendRadius = 0.35f;
    edit.RecolorRgba = Vector4{0.9f, 0.4f, 0.1f, 0.75f};
    edit.Offset = Vector3{0.1f, -0.2f, 0.3f};
    edit.DeleteInfluence = 0.6f;
    edit.Flags = kSplatSdfFlagInvert;

    SplatSdfEdit disabled{};
    disabled.Enabled = false;

    const std::array<SplatSdfEdit, 2> edits{edit, disabled};
    const std::vector<PackedSplatSdfEditTexels> packed = PackSplatSdfEditsForGpu(edits);
    const std::vector<Vector4> texels = PackSplatSdfEditsAsTexelBuffer(edits);

    ASSERT_EQ(packed.size(), 1u);
    ASSERT_EQ(texels.size(), kPackedSplatSdfTexelsPerEdit);

    const SplatSdfEdit unpacked = UnpackSplatSdfEditFromGpu(packed[0]);
    EXPECT_EQ(unpacked.Shape, edit.Shape);
    EXPECT_EQ(unpacked.Flags, edit.Flags);
    EXPECT_NEAR(unpacked.Center.x, edit.Center.x, 1.0e-5f);
    EXPECT_NEAR(unpacked.Center.y, edit.Center.y, 1.0e-5f);
    EXPECT_NEAR(unpacked.Center.z, edit.Center.z, 1.0e-5f);
    EXPECT_NEAR(unpacked.HalfExtents.x, edit.HalfExtents.x, 1.0e-5f);
    EXPECT_NEAR(unpacked.HalfExtents.y, edit.HalfExtents.y, 1.0e-5f);
    EXPECT_NEAR(unpacked.BlendRadius, edit.BlendRadius, 1.0e-5f);
    EXPECT_NEAR(unpacked.RecolorRgba.w, edit.RecolorRgba.w, 1.0e-5f);
    EXPECT_NEAR(unpacked.Offset.y, edit.Offset.y, 1.0e-5f);
    EXPECT_NEAR(unpacked.DeleteInfluence, edit.DeleteInfluence, 1.0e-5f);
}

// ============================================================================
// 3. SplatCollisionBaker Tests
// ============================================================================

TEST(SplatCollisionBakerTests, BakesGroundFloodFillAndSlidingWallCollision)
{
    SplatCloud cloud;
    cloud.ShDegree = 0u;

    // Flat floor covering x in [-4, 4], z in [-4, 4] at y = 0.
    for (float32 z = -4.0f; z <= 4.0f; z += 0.25f)
    {
        for (float32 x = -4.0f; x <= 4.0f; x += 0.25f)
        {
            cloud.Splats.push_back(MakeSplat({x, 0.0f, z}, {0.15f, 0.04f, 0.15f}, {0.3f, 0.5f, 0.2f}, 0.95f));
        }
    }

    // Vertical wall along z = +2.0 across full width, height y in [0.5, 1.8].
    for (float32 x = -4.0f; x <= 4.0f; x += 0.25f)
    {
        for (float32 y = 0.5f; y <= 1.75f; y += 0.25f)
        {
            cloud.Splats.push_back(MakeSplat({x, y, 2.0f}, {0.15f, 0.15f, 0.15f}, {0.7f, 0.6f, 0.5f}, 0.98f));
        }
    }

    // Unreachable elevated platform at y = 2.5 (above step height) off to the side.
    for (float32 x = 5.0f; x <= 6.0f; x += 0.25f)
    {
        for (float32 z = -1.0f; z <= 1.0f; z += 0.25f)
        {
            cloud.Splats.push_back(MakeSplat({x, 2.5f, z}, {0.15f, 0.04f, 0.15f}, {0.5f, 0.5f, 0.8f}, 0.95f));
        }
    }
    cloud.RecomputeBounds();

    SplatCollisionBakeConfig config{};
    config.CellSizeMeters = 0.25f;
    config.UseExplicitSeed = true;
    config.SeedPosition = Vector3{0.0f, 0.0f, 0.0f};
    config.MaxStepHeightMeters = 0.45f;

    const SplatCollisionField field = BakeSplatCollisionField(cloud, config);
    ASSERT_TRUE(field.Valid());
    EXPECT_GT(field.WalkableCellCount, 100u);
    EXPECT_GT(field.WallCellCount, 10u);

    // Open floor should have positive signed distance; wall cell center (z=2.0..2.25 -> 2.125) should be negative.
    const float32 openDist = field.SampleWallDistanceBSpline({0.0f, 0.0f});
    const float32 wallDist = field.SampleWallDistanceBSpline({0.0f, 2.125f});
    EXPECT_GT(openDist, 0.8f);
    EXPECT_LT(wallDist, 0.0f);

    // Outward B-spline gradient near the wall (at z = 1.4) should point toward -Z (away from wall).
    const Vector2 grad = field.SampleWallGradientBSpline({0.0f, 1.4f});
    EXPECT_LT(grad.y, -0.5f);
    EXPECT_NEAR(grad.x, 0.0f, 0.25f);

    // Ground height query returns flat floor y ~ 0.
    float32 floorH = -10.0f;
    ASSERT_TRUE(field.SampleGroundHeight({0.0f, 0.0f}, floorH));
    EXPECT_NEAR(floorH, 0.0f, 0.05f);

    // Walk diagonally into wall at z = 2.0 -> must slide along +X without penetrating body.Radius.
    SplatCollisionBody body{};
    body.Position = Vector3{0.0f, 0.0f, 1.5f};
    body.Radius = 0.4f;
    const SplatCollisionMoveResult move =
        ResolveSlidingBodyCollision(field, body, Vector2{0.6f, 0.7f});

    EXPECT_TRUE(move.HitWall);
    EXPECT_TRUE(move.Grounded);
    EXPECT_NEAR(move.Position.y, 0.0f, 0.05f);
    EXPECT_GT(move.AppliedDisplacementXZ.x, 0.4f); // Tangential slide preserved!
    EXPECT_GE(field.SampleWallDistanceBSpline({move.Position.x, move.Position.z}), body.Radius - 0.05f);

    // Elevated detached platform cell should not be marked walkable by flood fill.
    const int32 platX = static_cast<int32>(std::floor((5.5f - field.OriginXZ.x) / field.CellSizeMeters));
    const int32 platZ = static_cast<int32>(std::floor((0.0f - field.OriginXZ.y) / field.CellSizeMeters));
    EXPECT_FALSE(field.IsWalkable(platX, platZ));
}

// ============================================================================
// 4. SortlessSplatRaster Tests
// ============================================================================

TEST(SortlessSplatRasterTests, AtomicInverseDepthEncodingIsMonotonicAndRoundTrips)
{
    const uint32 kEmpty = EncodeInverseDepthAtomicKey(0.0f, 0.0f, 100.0f);
    const uint32 kFar = EncodeInverseDepthAtomicKey(0.1f, 0.0f, 100.0f);
    const uint32 kMid = EncodeInverseDepthAtomicKey(1.0f, 0.0f, 100.0f);
    const uint32 kNear = EncodeInverseDepthAtomicKey(10.0f, 0.0f, 100.0f);

    EXPECT_EQ(kEmpty, 0u);
    EXPECT_LT(kEmpty, kFar);
    EXPECT_LT(kFar, kMid);
    EXPECT_LT(kMid, kNear);

    EXPECT_NEAR(DecodeInverseDepthAtomicKey(kMid, 0.0f, 100.0f), 1.0f, 1.0e-4f);
    EXPECT_NEAR(DecodeInverseDepthAtomicKey(kNear, 0.0f, 100.0f), 10.0f, 1.0e-4f);
}

TEST(SortlessSplatRasterTests, FrontDiscOccludesBackDiscOrderIndependently)
{
    SplatCloud cloud;
    cloud.ShDegree = 0u;
    // Front red disc facing -Z at z=2.0, thin along Z so its normal is +/-Z.
    cloud.Splats.push_back(MakeSplat({0.0f, 0.0f, 2.0f}, {0.6f, 0.6f, 0.02f}, {0.9f, 0.1f, 0.1f}, 0.98f));
    // Back blue disc at z=4.0 covering same screen center.
    cloud.Splats.push_back(MakeSplat({0.0f, 0.0f, 4.0f}, {1.2f, 1.2f, 0.02f}, {0.1f, 0.2f, 0.95f}, 0.98f));
    cloud.RecomputeBounds();

    const Vector3 camPos{0.0f, 0.0f, 0.0f};
    const Matrix4x4 view = Matrix4x4::LookAt(camPos, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f});
    const Matrix4x4 proj = Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);

    const std::vector<PackedSurfaceDiscSplat> discsForward =
        BuildSurfaceDiscsFromCloud(cloud, camPos, false);
    ASSERT_EQ(discsForward.size(), 2u);

    std::vector<PackedSurfaceDiscSplat> discsReversed = discsForward;
    std::reverse(discsReversed.begin(), discsReversed.end());

    const uint32 w = 32u;
    const uint32 h = 32u;
    SortlessRasterStats stats{};
    const SortlessRasterBuffer bufA =
        RasterizeSurfaceDiscsSortless(discsForward, camPos, view, proj, w, h, 0.1f, {}, {}, &stats);
    const SortlessRasterBuffer bufB =
        RasterizeSurfaceDiscsSortless(discsReversed, camPos, view, proj, w, h, 0.1f);

    EXPECT_EQ(stats.ProjectedDiscCount, 2u);
    EXPECT_GT(stats.PixelsShaded, 0u);
    EXPECT_EQ(bufA.AtomicMaxInvDepth, bufB.AtomicMaxInvDepth);

    // Center pixel must be front red disc regardless of submission order.
    const size_t centerIdx = (h / 2u) * w + (w / 2u);
    EXPECT_NEAR(bufA.ColorRgba[centerIdx].x, 0.9f, 1.0e-3f);
    EXPECT_NEAR(bufA.ColorRgba[centerIdx].z, 0.1f, 1.0e-3f);
    EXPECT_NEAR(bufA.ColorRgba[centerIdx].x, bufB.ColorRgba[centerIdx].x, 1.0e-4f);
    EXPECT_NEAR(bufA.ColorRgba[centerIdx].z, bufB.ColorRgba[centerIdx].z, 1.0e-4f);
}

TEST(SortlessSplatRasterTests, SolidHullRejectsOccludedPixels)
{
    SplatCloud cloud;
    cloud.ShDegree = 0u;
    cloud.Splats.push_back(MakeSplat({0.0f, 0.0f, 3.0f}, {1.5f, 1.5f, 0.02f}, {0.2f, 0.9f, 0.3f}, 0.98f));

    const Vector3 camPos{0.0f, 0.0f, 0.0f};
    const Matrix4x4 view = Matrix4x4::LookAt(camPos, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f});
    const Matrix4x4 proj = Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const std::vector<PackedSurfaceDiscSplat> discs = BuildSurfaceDiscsFromCloud(cloud, camPos, false);

    const uint32 w = 24u;
    const uint32 h = 24u;
    std::vector<float32> hullInvDepth(static_cast<size_t>(w) * h, 0.0f);
    // Block left half with an occluding hull at z=1.0 (invZ = 1.0 > disc invZ ~ 0.33).
    for (uint32 y = 0u; y < h; ++y)
    {
        for (uint32 x = 0u; x < w / 2u; ++x)
            hullInvDepth[static_cast<size_t>(y) * w + x] = 1.0f;
    }

    SortlessRasterStats stats{};
    const SortlessRasterBuffer buf =
        RasterizeSurfaceDiscsSortless(discs, camPos, view, proj, w, h, 0.1f, hullInvDepth, {}, &stats);

    EXPECT_GT(stats.DepthSamplesRejectedByHull, 0u);
    const size_t leftCenter = (h / 2u) * w + (w / 4u);
    const size_t rightCenter = (h / 2u) * w + (3u * w / 4u);
    EXPECT_EQ(buf.AtomicMaxInvDepth[leftCenter], 0u);
    EXPECT_GT(buf.AtomicMaxInvDepth[rightCenter], 0u);
}

TEST(SortlessSplatRasterTests, LocalColorPlaneFitSmoothlyReconstructsGradient)
{
    SplatCloud cloud;
    cloud.ShDegree = 0u;
    // Overlapping coplanar discs encoding a linear red-to-green X gradient.
    for (int i = -2; i <= 2; ++i)
    {
        const float32 x = static_cast<float32>(i) * 0.35f;
        const float32 t = static_cast<float32>(i + 2) / 4.0f;
        cloud.Splats.push_back(MakeSplat({x, 0.0f, 3.0f}, {0.45f, 0.45f, 0.02f}, {1.0f - t, t, 0.1f}, 0.98f));
    }

    const Vector3 camPos{0.0f, 0.0f, 0.0f};
    const Matrix4x4 view = Matrix4x4::LookAt(camPos, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f});
    const Matrix4x4 proj = Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const std::vector<PackedSurfaceDiscSplat> discs = BuildSurfaceDiscsFromCloud(cloud, camPos, true);

    SortlessRasterConfig cfg{};
    cfg.EnableLocalColorPlaneFit = true;
    cfg.DepthBandRelative = 0.05f;

    SortlessRasterStats stats{};
    const SortlessRasterBuffer buf =
        RasterizeSurfaceDiscsSortless(discs, camPos, view, proj, 32u, 32u, 0.1f, {}, cfg, &stats);

    EXPECT_GT(stats.PlaneFitSolves, 0u);
    const size_t center = 16u * 32u + 16u;
    EXPECT_NEAR(buf.ColorRgba[center].x, 0.5f, 0.1f);
    EXPECT_NEAR(buf.ColorRgba[center].y, 0.5f, 0.1f);
}

// ============================================================================
// 5. MeshToSplatConverter Tests
// ============================================================================

TEST(MeshToSplatConverterTests, AreaProportionalSamplingMatchesTriangleAreaRatio)
{
    SplatSourceMesh mesh;
    // Triangle 0: area = 0.5 * 6 * 3 = 9.0
    mesh.Positions.push_back({0.0f, 0.0f, 0.0f});
    mesh.Positions.push_back({6.0f, 0.0f, 0.0f});
    mesh.Positions.push_back({0.0f, 0.0f, 3.0f});
    // Triangle 1: area = 0.5 * 2 * 1 = 1.0
    mesh.Positions.push_back({10.0f, 0.0f, 0.0f});
    mesh.Positions.push_back({12.0f, 0.0f, 0.0f});
    mesh.Positions.push_back({10.0f, 0.0f, 1.0f});
    mesh.Indices = {0u, 2u, 1u, 3u, 5u, 4u};

    MeshToSplatConfig config{};
    config.TargetSplatCount = 1000u;
    config.Seed = 42u;

    const SplatMeshConversionResult res = ConvertMeshToSplats(mesh, config);
    ASSERT_EQ(res.Cloud.Size(), 1000u);
    EXPECT_NEAR(res.TotalSurfaceArea, 10.0f, 1.0e-4f);
    EXPECT_EQ(res.TriangleCount, 2u);

    uint32 tri0Count = 0u;
    for (uint32 tid : res.SourceTriangleIndices)
    {
        if (tid == 0u) ++tri0Count;
    }
    // Expect ~900 on triangle 0 with tight tolerance thanks to stratified CDF sampling.
    EXPECT_GE(tri0Count, 880u);
    EXPECT_LE(tri0Count, 920u);

    // Same seed must produce identical output.
    const SplatMeshConversionResult res2 = ConvertMeshToSplats(mesh, config);
    ASSERT_EQ(res2.Cloud.Size(), res.Cloud.Size());
    EXPECT_FLOAT_EQ(res2.Cloud.Splats[123].Position.x, res.Cloud.Splats[123].Position.x);
    EXPECT_FLOAT_EQ(res2.Cloud.Splats[123].Position.z, res.Cloud.Splats[123].Position.z);
}

TEST(MeshToSplatConverterTests, InterpolatesAttributesAndEvaluatesRigidAndLinearBlendPoses)
{
    SplatSourceMesh mesh;
    // Skinned quad on XZ plane: left vertices bound to bone 0, right vertices bound to bone 1.
    mesh.Positions = {
        {-1.0f, 0.0f, -1.0f},
        { 1.0f, 0.0f, -1.0f},
        { 1.0f, 0.0f,  1.0f},
        {-1.0f, 0.0f,  1.0f}};
    mesh.Normals = {
        {0.0f, 1.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 1.0f, 0.0f}};
    mesh.Colors = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {1.0f, 0.0f, 0.0f}};

    SplatSkinBinding bone0{};
    bone0.BoneIndices = {0u, 0u, 0u, 0u};
    bone0.BoneWeights = {1.0f, 0.0f, 0.0f, 0.0f};
    SplatSkinBinding bone1{};
    bone1.BoneIndices = {1u, 0u, 0u, 0u};
    bone1.BoneWeights = {1.0f, 0.0f, 0.0f, 0.0f};

    mesh.Skinning = {bone0, bone1, bone1, bone0};
    mesh.Indices = {0u, 3u, 1u, 1u, 3u, 2u};

    MeshToSplatConfig config{};
    config.TargetSplatCount = 128u;
    config.Seed = 7u;
    const SplatMeshConversionResult res = ConvertMeshToSplats(mesh, config);

    ASSERT_EQ(res.Cloud.Size(), 128u);
    ASSERT_EQ(res.SplatSkinning.size(), 128u);
    ASSERT_EQ(res.DominantBoneIndices.size(), 128u);

    // Every blended skin binding must sum to 1.0.
    for (const SplatSkinBinding& bind : res.SplatSkinning)
    {
        const float32 wSum = bind.BoneWeights[0] + bind.BoneWeights[1] + bind.BoneWeights[2] + bind.BoneWeights[3];
        EXPECT_NEAR(wSum, 1.0f, 1.0e-4f);
    }

    // Bone 0 stays at identity; bone 1 translates +4.0 along Y.
    SplatBoneTransform b0{};
    SplatBoneTransform b1{};
    b1.Position = Vector3{0.0f, 4.0f, 0.0f};
    const std::array<Matrix4x4, 2> pose{b0.ToMatrix(), b1.ToMatrix()};

    SplatPoseEvaluator evaluator(res.Cloud, res.SplatSkinning);
    const SplatCloud rigid = evaluator.EvaluatePoseRigid(pose);
    const SplatCloud lbs = evaluator.EvaluatePoseLinearBlend(pose);

    ASSERT_EQ(rigid.Size(), res.Cloud.Size());
    ASSERT_EQ(lbs.Size(), res.Cloud.Size());

    for (size_t i = 0; i < res.Cloud.Size(); ++i)
    {
        const uint32 domBone = res.DominantBoneIndices[i];
        const float32 expectedRigidY = (domBone == 1u) ? 4.0f : 0.0f;
        EXPECT_NEAR(rigid.Splats[i].Position.y, expectedRigidY, 1.0e-4f);

        // Find bone 1 weight for exact LBS verification.
        float32 w1 = 0.0f;
        for (size_t k = 0; k < 4u; ++k)
        {
            if (res.SplatSkinning[i].BoneIndices[k] == 1u)
                w1 += res.SplatSkinning[i].BoneWeights[k];
        }
        EXPECT_NEAR(lbs.Splats[i].Position.y, 4.0f * w1, 1.0e-4f);

        // Normal axis (local +Y rotated by splat quaternion) must point +Y for unrotated pose.
        const Vector3 worldNormal = rigid.Splats[i].Rotation.Rotate({0.0f, 1.0f, 0.0f});
        EXPECT_NEAR(worldNormal.y, 1.0f, 1.0e-3f);
    }
}

} // namespace
