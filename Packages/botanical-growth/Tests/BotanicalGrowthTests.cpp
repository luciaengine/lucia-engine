#include "BotanicalGrowth.h"
#include "BotanicalGrowthComponent.h"
#include "BotanicalGrowthExtractionSystem.h"
#include "BotanicalGrowthMeshBuilder.h"
#include "BotanicalGrowthSceneSchema.h"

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
#include <limits>
#include <vector>

namespace GameEngine::BotanicalGrowth
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;

bool IsFiniteVec3(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// ---------------------------------------------------------------------------
// 1. Plant Growth Animation
// ---------------------------------------------------------------------------

TEST(BotanicalGrowthTests, GrowthAnimation_BirthTimesNormalizedAndMonotonic)
{
    const BotanicalMesh mesh = MakeHierarchySampleMesh(8u, 3u);
    ASSERT_TRUE(mesh.IsValid());

    std::vector<std::uint32_t> roots = {0u};
    std::vector<std::uint32_t> depths(mesh.VertexCount(), 0u);
    // Assign higher support depth to vertices further up the stem or on branches.
    for (std::uint32_t i = 0u; i < mesh.VertexCount(); ++i)
    {
        const float radial = std::sqrt(mesh.Positions[i].x * mesh.Positions[i].x + mesh.Positions[i].z * mesh.Positions[i].z);
        depths[i] = (radial > 0.25f) ? 2u : ((mesh.Positions[i].y > 1.2f) ? 1u : 0u);
    }

    GrowthAnimationParams params;
    params.HierarchyWeight = 0.5f;
    params.DistanceWeight = 0.5f;
    const VertexGrowthData data = ComputeVertexBirthTimes(mesh, roots, depths, params);

    ASSERT_EQ(data.BirthTimes.size(), mesh.Positions.size());
    EXPECT_FLOAT_EQ(data.BirthTimes[0], 0.0f);

    float maxBirth = 0.0f;
    for (std::size_t i = 0; i < data.BirthTimes.size(); ++i)
    {
        ASSERT_TRUE(std::isfinite(data.BirthTimes[i]));
        EXPECT_GE(data.BirthTimes[i], 0.0f);
        EXPECT_LE(data.BirthTimes[i], 1.0f);
        maxBirth = std::max(maxBirth, data.BirthTimes[i]);
    }
    EXPECT_GT(maxBirth, 0.8f);

    // Pure distance-based check on trunk ring column: strictly monotonic with height.
    GrowthAnimationParams distOnly;
    distOnly.HierarchyWeight = 0.0f;
    distOnly.DistanceWeight = 1.0f;
    const VertexGrowthData distData = ComputeVertexBirthTimes(mesh, roots, depths, distOnly);
    constexpr std::uint32_t kRadial = 10u;
    for (std::uint32_t r = 0u; r < 8u; ++r)
    {
        const std::uint32_t lower = r * kRadial;
        const std::uint32_t upper = (r + 1u) * kRadial;
        EXPECT_LE(distData.BirthTimes[lower], distData.BirthTimes[upper] + 1e-5f);
    }
}

TEST(BotanicalGrowthTests, GrowthAnimation_RevealCurveBoundsAndMonotonicity)
{
    GrowthAnimationParams params;
    params.RevealWindow = 0.24f;
    params.SmoothStep = true;

    EXPECT_FLOAT_EQ(EvaluateGrowthReveal(0.0f, 0.0f, params), 0.0f);
    EXPECT_FLOAT_EQ(EvaluateGrowthReveal(1.0f, 0.0f, params), 0.0f);
    EXPECT_FLOAT_EQ(EvaluateGrowthReveal(0.0f, 1.0f, params), 1.0f);
    EXPECT_FLOAT_EQ(EvaluateGrowthReveal(1.0f, 1.0f, params), 1.0f);

    for (float birth : {0.0f, 0.25f, 0.5f, 0.8f, 1.0f})
    {
        float prev = 0.0f;
        for (int step = 0; step <= 20; ++step)
        {
            const float age = static_cast<float>(step) / 20.0f;
            const float val = EvaluateGrowthReveal(birth, age, params);
            EXPECT_GE(val, prev - 1e-6f);
            EXPECT_GE(val, 0.0f);
            EXPECT_LE(val, 1.0f);
            prev = val;
        }
    }

    // Earlier-born vertices always have reveal >= later-born vertices at any age.
    for (int step = 0; step <= 20; ++step)
    {
        const float age = static_cast<float>(step) / 20.0f;
        EXPECT_GE(EvaluateGrowthReveal(0.15f, age, params), EvaluateGrowthReveal(0.75f, age, params));
    }
}

TEST(BotanicalGrowthTests, GrowthAnimation_HandlesDisconnectedAndInvalidParams)
{
    BotanicalMesh mesh;
    // Triangle 0-1-2 connected, vertex 3 isolated.
    mesh.Positions = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {5.0f, 5.0f, 5.0f}};
    mesh.Indices = {0u, 1u, 2u};

    GrowthAnimationParams nanParams;
    nanParams.RevealWindow = std::numeric_limits<float>::quiet_NaN();
    nanParams.CurvePower = std::numeric_limits<float>::infinity();
    const VertexGrowthData data = ComputeVertexBirthTimes(mesh, {}, {}, nanParams);

    ASSERT_EQ(data.BirthTimes.size(), 4u);
    for (float b : data.BirthTimes)
    {
        EXPECT_TRUE(std::isfinite(b));
        EXPECT_GE(b, 0.0f);
        EXPECT_LE(b, 1.0f);
    }
    EXPECT_TRUE(std::isfinite(EvaluateGrowthReveal(data.BirthTimes[3], std::numeric_limits<float>::quiet_NaN(), nanParams)));
}

