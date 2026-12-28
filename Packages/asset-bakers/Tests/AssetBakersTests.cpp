#include "AssetBakers.h"
#include "AssetBakerExporter.h"
#include "AssetBakersExport.h"
#include "Image/Decode.h"

#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::AssetBakers
{
namespace
{

// ---------------------------------------------------------------------------
// 1. Mesh Texture Baking
// ---------------------------------------------------------------------------

TEST(AssetBakersTests, FlatPlaneBakeProducesCleanAoCurvatureAndAttributes)
{
    const MeshData plane = MakeUnitPlaneMesh(4);
    const MeshData snapshot = plane;

    MeshBakeParams params;
    params.AtlasWidth = 32;
    params.AtlasHeight = 32;
    params.AoSamples = 16;
    params.AoMaxDistance = 2.0f;
    params.GutterPixels = 2;

    const MeshBakeResult result = BakeMeshTextures(plane, params);
    EXPECT_TRUE(result.AmbientOcclusion.IsValid());
    EXPECT_TRUE(result.Curvature.IsValid());
    EXPECT_TRUE(result.Emission.IsValid());
    EXPECT_TRUE(result.Albedo.IsValid());
    EXPECT_GT(result.CoveredTexels, 400u);

    // Flat plane has zero self-occlusion and flat curvature (~0.5).
    EXPECT_NEAR(result.MeanAo, 1.0f, 0.02f);
    EXPECT_NEAR(result.MeanCurvature, 0.5f, 0.02f);

    // Verify emission and albedo transferred cleanly across center texel.
    const ColorLinear centerEm = result.Emission.At(16, 16);
    EXPECT_GT(centerEm.r, 0.1f);
    EXPECT_GT(centerEm.g, 0.1f);
    EXPECT_NEAR(centerEm.b, 0.25f, 0.05f);

    const ColorLinear centerAlb = result.Albedo.At(16, 16);
    EXPECT_NEAR(centerAlb.g, 0.5f, 0.03f);

    // Source mesh must remain untouched.
    ASSERT_EQ(plane.Positions.size(), snapshot.Positions.size());
    EXPECT_EQ(plane.Indices, snapshot.Indices);
    for (std::size_t i = 0; i < plane.Positions.size(); ++i)
    {
        EXPECT_FLOAT_EQ(plane.Positions[i].x, snapshot.Positions[i].x);
        EXPECT_FLOAT_EQ(plane.Positions[i].y, snapshot.Positions[i].y);
        EXPECT_FLOAT_EQ(plane.Positions[i].z, snapshot.Positions[i].z);
    }
}

TEST(AssetBakersTests, ConcaveCreaseDarkensAmbientOcclusionRelativeToOpenPlane)
{
    const MeshData plane = MakeUnitPlaneMesh(4);
    const MeshData crease = MakeCreaseCornerMesh();

    MeshBakeParams params;
    params.AtlasWidth = 32;
    params.AtlasHeight = 32;
    params.AoSamples = 24;
    params.AoMaxDistance = 2.0f;
    params.GutterPixels = 2;

    const MeshBakeResult planeResult = BakeMeshTextures(plane, params);
    const MeshBakeResult creaseResult = BakeMeshTextures(crease, params);

    EXPECT_LT(creaseResult.MeanAo, planeResult.MeanAo - 0.08f);
    EXPECT_GT(creaseResult.MeanAo, 0.15f);
}

TEST(AssetBakersTests, ConvexSphereReportsCurvatureAboveNeutralMidpoint)
{
    const MeshData sphere = MakeSphereMesh(1.0f, 12, 18);

    MeshBakeParams params;
    params.AtlasWidth = 32;
    params.AtlasHeight = 32;
    params.BakeAo = false;
    params.BakeCurvature = true;
    params.CurvatureScale = 0.6f;
    params.GutterPixels = 2;

    const MeshBakeResult result = BakeMeshTextures(sphere, params);
    EXPECT_GT(result.CoveredTexels, 400u);
    EXPECT_GT(result.MeanCurvature, 0.55f);
    EXPECT_LE(result.MeanCurvature, 1.0f);
}

TEST(AssetBakersTests, GutterDilationFillsBorderWithoutMutatingCoveredTexels)
{
    ImageBuffer image(16, 16, {0.0f, 0.0f, 0.0f, 1.0f});
    std::vector<std::uint8_t> mask(16 * 16, 0u);
    const ColorLinear fillColor(0.8f, 0.3f, 0.2f, 1.0f);

    for (std::uint32_t y = 6; y < 10; ++y)
    {
        for (std::uint32_t x = 6; x < 10; ++x)
        {
            image.At(x, y) = fillColor;
            mask[static_cast<std::size_t>(y) * 16u + x] = 1u;
        }
    }

    DilateGutters(image, mask, 2);

    // Covered interior texel stays exact.
    const ColorLinear inside = image.At(7, 7);
    EXPECT_FLOAT_EQ(inside.r, fillColor.r);
    EXPECT_FLOAT_EQ(inside.g, fillColor.g);
    EXPECT_FLOAT_EQ(inside.b, fillColor.b);

    // 2-pixel gutter border receives dilated color.
    const ColorLinear border1 = image.At(5, 7);
    EXPECT_NEAR(border1.r, fillColor.r, 1.0e-4f);
    const ColorLinear border2 = image.At(4, 7);
    EXPECT_NEAR(border2.r, fillColor.r, 1.0e-4f);

    // Far texel beyond dilation radius remains untouched.
    const ColorLinear far = image.At(0, 0);
    EXPECT_FLOAT_EQ(far.r, 0.0f);
}

TEST(AssetBakersTests, InvalidMeshAndNanBakeParamsFailGracefully)
{
    MeshData empty;
    MeshBakeParams params;
    params.AoMaxDistance = std::numeric_limits<float>::quiet_NaN();
    params.CurvatureScale = std::numeric_limits<float>::infinity();
    params.NormalBias = -1.0f;

    const MeshBakeResult result = BakeMeshTextures(empty, params);
    EXPECT_EQ(result.CoveredTexels, 0u);
    EXPECT_TRUE(result.AmbientOcclusion.IsValid());
}

// ---------------------------------------------------------------------------
// 2. Multiview Texture Baking
// ---------------------------------------------------------------------------

TEST(AssetBakersTests, MultiviewProjectionPrefersStraightOnViewAndRejectsOccludedSide)
{
    // Unit plane facing +Y with constant white vertex color so camera tint dominates.
    MeshData plane = MakeUnitPlaneMesh(2);
    for (ColorLinear& c : plane.VertexColors)
        c = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);

    // Straight-on top camera (red tint) vs oblique grazing camera (blue tint).
    const CameraView topView = RenderSyntheticCameraView(
        plane, {0.0f, 3.0f, 0.01f}, {0.0f, 0.0f, 0.0f}, 32, 32, {0.9f, 0.1f, 0.1f, 1.0f});
    const CameraView obliqueView = RenderSyntheticCameraView(
        plane, {2.8f, 0.9f, 0.0f}, {0.0f, 0.0f, 0.0f}, 32, 32, {0.1f, 0.2f, 0.9f, 1.0f});
    // Back-side camera looking at the underside (-Y): must be rejected by dot(N, V) >= MinCosine.
    const CameraView backView = RenderSyntheticCameraView(
        plane, {0.0f, -3.0f, 0.01f}, {0.0f, 0.0f, 0.0f}, 32, 32, {0.1f, 0.95f, 0.1f, 1.0f});

    const std::array<CameraView, 3> views = {topView, obliqueView, backView};
    MultiviewBakeParams params;
    params.AtlasWidth = 32;
    params.AtlasHeight = 32;
    params.AngleWeightPower = 4.0f;
    params.MinCosine = 0.05f;
    params.GutterPixels = 2;

    const MultiviewBakeResult result = BakeMultiviewTextures(plane, views, params);
    EXPECT_GT(result.DirectObservedTexels, 400u);

    const ColorLinear center = result.Albedo.At(16, 16);
    EXPECT_GT(center.r, center.b * 2.0f);
    EXPECT_LT(center.g, 0.25f);
}

TEST(AssetBakersTests, MultiviewDepthBiasRejectsOccludedTexels)
{
    MeshData plane = MakeUnitPlaneMesh(2);
    for (ColorLinear& c : plane.VertexColors)
        c = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);

    CameraView occludedView = RenderSyntheticCameraView(
        plane, {0.0f, 3.0f, 0.01f}, {0.0f, 0.0f, 0.0f}, 32, 32, {0.9f, 0.1f, 0.1f, 1.0f});
    // Place an artificial occluder closer than the plane across the center.
    std::fill(occludedView.Depth.begin(), occludedView.Depth.end(), 1.0f);

    const std::array<CameraView, 1> views = {occludedView};
    MultiviewBakeParams params;
    params.AtlasWidth = 24;
    params.AtlasHeight = 24;
    params.DepthBias = 0.05f;
    params.EnableHoleInpainting = false;

    const MultiviewBakeResult result = BakeMultiviewTextures(plane, views, params);
    EXPECT_EQ(result.DirectObservedTexels, 0u);
    EXPECT_EQ(result.InpaintedTexels, 0u);
}

