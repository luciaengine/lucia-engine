#include "SparseVoxelTree.h"
#include "VoxelChunk.h"
#include "VoxelLighting.h"
#include "VoxelRemesh.h"
#include "VoxelWorldComponent.h"
#include "VoxelWorldExtractionSystem.h"
#include "VoxelWorldMeshBuilder.h"
#include "VoxelWorldSceneBuilder.h"
#include "VoxelWorldSceneSchema.h"

#include "Assets/ModelAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <vector>

namespace GameEngine::VoxelWorld
{
namespace
{

TEST(VoxelWorldTests, GreedyMeshingSolidCubeExactAreaAndReduction)
{
    VoxelChunk chunk({0, 0, 0});
    chunk.Fill(kMaterialStone);

    const VoxelMesh naive = MeshChunkNaive(chunk);
    const VoxelMesh greedy = MeshChunkGreedy(chunk);
    const MeshComparisonStats stats = CompareChunkMeshing(chunk);

    EXPECT_EQ(naive.CountQuads(), 1536u);
    EXPECT_EQ(greedy.CountQuads(), 6u);
    EXPECT_GT(stats.ReductionPercent, 99.5f);
    EXPECT_NEAR(naive.ComputeSurfaceArea(), 1536.0f, 1e-3f);
    EXPECT_NEAR(greedy.ComputeSurfaceArea(), 1536.0f, 1e-3f);
    EXPECT_TRUE(naive.VerifyOutwardNormals());
    EXPECT_TRUE(greedy.VerifyOutwardNormals());
}

TEST(VoxelWorldTests, GreedyMeshingTerrainMatchesNaiveAreaAndNormals)
{
    const VoxelChunk chunk = GenerateTerrainChunk({0, 0, 0}, 4242u);
    const VoxelMesh naive = MeshChunkNaive(chunk);
    const VoxelMesh greedy = MeshChunkGreedy(chunk);
    const MeshComparisonStats stats = CompareChunkMeshing(chunk);

    EXPECT_GT(naive.CountQuads(), 0u);
    EXPECT_LT(greedy.CountQuads(), naive.CountQuads());
    EXPECT_GT(stats.ReductionPercent, 25.0f);
    EXPECT_NEAR(greedy.ComputeSurfaceArea(), naive.ComputeSurfaceArea(), 1e-2f);
    EXPECT_TRUE(naive.VerifyOutwardNormals());
    EXPECT_TRUE(greedy.VerifyOutwardNormals());
}

TEST(VoxelWorldTests, GreedyMeshingRespectsMaterialAndAoBoundaries)
{
    VoxelChunk chunk({0, 0, 0});
    // 2x2 alternating materials on a flat slab must not merge across material IDs.
    chunk.Set(0, 0, 0, kMaterialStone);
    chunk.Set(1, 0, 0, kMaterialSoil);
    chunk.Set(0, 0, 1, kMaterialSoil);
    chunk.Set(1, 0, 1, kMaterialStone);

    const VoxelMesh naive = MeshChunkNaive(chunk);
    const VoxelMesh greedy = MeshChunkGreedy(chunk);
    EXPECT_EQ(greedy.CountQuads(), naive.CountQuads());

    // Uniform slab with one raised neighbor creates distinct AO corner masks on top.
    VoxelChunk aoChunk({0, 0, 0});
    for (int z = 2; z <= 6; ++z)
    {
        for (int x = 2; x <= 6; ++x)
            aoChunk.Set(x, 2, z, kMaterialStone);
    }
    aoChunk.Set(4, 3, 4, kMaterialStone);

    const VoxelMesh aoGreedy = MeshChunkGreedy(aoChunk);
    EXPECT_TRUE(aoGreedy.VerifyOutwardNormals());
    EXPECT_NEAR(aoGreedy.ComputeSurfaceArea(), MeshChunkNaive(aoChunk).ComputeSurfaceArea(), 1e-3f);
    EXPECT_LT(aoGreedy.CountQuads(), MeshChunkNaive(aoChunk).CountQuads());
}

TEST(VoxelWorldTests, DeterministicChunkGenerationAndDifferentSeeds)
{
    const VoxelChunk a = GenerateTerrainChunk({3, 0, -2}, 1337u);
    const VoxelChunk b = GenerateTerrainChunk({3, 0, -2}, 1337u);
    const VoxelChunk c = GenerateTerrainChunk({3, 0, -2}, 9001u);

    EXPECT_EQ(a.Data(), b.Data());
    EXPECT_NE(a.Data(), c.Data());
    EXPECT_GT(a.CountSolid(), 0u);
}

TEST(VoxelWorldTests, ChunkStreamerBudgetHysteresisAndLruEviction)
{
    ChunkStreamingConfig config;
    config.LoadRadius = 1;
    config.UnloadHysteresis = 1;
    config.MaxChunksPerFrame = 3;
    config.MaxCachedChunks = 20;
    config.Seed = 777u;

    ChunkStreamer streamer(config);
    streamer.Update(Mathematics::Vector3(8.0f, 8.0f, 8.0f));
    EXPECT_EQ(streamer.BuiltLastFrame(), 3u);
    EXPECT_EQ(streamer.LoadedCount(), 3u);
    EXPECT_EQ(streamer.PendingCount(), 6u);

    // Finish loading the 3x3 ring around (0, 0, 0).
    for (int i = 0; i < 4; ++i)
        streamer.Update(Mathematics::Vector3(8.0f, 8.0f, 8.0f));
    EXPECT_EQ(streamer.LoadedCount(), 9u);
    EXPECT_EQ(streamer.PendingCount(), 0u);
    EXPECT_NE(streamer.GetChunk({-1, 0, -1}), nullptr);

    // Move 1 chunk in +X: (-1, 0, 0) is distance 2 == LoadRadius + UnloadHysteresis, so it stays loaded!
    streamer.Update(Mathematics::Vector3(24.0f, 8.0f, 8.0f));
    EXPECT_NE(streamer.GetChunk({-1, 0, 0}), nullptr);
    EXPECT_EQ(streamer.UnloadedLastFrame(), 0u);

    // Move far away: old chunks exceed hysteresis and unload cleanly.
    streamer.Update(Mathematics::Vector3(160.0f, 8.0f, 160.0f));
    EXPECT_EQ(streamer.GetChunk({-1, 0, 0}), nullptr);
    EXPECT_GT(streamer.UnloadedLastFrame(), 0u);
}

TEST(VoxelWorldTests, SparseVoxelTreeMatchesDenseOccupancyAndMaterials)
{
    VoxelChunk empty({0, 0, 0});
    SparseVoxelTree emptyTree;
    emptyTree.BuildFromChunk(empty);
    EXPECT_TRUE(emptyTree.IsEmpty());
    EXPECT_EQ(emptyTree.CountNodes(), 0u);

    const VoxelChunk chunk = GenerateTerrainChunk({1, 0, -1}, 2026u);
    SparseVoxelTree tree;
    tree.BuildFromChunk(chunk);

    EXPECT_FALSE(tree.IsEmpty());
    EXPECT_EQ(tree.GetDepth(), 2u);
    EXPECT_EQ(tree.GetGridExtent(), 16u);
    EXPECT_EQ(tree.CountSolidVoxels(), chunk.CountSolid());

    for (int z = 0; z < kChunkSize; ++z)
    {
        for (int y = 0; y < kChunkSize; ++y)
        {
            for (int x = 0; x < kChunkSize; ++x)
            {
                EXPECT_EQ(tree.GetMaterial(x, y, z), chunk.Get(x, y, z));
            }
        }
    }
}

TEST(VoxelWorldTests, SparseVoxelTreeRaymarchMatchesBruteForceDda)
{
    const VoxelChunk chunk = GenerateTerrainChunk({0, 0, 0}, 5150u);
    SparseVoxelTree tree;
    tree.BuildFromChunk(chunk);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(tree.Raycast({8.0f, 20.0f, 8.0f}, {0.0f, 0.0f, 0.0f}).Hit);
    EXPECT_FALSE(tree.Raycast({8.0f, 20.0f, 8.0f}, {nan, -1.0f, 0.0f}).Hit);

    struct TestRay
    {
        Mathematics::Vector3 Origin;
        Mathematics::Vector3 Dir;
    };

    const TestRay rays[] = {
        {{8.5f, 24.0f, 8.5f}, {0.0f, -1.0f, 0.0f}},
        {{-6.0f, 3.5f, 7.5f}, {1.0f, 0.0f, 0.0f}},
        {{24.0f, 4.5f, 6.5f}, {-1.0f, 0.0f, 0.0f}},
        {{6.5f, 3.5f, -5.0f}, {0.0f, 0.0f, 1.0f}},
        {{5.5f, 3.5f, 24.0f}, {0.0f, 0.0f, -1.0f}},
        {{-3.0f, 20.0f, -2.0f}, {0.5f, -0.8f, 0.45f}},
        {{19.0f, 18.0f, 18.5f}, {-0.6f, -0.7f, -0.5f}},
        {{8.5f, 14.5f, 8.5f}, {0.2f, -1.0f, -0.15f}},
        {{30.0f, 30.0f, 30.0f}, {1.0f, 1.0f, 1.0f}},
    };

    for (const TestRay& ray : rays)
    {
        const SvtRayHit svt = tree.Raycast(ray.Origin, ray.Dir, 128.0f);
        const SvtRayHit ref = RaycastBruteForceDda(chunk, ray.Origin, ray.Dir, 128.0f);
        EXPECT_EQ(svt.Hit, ref.Hit);
        if (svt.Hit && ref.Hit)
        {
            EXPECT_EQ(svt.VoxelX, ref.VoxelX);
            EXPECT_EQ(svt.VoxelY, ref.VoxelY);
            EXPECT_EQ(svt.VoxelZ, ref.VoxelZ);
            EXPECT_EQ(svt.Material, ref.Material);
            EXPECT_NEAR(svt.Distance, ref.Distance, 1e-3f);
            EXPECT_NEAR(svt.Normal.x, ref.Normal.x, 1e-4f);
            EXPECT_NEAR(svt.Normal.y, ref.Normal.y, 1e-4f);
            EXPECT_NEAR(svt.Normal.z, ref.Normal.z, 1e-4f);
        }
    }

    const SvtRayBatchStats batch = CastDiagnosticRayBatch(tree, &chunk, 10);
    EXPECT_EQ(batch.TotalRays, 100u);
    EXPECT_EQ(batch.ExactMatches, batch.TotalRays);
    EXPECT_GT(batch.HitRatePercent, 50.0f);
}

TEST(VoxelWorldTests, FloodFillRgbLightPropagationAndOverlappingReseed)
{
    VoxelLightVolume inc(16, 16, 16);
    VoxelLightVolume ref(16, 16, 16);

    // Place two overlapping RGB emitters.
    inc.SetEmitter(4, 8, 8, {15, 6, 0});
    inc.SetEmitter(9, 8, 8, {10, 0, 14});
    EXPECT_EQ(inc.GetLight(4, 8, 8).Red, 15u);
    EXPECT_EQ(inc.GetLight(5, 8, 8).Red, 14u);
    EXPECT_EQ(inc.GetLight(9, 8, 8).Blue, 14u);
    EXPECT_EQ(inc.GetLight(8, 8, 8).Blue, 13u);

    // Remove the first emitter incrementally and compare bit-for-bit against a full recompute.
    inc.RemoveEmitter(4, 8, 8);
    ref.SetEmitter(9, 8, 8, {10, 0, 14});
    ref.RecomputeAll();

    for (int z = 0; z < 16; ++z)
    {
        for (int y = 0; y < 16; ++y)
        {
            for (int x = 0; x < 16; ++x)
            {
                EXPECT_EQ(inc.GetLight(x, y, z).Red, ref.GetLight(x, y, z).Red);
                EXPECT_EQ(inc.GetLight(x, y, z).Green, ref.GetLight(x, y, z).Green);
                EXPECT_EQ(inc.GetLight(x, y, z).Blue, ref.GetLight(x, y, z).Blue);
            }
        }
    }
}

TEST(VoxelWorldTests, FloodFillSkyLightOcclusionAndRemovalMatchesRecompute)
{
    VoxelLightVolume inc(12, 12, 12);
    inc.RecomputeAll();

    // Build an opaque overhang at y = 8 covering x in [3..8], z in [3..8].
    for (int z = 3; z <= 8; ++z)
    {
        for (int x = 3; x <= 8; ++x)
            inc.SetOpaque(x, 8, z, true);
    }

    VoxelLightVolume ref = inc;
    ref.RecomputeAll();
    for (int z = 0; z < 12; ++z)
    {
        for (int y = 0; y < 12; ++y)
        {
            for (int x = 0; x < 12; ++x)
                EXPECT_EQ(inc.GetLight(x, y, z).Sky, ref.GetLight(x, y, z).Sky);
        }
    }
    EXPECT_LT(inc.GetLight(5, 7, 5).Sky, kMaxLightLevel);

    // Punch a skylight shaft at (5, 8, 5) and verify exact match with full recompute.
    inc.SetOpaque(5, 8, 5, false);
    ref = inc;
    ref.RecomputeAll();
    EXPECT_EQ(inc.GetLight(5, 7, 5).Sky, kMaxLightLevel);
    for (int z = 0; z < 12; ++z)
    {
        for (int y = 0; y < 12; ++y)
        {
            for (int x = 0; x < 12; ++x)
                EXPECT_EQ(inc.GetLight(x, y, z).Sky, ref.GetLight(x, y, z).Sky);
        }
    }
}

TEST(VoxelWorldTests, FloodFillTrilinearSamplingIsSmoothAndSafe)
{
    VoxelLightVolume vol(12, 12, 12);
    vol.SetEmitter(6, 6, 6, {15, 0, 0});

    const LightSampleFloat center = vol.SampleTrilinear({6.5f, 6.5f, 6.5f});
    const LightSampleFloat mid = vol.SampleTrilinear({7.0f, 6.5f, 6.5f});
    const LightSampleFloat next = vol.SampleTrilinear({7.5f, 6.5f, 6.5f});

    EXPECT_NEAR(center.Red, 1.0f, 1e-4f);
    EXPECT_GT(center.Red, mid.Red);
    EXPECT_GT(mid.Red, next.Red);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const LightSampleFloat bad = vol.SampleTrilinear({nan, -100.0f, 999.0f});
    EXPECT_TRUE(std::isfinite(bad.Red));
    EXPECT_TRUE(std::isfinite(bad.Sky));
}

TEST(VoxelWorldTests, ColumnIntervalPrimitiveVoxelizationMergesAndMatchesPrimitives)
{
    const std::vector<VoxelPrimitive> primitives = {
        VoxelPrimitive::MakeSphere({8.0f, 8.0f, 8.0f}, 4.0f, kMaterialStone),
        VoxelPrimitive::MakeBox({8.0f, 4.0f, 8.0f}, {3.0f, 2.0f, 3.0f}, kMaterialStone),
        VoxelPrimitive::MakeCapsule({4.0f, 6.0f, 8.0f}, {12.0f, 10.0f, 8.0f}, 1.5f, kMaterialTurf)
    };

    const ColumnIntervalMap map = BuildColumnIntervals(primitives, 0, 15, 0, 15);
    EXPECT_GT(map.CountColumns(), 20u);
    EXPECT_GE(map.CountIntervals(), map.CountColumns());

    const VoxelChunk chunk = VoxelizePrimitivesToChunk(primitives, {0, 0, 0});
    EXPECT_EQ(chunk.Get(8, 11, 8), kMaterialStone);
    EXPECT_EQ(chunk.Get(8, 3, 8), kMaterialStone);
    EXPECT_EQ(chunk.Get(12, 10, 8), kMaterialTurf);
    EXPECT_EQ(chunk.Get(0, 0, 0), kMaterialAir);
    EXPECT_GT(chunk.CountSolid(), 200u);
}

TEST(VoxelWorldTests, QefDualContouringSphereAndBoxWatertightManifold)
{
    const std::vector<VoxelPrimitive> spherePrim = {
        VoxelPrimitive::MakeSphere({7.5f, 7.5f, 7.5f}, 4.2f, kMaterialStone)
    };
    const SdfGrid sphereSdf = BuildSdfFromPrimitives(spherePrim, 16, 16, 16, {0.0f, 0.0f, 0.0f}, 1.0f);

    const RemeshMesh qefSphere = RemeshSdf(sphereSdf, true, 0.05f);
    const RemeshMesh netSphere = RemeshSdf(sphereSdf, false, 0.05f);

    const ManifoldReport qefReport = VerifyWatertightManifold(qefSphere);
    const ManifoldReport netReport = VerifyWatertightManifold(netSphere);

    EXPECT_TRUE(qefReport.IsWatertight);
    EXPECT_EQ(qefReport.BoundaryEdges, 0u);
    EXPECT_EQ(qefReport.NonManifoldEdges, 0u);
    EXPECT_TRUE(netReport.IsWatertight);

    // Every QEF vertex on the sphere should sit tightly near radius 4.2.
    float maxRadiusError = 0.0f;
    for (const Mathematics::Vector3& v : qefSphere.Vertices)
    {
        const float r = (v - Mathematics::Vector3(7.5f, 7.5f, 7.5f)).Length();
        maxRadiusError = std::max(maxRadiusError, std::abs(r - 4.2f));
    }
    EXPECT_LT(maxRadiusError, 0.35f);

    // Sharp box SDF should also produce a closed watertight manifold.
    const std::vector<VoxelPrimitive> boxPrim = {
        VoxelPrimitive::MakeBox({7.5f, 7.5f, 7.5f}, {3.6f, 3.6f, 3.6f}, kMaterialStone)
    };
    const SdfGrid boxSdf = BuildSdfFromPrimitives(boxPrim, 16, 16, 16, {0.0f, 0.0f, 0.0f}, 1.0f);
    const RemeshMesh qefBox = RemeshSdf(boxSdf, true, 0.02f);
    const ManifoldReport boxReport = VerifyWatertightManifold(qefBox);
    EXPECT_TRUE(boxReport.IsWatertight);
    EXPECT_GT(qefBox.ComputeSurfaceArea(), 100.0f);
}

TEST(VoxelWorldTests, SparseVolume8LosslessRoundTripAndBounds)
{
    SparseVolume8 volume(-1.0f);
    volume.SetVoxel(0, 0, 0, 3.25f);
    volume.SetVoxel(5, 7, 2, -0.75f);
    volume.SetVoxel(-5, -10, -3, 12.5f);
    volume.SetVoxel(40, 12, 33, -4.0f);

    EXPECT_EQ(volume.CountActiveVoxels(), 4u);
    EXPECT_EQ(volume.CountLeafBlocks(), 3u);
    EXPECT_EQ(volume.CountInternalNodes(), 3u);

    const SparseVolumeBounds bounds = volume.ComputeActiveBounds();
    EXPECT_TRUE(bounds.Valid);
    EXPECT_EQ(bounds.MinX, -5);
    EXPECT_EQ(bounds.MinY, -10);
    EXPECT_EQ(bounds.MinZ, -3);
    EXPECT_EQ(bounds.MaxX, 40);
    EXPECT_EQ(bounds.MaxY, 12);
    EXPECT_EQ(bounds.MaxZ, 33);

    std::vector<std::uint8_t> bytes;
    ASSERT_TRUE(volume.WriteToBytes(bytes));
    EXPECT_EQ(bytes.size(), volume.SerializedByteSize());

    SparseVolume8 restored;
    ASSERT_TRUE(restored.ReadFromBytes(bytes));
    EXPECT_EQ(restored.CountActiveVoxels(), volume.CountActiveVoxels());
    EXPECT_EQ(restored.CountLeafBlocks(), volume.CountLeafBlocks());
    EXPECT_FLOAT_EQ(restored.GetBackgroundValue(), -1.0f);
    EXPECT_FLOAT_EQ(restored.GetVoxel(0, 0, 0), 3.25f);
    EXPECT_FLOAT_EQ(restored.GetVoxel(5, 7, 2), -0.75f);
    EXPECT_FLOAT_EQ(restored.GetVoxel(-5, -10, -3), 12.5f);
    EXPECT_FLOAT_EQ(restored.GetVoxel(40, 12, 33), -4.0f);
    EXPECT_FLOAT_EQ(restored.GetVoxel(100, 100, 100), -1.0f);
    EXPECT_FALSE(restored.IsActive(100, 100, 100));

    // Reject corrupted magic cleanly.
    bytes[0] ^= 0xFF;
    EXPECT_FALSE(restored.ReadFromBytes(bytes));
}

TEST(VoxelWorldTests, SpawnVoxelWorldGreedyWritesAssetsAndRespectsOverrides)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("voxel_world_greedy"));
    ECS::World world;