// ---------------------------------------------------------------------------
// 2. Plant Growth Morph Rig
// ---------------------------------------------------------------------------

TEST(BotanicalGrowthTests, MorphRig_CausalOrderingWoodBeforeLeaves)
{
    const std::vector<MorphNodeInput> skeleton = MakeSampleMorphSkeleton();
    MorphRigParams params;
    const MorphRig rig = CompilePlantMorphRig(skeleton, params);

    ASSERT_EQ(rig.Bindings.size(), skeleton.size());
    EXPECT_TRUE(rig.IsCausallyValid);
    EXPECT_LE(rig.MaxDetachmentDistance, 1e-4f);

    for (const MorphBinding& binding : rig.Bindings)
    {
        EXPECT_GE(binding.ArrivalTime, 0.0f);
        EXPECT_LE(binding.CompleteTime, 1.0f + 1e-5f);
        EXPECT_LE(binding.ArrivalTime, binding.CompleteTime);

        if (binding.Kind == MorphPartKind::Pop && binding.ParentIndex >= 0)
        {
            const MorphBinding& parent = rig.Bindings[static_cast<std::size_t>(binding.ParentIndex)];
            EXPECT_GE(binding.ArrivalTime + 1e-5f, parent.CompleteTime);
        }
    }

    // Verify at early age that root wood is growing while terminal leaves have not unfurled yet.
    const std::vector<MorphNodePose> earlyPoses = EvaluateMorphRig(rig, 0.15f);
    EXPECT_GT(earlyPoses[0].GrowthProgress, 0.0f);
    EXPECT_FLOAT_EQ(earlyPoses[6].PopScale, 0.0f);
    EXPECT_FLOAT_EQ(earlyPoses[7].PopScale, 0.0f);

    // At age 1.0 every node is complete.
    const std::vector<MorphNodePose> finalPoses = EvaluateMorphRig(rig, 1.0f);
    for (const MorphNodePose& pose : finalPoses)
    {
        EXPECT_FLOAT_EQ(pose.GrowthProgress, 1.0f);
        EXPECT_TRUE(pose.Active);
    }
}