TEST(AssetBakersTests, PullPushAndNearestInpaintingFillUnobservedChartHoles)
{
    constexpr std::uint32_t kSize = 16;
    const ColorLinear known(0.2f, 0.65f, 0.85f, 1.0f);
    std::vector<std::uint8_t> validMask(kSize * kSize, 1u);

    // Pull-push pyramid test.
    {
        ImageBuffer img(kSize, kSize, {0.0f, 0.0f, 0.0f, 1.0f});
        std::vector<std::uint8_t> filled(kSize * kSize, 0u);
        for (std::uint32_t y = 0; y < kSize; ++y)
        {
            for (std::uint32_t x = 0; x < kSize; ++x)
            {
                const bool isHole = (x >= 5 && x <= 10 && y >= 5 && y <= 10);
                if (!isHole)
                {
                    img.At(x, y) = known;
                    filled[static_cast<std::size_t>(y) * kSize + x] = 1u;
                }
            }
        }
        const std::uint32_t count = InpaintPullPush(img, filled, validMask);
        EXPECT_EQ(count, 36u);
        const ColorLinear holeCenter = img.At(7, 7);
        EXPECT_NEAR(holeCenter.r, known.r, 0.02f);
        EXPECT_NEAR(holeCenter.g, known.g, 0.02f);
        EXPECT_NEAR(holeCenter.b, known.b, 0.02f);
    }

    // Nearest-covered-pixel test.
    {
        ImageBuffer img(kSize, kSize, {0.0f, 0.0f, 0.0f, 1.0f});
        std::vector<std::uint8_t> filled(kSize * kSize, 0u);
        for (std::uint32_t y = 0; y < kSize; ++y)
        {
            for (std::uint32_t x = 0; x < kSize; ++x)
            {
                const bool isHole = (x >= 6 && x <= 9 && y >= 6 && y <= 9);
                if (!isHole)
                {
                    img.At(x, y) = known;
                    filled[static_cast<std::size_t>(y) * kSize + x] = 1u;
                }
            }
        }
        const std::uint32_t count = InpaintNearestCovered(img, filled, validMask);
        EXPECT_EQ(count, 16u);
        const ColorLinear holeCenter = img.At(7, 7);
        EXPECT_NEAR(holeCenter.r, known.r, 0.02f);
        EXPECT_NEAR(holeCenter.g, known.g, 0.02f);
        EXPECT_NEAR(holeCenter.b, known.b, 0.02f);
    }
}