    VoxelWorldSettings settings;
    settings.BiomeSeed = 4242;
    settings.LoadRadius = 1;
    settings.ActiveRemeshMode = RemeshMode::GreedyVoxel;
    settings.EnableLighting = true;

    VoxelSceneOverrides overrides;
    overrides.VoxelScale = 1.5f;
    overrides.ScatterPropCount = 6;
    overrides.ExportSparseVolume = true;
    const GUID turfOverride = GUID::Derive(GUID::Null(), "test:custom-turf-mat");
    const GUID propOverride = GUID::Derive(GUID::Null(), "test:custom-prop-model");
    overrides.TurfMaterialAsset = turfOverride;
    overrides.SurfacePropAsset = propOverride;

    std::vector<std::filesystem::path> registered;
    const VoxelSceneSpawnReport report = SpawnVoxelWorldInWorld(
        world, settings, overrides, temp.Path(),
        [&](const std::vector<std::filesystem::path>& files) {
            registered.insert(registered.end(), files.begin(), files.end());
        },
        nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_EQ(report.ChunksSpawned, 9);
    EXPECT_GT(report.TrianglesGenerated, 0u);
    EXPECT_GE(report.ReplacedMaterials, 1);
    EXPECT_GT(report.PropsSpawned, 0);
    EXPECT_FALSE(report.SparseVolumePath.empty());
    EXPECT_TRUE(std::filesystem::exists(report.SparseVolumePath));
    EXPECT_FALSE(registered.empty());

    bool sawTurfOverride = false;
    int propCount = 0;
    world.Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&](ECS::EntityHandle, const Components::MeshRenderer& mr) {
            if (mr.materialAssetGuid.ToGuid() == turfOverride)
                sawTurfOverride = true;
            if (mr.modelAssetGuid.ToGuid() == propOverride)
                ++propCount;
        });
    EXPECT_TRUE(sawTurfOverride);
    EXPECT_EQ(propCount, report.PropsSpawned);
}