TEST(BotanicalGrowthTests, MorphRig_OutOfOrderParentsHaveZeroDetachment)
{
    // Leaf listed before twig, twig listed before trunk.
    const std::vector<MorphNodeInput> unsorted = {
        {1, MorphPartKind::Pop, {0.6f, 1.6f, 0.0f}, {0.8f, 1.8f, 0.0f}, 0.1f, 1.0f},
        {2, MorphPartKind::Twig, {0.0f, 1.0f, 0.0f}, {0.6f, 1.6f, 0.0f}, 0.04f, 1.0f},
        {-1, MorphPartKind::Wood, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.09f, 1.0f},
    };
    const MorphRig rig = CompilePlantMorphRig(unsorted, MorphRigParams{});
    EXPECT_TRUE(rig.IsCausallyValid);
    EXPECT_LE(rig.MaxDetachmentDistance, 1e-4f);
    EXPECT_GT(rig.Bindings[0].ArrivalTime, rig.Bindings[1].ArrivalTime);
    EXPECT_GT(rig.Bindings[1].ArrivalTime, rig.Bindings[2].ArrivalTime);
}

TEST(BotanicalGrowthTests, MorphRig_DetectsCyclesCleanly)
{
    const std::vector<MorphNodeInput> cyclic = {
        {1, MorphPartKind::Wood, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.08f, 1.0f},
        {0, MorphPartKind::Twig, {0.0f, 1.0f, 0.0f}, {0.5f, 1.5f, 0.0f}, 0.05f, 1.0f},
    };
    const MorphRig rig = CompilePlantMorphRig(cyclic, MorphRigParams{});
    EXPECT_FALSE(rig.IsCausallyValid);
}

// ---------------------------------------------------------------------------
// 3. Trellis-Guided Growth
// ---------------------------------------------------------------------------

TEST(BotanicalGrowthTests, Trellis_NearestPointClampsToRectangle)
{
    TrellisGrid grid;
    grid.Origin = Mathematics::Vector3(-1.0f, 0.0f, 1.0f);
    grid.AxisU = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    grid.AxisV = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    grid.Width = 2.0f;
    grid.Height = 3.0f;

    const TrellisQueryResult inside = QueryNearestTrellisPoint(grid, Mathematics::Vector3(0.0f, 1.5f, 2.0f));
    EXPECT_NEAR(inside.NearestPoint.x, 0.0f, 1e-5f);
    EXPECT_NEAR(inside.NearestPoint.y, 1.5f, 1e-5f);
    EXPECT_NEAR(inside.NearestPoint.z, 1.0f, 1e-5f);
    EXPECT_NEAR(inside.Distance, 1.0f, 1e-5f);
    EXPECT_NEAR(inside.U, 0.5f, 1e-5f);
    EXPECT_NEAR(inside.V, 0.5f, 1e-5f);

    const TrellisQueryResult outside = QueryNearestTrellisPoint(grid, Mathematics::Vector3(5.0f, 6.0f, 1.0f));
    EXPECT_NEAR(outside.NearestPoint.x, 1.0f, 1e-5f);
    EXPECT_NEAR(outside.NearestPoint.y, 3.0f, 1e-5f);
    EXPECT_NEAR(outside.U, 1.0f, 1e-5f);
    EXPECT_NEAR(outside.V, 1.0f, 1e-5f);
}

TEST(BotanicalGrowthTests, Trellis_BranchConvergesAndRespectsClimbStiffness)
{
    TrellisGrid grid;
    grid.Origin = Mathematics::Vector3(-1.0f, 0.0f, 1.0f);
    grid.Width = 2.0f;
    grid.Height = 4.0f;

    TrellisGrowthParams flexible;
    flexible.Steps = 28u;
    flexible.SegmentLength = 0.14f;
    flexible.AttractionWeight = 0.9f;
    flexible.TangentAlignWeight = 0.5f;
    flexible.ClimbStiffness = 0.25f;
    flexible.TrellisOffset = 0.04f;
    flexible.AttractionRadius = 3.0f;

    const Mathematics::Vector3 start(0.0f, 0.1f, -0.6f);
    const Mathematics::Vector3 startDir(0.0f, 1.0f, 0.0f);
    const TrellisBranchPath flexPath = GrowBranchTowardTrellis(grid, start, startDir, flexible);

    ASSERT_EQ(flexPath.Points.size(), flexible.Steps + 1u);
    EXPECT_LT(flexPath.FinalDistanceToTrellis, flexPath.InitialDistanceToTrellis * 0.35f);
    EXPECT_GT(flexPath.Points.back().y, flexPath.Points.front().y);

    TrellisGrowthParams stiff = flexible;
    stiff.ClimbStiffness = 0.85f;
    const TrellisBranchPath stiffPath = GrowBranchTowardTrellis(grid, start, startDir, stiff);

    // Higher climb stiffness produces a smaller turn angle on the very first segment.
    const float flexDot = Mathematics::Vector3::Dot(startDir, flexPath.Tangents[1]);
    const float stiffDot = Mathematics::Vector3::Dot(startDir, stiffPath.Tangents[1]);
    EXPECT_GT(stiffDot, flexDot);
}