// ---------------------------------------------------------------------------
// 3. Layered Art Auto-Rigging
// ---------------------------------------------------------------------------

TEST(AssetBakersTests, LayeredArtAutoRigClassifiesSemanticsAndNeverMutatesPixels)
{
    const std::vector<ArtLayer> layers = MakeSampleLayeredCharacter();
    const std::vector<ArtLayer> originalCopy = layers;

    const RigPlan plan = BuildLayeredArtRigPlan(layers);
    EXPECT_EQ(plan.TotalLayerCount, layers.size());
    EXPECT_EQ(plan.MatchedLayerCount, layers.size());
    EXPECT_EQ(plan.Bones.size(), layers.size() + 1u); // +1 root bone
    EXPECT_EQ(plan.DrawOrder.size(), layers.size());
    EXPECT_EQ(plan.LayerBindings.size(), layers.size());

    // Confirm semantic parts and sides were classified accurately.
    bool sawLeftWing = false;
    bool sawRightHand = false;
    bool sawHead = false;
    bool sawTorso = false;
    for (const LayerAnalysis& a : plan.Analyses)
    {
        if (a.Part == SemanticPartKind::Wing && a.Side == BodySide::Left)
            sawLeftWing = true;
        if (a.Part == SemanticPartKind::Hand && a.Side == BodySide::Right)
            sawRightHand = true;
        if (a.Part == SemanticPartKind::Head)
            sawHead = true;
        if (a.Part == SemanticPartKind::Torso)
            sawTorso = true;
        EXPECT_TRUE(a.HasOpaquePixels);
    }
    EXPECT_TRUE(sawLeftWing);
    EXPECT_TRUE(sawRightHand);
    EXPECT_TRUE(sawHead);
    EXPECT_TRUE(sawTorso);

    // Confirm pixel data was never modified (pure data rig plan).
    for (std::size_t i = 0; i < layers.size(); ++i)
        EXPECT_EQ(layers[i].Rgba, originalCopy[i].Rgba);
}

