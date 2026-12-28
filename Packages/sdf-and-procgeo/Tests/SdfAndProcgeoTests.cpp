#include "BranchingSdf.h"
#include "DualContourMesher.h"
#include "OrganismGrowth.h"
#include "RoadJunction.h"
#include "RockFormation.h"
#include "SdfAndProcgeoComponent.h"
#include "SdfAndProcgeoExtractionSystem.h"
#include "SdfAndProcgeoMeshBuilder.h"
#include "SdfAndProcgeoSceneSchema.h"
#include "SdfScene.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

// ---------------------------------------------------------------------------
// 1. Live Data-Driven SDF Scenes
// ---------------------------------------------------------------------------

TEST(SdfSceneTest, FlatBytecodePrimitivesAndTransformsMatchAnalyticDistances)
{
    SdfSceneBuilder builder;
    builder.BeginTransform(Mathematics::Vector3(2.0f, 0.0f, 0.0f),
                           Mathematics::Quaternion::Identity(),
                           2.0f)
        .Sphere(0.5f, 7)
    .End();
    const SdfProgram program = builder.Build();
    ASSERT_TRUE(program.IsValid());

    // Scaled sphere of radius 0.5 * 2 = 1.0 centered at (2, 0, 0).
    const SdfEvalResult surface = EvaluateSdfProgram(program, Mathematics::Vector3(3.0f, 0.0f, 0.0f));
    EXPECT_NEAR(surface.Distance, 0.0f, 1.0e-5f);
    EXPECT_EQ(surface.MaterialId, 7u);

    const SdfEvalResult center = EvaluateSdfProgram(program, Mathematics::Vector3(2.0f, 0.0f, 0.0f));
    EXPECT_NEAR(center.Distance, -1.0f, 1.0e-5f);

    const SdfEvalResult outside = EvaluateSdfProgram(program, Mathematics::Vector3(5.0f, 0.0f, 0.0f));
    EXPECT_NEAR(outside.Distance, 2.0f, 1.0e-5f);
}