// ---------------------------------------------------------------------------
// 4. Branch Collar Welding
// ---------------------------------------------------------------------------

TEST(BotanicalGrowthTests, BranchCollar_ManifoldConsistentWindingAndOutwardNormals)
{
    BranchCollarParams params;
    params.TrunkRadius = 0.55f;
    params.TrunkHeight = 3.0f;
    params.TrunkRadialSegments = 20u;
    params.TrunkHeightSegments = 12u;
    params.BranchRadius = 0.22f;
    params.BranchLength = 1.0f;
    params.BranchAzimuthRadians = 0.8f;
    params.BranchPitchRadians = 0.35f;
    params.CollarRings = 5u;

    const CollarWeldResult weld = BuildWeldedBranchCollar(params);

    ASSERT_TRUE(weld.Mesh.IsValid());
    EXPECT_GT(weld.RemovedPatchQuadCount, 0u);
    EXPECT_GT(weld.CollarTriangleCount, 0u);
    EXPECT_EQ(weld.RimVertexIndices.size(), weld.BranchBaseRingIndices.size());
    EXPECT_EQ(weld.NonManifoldEdgeCount, 0u);
    EXPECT_EQ(weld.InconsistentWindingEdgeCount, 0u);
    EXPECT_GT(weld.MinOutwardAlignment, 0.0f);

    for (const Mathematics::Vector3& n : weld.Mesh.Normals)
    {
        EXPECT_TRUE(IsFiniteVec3(n));
        EXPECT_NEAR(n.Length(), 1.0f, 1e-3f);
    }
}

TEST(BotanicalGrowthTests, BranchCollar_SeamCrossingAzimuthStaysManifold)
{
    for (float azimuth : {0.0f, 0.1f, kTwoPi - 0.15f})
    {
        for (float pitch : {-0.35f, 0.0f, 0.5f})
        {
            BranchCollarParams params;
            params.BranchAzimuthRadians = azimuth;
            params.BranchPitchRadians = pitch;
            const CollarWeldResult weld = BuildWeldedBranchCollar(params);
            ASSERT_TRUE(weld.Mesh.IsValid());
            EXPECT_EQ(weld.NonManifoldEdgeCount, 0u);
            EXPECT_EQ(weld.InconsistentWindingEdgeCount, 0u);
            EXPECT_GT(weld.MinOutwardAlignment, 0.0f);
        }
    }
}

// ---------------------------------------------------------------------------
// 5. Procedural Bark Sculpting
// ---------------------------------------------------------------------------

TEST(BotanicalGrowthTests, BarkSculpt_PeriodicContinuityAndDeterminism)
{
    BarkSculptParams params;
    params.Seed = 424242u;
    params.ButtressCount = 5u;
    params.RibCount = 12u;

    const BarkProfile p1 = CreateBarkProfile(params);
    const BarkProfile p2 = CreateBarkProfile(params);

    ASSERT_EQ(p1.Buttresses.size(), p2.Buttresses.size());
    ASSERT_EQ(p1.Ribs.size(), p2.Ribs.size());

    // Exact determinism.
    for (int i = 0; i < 16; ++i)
    {
        const float theta = static_cast<float>(i) * (kTwoPi / 16.0f);
        const float y = static_cast<float>(i) * 0.2f;
        EXPECT_FLOAT_EQ(EvaluateBarkRadius(p1, theta, y), EvaluateBarkRadius(p2, theta, y));
    }

    // Exact 2*pi seam periodicity.
    for (float y : {0.0f, 0.45f, 1.25f, 2.5f, 3.5f})
    {
        EXPECT_NEAR(EvaluateBarkRadius(p1, 0.0f, y), EvaluateBarkRadius(p1, kTwoPi, y), 1e-4f);
    }

    // Root buttresses flare trunk noticeably more near the base than near the top.
    float maxBaseRadius = 0.0f;
    float maxTopRadius = 0.0f;
    for (int i = 0; i < 64; ++i)
    {
        const float theta = static_cast<float>(i) * (kTwoPi / 64.0f);
        maxBaseRadius = std::max(maxBaseRadius, EvaluateBarkRadius(p1, theta, 0.0f));
        maxTopRadius = std::max(maxTopRadius, EvaluateBarkRadius(p1, theta, params.Height));
    }
    EXPECT_GT(maxBaseRadius, maxTopRadius + 0.05f);
}