TEST(AssetBakersTests, LayeredArtAutoRigPlanIsDeterministicAcrossInputOrders)
{
    const std::vector<ArtLayer> forward = MakeSampleLayeredCharacter();
    std::vector<ArtLayer> reversed = forward;
    std::reverse(reversed.begin(), reversed.end());

    const RigPlan planA = BuildLayeredArtRigPlan(forward);
    const RigPlan planB = BuildLayeredArtRigPlan(reversed);

    ASSERT_EQ(planA.Bones.size(), planB.Bones.size());
    for (std::size_t i = 0; i < planA.Bones.size(); ++i)
    {
        EXPECT_EQ(planA.Bones[i].Name, planB.Bones[i].Name);
        EXPECT_EQ(planA.Bones[i].ParentId, planB.Bones[i].ParentId);
        EXPECT_EQ(planA.Bones[i].Part, planB.Bones[i].Part);
        EXPECT_EQ(planA.Bones[i].Side, planB.Bones[i].Side);
        EXPECT_NEAR(planA.Bones[i].Pivot.x, planB.Bones[i].Pivot.x, 1.0e-3f);
        EXPECT_NEAR(planA.Bones[i].Pivot.y, planB.Bones[i].Pivot.y, 1.0e-3f);
    }

    ASSERT_EQ(planA.LayerBindings.size(), planB.LayerBindings.size());
    for (std::size_t i = 0; i < planA.LayerBindings.size(); ++i)
        EXPECT_EQ(planA.LayerBindings[i].LayerName, planB.LayerBindings[i].LayerName);
}

TEST(AssetBakersTests, LayeredArtAutoRigHandlesCamelCaseAndOpaqueBounds)
{
    ArtLayer arm;
    arm.Name = "leftForearm";
    arm.Width = 20;
    arm.Height = 20;
    arm.Rgba.assign(20u * 20u * 4u, 0u);
    for (std::uint32_t y = 4; y < 16; ++y)
    {
        for (std::uint32_t x = 8; x < 12; ++x)
        {
            const std::size_t idx = (static_cast<std::size_t>(y) * 20u + x) * 4u;
            arm.Rgba[idx + 3u] = 255u;
        }
    }

    const std::array<ArtLayer, 1> layers = {arm};
    const RigPlan plan = BuildLayeredArtRigPlan(layers);
    ASSERT_EQ(plan.Analyses.size(), 1u);
    EXPECT_EQ(plan.Analyses[0].Part, SemanticPartKind::LowerArm);
    EXPECT_EQ(plan.Analyses[0].Side, BodySide::Left);
    EXPECT_FLOAT_EQ(plan.Analyses[0].BoundsMinX, 8.0f);
    EXPECT_FLOAT_EQ(plan.Analyses[0].BoundsMaxX, 12.0f);
    EXPECT_FLOAT_EQ(plan.Analyses[0].BoundsMinY, 4.0f);
    EXPECT_FLOAT_EQ(plan.Analyses[0].BoundsMaxY, 16.0f);
}