TEST(VoxelWorldTests, SpawnVoxelWorldQefRemeshWritesWatertightObjAndSpawnsEntity)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("voxel_world_remesh"));
    ECS::World world;

    VoxelWorldSettings settings;
    settings.BiomeSeed = 1337;
    settings.LoadRadius = 1;
    settings.ActiveRemeshMode = RemeshMode::DualContouringQef;
    settings.EnableLighting = false;

    VoxelSceneOverrides overrides;
    overrides.ExportSparseVolume = false;

    const VoxelSceneSpawnReport report = SpawnVoxelWorldInWorld(
        world, settings, overrides, temp.Path(), {}, nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_GT(report.TrianglesGenerated, 0u);
    EXPECT_EQ(report.LightsSpawned, 0);
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "voxel_remesh.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "voxel_turf.mat"));
}

TEST(VoxelWorldTests, VoxelWorldVolumeSchemaRoundTrip)
{
    RegisterVoxelWorldSceneSchemas();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("VoxelWorldVolume");
    ASSERT_NE(schema, nullptr);
    EXPECT_EQ(schema->GetComponentName(), "VoxelWorldVolume");
    EXPECT_EQ(schema->GetOwnedComponentType(), ECS::GetComponentTypeId<Components::VoxelWorldVolume>());

    ECS::World world;
    const ECS::EntityHandle src = world.CreateEntity();

    Components::VoxelWorldVolume authored{};
    authored.Seed = 9001;
    authored.Width = 48;
    authored.Height = 32;
    authored.Depth = 20;
    authored.VoxelScale = 1.25f;
    authored.SurfaceThreshold = 0.62f;
    authored.TerrainPreset = Components::VoxelTerrainPreset::Islands;
    authored.GreedyMeshing = false;
    authored.GenerateCollider = true;
    world.AddComponentImmediate(src, authored);

    EXPECT_TRUE(schema->IsPresent(world, src));

    std::vector<std::string> lines;
    schema->Serialize(world, src, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_EQ(lines.size(), 9u);

    const ECS::EntityHandle dst = world.CreateEntity();
    std::string error;
    ASSERT_TRUE(schema->AddDefault(world, dst, &error)) << error;
    EXPECT_TRUE(schema->IsPresent(world, dst));

    for (const std::string& line : lines)
    {
        const std::size_t dotPos = line.find('.');
        const std::size_t eqPos = line.find(" = ");
        ASSERT_NE(dotPos, std::string::npos) << line;
        ASSERT_NE(eqPos, std::string::npos) << line;
        const std::string_view prop(line.data() + dotPos + 1u, eqPos - (dotPos + 1u));
        const std::string_view val(line.data() + eqPos + 3u, line.size() - (eqPos + 3u));
        EXPECT_TRUE(schema->ApplyProperty(world, dst, Scene::SceneReadContext{}, prop, val, &error))
            << prop << " = " << val << " -> " << error;
    }

    const auto* restored = world.GetComponent<Components::VoxelWorldVolume>(dst);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(*restored, authored);

    // Out-of-range dimensions clamp safely on load.
    EXPECT_TRUE(schema->ApplyProperty(world, dst, Scene::SceneReadContext{}, "width", "999", &error));
    EXPECT_TRUE(schema->ApplyProperty(world, dst, Scene::SceneReadContext{}, "height", "2", &error));
    EXPECT_TRUE(schema->ApplyProperty(world, dst, Scene::SceneReadContext{}, "terrainPreset", "caves", &error));
    restored = world.GetComponent<Components::VoxelWorldVolume>(dst);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->Width, 64);
    EXPECT_EQ(restored->Height, 16);
    EXPECT_EQ(restored->TerrainPreset, Components::VoxelTerrainPreset::Caves);

    EXPECT_TRUE(schema->Remove(world, dst));
    EXPECT_FALSE(schema->IsPresent(world, dst));
}