TEST(BotanicalGrowthTests, BarkSculpt_StripBakeAndMeshValid)
{
    BarkSculptParams params;
    params.StripWidth = 32u;
    params.StripHeight = 24u;
    const BarkProfile profile = CreateBarkProfile(params);
    const BarkStrip strip = BakeBarkStrip(profile);

    ASSERT_EQ(strip.Displacements.size(), 32u * 24u);
    ASSERT_EQ(strip.Normals.size(), 32u * 24u);

    for (std::size_t i = 0; i < strip.Displacements.size(); ++i)
    {
        EXPECT_TRUE(std::isfinite(strip.Displacements[i]));
        EXPECT_TRUE(IsFiniteVec3(strip.Normals[i]));
        EXPECT_NEAR(strip.Normals[i].Length(), 1.0f, 1e-3f);
    }

    const BotanicalMesh mesh = BuildSculptedBarkMesh(profile, 24u, 16u);
    EXPECT_TRUE(mesh.IsValid());
}

// ---------------------------------------------------------------------------
// 6. Differential Growth Meshes
// ---------------------------------------------------------------------------

TEST(BotanicalGrowthTests, DifferentialGrowth_ExpandsAreaWithoutExplosionOrNaN)
{
    DifferentialGrowthSheet sheet = MakeRadialLeafSheet(4u, 16u, 1.0f, true);
    ASSERT_TRUE(sheet.Mesh.IsValid());
    const float initialArea = sheet.InitialArea;
    ASSERT_GT(initialArea, 0.5f);

    DifferentialGrowthParams params;
    params.GrowthRate = 0.06f;
    params.EdgeBias = 1.6f;
    params.SpringStiffness = 0.65f;
    params.RepulsionRadius = 0.25f;
    params.RepulsionStrength = 0.16f;
    params.SmoothingStrength = 0.10f;
    params.MaxDisplacementPerStep = 0.05f;
    params.MaxRestLengthFactor = 2.8f;

    StepDifferentialGrowth(sheet, params, 36u);

    EXPECT_EQ(sheet.CompletedIterations, 36u);
    EXPECT_TRUE(std::isfinite(sheet.CurrentArea));
    EXPECT_GT(sheet.CurrentArea, initialArea * 1.15f);
    EXPECT_LT(sheet.CurrentArea, initialArea * 12.0f);

    // Center anchor remains strictly pinned at origin.
    EXPECT_FLOAT_EQ(sheet.Mesh.Positions[0].x, 0.0f);
    EXPECT_FLOAT_EQ(sheet.Mesh.Positions[0].y, 0.0f);
    EXPECT_FLOAT_EQ(sheet.Mesh.Positions[0].z, 0.0f);

    float maxAbsCoord = 0.0f;
    for (std::size_t i = 0; i < sheet.Mesh.Positions.size(); ++i)
    {
        const Mathematics::Vector3& p = sheet.Mesh.Positions[i];
        ASSERT_TRUE(IsFiniteVec3(p));
        ASSERT_TRUE(IsFiniteVec3(sheet.Mesh.Normals[i]));
        maxAbsCoord = std::max(maxAbsCoord, p.Length());
    }
    EXPECT_LT(maxAbsCoord, 6.0f);
}

// ---------------------------------------------------------------------------
// Aggregate Stage Metrics
// ---------------------------------------------------------------------------