// ---------------------------------------------------------------------------
// 4. CAD-to-Primitive Fitting
// ---------------------------------------------------------------------------

TEST(AssetBakersTests, CadFitRecoversPlaneWithZeroResidual)
{
    const MeshData plane = MakeUnitPlaneMesh(4);
    const CadFitResult fit = FitCadPrimitives(plane);

    EXPECT_EQ(fit.BestPrimitive.Type, PrimitiveType::Plane);
    EXPECT_NEAR(std::fabs(fit.BestPrimitive.Axis.y), 1.0f, 1.0e-3f);
    EXPECT_LT(fit.BestPrimitive.RmsError, 1.0e-3f);
    EXPECT_GT(fit.TotalCoveragePercent, 99.0f);
}

TEST(AssetBakersTests, CadFitRecoversSphereRadiusAndCenter)
{
    const MeshData sphere = MakeSphereMesh(1.25f, 16, 24);
    const CadFitResult fit = FitCadPrimitives(sphere);

    EXPECT_EQ(fit.BestPrimitive.Type, PrimitiveType::Sphere);
    EXPECT_NEAR(fit.BestPrimitive.Radius, 1.25f, 0.05f);
    EXPECT_NEAR(fit.BestPrimitive.Origin.Length(), 0.0f, 0.04f);
    EXPECT_LT(fit.BestPrimitive.RmsError, 0.03f);
    EXPECT_GT(fit.BestPrimitive.CoveragePercent, 98.0f);
}

TEST(AssetBakersTests, CadFitRecoversOpenCylinderAndSegmentsCappedCylinder)
{
    const MeshData openCylinder = MakeCylinderMesh(0.7f, 1.8f, 28, false);
    const CadFitResult openFit = FitCadPrimitives(openCylinder);

    EXPECT_EQ(openFit.BestPrimitive.Type, PrimitiveType::Cylinder);
    EXPECT_NEAR(openFit.BestPrimitive.Radius, 0.7f, 0.04f);
    EXPECT_NEAR(std::fabs(openFit.BestPrimitive.Axis.y), 1.0f, 0.05f);
    EXPECT_LT(openFit.BestPrimitive.RmsError, 0.03f);

    const MeshData cappedCylinder = MakeCylinderMesh(0.75f, 1.8f, 24, true);
    const CadFitResult cappedFit = FitCadPrimitives(cappedCylinder);

    bool foundCylinder = false;
    int planeCount = 0;
    for (const FittedPrimitive& p : cappedFit.Primitives)
    {
        if (p.Type == PrimitiveType::Cylinder)
            foundCylinder = true;
        if (p.Type == PrimitiveType::Plane)
            ++planeCount;
    }
    EXPECT_TRUE(foundCylinder);
    EXPECT_GE(planeCount, 2);
    EXPECT_GT(cappedFit.TotalCoveragePercent, 95.0f);
    EXPECT_LT(cappedFit.TotalRmsError, 0.03f);
}

TEST(AssetBakersTests, CadFitRecoversConeAndTorus)
{
    const MeshData cone = MakeConeMesh(0.8f, 1.6f, 28, false);
    const CadFitResult coneFit = FitCadPrimitives(cone);
    EXPECT_EQ(coneFit.BestPrimitive.Type, PrimitiveType::Cone);
    const float expectedHalfAngle = std::atan(0.8f / 1.6f);
    EXPECT_NEAR(coneFit.BestPrimitive.HalfAngleRadians, expectedHalfAngle, 0.06f);
    EXPECT_LT(coneFit.BestPrimitive.RmsError, 0.04f);

    const MeshData torus = MakeTorusMesh(1.0f, 0.32f, 28, 16);
    const CadFitResult torusFit = FitCadPrimitives(torus);
    EXPECT_EQ(torusFit.BestPrimitive.Type, PrimitiveType::Torus);
    EXPECT_NEAR(torusFit.BestPrimitive.Radius, 1.0f, 0.06f);
    EXPECT_NEAR(torusFit.BestPrimitive.SecondaryRadius, 0.32f, 0.04f);
    EXPECT_LT(torusFit.BestPrimitive.RmsError, 0.03f);
}