TEST(SdfSceneTest, CsgOperatorsMaterialTagsAndSphereTraceHits)
{
    SdfSceneBuilder builder;
    builder.BeginSubtract()
        .BeginMaterialTag(11)
            .Box(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 1)
        .End()
        .BeginTransform(Mathematics::Vector3(0.0f, 0.0f, 0.9f))
            .Sphere(0.6f, 22)
        .End()
    .End();
    const SdfProgram program = builder.Build();
    ASSERT_TRUE(program.IsValid());

    // Point inside the carved cavity on the +Z face should be outside the subtracted solid.
    const SdfEvalResult cavity = EvaluateSdfProgram(program, Mathematics::Vector3(0.0f, 0.0f, 0.95f));
    EXPECT_GT(cavity.Distance, 0.4f);

    // Ray aimed straight at the carved face should hit the subtracted sphere surface (material 22).
    const SdfRayHit hit = SphereTraceSdf(
        program,
        Mathematics::Vector3(0.0f, 0.0f, 4.0f),
        Mathematics::Vector3(0.0f, 0.0f, -1.0f));
    ASSERT_TRUE(hit.Hit);
    EXPECT_EQ(hit.MaterialId, 22u);
    EXPECT_NEAR(hit.Position.z, 0.3f, 0.02f);
    EXPECT_NEAR(hit.Normal.Length(), 1.0f, 1.0e-2f);
    EXPECT_GT(hit.Steps, 0u);
    EXPECT_LT(hit.Steps, 128u);

    // Showcase scene exercises Union, Subtract, Intersect, SmoothUnion, Transform, MaterialTag, and all primitives.
    const SdfProgram showcase = BuildShowcaseSdfScene(0.25f, 1.0f);
    ASSERT_TRUE(showcase.IsValid());
    const SdfRayHit showcaseHit = SphereTraceSdf(
        showcase,
        Mathematics::Vector3(0.0f, 0.25f, 5.0f),
        Mathematics::Vector3(0.0f, -0.05f, -1.0f));
    ASSERT_TRUE(showcaseHit.Hit);
    EXPECT_NEAR(showcaseHit.Normal.Length(), 1.0f, 1.0e-2f);
    EXPECT_GT(showcaseHit.MaterialId, 0u);

    // Ray pointing away should miss cleanly.
    const SdfRayHit miss = SphereTraceSdf(
        showcase,
        Mathematics::Vector3(0.0f, 0.25f, 5.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    EXPECT_FALSE(miss.Hit);
}

TEST(SdfSceneTest, SmoothUnionProducesLowerDistanceThanHardUnion)
{
    SdfSceneBuilder hardBuilder;
    hardBuilder.BeginUnion()
        .BeginTransform(Mathematics::Vector3(-0.6f, 0.0f, 0.0f)).Sphere(0.55f, 1).End()
        .BeginTransform(Mathematics::Vector3(0.6f, 0.0f, 0.0f)).Sphere(0.55f, 2).End()
    .End();
    const SdfProgram hardProg = hardBuilder.Build();

    SdfSceneBuilder smoothBuilder;
    smoothBuilder.BeginSmoothUnion(0.35f)
        .BeginTransform(Mathematics::Vector3(-0.6f, 0.0f, 0.0f)).Sphere(0.55f, 1).End()
        .BeginTransform(Mathematics::Vector3(0.6f, 0.0f, 0.0f)).Sphere(0.55f, 2).End()
    .End();
    const SdfProgram smoothProg = smoothBuilder.Build();

    const Mathematics::Vector3 bridge(0.0f, 0.0f, 0.0f);
    EXPECT_LT(EvaluateSdfProgram(smoothProg, bridge).Distance,
              EvaluateSdfProgram(hardProg, bridge).Distance);
}

TEST(SdfSceneTest, RoundedBoxAndCylinderMatchAnalyticDistances)
{
    SdfSceneBuilder roundedBuilder;
    roundedBuilder.RoundedBox(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 0.2f, 5);
    const SdfProgram roundedBox = roundedBuilder.Build();
    ASSERT_TRUE(roundedBox.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(roundedBox, Mathematics::Vector3(1.0f, 0.0f, 0.0f)).Distance, 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(roundedBox, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Distance, -1.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(roundedBox, Mathematics::Vector3(1.0f, 1.0f, 1.0f)).Distance,
                0.2f * std::sqrt(3.0f) - 0.2f, 1.0e-4f);
    EXPECT_EQ(EvaluateSdfProgram(roundedBox, Mathematics::Vector3(1.0f, 0.0f, 0.0f)).MaterialId, 5u);

    SdfSceneBuilder cylinderBuilder;
    cylinderBuilder.Cylinder(1.5f, 0.5f, 0.0f, 6);
    const SdfProgram cylinder = cylinderBuilder.Build();
    ASSERT_TRUE(cylinder.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(cylinder, Mathematics::Vector3(0.5f, 0.0f, 0.0f)).Distance, 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(cylinder, Mathematics::Vector3(0.0f, 1.5f, 0.0f)).Distance, 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(cylinder, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Distance, -0.5f, 1.0e-5f);
    EXPECT_EQ(EvaluateSdfProgram(cylinder, Mathematics::Vector3(0.5f, 0.0f, 0.0f)).MaterialId, 6u);
}

TEST(SdfSceneTest, SmoothAndChamferBooleansProduceExpectedDistances)
{
    SdfSceneBuilder hardSubBuilder;
    hardSubBuilder.BeginSubtract()
        .Box(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 1)
        .BeginTransform(Mathematics::Vector3(0.0f, 0.0f, 1.0f)).Sphere(0.6f, 2).End()
    .End();
    const SdfProgram hardSub = hardSubBuilder.Build();

    SdfSceneBuilder smoothSubBuilder;
    smoothSubBuilder.BeginSmoothSubtract(0.3f)
        .Box(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 1)
        .BeginTransform(Mathematics::Vector3(0.0f, 0.0f, 1.0f)).Sphere(0.6f, 2).End()
    .End();
    const SdfProgram smoothSub = smoothSubBuilder.Build();

    const Mathematics::Vector3 lipPoint(0.0f, 0.6f, 1.0f);
    EXPECT_GT(EvaluateSdfProgram(smoothSub, lipPoint).Distance,
              EvaluateSdfProgram(hardSub, lipPoint).Distance);

    SdfSceneBuilder smoothIntBuilder;
    smoothIntBuilder.BeginSmoothIntersect(0.25f)
        .Box(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 1)
        .Sphere(1.1f, 2)
    .End();
    const SdfProgram smoothInt = smoothIntBuilder.Build();
    ASSERT_TRUE(smoothInt.IsValid());
    EXPECT_GT(EvaluateSdfProgram(smoothInt, Mathematics::Vector3(0.7f, 0.7f, 0.0f)).Distance,
              EvaluateSdfProgram(smoothInt, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Distance);

    SdfSceneBuilder chamferUnionBuilder;
    chamferUnionBuilder.BeginChamferUnion(0.5f)
        .BeginTransform(Mathematics::Vector3(-0.5f, 0.0f, 0.0f)).Box(Mathematics::Vector3(0.5f, 0.5f, 0.5f), 1).End()
        .BeginTransform(Mathematics::Vector3(0.5f, 0.0f, 0.0f)).Box(Mathematics::Vector3(0.5f, 0.5f, 0.5f), 2).End()
    .End();
    const SdfProgram chamferUnion = chamferUnionBuilder.Build();
    ASSERT_TRUE(chamferUnion.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(chamferUnion, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Distance,
                -0.5f * std::sqrt(0.5f), 1.0e-3f);

    SdfSceneBuilder chamferSubBuilder;
    chamferSubBuilder.BeginChamferSubtract(0.4f)
        .Box(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 1)
        .BeginTransform(Mathematics::Vector3(1.0f, 1.0f, 0.0f)).Box(Mathematics::Vector3(0.5f, 0.5f, 2.0f), 2).End()
    .End();
    const SdfProgram chamferSub = chamferSubBuilder.Build();
    ASSERT_TRUE(chamferSub.IsValid());
    // At (0.4, 0.8, 0): main box d = -0.2, cut box d = +0.1 (hard subtract is -0.1), chamfer = +0.1 / sqrt(2) > 0.
    EXPECT_GT(EvaluateSdfProgram(chamferSub, Mathematics::Vector3(0.4f, 0.8f, 0.0f)).Distance, 0.0f);

    SdfSceneBuilder chamferIntBuilder;
    chamferIntBuilder.BeginChamferIntersect(0.4f)
        .Box(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 1)
        .BeginTransform(Mathematics::Vector3(0.5f, 0.0f, 0.0f)).Box(Mathematics::Vector3(1.0f, 1.0f, 1.0f), 2).End()
    .End();
    const SdfProgram chamferInt = chamferIntBuilder.Build();
    ASSERT_TRUE(chamferInt.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(chamferInt, Mathematics::Vector3(1.0f, 0.0f, 0.0f)).Distance, 0.0f, 1.0e-4f);
}

TEST(SdfSceneTest, DomainModifiersBendTwistGridRepeatAndPolarRepeatTransformSpace)
{
    SdfSceneBuilder bendBuilder;
    bendBuilder.BeginBend(1.0f)
        .Box(Mathematics::Vector3(kPi * 0.5f, 0.1f, 0.2f), 1)
    .End();
    const SdfProgram bent = bendBuilder.Build();
    ASSERT_TRUE(bent.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(bent, Mathematics::Vector3(std::sin(0.5f), 1.0f - std::cos(0.5f), 0.0f)).Distance,
                -0.1f, 1.0e-3f);
    EXPECT_NEAR(EvaluateSdfProgram(bent, Mathematics::Vector3(1.0f, 1.0f, 0.0f)).Distance, 0.0f, 1.0e-3f);

    SdfSceneBuilder twistBuilder;
    twistBuilder.BeginTwist(kPi * 0.5f)
        .Box(Mathematics::Vector3(1.0f, 2.0f, 0.2f), 1)
    .End();
    const SdfProgram twisted = twistBuilder.Build();
    ASSERT_TRUE(twisted.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(twisted, Mathematics::Vector3(0.0f, 1.0f, -1.0f)).Distance, 0.0f, 1.0e-3f);

    SdfSceneBuilder gridBuilder;
    gridBuilder.BeginGridRepeat(Mathematics::Vector3(2.0f, 0.0f, 0.0f), Mathematics::Vector3(1.0f, 0.0f, 0.0f))
        .Sphere(0.4f, 1)
    .End();
    const SdfProgram grid = gridBuilder.Build();
    ASSERT_TRUE(grid.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(grid, Mathematics::Vector3(2.0f, 0.0f, 0.0f)).Distance, -0.4f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(grid, Mathematics::Vector3(-2.0f, 0.0f, 0.0f)).Distance, -0.4f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(grid, Mathematics::Vector3(4.0f, 0.0f, 0.0f)).Distance, 1.6f, 1.0e-5f);

    SdfSceneBuilder polarBuilder;
    polarBuilder.BeginPolarRepeat(4u)
        .BeginTransform(Mathematics::Vector3(2.0f, 0.0f, 0.0f)).Sphere(0.25f, 1).End()
    .End();
    const SdfProgram polar = polarBuilder.Build();
    ASSERT_TRUE(polar.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(polar, Mathematics::Vector3(2.0f, 0.0f, 0.0f)).Distance, -0.25f, 1.0e-4f);
    EXPECT_NEAR(EvaluateSdfProgram(polar, Mathematics::Vector3(0.0f, 0.0f, 2.0f)).Distance, -0.25f, 1.0e-4f);
    EXPECT_NEAR(EvaluateSdfProgram(polar, Mathematics::Vector3(-2.0f, 0.0f, 0.0f)).Distance, -0.25f, 1.0e-4f);
    EXPECT_NEAR(EvaluateSdfProgram(polar, Mathematics::Vector3(0.0f, 0.0f, -2.0f)).Distance, -0.25f, 1.0e-4f);
}

TEST(SdfSceneTest, TwoDToThreeDExtrudeRevolveAndSweepMatchAnalyticDistances)
{
    const std::vector<Mathematics::Vector2> square = {
        Mathematics::Vector2(-1.0f, -1.0f),
        Mathematics::Vector2(1.0f, -1.0f),
        Mathematics::Vector2(1.0f, 1.0f),
        Mathematics::Vector2(-1.0f, 1.0f)
    };
    SdfSceneBuilder extrudeBuilder;
    extrudeBuilder.Extrude(square, 2.0f, 0.0f, 3);
    const SdfProgram extruded = extrudeBuilder.Build();
    ASSERT_TRUE(extruded.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(extruded, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Distance, -1.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(extruded, Mathematics::Vector3(0.0f, 0.0f, 2.0f)).Distance, 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(extruded, Mathematics::Vector3(2.0f, 0.0f, 3.0f)).Distance,
                std::sqrt(2.0f), 1.0e-4f);

    const std::vector<Mathematics::Vector2> rect = {
        Mathematics::Vector2(0.0f, -1.0f),
        Mathematics::Vector2(1.0f, -1.0f),
        Mathematics::Vector2(1.0f, 1.0f),
        Mathematics::Vector2(0.0f, 1.0f)
    };
    SdfSceneBuilder revolveBuilder;
    revolveBuilder.Revolve(rect, 0.0f, 0.0f, 4);
    const SdfProgram revolved = revolveBuilder.Build();
    ASSERT_TRUE(revolved.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(revolved, Mathematics::Vector3(1.0f, 0.0f, 0.0f)).Distance, 0.0f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(revolved, Mathematics::Vector3(0.5f, 0.5f, 0.0f)).Distance, -0.5f, 1.0e-5f);

    const std::vector<Mathematics::Vector3> path = {
        Mathematics::Vector3(-1.0f, 0.0f, 0.0f),
        Mathematics::Vector3(1.0f, 0.0f, 0.0f),
        Mathematics::Vector3(1.0f, 1.0f, 0.0f)
    };
    SdfSceneBuilder sweepBuilder;
    sweepBuilder.Sweep(path, 0.25f, false, 7);
    const SdfProgram swept = sweepBuilder.Build();
    ASSERT_TRUE(swept.IsValid());
    EXPECT_NEAR(EvaluateSdfProgram(swept, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Distance, -0.25f, 1.0e-5f);
    EXPECT_NEAR(EvaluateSdfProgram(swept, Mathematics::Vector3(1.0f, 0.5f, 0.25f)).Distance, 0.0f, 1.0e-5f);
}

TEST(SdfSceneTest, SculptBrushesComposeFlatlyAndPreserveValidity)
{
    SdfSceneBuilder baseBuilder;
    baseBuilder.Sphere(0.6f, 1);
    SdfProgram sculpted = baseBuilder.Build();
    for (int strokeIndex = 0; strokeIndex < 40; ++strokeIndex)
    {
        SdfSculptBrush brush;
        brush.Mode = SdfBrushMode::SmoothAdd;
        brush.Center = Mathematics::Vector3(0.05f * static_cast<float>(strokeIndex), 0.0f, 0.0f);
        brush.Radius = 0.25f;
        brush.BlendRadius = 0.1f;
        brush.MaterialId = 2;
        sculpted = ApplySdfSculptBrush(sculpted, brush);
    }
    ASSERT_TRUE(sculpted.IsValid());
    EXPECT_LT(EvaluateSdfProgram(sculpted, Mathematics::Vector3(1.95f, 0.0f, 0.0f)).Distance, 0.0f);

    SdfSculptBrush carveBrush;
    carveBrush.Mode = SdfBrushMode::Subtract;
    carveBrush.Center = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    carveBrush.Radius = 0.4f;
    carveBrush.MaterialId = 3;
    const SdfProgram carved = ApplySdfSculptBrush(sculpted, carveBrush);
    ASSERT_TRUE(carved.IsValid());
    EXPECT_GT(EvaluateSdfProgram(carved, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Distance, 0.3f);
}

TEST(DualContourMesherTest, QefAccumulatorRecoversExactCornerAndClampsOutOfCell)
{
    QefAccumulator cornerQef;
    cornerQef.AddSample(Mathematics::Vector3(0.5f, 0.2f, 0.3f), Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    cornerQef.AddSample(Mathematics::Vector3(0.1f, 0.5f, 0.2f), Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    cornerQef.AddSample(Mathematics::Vector3(0.2f, 0.1f, 0.5f), Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const QefSolveResult exactCorner = cornerQef.Solve(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f),
        0.0f,
        true);
    EXPECT_FALSE(exactCorner.Clamped);
    EXPECT_NEAR(exactCorner.Position.x, 0.5f, 1.0e-4f);
    EXPECT_NEAR(exactCorner.Position.y, 0.5f, 1.0e-4f);
    EXPECT_NEAR(exactCorner.Position.z, 0.5f, 1.0e-4f);
    EXPECT_NEAR(exactCorner.Residual, 0.0f, 1.0e-4f);

    QefAccumulator runawayQef;
    runawayQef.AddSample(Mathematics::Vector3(5.0f, 0.0f, 0.0f), Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    runawayQef.AddSample(Mathematics::Vector3(0.0f, 5.0f, 0.0f), Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    runawayQef.AddSample(Mathematics::Vector3(0.0f, 0.0f, 5.0f), Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const QefSolveResult clamped = runawayQef.Solve(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f),
        0.01f,
        true);
    EXPECT_TRUE(clamped.Clamped);
    EXPECT_LE(clamped.Position.x, 1.0f);
    EXPECT_LE(clamped.Position.y, 1.0f);
    EXPECT_LE(clamped.Position.z, 1.0f);
}

TEST(DualContourMesherTest, ExtractsWatertightSharpBoxWithPositiveVolumeAndCornerAccuracy)
{
    SdfSceneBuilder boxBuilder;
    boxBuilder.Box(Mathematics::Vector3(0.9f, 0.9f, 0.9f), 2);
    const SdfProgram boxProgram = boxBuilder.Build();

    DualContourSettings settings;
    settings.Bounds = Bounds3D{
        Mathematics::Vector3(-1.6f, -1.6f, -1.6f),
        Mathematics::Vector3(1.6f, 1.6f, 1.6f),
        true};
    settings.Resolution = 12u;
    settings.QefRegularization = 0.01f;
    settings.ClampToCellBounds = true;
    settings.RootFindIterations = 6u;

    const DualContourResult result = ExtractDualContourMesh(boxProgram, settings);
    ASSERT_FALSE(result.Mesh.IsEmpty());
    EXPECT_TRUE(result.Topology.IsWatertight())
        << "boundary=" << result.Topology.BoundaryEdges
        << " nonManifold=" << result.Topology.NonManifoldEdges
        << " inconsistent=" << result.Topology.InconsistentEdges;
    EXPECT_EQ(result.Topology.DegenerateTriangles, 0u);
    EXPECT_TRUE(result.Mesh.HasValidNormals());
    EXPECT_GT(result.Mesh.ComputeSignedVolume(), 5.0f);
    EXPECT_EQ(result.Mesh.MaterialIds.size(), result.Mesh.Vertices.size());

    float bestCornerError = 1.0e6f;
    for (const Mathematics::Vector3& vertex : result.Mesh.Vertices)
    {
        const float dx = std::abs(vertex.x) - 0.9f;
        const float dy = std::abs(vertex.y) - 0.9f;
        const float dz = std::abs(vertex.z) - 0.9f;
        const float cornerDist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (cornerDist < bestCornerError)
            bestCornerError = cornerDist;
    }
    EXPECT_LT(bestCornerError, 0.03f);
}

// ---------------------------------------------------------------------------
// 2. Procedural Rock Formations
// ---------------------------------------------------------------------------

TEST(RockFormationTest, AllStoneTypesProduceWatertightTerrainClippedMeshes)
{
    const StoneType stoneTypes[3] = {
        StoneType::Granite,
        StoneType::Sandstone,
        StoneType::Limestone
    };

    float volumes[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < 3; ++i)
    {
        RockFormationSettings settings;
        settings.Seed = 108u;
        settings.Stone = stoneTypes[i];
        settings.TerrainY = 0.5f;
        settings.GridResolution = 22u;
        settings.DisplacementScale = 0.14f;

        const RockFormationResult result = GenerateRockFormation(settings);
        ASSERT_FALSE(result.Mesh.IsEmpty()) << StoneTypeLabel(stoneTypes[i]);
        EXPECT_TRUE(result.Topology.IsWatertight())
            << StoneTypeLabel(stoneTypes[i])
            << " boundary=" << result.Topology.BoundaryEdges
            << " nonManifold=" << result.Topology.NonManifoldEdges
            << " inconsistent=" << result.Topology.InconsistentEdges;
        EXPECT_GT(result.SignedVolume, 0.1f) << StoneTypeLabel(stoneTypes[i]);
        EXPECT_TRUE(result.Mesh.HasValidNormals()) << StoneTypeLabel(stoneTypes[i]);

        const Bounds3D bounds = result.Mesh.ComputeBounds();
        ASSERT_TRUE(bounds.Valid);
        EXPECT_GE(bounds.Min.y, settings.TerrainY - 1.0e-4f);
        EXPECT_LE(bounds.Min.y, settings.TerrainY + 0.05f);
        volumes[i] = result.SignedVolume;
    }

    // Different stratification models should yield measurably distinct rock volumes.
    EXPECT_GT(std::abs(volumes[0] - volumes[1]) + std::abs(volumes[1] - volumes[2]), 0.01f);
}

// ---------------------------------------------------------------------------
// 3. Road Junction Meshing
// ---------------------------------------------------------------------------

TEST(RoadJunctionTest, SetbacksBezierKerbsPolygonAndSidewalkSweepAreValid)
{
    RoadJunctionSettings settings;
    settings.ArmCount = 4u;
    settings.RoadHalfWidth = 2.0f;
    settings.SidewalkWidth = 1.25f;
    settings.SidewalkHeight = 0.14f;
    settings.KerbRadius = 1.5f;
    settings.KerbSegments = 8u;
    settings.StubLength = 4.0f;
    settings.ElevationY = 0.25f;

    const RoadJunctionResult res = GenerateRoadJunction(settings);
    ASSERT_EQ(res.ArmSetbacks.size(), 4u);
    for (float setback : res.ArmSetbacks)
        EXPECT_GE(setback, settings.KerbRadius);

    ASSERT_EQ(res.KerbCurves.size(), 4u);
    for (const auto& curve : res.KerbCurves)
        EXPECT_EQ(curve.size(), static_cast<std::size_t>(settings.KerbSegments) + 1u);

    EXPECT_GT(res.JunctionPolygon.size(), 12u);
    EXPECT_GT(res.PolygonArea, 10.0f);
    EXPECT_FALSE(res.RoadMesh.IsEmpty());
    EXPECT_FALSE(res.SidewalkMesh.IsEmpty());
    EXPECT_TRUE(res.RoadMesh.HasValidNormals());
    EXPECT_TRUE(res.SidewalkMesh.HasValidNormals());

    // Every road normal must point strictly +Y.
    for (const Mathematics::Vector3& n : res.RoadMesh.Normals)
        EXPECT_NEAR(n.y, 1.0f, 1.0e-4f);

    // Verify triangle winding of road mesh matches +Y normal orientation.
    for (std::size_t t = 0; t < res.RoadMesh.TriangleCount(); ++t)
    {
        const Mathematics::Vector3& a = res.RoadMesh.Vertices[res.RoadMesh.Indices[t * 3u]];
        const Mathematics::Vector3& b = res.RoadMesh.Vertices[res.RoadMesh.Indices[t * 3u + 1u]];
        const Mathematics::Vector3& c = res.RoadMesh.Vertices[res.RoadMesh.Indices[t * 3u + 2u]];
        const Mathematics::Vector3 face = Mathematics::Vector3::Cross(b - a, c - a);
        EXPECT_GE(face.y, 0.0f);
    }

    // Sidewalk mesh should rise to ElevationY + SidewalkHeight.
    const Bounds3D swBounds = res.SidewalkMesh.ComputeBounds();
    ASSERT_TRUE(swBounds.Valid);
    EXPECT_NEAR(swBounds.Min.y, settings.ElevationY, 1.0e-4f);
    EXPECT_NEAR(swBounds.Max.y, settings.ElevationY + settings.SidewalkHeight, 1.0e-4f);
}

TEST(RoadJunctionTest, AsymmetricAndThreeArmJunctionsTriangulateCleanly)
{
    RoadJunctionSettings threeArm;
    threeArm.ArmCount = 3u;
    threeArm.Asymmetric = true;
    threeArm.KerbSegments = 6u;
    const RoadJunctionResult res3 = GenerateRoadJunction(threeArm);
    EXPECT_GT(res3.PolygonArea, 5.0f);
    EXPECT_GT(res3.RoadMesh.TriangleCount(), 8u);
    EXPECT_GT(res3.SidewalkMesh.TriangleCount(), 12u);

    RoadJunctionSettings fiveArm;
    fiveArm.ArmCount = 5u;
    fiveArm.Asymmetric = true;
    fiveArm.KerbSegments = 6u;
    const RoadJunctionResult res5 = GenerateRoadJunction(fiveArm);
    EXPECT_GT(res5.PolygonArea, 5.0f);
    EXPECT_EQ(res5.KerbCurves.size(), 5u);
    EXPECT_TRUE(res5.RoadMesh.HasValidNormals());
}

// ---------------------------------------------------------------------------
// 4. Branching SDF Growth
// ---------------------------------------------------------------------------

TEST(BranchingSdfTest, SubtreeCullingMatchesBruteForceAndReducesEvaluations)
{
    BranchingSdfSettings settings;
    settings.Seed = 314u;
    settings.MaxDepth = 4u;
    settings.LateralsPerNode = 2u;
    settings.SmoothBlend = 0.06f;
    settings.FadeWidth = 0.35f;
    settings.CupDepth = 0.4f;
    settings.BudScale = 1.7f;

    const BranchSkeleton skeleton = BuildBranchSkeleton(settings);
    ASSERT_GT(skeleton.Segments.size(), 20u);

    std::uint64_t totalBruteVisited = 0;
    std::uint64_t totalCulledVisited = 0;
    std::uint64_t totalCulledSubtrees = 0;

    // Sample a dense 3D lattice surrounding the branching canopy.
    for (int iz = -2; iz <= 2; ++iz)
    {
        for (int iy = 0; iy <= 4; ++iy)
        {
            for (int ix = -2; ix <= 2; ++ix)
            {
                const Mathematics::Vector3 p(
                    static_cast<float>(ix) * 1.15f,
                    static_cast<float>(iy) * 0.95f,
                    static_cast<float>(iz) * 1.15f);
                BranchEvalStats bruteStats;
                BranchEvalStats culledStats;
                const BranchEvalResult bRes = EvaluateBranchingSdfBruteForce(skeleton, p, &bruteStats);
                const BranchEvalResult cRes = EvaluateBranchingSdfCulled(skeleton, p, &culledStats);

                EXPECT_NEAR(cRes.Distance, bRes.Distance, 1.0e-4f);
                EXPECT_EQ(cRes.NearestSegmentIndex, bRes.NearestSegmentIndex);
                totalBruteVisited += bruteStats.VisitedSegments;
                totalCulledVisited += culledStats.VisitedSegments;
                totalCulledSubtrees += culledStats.CulledSubtrees;
            }
        }
    }

    EXPECT_LT(totalCulledVisited, totalBruteVisited);
    EXPECT_GT(totalCulledSubtrees, 0u);
}

TEST(BranchingSdfTest, TerminalBudModulationAltersTipDistanceField)
{
    BranchingSdfSettings noCup;
    noCup.Seed = 55u;
    noCup.MaxDepth = 2u;
    noCup.CupDepth = 0.0f;
    noCup.BudScale = 1.0f;

    BranchingSdfSettings withCup = noCup;
    withCup.CupDepth = 0.85f;
    withCup.BudScale = 2.0f;

    const BranchSkeleton skelNoCup = BuildBranchSkeleton(noCup);
    const BranchSkeleton skelWithCup = BuildBranchSkeleton(withCup);

    const auto it = std::find_if(skelWithCup.Segments.begin(), skelWithCup.Segments.end(),
                                 [](const BranchSegment& s) { return s.HasBud; });
    ASSERT_NE(it, skelWithCup.Segments.end());
    const Mathematics::Vector3 dir = SafeNormalize(it->End - it->Start);
    const Mathematics::Vector3 tipProbe = it->End + dir * (it->RadiusEnd * 0.9f);

    const BranchEvalResult r0 = EvaluateBranchingSdfCulled(skelNoCup, tipProbe);
    const BranchEvalResult r1 = EvaluateBranchingSdfCulled(skelWithCup, tipProbe);
    EXPECT_NE(r0.Distance, r1.Distance);
}

// ---------------------------------------------------------------------------
// 5. Genome-Driven Organism Growth
// ---------------------------------------------------------------------------

TEST(OrganismGrowthTest, SameSeedIsDeterministicAndRespectsGrammarDepth)
{
    OrganismGrowthSettings settings;
    settings.Seed = 9001u;
    settings.Archetype = OrganismArchetype::Quadruped;
    settings.MaxGrammarDepth = 4u;
    settings.TubeSides = 8u;

    const OrganismResult a = GenerateOrganism(settings);
    const OrganismResult b = GenerateOrganism(settings);

    EXPECT_EQ(a.Genome.SpeciesCode, b.Genome.SpeciesCode);
    EXPECT_EQ(a.Diagnostics.GrammarNodeCount, b.Diagnostics.GrammarNodeCount);
    EXPECT_EQ(a.Diagnostics.JointCount, b.Diagnostics.JointCount);
    ASSERT_EQ(a.Mesh.Vertices.size(), b.Mesh.Vertices.size());
    for (std::size_t i = 0; i < a.Mesh.Vertices.size(); ++i)
    {
        EXPECT_FLOAT_EQ(a.Mesh.Vertices[i].x, b.Mesh.Vertices[i].x);
        EXPECT_FLOAT_EQ(a.Mesh.Vertices[i].y, b.Mesh.Vertices[i].y);
        EXPECT_FLOAT_EQ(a.Mesh.Vertices[i].z, b.Mesh.Vertices[i].z);
    }

    EXPECT_LE(a.Diagnostics.MaxObservedGrammarDepth, settings.MaxGrammarDepth);
    EXPECT_GT(a.Diagnostics.LimbCount, 0u);

    OrganismGrowthSettings otherSettings = settings;
    otherSettings.Seed = 9002u;
    const OrganismResult c = GenerateOrganism(otherSettings);
    EXPECT_NE(a.Genome.SpeciesCode, c.Genome.SpeciesCode);
}

TEST(OrganismGrowthTest, AllArchetypesAreGroundedWithValidBoundsAndNormals)
{
    const OrganismArchetype archetypes[4] = {
        OrganismArchetype::Biped,
        OrganismArchetype::Quadruped,
        OrganismArchetype::Hexapod,
        OrganismArchetype::Radial
    };
    const std::uint32_t expectedMinLimbs[4] = {2u, 4u, 6u, 3u};

    for (int i = 0; i < 4; ++i)
    {
        OrganismGrowthSettings settings;
        settings.Seed = 4242u + static_cast<std::uint32_t>(i);
        settings.Archetype = archetypes[i];
        settings.MaxGrammarDepth = 5u;

        const OrganismResult res = GenerateOrganism(settings);
        ASSERT_FALSE(res.Mesh.IsEmpty()) << OrganismArchetypeLabel(archetypes[i]);
        EXPECT_TRUE(res.Mesh.HasValidNormals()) << OrganismArchetypeLabel(archetypes[i]);
        EXPECT_GE(res.Diagnostics.LimbCount, expectedMinLimbs[i]) << OrganismArchetypeLabel(archetypes[i]);
        EXPECT_NEAR(res.Diagnostics.Bounds.Min.y, 0.0f, 1.0e-4f) << OrganismArchetypeLabel(archetypes[i]);
        EXPECT_GT(res.Diagnostics.GroundContactVertices, 0u) << OrganismArchetypeLabel(archetypes[i]);
        EXPECT_GT(res.Diagnostics.Bounds.Size().y, 0.5f) << OrganismArchetypeLabel(archetypes[i]);
        EXPECT_GT(res.Diagnostics.Bounds.Size().x, 0.25f) << OrganismArchetypeLabel(archetypes[i]);
        EXPECT_LE(res.Diagnostics.MaxObservedGrammarDepth, settings.MaxGrammarDepth);
    }
}

TEST(SdfProceduralGeometryComponentTest, RegistrationFactoryAndSceneSchemaRoundTrip)
{
    ECS::ComponentRegistry::RegisterComponent<Components::SdfProceduralGeometry>("SdfProceduralGeometry");
    const Components::SdfProceduralGeometry defaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(
        ECS::GetComponentTypeId<Components::SdfProceduralGeometry>(),
        &defaults,
        sizeof(defaults),
        /*addable=*/true);
    RegisterSdfAndProcgeoSceneSchemas();

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::SdfProceduralGeometry>();
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    std::vector<std::uint8_t> defaultBytes;
    ASSERT_TRUE(ECS::ComponentFactory::GetDefaultBytes(typeId, defaultBytes));
    EXPECT_EQ(defaultBytes.size(), sizeof(Components::SdfProceduralGeometry));
    const auto addableTypes = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(addableTypes.begin(), addableTypes.end(), typeId), addableTypes.end());

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Components::SdfProceduralGeometry>(entity));

    Components::SdfProceduralGeometry edited{};
    edited.Mode = SdfAndProcgeoMode::RoadJunction;
    edited.Sdf.SmoothBlendK = 0.45f;
    edited.Sdf.Scale = 1.4f;
    edited.Rock.Stone = StoneType::Sandstone;
    edited.Rock.BaseRadius = 1.9f;
    edited.Road.ArmCount = 5u;
    edited.Road.Asymmetric = true;
    edited.Branch.TrunkLength = 2.2f;
    edited.Organism.Archetype = OrganismArchetype::Hexapod;
    edited.Organism.GlobalScale = 1.3f;
    world.AddComponentImmediate(entity, edited);

    const auto* stored = world.GetComponent<Components::SdfProceduralGeometry>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(*stored, edited);

    const auto* schema = Scene::SceneSchemaRegistry::Find("SdfProceduralGeometry");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle loaded = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string_view prop(line.data() + dot + 1u, eq - dot - 1u);
        const std::string_view val(line.data() + eq + 3u, line.size() - eq - 3u);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, loaded, readCtx, prop, val, &err)) << err;
    }

    const auto* roundTripped = world.GetComponent<Components::SdfProceduralGeometry>(loaded);
    ASSERT_NE(roundTripped, nullptr);
    EXPECT_EQ(roundTripped->Mode, edited.Mode);
    EXPECT_FLOAT_EQ(roundTripped->Sdf.SmoothBlendK, edited.Sdf.SmoothBlendK);
    EXPECT_FLOAT_EQ(roundTripped->Sdf.Scale, edited.Sdf.Scale);
    EXPECT_EQ(roundTripped->Rock.Stone, edited.Rock.Stone);
    EXPECT_FLOAT_EQ(roundTripped->Rock.BaseRadius, edited.Rock.BaseRadius);
    EXPECT_EQ(roundTripped->Road.ArmCount, edited.Road.ArmCount);
    EXPECT_EQ(roundTripped->Road.Asymmetric, edited.Road.Asymmetric);
    EXPECT_FLOAT_EQ(roundTripped->Branch.TrunkLength, edited.Branch.TrunkLength);
    EXPECT_EQ(roundTripped->Organism.Archetype, edited.Organism.Archetype);
    EXPECT_FLOAT_EQ(roundTripped->Organism.GlobalScale, edited.Organism.GlobalScale);
}

TEST(SdfAndProcgeoMeshBuilderTest, AllModesProduceValidUnitNormalMeshes)
{
    const SdfAndProcgeoMode modes[5] = {
        SdfAndProcgeoMode::SdfScene,
        SdfAndProcgeoMode::RockFormation,
        SdfAndProcgeoMode::RoadJunction,
        SdfAndProcgeoMode::BranchingSdf,
        SdfAndProcgeoMode::OrganismGrowth,
    };

    for (const SdfAndProcgeoMode mode : modes)
    {
        Components::SdfProceduralGeometry comp{};
        comp.Mode = mode;
        const SdfAndProcgeoMeshOutput output = BuildSdfAndProcgeoMeshOutput(comp);
        const std::shared_ptr<Mesh>& mesh = output.CpuMesh;

        ASSERT_NE(mesh, nullptr) << SdfAndProcgeoModeLabel(mode);
        EXPECT_NE(output.Revision, 0u) << SdfAndProcgeoModeLabel(mode);
        EXPECT_EQ(output.Revision, HashSdfAndProcgeoMesh(comp)) << SdfAndProcgeoModeLabel(mode);
        EXPECT_GE(output.Roughness, 0.0f) << SdfAndProcgeoModeLabel(mode);
        EXPECT_LE(output.Roughness, 1.0f) << SdfAndProcgeoModeLabel(mode);
        EXPECT_GE(output.Metallic, 0.0f) << SdfAndProcgeoModeLabel(mode);
        EXPECT_LE(output.Metallic, 1.0f) << SdfAndProcgeoModeLabel(mode);
        EXPECT_FLOAT_EQ(output.BaseColor.w, 1.0f) << SdfAndProcgeoModeLabel(mode);

        EXPECT_FALSE(mesh->Vertices.empty()) << SdfAndProcgeoModeLabel(mode);
        EXPECT_FALSE(mesh->Indices.empty()) << SdfAndProcgeoModeLabel(mode);
        EXPECT_EQ(mesh->Indices.size() % 3u, 0u) << SdfAndProcgeoModeLabel(mode);

        for (const uint32_t idx : mesh->Indices)
            EXPECT_LT(idx, mesh->Vertices.size()) << SdfAndProcgeoModeLabel(mode);

        for (const Vertex& v : mesh->Vertices)
        {
            EXPECT_TRUE(std::isfinite(v.Position[0]) &&
                        std::isfinite(v.Position[1]) &&
                        std::isfinite(v.Position[2])) << SdfAndProcgeoModeLabel(mode);
            EXPECT_TRUE(std::isfinite(v.Normal[0]) &&
                        std::isfinite(v.Normal[1]) &&
                        std::isfinite(v.Normal[2])) << SdfAndProcgeoModeLabel(mode);
            const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] +
                                         v.Normal[1] * v.Normal[1] +
                                         v.Normal[2] * v.Normal[2]);
            EXPECT_NEAR(nLen, 1.0f, 1.0e-3f) << SdfAndProcgeoModeLabel(mode);
        }

        if (mode == SdfAndProcgeoMode::SdfScene || mode == SdfAndProcgeoMode::RockFormation)
        {
            double volume6 = 0.0;
            for (std::size_t t = 0; t + 2u < mesh->Indices.size(); t += 3u)
            {
                const float* a = mesh->Vertices[mesh->Indices[t]].Position;
                const float* b = mesh->Vertices[mesh->Indices[t + 1u]].Position;
                const float* c = mesh->Vertices[mesh->Indices[t + 2u]].Position;
                const double cx = static_cast<double>(b[1]) * c[2] - static_cast<double>(b[2]) * c[1];
                const double cy = static_cast<double>(b[2]) * c[0] - static_cast<double>(b[0]) * c[2];
                const double cz = static_cast<double>(b[0]) * c[1] - static_cast<double>(b[1]) * c[0];
                volume6 += a[0] * cx + a[1] * cy + a[2] * cz;
            }
            EXPECT_GT(volume6, 0.0) << SdfAndProcgeoModeLabel(mode);
        }
    }
}

TEST(SdfAndProcgeoExtractionSystemTest, HeadlessExtractionCachesAndUpdatesRevision)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Components::WorldTransform wt{};
    world.AddComponentImmediate(entity, wt);

    Components::SdfProceduralGeometry comp{};
    comp.Mode = SdfAndProcgeoMode::RockFormation;
    comp.Rock.GridResolution = 16u;
    world.AddComponentImmediate(entity, comp);

    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();
    SdfAndProcgeoExtractionSystem system(nullptr);
    system.Update(world, 0.016f);

    Engine::Renderer::ExternalProceduralMeshInfo firstInfo{};
    ASSERT_TRUE(service.ResolveExternalMesh(kSdfAndProcgeoProviderId, world, entity, firstInfo));
    ASSERT_NE(firstInfo.CpuMesh, nullptr);
    EXPECT_EQ(firstInfo.GeometryRevision, HashSdfAndProcgeoMesh(comp));
    EXPECT_FALSE(firstInfo.CpuMesh->Vertices.empty());
    EXPECT_FALSE(firstInfo.CpuMesh->Indices.empty());

    // Idle frame should reuse the exact same cached CPU mesh pointer and revision.
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo secondInfo{};
    ASSERT_TRUE(service.ResolveExternalMesh(kSdfAndProcgeoProviderId, world, entity, secondInfo));
    EXPECT_EQ(secondInfo.CpuMesh.get(), firstInfo.CpuMesh.get());
    EXPECT_EQ(secondInfo.GeometryRevision, firstInfo.GeometryRevision);

    // Editing component parameters should rebuild and advance the revision.
    comp.Mode = SdfAndProcgeoMode::OrganismGrowth;
    comp.Organism.Archetype = OrganismArchetype::Quadruped;
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.016f);

    Engine::Renderer::ExternalProceduralMeshInfo updatedInfo{};
    ASSERT_TRUE(service.ResolveExternalMesh(kSdfAndProcgeoProviderId, world, entity, updatedInfo));
    ASSERT_NE(updatedInfo.CpuMesh, nullptr);
    EXPECT_EQ(updatedInfo.GeometryRevision, HashSdfAndProcgeoMesh(comp));
    EXPECT_NE(updatedInfo.GeometryRevision, firstInfo.GeometryRevision);
    EXPECT_NE(updatedInfo.CpuMesh.get(), firstInfo.CpuMesh.get());

    // Removing the component should release the cached entry on the next update.
    world.RemoveComponentImmediate<Components::SdfProceduralGeometry>(entity);
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo removedInfo{};
    EXPECT_FALSE(service.ResolveExternalMesh(kSdfAndProcgeoProviderId, world, entity, removedInfo));

    service.ReleaseProvider(kSdfAndProcgeoProviderId, nullptr);
}

} // namespace
} // namespace GameEngine::SdfAndProcgeo