TEST(BotanicalGrowthTests, AggregateMetrics_AllStagesValid)
{
    const BotanicalStage stages[] = {
        BotanicalStage::GrowthAnimation,
        BotanicalStage::MorphRig,
        BotanicalStage::TrellisGrowth,
        BotanicalStage::BranchCollar,
        BotanicalStage::BarkSculpt,
        BotanicalStage::DifferentialGrowth,
    };
    for (BotanicalStage stage : stages)
    {
        BotanicalSettings settings;
        settings.Stage = stage;
        const BotanicalMetrics metrics = EvaluateStageMetrics(settings);
        EXPECT_EQ(metrics.Stage, stage);
        EXPECT_TRUE(metrics.Valid);
        EXPECT_GT(metrics.VertexCount, 0u);
        EXPECT_TRUE(std::isfinite(metrics.PrimaryValue));
        EXPECT_TRUE(std::isfinite(metrics.SecondaryValue));
    }
}

TEST(BotanicalGrowthTests, ComponentRegistrationFactoryAndSceneSchemaRoundTrip)
{
    ECS::ComponentRegistry::RegisterComponent<Components::BotanicalGrowth>("BotanicalGrowth");
    const Components::BotanicalGrowth defaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(
        ECS::GetComponentTypeId<Components::BotanicalGrowth>(),
        &defaults,
        sizeof(defaults),
        /*addable=*/true);
    RegisterBotanicalGrowthSceneSchemas();

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::BotanicalGrowth>();
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    std::vector<std::uint8_t> defaultBytes;
    ASSERT_TRUE(ECS::ComponentFactory::GetDefaultBytes(typeId, defaultBytes));
    EXPECT_EQ(defaultBytes.size(), sizeof(Components::BotanicalGrowth));
    const auto addableTypes = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(addableTypes.begin(), addableTypes.end(), typeId), addableTypes.end());

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Components::BotanicalGrowth>(entity));

    Components::BotanicalGrowth edited{};
    edited.Stage = BotanicalStage::BarkSculpt;
    edited.Growth.PreviewAge = 0.72f;
    edited.Growth.SmoothStep = false;
    edited.Morph.WoodDuration = 0.42f;
    edited.Trellis.AttractionWeight = 1.15f;
    edited.Collar.TrunkRadius = 0.75f;
    edited.Bark.Seed = 7777u;
    edited.Bark.RibTwist = -0.6f;
    edited.Differential.GrowthRate = 0.08f;
    world.AddComponentImmediate(entity, edited);

    const auto* stored = world.GetComponent<Components::BotanicalGrowth>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(*stored, edited);

    const auto* schema = Scene::SceneSchemaRegistry::Find("BotanicalGrowth");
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

    const auto* roundTripped = world.GetComponent<Components::BotanicalGrowth>(loaded);
    ASSERT_NE(roundTripped, nullptr);
    EXPECT_EQ(roundTripped->Stage, edited.Stage);
    EXPECT_FLOAT_EQ(roundTripped->Growth.PreviewAge, edited.Growth.PreviewAge);
    EXPECT_EQ(roundTripped->Growth.SmoothStep, edited.Growth.SmoothStep);
    EXPECT_FLOAT_EQ(roundTripped->Morph.WoodDuration, edited.Morph.WoodDuration);
    EXPECT_FLOAT_EQ(roundTripped->Trellis.AttractionWeight, edited.Trellis.AttractionWeight);
    EXPECT_FLOAT_EQ(roundTripped->Collar.TrunkRadius, edited.Collar.TrunkRadius);
    EXPECT_EQ(roundTripped->Bark.Seed, edited.Bark.Seed);
    EXPECT_FLOAT_EQ(roundTripped->Bark.RibTwist, edited.Bark.RibTwist);
    EXPECT_FLOAT_EQ(roundTripped->Differential.GrowthRate, edited.Differential.GrowthRate);
}