TEST(AssetBakersTests, CadFitSegmentsBoxIntoSixPlanarFaces)
{
    const MeshData box = MakeBoxMesh(1.2f, 0.9f, 1.5f);
    const CadFitResult fit = FitCadPrimitives(box);

    ASSERT_EQ(fit.Primitives.size(), 6u);
    for (const FittedPrimitive& p : fit.Primitives)
    {
        EXPECT_EQ(p.Type, PrimitiveType::Plane);
        EXPECT_LT(p.RmsError, 1.0e-3f);
    }
    EXPECT_GT(fit.TotalCoveragePercent, 99.0f);
    EXPECT_LT(fit.TotalRmsError, 1.0e-3f);
}

// ---------------------------------------------------------------------------
// 5. Editor Preview Diagnostics Sanity
// ---------------------------------------------------------------------------

TEST(AssetBakersTests, PreviewDiagnosticsSucceedForEveryPipelineMode)
{
    AssetBakersSettings settings;
    settings.MeshBake.AtlasWidth = 24;
    settings.MeshBake.AtlasHeight = 24;
    settings.MeshBake.AoSamples = 8;
    settings.MultiviewBake.AtlasWidth = 24;
    settings.MultiviewBake.AtlasHeight = 24;

    for (BakerMode mode : {BakerMode::MeshTextureBaking,
                           BakerMode::MultiviewTextureBaking,
                           BakerMode::LayeredArtAutoRigging,
                           BakerMode::CadPrimitiveFitting})
    {
        settings.Mode = mode;
        const BakerDiagnostics diag = EvaluatePreviewDiagnostics(settings);
        EXPECT_EQ(diag.Mode, mode);
        EXPECT_FALSE(diag.PrimaryLine.empty());
        EXPECT_FALSE(diag.SecondaryLine.empty());
        EXPECT_FALSE(diag.SummaryLine.empty());
    }
}

TEST(AssetBakersTests, RunAssetBakerAndExportCreatesAssetsAndSpawnsForAllModes)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("asset_bakers_export"));

    AssetBakersSettings settings;
    settings.MeshBake.AoSamples = 4;

    const GUID customMat = GUID::Derive(GUID::Null(), "test:custom-baker-mat");
    const GUID customObj = GUID::Derive(GUID::Null(), "test:custom-baker-obj");

    // 1. Mesh Texture Baking
    {
        ECS::World world;
        settings.Mode = BakerMode::MeshTextureBaking;
        AssetBakerIoSettings io;
        io.ExportResolution = 32;
        io.SampleMesh = BakerSampleMesh::CreaseCorner;
        io.MaterialOverrideAsset = customMat;

        const AssetBakerExportReport report = RunAssetBakerAndExport(
            &world, settings, io, temp.Path() / "mesh_bake", {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid());
        EXPECT_EQ(report.TexturesWritten, 4);
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "mesh_bake" / "mesh_ao.png"));
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "mesh_bake" / "baked_source.obj"));
        const auto* mr = world.GetComponent<Components::MeshRenderer>(report.RootEntity);
        ASSERT_NE(mr, nullptr);
        EXPECT_EQ(mr->materialAssetGuid.ToGuid(), customMat);
    }

    // 2. Multiview Texture Baking
    {
        ECS::World world;
        settings.Mode = BakerMode::MultiviewTextureBaking;
        AssetBakerIoSettings io;
        io.ExportResolution = 32;
        io.SampleMesh = BakerSampleMesh::Box;

        const AssetBakerExportReport report = RunAssetBakerAndExport(
            &world, settings, io, temp.Path() / "multiview", {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid());
        EXPECT_EQ(report.TexturesWritten, 1);
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "multiview" / "multiview_albedo.png"));
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "multiview" / "multiview_baked.mat"));
    }

    // 3. Layered Art Auto-Rigging
    {
        ECS::World world;
        settings.Mode = BakerMode::LayeredArtAutoRigging;
        AssetBakerIoSettings io;

        const AssetBakerExportReport report = RunAssetBakerAndExport(
            &world, settings, io, temp.Path() / "autorig", {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid());
        EXPECT_EQ(report.JsonFilesWritten, 1);
        EXPECT_GT(report.TexturesWritten, 1);
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "autorig" / "rig_plan.json"));
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "autorig" / "character_composite.png"));
        int spriteCount = 0;
        world.Query<ECS::Read<Components::Sprite2D>>().Each(
            [&](ECS::EntityHandle, const Components::Sprite2D&) { ++spriteCount; });
        EXPECT_GT(spriteCount, 0);
    }

    // 4. CAD Primitive Fitting with Object Override
    {
        ECS::World world;
        settings.Mode = BakerMode::CadPrimitiveFitting;
        AssetBakerIoSettings io;
        io.SampleMesh = BakerSampleMesh::Cylinder;
        io.ReplacementPrimitiveAsset = customObj;

        const AssetBakerExportReport report = RunAssetBakerAndExport(
            &world, settings, io, temp.Path() / "cad_fit", {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid());
        EXPECT_EQ(report.JsonFilesWritten, 1);
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "cad_fit" / "cad_fit_report.json"));
        int overridden = 0;
        world.Query<ECS::Read<Components::MeshRenderer>>().Each(
            [&](ECS::EntityHandle, const Components::MeshRenderer& mr) {
                if (mr.modelAssetGuid.ToGuid() == customObj)
                    ++overridden;
            });
        EXPECT_GT(overridden, 0);
    }
}