TEST(VoxelWorldTests, VoxelWorldMeshBuilderGreedyProducesValidMesh)
{
    Components::VoxelWorldVolume volume{};
    volume.Seed = 1337;
    volume.Width = 32;
    volume.Height = 24;
    volume.Depth = 32;
    volume.VoxelScale = 0.5f;
    volume.SurfaceThreshold = 0.45f;
    volume.TerrainPreset = Components::VoxelTerrainPreset::Hills;
    volume.GreedyMeshing = true;

    const VoxelWorldMeshOutput greedy = BuildVoxelWorldMesh(volume);
    ASSERT_NE(greedy.CpuMesh, nullptr);
    EXPECT_NE(greedy.Revision, 0u);
    EXPECT_GT(greedy.CpuMesh->Vertices.size(), 0u);
    EXPECT_GT(greedy.CpuMesh->Indices.size(), 0u);
    EXPECT_EQ(greedy.CpuMesh->Indices.size() % 3u, 0u);
    EXPECT_EQ(greedy.CpuMesh->Color0.size(), greedy.CpuMesh->Vertices.size() * 4u);
    EXPECT_LT(greedy.CpuMesh->MinBounds[0], greedy.CpuMesh->MaxBounds[0]);
    EXPECT_LT(greedy.CpuMesh->MinBounds[1], greedy.CpuMesh->MaxBounds[1]);
    EXPECT_LT(greedy.CpuMesh->MinBounds[2], greedy.CpuMesh->MaxBounds[2]);

    for (const Vertex& v : greedy.CpuMesh->Vertices)
    {
        const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] +
                                     v.Normal[1] * v.Normal[1] +
                                     v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-4f);
        EXPECT_TRUE(std::isfinite(v.TexCoords[0]));
        EXPECT_TRUE(std::isfinite(v.TexCoords[1]));
    }

    for (std::size_t i = 0; i + 2 < greedy.CpuMesh->Indices.size(); i += 3)
    {
        const std::uint32_t i0 = greedy.CpuMesh->Indices[i + 0];
        const std::uint32_t i1 = greedy.CpuMesh->Indices[i + 1];
        const std::uint32_t i2 = greedy.CpuMesh->Indices[i + 2];
        ASSERT_LT(i0, greedy.CpuMesh->Vertices.size());
        ASSERT_LT(i1, greedy.CpuMesh->Vertices.size());
        ASSERT_LT(i2, greedy.CpuMesh->Vertices.size());

        const Vertex& a = greedy.CpuMesh->Vertices[i0];
        const Vertex& b = greedy.CpuMesh->Vertices[i1];
        const Vertex& c = greedy.CpuMesh->Vertices[i2];
        const Mathematics::Vector3 e1(b.Position[0] - a.Position[0],
                                      b.Position[1] - a.Position[1],
                                      b.Position[2] - a.Position[2]);
        const Mathematics::Vector3 e2(c.Position[0] - a.Position[0],
                                      c.Position[1] - a.Position[1],
                                      c.Position[2] - a.Position[2]);
        const Mathematics::Vector3 n(a.Normal[0], a.Normal[1], a.Normal[2]);
        EXPECT_GT(Mathematics::Vector3::Dot(Mathematics::Vector3::Cross(e1, e2), n), 0.0f);
    }

    volume.GreedyMeshing = false;
    const VoxelWorldMeshOutput naive = BuildVoxelWorldMesh(volume);
    ASSERT_NE(naive.CpuMesh, nullptr);
    EXPECT_LT(greedy.CpuMesh->Indices.size(), naive.CpuMesh->Indices.size());

    // Every terrain preset produces a non-empty mesh with a distinct revision.
    const Components::VoxelTerrainPreset presets[] = {
        Components::VoxelTerrainPreset::Hills,
        Components::VoxelTerrainPreset::Caves,
        Components::VoxelTerrainPreset::Terrace,
        Components::VoxelTerrainPreset::Islands,
    };
    std::vector<std::uint64_t> revisions;
    for (const Components::VoxelTerrainPreset preset : presets)
    {
        Components::VoxelWorldVolume p = volume;
        p.GreedyMeshing = true;
        p.TerrainPreset = preset;
        const VoxelWorldMeshOutput out = BuildVoxelWorldMesh(p);
        ASSERT_NE(out.CpuMesh, nullptr);
        EXPECT_GT(out.CpuMesh->Indices.size(), 0u);
        for (std::uint64_t prev : revisions)
            EXPECT_NE(out.Revision, prev);
        revisions.push_back(out.Revision);
    }
}