TEST(BotanicalGrowthTests, MeshBuilderProducesValid3DMeshAcrossAllStages)
{
    const BotanicalStage stages[] = {
        BotanicalStage::GrowthAnimation,
        BotanicalStage::MorphRig,
        BotanicalStage::TrellisGrowth,
        BotanicalStage::BranchCollar,
        BotanicalStage::BarkSculpt,
        BotanicalStage::DifferentialGrowth,
    };

    std::uint64_t prevHash = 0u;
    for (BotanicalStage stage : stages)
    {
        Components::BotanicalGrowth comp{};
        comp.Stage = stage;
        const std::uint64_t hash = HashBotanicalGrowthMesh(comp);
        EXPECT_NE(hash, 0u);
        EXPECT_EQ(hash, HashBotanicalGrowthMesh(comp));
        EXPECT_NE(hash, prevHash);
        prevHash = hash;

        const BotanicalGrowthMeshOutput out = BuildBotanicalGrowthMesh(comp);
        ASSERT_NE(out.CpuMesh, nullptr);
        EXPECT_EQ(out.Hash, hash);
        EXPECT_GT(out.CpuMesh->Vertices.size(), 0u);
        EXPECT_GT(out.CpuMesh->Indices.size(), 0u);
        EXPECT_EQ(out.CpuMesh->Indices.size() % 3u, 0u);
        EXPECT_TRUE(out.IsTreeOrFoliage);
        EXPECT_GT(out.LocalBounds.halfExtents.Length(), 0.0f);

        const std::uint32_t vertCount = static_cast<std::uint32_t>(out.CpuMesh->Vertices.size());
        for (std::uint32_t idx : out.CpuMesh->Indices)
            EXPECT_LT(idx, vertCount);

        for (const Vertex& v : out.CpuMesh->Vertices)
        {
            EXPECT_TRUE(std::isfinite(v.Position[0]) && std::isfinite(v.Position[1]) && std::isfinite(v.Position[2]));
            EXPECT_TRUE(std::isfinite(v.Normal[0]) && std::isfinite(v.Normal[1]) && std::isfinite(v.Normal[2]));
            const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] +
                                         v.Normal[1] * v.Normal[1] +
                                         v.Normal[2] * v.Normal[2]);
            EXPECT_NEAR(nLen, 1.0f, 1e-3f);
            EXPECT_TRUE(std::isfinite(v.TexCoords[0]) && std::isfinite(v.TexCoords[1]));
        }
    }
}

TEST(BotanicalGrowthTests, ExtractionSystemCachesAndResolvesExternalMeshHeadlessly)
{
    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();
    service.ReleaseProvider(kProceduralProviderId, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::BotanicalGrowth comp{};
    comp.Stage = BotanicalStage::BranchCollar;
    world.AddComponentImmediate(entity, comp);
    world.AddComponentImmediate(entity, Components::WorldTransform{});

    BotanicalGrowthExtractionSystem system(nullptr);
    EXPECT_TRUE(system.RequiresExclusiveUpdate());
    system.Update(world, 0.016f);

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    ASSERT_TRUE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, info));
    ASSERT_NE(info.CpuMesh, nullptr);
    EXPECT_GT(info.CpuMesh->Vertices.size(), 0u);
    EXPECT_EQ(info.GeometryRevision, HashBotanicalGrowthMesh(comp));
    EXPECT_TRUE(info.IsTreeOrFoliage);
    EXPECT_FALSE(info.MeshGuid.IsNull());

    const std::shared_ptr<const Mesh> cachedMesh = info.CpuMesh;

    // Second update with identical parameters reuses cached CPU mesh pointer.
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo infoSecond{};
    ASSERT_TRUE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, infoSecond));
    EXPECT_EQ(infoSecond.CpuMesh.get(), cachedMesh.get());
    EXPECT_EQ(infoSecond.GeometryRevision, info.GeometryRevision);

    // Changing stage triggers a rebuild and updates the revision.
    comp.Stage = BotanicalStage::BarkSculpt;
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo infoUpdated{};
    ASSERT_TRUE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, infoUpdated));
    EXPECT_EQ(infoUpdated.GeometryRevision, HashBotanicalGrowthMesh(comp));
    EXPECT_NE(infoUpdated.GeometryRevision, info.GeometryRevision);
    EXPECT_NE(infoUpdated.CpuMesh.get(), cachedMesh.get());

    // Destroying the entity releases its cached entry on the next update.
    world.DestroyEntityImmediate(entity);
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo infoAfterDestroy{};
    EXPECT_FALSE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, infoAfterDestroy));

    service.ReleaseProvider(kProceduralProviderId, nullptr);
}

} // namespace
} // namespace GameEngine::BotanicalGrowth