TEST(AssetBakersTests, ExportSampleBakeSetWritesDecodableAoAndCurvaturePngs)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("asset_bakers_png_export"));
    const std::filesystem::path outDir = temp.Path() / "nested" / "baked";

    std::vector<std::filesystem::path> exportedFiles;
    std::string error;
    constexpr std::uint32_t kResolution = 32u;
    ASSERT_TRUE(ExportSampleBakeSetToDirectory(outDir, "crease", kResolution, &exportedFiles, &error)) << error;
    ASSERT_EQ(exportedFiles.size(), 2u);
    EXPECT_EQ(exportedFiles[0].filename(), "crease_ao.png");
    EXPECT_EQ(exportedFiles[1].filename(), "crease_curvature.png");

    for (const std::filesystem::path& filePath : exportedFiles)
    {
        ASSERT_TRUE(std::filesystem::exists(filePath)) << filePath.string();
        std::ifstream in(filePath, std::ios::binary);
        ASSERT_TRUE(in.is_open()) << filePath.string();
        const std::vector<std::uint8_t> bytes{
            std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        ASSERT_FALSE(bytes.empty());

        const Image::Image8 decoded = Image::Decode8(bytes, filePath.string(), Image::DecodeChannels::Rgba);
        ASSERT_TRUE(decoded.Valid) << filePath.string();
        EXPECT_EQ(decoded.Width, kResolution);
        EXPECT_EQ(decoded.Height, kResolution);
        EXPECT_EQ(decoded.Channels, 4u);
        ASSERT_EQ(decoded.Pixels.size(), static_cast<std::size_t>(kResolution) * kResolution * 4u);

        bool anyNonZeroRgb = false;
        for (std::size_t i = 0; i < decoded.Pixels.size(); i += 4u)
        {
            if (decoded.Pixels[i + 0u] > 0u || decoded.Pixels[i + 1u] > 0u || decoded.Pixels[i + 2u] > 0u)
            {
                anyNonZeroRgb = true;
                break;
            }
        }
        EXPECT_TRUE(anyNonZeroRgb) << filePath.string();
    }

    // Invalid buffer size and zero dimensions are rejected cleanly.
    const std::vector<std::uint8_t> badBuffer(4u, 255u);
    EXPECT_FALSE(ExportBakedRgbaToPng(outDir / "bad.png", 4u, 4u, badBuffer, &error));
    EXPECT_FALSE(error.empty());
    error.clear();
    EXPECT_FALSE(ExportBakedRgbaToPng(outDir / "zero.png", 0u, 4u, {}, &error));
    EXPECT_FALSE(error.empty());
}

} // namespace
} // namespace GameEngine::AssetBakers