TEST(VoxelWorldTests, VoxelWorldExtractionSystemHeadlessAndResolveExternalMesh)
{
    Engine::Renderer::RegisterExternalCpuMeshProvider(
        kVoxelWorldProviderId,
        [](ECS::World& world,
           ECS::EntityHandle entity,
           Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
            return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                kVoxelWorldProviderId, world, entity, outInfo);
        });

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(2.0f, 0.0f, -3.0f));
    wt.Basis = Mathematics::Matrix3x3::Identity();
    world.AddComponentImmediate(entity, wt);

    Components::VoxelWorldVolume volume{};
    volume.Seed = 777;
    volume.Width = 16;
    volume.Height = 16;
    volume.Depth = 16;
    volume.VoxelScale = 0.5f;
    volume.TerrainPreset = Components::VoxelTerrainPreset::Hills;
    volume.GreedyMeshing = true;
    volume.GenerateCollider = false;
    world.AddComponentImmediate(entity, volume);

    VoxelWorldExtractionSystem system(nullptr);
    system.Update(world, 0.016f);

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    ASSERT_TRUE(Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kVoxelWorldProviderId, world, entity, info));
    ASSERT_NE(info.CpuMesh, nullptr);
    EXPECT_GT(info.CpuMesh->Indices.size(), 0u);
    EXPECT_EQ(info.GeometryRevision, ComputeVoxelWorldVolumeRevision(volume));
    EXPECT_FALSE(info.MeshGuid.IsNull());
    EXPECT_GT(info.LocalBoundingRadiusMeters, 0.05f);

    Engine::Renderer::ExternalProceduralMeshInfo externalInfo{};
    ASSERT_TRUE(Engine::Renderer::ResolveExternalCpuMesh(world, entity, externalInfo));
    EXPECT_EQ(externalInfo.GeometryRevision, info.GeometryRevision);

    // Updating the component triggers a rebuild and updates the cached revision.
    volume.TerrainPreset = Components::VoxelTerrainPreset::Terrace;
    volume.Seed = 2026;
    world.AddComponentImmediate(entity, volume);
    system.Update(world, 0.016f);

    Engine::Renderer::ExternalProceduralMeshInfo updatedInfo{};
    ASSERT_TRUE(Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kVoxelWorldProviderId, world, entity, updatedInfo));
    EXPECT_EQ(updatedInfo.GeometryRevision, ComputeVoxelWorldVolumeRevision(volume));
    EXPECT_NE(updatedInfo.GeometryRevision, info.GeometryRevision);

    // Removing the component prunes the cached CPU mesh entry on the next update.
    world.RemoveComponentImmediate<Components::VoxelWorldVolume>(entity);
    system.Update(world, 0.016f);
    EXPECT_FALSE(Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kVoxelWorldProviderId, world, entity, updatedInfo));

    Engine::Renderer::UnregisterExternalCpuMeshProvider(kVoxelWorldProviderId);
    ReleaseAllVoxelWorldColliders();
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(kVoxelWorldProviderId, nullptr);
}

} // namespace
} // namespace GameEngine::VoxelWorld
