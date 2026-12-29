#include "ProcgenWorldComponent.h"
#include "ProcgenWorldExtractionSystem.h"
#include "ProcgenWorldMeshBuilder.h"
#include "ProcgenWorldSceneSchema.h"
#include "ProcgenWorlds.h"
#include "ProcgenWorldsSceneBuilder.h"

#include "Assets/ModelAsset.h"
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

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

namespace GameEngine::ProcgenWorlds
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

std::vector<std::uint32_t> MakeSyntheticTerritoryGrid(std::uint32_t width, std::uint32_t height)
{
    std::vector<std::uint32_t> ids(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0u);
    for (std::uint32_t y = 3u; y + 3u < height; ++y)
    {
        for (std::uint32_t x = 3u; x + 3u < width; ++x)
        {
            const std::uint32_t idx = y * width + x;
            if (x < width / 2u && y < height / 2u)
                ids[idx] = 1u;
            else if (x >= width / 2u && y < height / 2u)
                ids[idx] = 2u;
            else if (x < width / 2u && y >= height / 2u)
                ids[idx] = 3u;
            else
                ids[idx] = 4u;
        }
    }
    return ids;
}

TEST(ProcgenWorldsTests, WorldMapGenerationIsDeterministicAndHasValidBiomesAndOceanFraction)
{
    WorldMapParams params;
    params.Seed = 4242u;
    params.Width = 64u;
    params.Height = 40u;
    params.RegionCount = 12u;
    params.RiverCount = 6u;
    params.SeaLevel = 0.44f;

    const WorldMapData first = GenerateWorldMap(params);
    const WorldMapData second = GenerateWorldMap(params);

    ASSERT_TRUE(first.IsValid());
    ASSERT_TRUE(second.IsValid());
    EXPECT_EQ(first.Elevation, second.Elevation);
    EXPECT_EQ(first.Moisture, second.Moisture);
    EXPECT_EQ(first.Temperature, second.Temperature);
    EXPECT_EQ(first.Biomes, second.Biomes);
    EXPECT_EQ(first.RegionIds, second.RegionIds);
    EXPECT_EQ(first.Rivers.size(), second.Rivers.size());

    // Ocean fraction should lie in a realistic non-degenerate band.
    const float oceanFraction = first.GetOceanFraction();
    EXPECT_GT(oceanFraction, 0.15f);
    EXPECT_LT(oceanFraction, 0.90f);

    // Distinct seed produces distinct terrain.
    WorldMapParams otherParams = params;
    otherParams.Seed = 9001u;
    const WorldMapData other = GenerateWorldMap(otherParams);
    ASSERT_TRUE(other.IsValid());
    EXPECT_NE(first.Elevation, other.Elevation);

    // Elevation, moisture, and temperature stay finite and normalized in [0, 1].
    for (std::size_t i = 0; i < first.Elevation.size(); ++i)
    {
        EXPECT_TRUE(std::isfinite(first.Elevation[i]));
        EXPECT_GE(first.Elevation[i], 0.0f);
        EXPECT_LE(first.Elevation[i], 1.0f);
        EXPECT_GE(first.Moisture[i], 0.0f);
        EXPECT_LE(first.Moisture[i], 1.0f);
        EXPECT_GE(first.Temperature[i], 0.0f);
        EXPECT_LE(first.Temperature[i], 1.0f);
    }

    EXPECT_GE(first.CountDistinctBiomes(), 3u);
    EXPECT_EQ(first.Regions.size(), params.RegionCount);
}

TEST(ProcgenWorldsTests, WorldMapVoronoiAdjacencyAndRiversAreValid)
{
    WorldMapParams params;
    params.Seed = 777u;
    params.Width = 64u;
    params.Height = 40u;
    params.RegionCount = 10u;
    params.RiverCount = 5u;

    const WorldMapData map = GenerateWorldMap(params);
    ASSERT_TRUE(map.IsValid());
    ASSERT_EQ(map.Regions.size(), 10u);

    // Every Voronoi region has cells and symmetric neighbor links.
    for (const VoronoiRegion& region : map.Regions)
    {
        EXPECT_GT(region.CellCount, 0u);
        for (std::uint32_t neighborId : region.Neighbors)
        {
            ASSERT_GE(neighborId, 1u);
            ASSERT_LE(neighborId, map.Regions.size());
            const auto& backLinks = map.Regions[neighborId - 1u].Neighbors;
            EXPECT_NE(std::find(backLinks.begin(), backLinks.end(), region.Id), backLinks.end());
        }
    }

    // Rivers flow monotonically downhill or terminate at ocean.
    EXPECT_GT(map.Rivers.size(), 0u);
    for (const RiverPath& river : map.Rivers)
    {
        ASSERT_GE(river.Points.size(), 3u);
        float prevElevation = std::numeric_limits<float>::max();
        for (const Mathematics::Vector2& pt : river.Points)
        {
            const auto x = static_cast<std::uint32_t>(std::clamp(pt.x, 0.0f, static_cast<float>(map.Width - 1u)));
            const auto y = static_cast<std::uint32_t>(std::clamp(pt.y, 0.0f, static_cast<float>(map.Height - 1u)));
            const float elev = map.Elevation[map.CellIndex(x, y)];
            EXPECT_LE(elev, prevElevation + 1e-5f);
            prevElevation = elev;
        }
    }
}

TEST(ProcgenWorldsTests, ProceduralPlanetHasZeroSeamDistortionPolarCapsAndSolvedOceanFraction)
{
    PlanetParams params;
    params.Seed = 2027u;
    params.Subdivisions = 3;
    params.TargetOceanFraction = 0.65f;
    params.SolveSeaLevelForOceanFraction = true;
    params.PolarIceLatitude = 0.78f;

    const ProceduralPlanetData planet = GenerateProceduralPlanet(params);
    ASSERT_TRUE(planet.IsValid());

    // Icosphere level 3: 10 * 4^3 + 2 = 642 vertices, 20 * 4^3 = 1280 triangles.
    EXPECT_EQ(planet.Directions.size(), 642u);
    EXPECT_EQ(planet.Triangles.size(), 1280u);

    // Every vertex direction is unit-length.
    for (const Mathematics::Vector3& dir : planet.Directions)
        EXPECT_NEAR(dir.Length(), 1.0f, 1e-4f);

    // Seamless 3D noise across ±pi longitude seam and polar convergence.
    EXPECT_LT(planet.MaxSeamDelta, 1e-4f);
    EXPECT_LT(MeasurePlanetSeamMaxDelta(params, 24u), 1e-4f);

    // Sample explicitly on both sides of ±pi seam at equator and mid-latitudes.
    for (float lat : {-0.9f, -0.35f, 0.0f, 0.45f, 0.9f})
    {
        const float c = std::cos(lat);
        const float s = std::sin(lat);
        const PlanetSample a = SamplePlanetDirection(
            Mathematics::Vector3(c * std::cos(-kPi), s, c * std::sin(-kPi)), params, planet.ResolvedSeaLevel);
        const PlanetSample b = SamplePlanetDirection(
            Mathematics::Vector3(c * std::cos(kPi), s, c * std::sin(kPi)), params, planet.ResolvedSeaLevel);
        EXPECT_NEAR(a.Elevation, b.Elevation, 1e-5f);
        EXPECT_NEAR(a.Moisture, b.Moisture, 1e-5f);
        EXPECT_NEAR(a.Temperature, b.Temperature, 1e-5f);
    }

    // Solved ocean fraction closely matches target.
    EXPECT_NEAR(planet.OceanFraction, params.TargetOceanFraction, 0.02f);

    // Polar caps classify north and south poles cleanly.
    const PlanetSample northPole = SamplePlanetDirection(
        Mathematics::Vector3(0.0f, 1.0f, 0.0f), params, planet.ResolvedSeaLevel);
    const PlanetSample southPole = SamplePlanetDirection(
        Mathematics::Vector3(0.0f, -1.0f, 0.0f), params, planet.ResolvedSeaLevel);
    EXPECT_TRUE(northPole.IsPolarCap);
    EXPECT_EQ(northPole.Biome, PlanetBiome::IceCap);
    EXPECT_TRUE(southPole.IsPolarCap);
    EXPECT_EQ(southPole.Biome, PlanetBiome::IceCap);
    EXPECT_GT(planet.IceCapFraction, 0.05f);
    EXPECT_LT(planet.IceCapFraction, 0.60f);
}

TEST(ProcgenWorldsTests, JumpFloodBorderSdfMatchesBruteForceEuclideanDistance)
{
    constexpr std::uint32_t kWidth = 48u;
    constexpr std::uint32_t kHeight = 36u;
    const std::vector<std::uint32_t> territories = MakeSyntheticTerritoryGrid(kWidth, kHeight);

    BorderSdfParams params;
    params.MaxDistance = 24.0f;
    params.EightConnectedBoundary = false;
    params.IncludeRefinementPass = true;
    params.TreatZeroAsUnclaimed = true;

    const BorderSdfField jfa = ComputeBorderSdfJumpFlood(territories.data(), kWidth, kHeight, params);
    const BorderSdfField ref = ComputeBorderSdfBruteForce(territories.data(), kWidth, kHeight, params);

    ASSERT_TRUE(jfa.IsValid());
    ASSERT_TRUE(ref.IsValid());
    EXPECT_EQ(jfa.SeedCount, ref.SeedCount);
    EXPECT_GT(jfa.SeedCount, 0u);
    EXPECT_LE(jfa.FloodPasses, 8u); // O(log N) passes + optional refinement pass.

    float maxUnsignedErr = 0.0f;
    float maxSignedErr = 0.0f;
    for (std::size_t i = 0; i < jfa.UnsignedDistance.size(); ++i)
    {
        maxUnsignedErr = std::max(maxUnsignedErr, std::abs(jfa.UnsignedDistance[i] - ref.UnsignedDistance[i]));
        maxSignedErr = std::max(maxSignedErr, std::abs(jfa.SignedDistance[i] - ref.SignedDistance[i]));
    }
    EXPECT_NEAR(maxUnsignedErr, 0.0f, 1e-3f);
    EXPECT_NEAR(maxSignedErr, 0.0f, 1e-3f);

    // Unclaimed zero texels carry negative signed distance; interior owned texels carry positive signed distance.
    EXPECT_LT(jfa.SignedDistance[0], 0.0f);
    EXPECT_GT(jfa.SignedDistance[jfa.CellIndex(12u, 9u)], 1.0f);

    // Outline alpha fades monotonically from 1 on boundary to 0 far inside territory.
    const float borderAlpha = ComputeBorderOutlineAlpha(0.0f, 1.5f, 1.0f);
    const float midAlpha = ComputeBorderOutlineAlpha(2.0f, 1.5f, 1.0f);
    const float farAlpha = ComputeBorderOutlineAlpha(5.0f, 1.5f, 1.0f);
    EXPECT_NEAR(borderAlpha, 1.0f, 1e-5f);
    EXPECT_GT(midAlpha, 0.0f);
    EXPECT_LT(midAlpha, 1.0f);
    EXPECT_NEAR(farAlpha, 0.0f, 1e-5f);
}

TEST(ProcgenWorldsTests, MapLabelPlacementsStayInsideTerritoriesAndAvoidOverlaps)
{
    constexpr std::uint32_t kWidth = 56u;
    constexpr std::uint32_t kHeight = 40u;
    const std::vector<std::uint32_t> territories = MakeSyntheticTerritoryGrid(kWidth, kHeight);

    BorderSdfParams sdfParams;
    sdfParams.MaxDistance = 28.0f;
    sdfParams.TreatZeroAsUnclaimed = true;
    const BorderSdfField sdf = ComputeBorderSdfJumpFlood(territories.data(), kWidth, kHeight, sdfParams);
    ASSERT_TRUE(sdf.IsValid());

    LabelPlacementParams labelParams;
    labelParams.MinBorderMargin = 1.5f;
    labelParams.BaseFontScale = 1.0f;
    labelParams.MinFontScale = 0.45f;
    labelParams.MaxCurvature = 0.22f;
    labelParams.AllowCurvedBaselines = true;
    labelParams.AvoidOverlaps = true;

    const MapLabelLayoutResult layout = ComputeMapLabelPlacements(
        territories.data(), kWidth, kHeight, sdf, labelParams);

    ASSERT_EQ(layout.Placements.size(), 4u);
    EXPECT_EQ(layout.ValidCount, 4u);
    EXPECT_EQ(layout.OverlapCount, 0u);

    for (const MapLabelPlacement& placement : layout.Placements)
    {
        EXPECT_TRUE(placement.Valid);
        EXPECT_FALSE(placement.OverlapsOther);
        EXPECT_GT(placement.PoleRadius, 3.0f);
        EXPECT_GE(placement.FontScaleFit, labelParams.MinFontScale);
        EXPECT_LE(placement.FontScaleFit, 1.0f);
        EXPECT_GE(placement.MinBorderClearance, 1.0f);

        // Every sampled point along the fitted spline baseline lies inside its own territory.
        const std::vector<Mathematics::Vector2> samples = SampleLabelBaseline(placement, 11u);
        for (const Mathematics::Vector2& p : samples)
        {
            const auto ix = static_cast<std::int32_t>(std::floor(p.x + 0.5f));
            const auto iy = static_cast<std::int32_t>(std::floor(p.y + 0.5f));
            ASSERT_GE(ix, 0);
            ASSERT_GE(iy, 0);
            ASSERT_LT(ix, static_cast<std::int32_t>(kWidth));
            ASSERT_LT(iy, static_cast<std::int32_t>(kHeight));
            EXPECT_EQ(territories[static_cast<std::uint32_t>(iy) * kWidth + static_cast<std::uint32_t>(ix)],
                      placement.TerritoryId);
        }
    }
}

TEST(ProcgenWorldsTests, MapLabelCurvedBaselineAndRealWorldMapIntegrationStayContained)
{
    // Build a curved L-shaped territory alongside a compact adjacent territory.
    constexpr std::uint32_t kWidth = 48u;
    constexpr std::uint32_t kHeight = 36u;
    std::vector<std::uint32_t> grid(kWidth * kHeight, 0u);
    for (std::uint32_t y = 4u; y < 30u; ++y)
    {
        for (std::uint32_t x = 4u; x < 18u; ++x)
            grid[y * kWidth + x] = 1u;
    }
    for (std::uint32_t y = 18u; y < 30u; ++y)
    {
        for (std::uint32_t x = 18u; x < 42u; ++x)
            grid[y * kWidth + x] = 1u;
    }
    for (std::uint32_t y = 6u; y < 16u; ++y)
    {
        for (std::uint32_t x = 22u; x < 40u; ++x)
            grid[y * kWidth + x] = 2u;
    }

    const BorderSdfField sdf = ComputeBorderSdfJumpFlood(grid.data(), kWidth, kHeight, {});
    const MapLabelLayoutResult layout = ComputeMapLabelPlacements(grid.data(), kWidth, kHeight, sdf, {});
    ASSERT_EQ(layout.ValidCount, 2u);
    EXPECT_EQ(layout.OverlapCount, 0u);

    // End-to-end preview summary helper produces consistent finite metrics.
    ProcgenWorldsSettings settings;
    settings.Sanitize();
    const ProcgenSummaryMetrics summary = EvaluatePreviewMetrics(settings);
    EXPECT_GT(summary.PlanetVertexCount, 0u);
    EXPECT_GT(summary.PlanetTriangleCount, 0u);
    EXPECT_LT(summary.PlanetSeamDelta, 1e-4f);
    EXPECT_GT(summary.BorderSeedCount, 0u);
    EXPECT_LT(summary.BorderMaxErrorVsBruteForce, 0.5f);
    EXPECT_GT(summary.LabelValidCount, 0u);
}

TEST(ProcgenWorldsTests, SanitizeHandlesNaNAndInfParametersSafely)
{
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();

    ProcgenWorldsSettings settings;
    settings.WorldMap.Width = 0u;
    settings.WorldMap.Height = 10000u;
    settings.WorldMap.SeaLevel = nanVal;
    settings.WorldMap.RadialFalloff = infVal;
    settings.Planet.Subdivisions = 99;
    settings.Planet.TargetOceanFraction = nanVal;
    settings.BorderSdf.OutlineWidth = -infVal;
    settings.BorderSdf.MaxDistance = nanVal;
    settings.Labels.MinBorderMargin = infVal;
    settings.Labels.MaxCurvature = nanVal;
    settings.Sanitize();

    EXPECT_GE(settings.WorldMap.Width, 8u);
    EXPECT_LE(settings.WorldMap.Height, 256u);
    EXPECT_TRUE(std::isfinite(settings.WorldMap.SeaLevel));
    EXPECT_TRUE(std::isfinite(settings.WorldMap.RadialFalloff));
    EXPECT_LE(settings.Planet.Subdivisions, 5);
    EXPECT_TRUE(std::isfinite(settings.Planet.TargetOceanFraction));
    EXPECT_TRUE(std::isfinite(settings.BorderSdf.OutlineWidth));
    EXPECT_TRUE(std::isfinite(settings.BorderSdf.MaxDistance));
    EXPECT_TRUE(std::isfinite(settings.Labels.MinBorderMargin));
    EXPECT_TRUE(std::isfinite(settings.Labels.MaxCurvature));
}

TEST(ProcgenWorldsTests, SpawnWorldMapInWorldCreatesTerrainOceanAndLandmarks)
{
    const TestUtils::ScopedTempDir temp(
        TestUtils::MakeUniqueTempDirectory("procgen-worlds-terrain"));
    ECS::World world;
    ProcgenWorldsSettings settings;
    settings.WorldMap.Seed = 1337u;
    settings.WorldMap.Width = 32u;
    settings.WorldMap.Height = 20u;
    WorldSceneOverrides overrides;
    overrides.BiomePropAsset = GUID::Generate();
    overrides.PropScatterCount = 8;

    std::size_t registeredCount = 0;
    const WorldSceneSpawnReport report = SpawnWorldMapInWorld(
        world, settings, overrides, temp.Path(),
        [&](const std::vector<std::filesystem::path>& files) { registeredCount += files.size(); },
        nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_EQ(report.Kind, WorldSpawnKind::WorldMapTerrain);
    EXPECT_EQ(report.VertexCount, 32 * 20);
    EXPECT_GT(report.TriangleCount, 0);
    EXPECT_GT(report.LandmarksSpawned, 0);
    EXPECT_GT(report.PropsSpawned, 0);
    EXPECT_GT(registeredCount, 0u);
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "world_1337_terrain.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "world_1337_biomes.tga"));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "world_1337_terrain.material"));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "world_ocean.material"));
}

TEST(ProcgenWorldsTests, SpawnPlanetInWorldCreatesPlanetAndAppliesOverrides)
{
    const TestUtils::ScopedTempDir temp(
        TestUtils::MakeUniqueTempDirectory("procgen-worlds-planet"));
    ECS::World world;
    ProcgenWorldsSettings settings;
    settings.Planet.Seed = 2027u;
    settings.Planet.Subdivisions = 2;

    const GUID landmarkGuid = GUID::Generate();
    const GUID landMatGuid = GUID::Generate();
    const GUID waterMatGuid = GUID::Generate();
    WorldSceneOverrides overrides;
    overrides.LandmarkAsset = landmarkGuid;
    overrides.LandMaterialAsset = landMatGuid;
    overrides.WaterMaterialAsset = waterMatGuid;

    const WorldSceneSpawnReport report = SpawnPlanetInWorld(
        world, settings, overrides, temp.Path(), nullptr, nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_EQ(report.Kind, WorldSpawnKind::SphericalPlanet);
    EXPECT_GT(report.VertexCount, 0);
    EXPECT_GT(report.TriangleCount, 0);
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "planet_2027.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "planet_2027_biomes.tga"));

    bool sawLandMat = false;
    bool sawWaterMat = false;
    int landmarkMatches = 0;
    world.Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&](ECS::EntityHandle, const Components::MeshRenderer& mr) {
            if (mr.materialAssetGuid.ToGuid() == landMatGuid) sawLandMat = true;
            if (mr.materialAssetGuid.ToGuid() == waterMatGuid) sawWaterMat = true;
            if (mr.modelAssetGuid.ToGuid() == landmarkGuid) ++landmarkMatches;
        });
    EXPECT_TRUE(sawLandMat);
    EXPECT_TRUE(sawWaterMat);
    EXPECT_EQ(landmarkMatches, report.LandmarksSpawned);
}

TEST(ProcgenWorldSpawnerTests, SchemaRoundTripPreservesFields)
{
    RegisterProcgenWorldSceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("ProcgenWorld");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle src = world.CreateEntity();
    Components::ProcgenWorld original{};
    original.Mode = static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet);
    original.SolveSeaLevelForOceanFraction = false;
    original.CastsShadows = false;
    original.Seed = 8888u;
    original.Width = 48u;
    original.Height = 32u;
    original.Octaves = 6;
    original.NoiseFrequency = 3.1f;
    original.RadialFalloff = 0.65f;
    original.SeaLevel = 0.52f;
    original.MoistureFrequency = 3.4f;
    original.WorldSizeMeters = 180.0f;
    original.ElevationScaleMeters = 32.0f;
    original.PlanetSubdivisions = 2;
    original.PlanetRadiusMeters = 35.0f;
    original.PlanetReliefMeters = 4.0f;
    original.PolarIceLatitude = 0.72f;
    original.TargetOceanFraction = 0.58f;
    original.Revision = 5u;
    world.AddComponentImmediate(src, original);

    std::vector<std::string> lines;
    schema->Serialize(world, src, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle dst = world.CreateEntity();
    Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const auto dot = line.find('.');
        const auto eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string_view prop(line.data() + dot + 1u, eq - (dot + 1u));
        const std::string_view val(line.data() + eq + 3u, line.size() - (eq + 3u));
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, dst, readCtx, prop, val, &err)) << err;
    }

    const auto* loaded = world.GetComponent<Components::ProcgenWorld>(dst);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Mode, original.Mode);
    EXPECT_EQ(loaded->SolveSeaLevelForOceanFraction, original.SolveSeaLevelForOceanFraction);
    EXPECT_EQ(loaded->CastsShadows, original.CastsShadows);
    EXPECT_EQ(loaded->Seed, original.Seed);
    EXPECT_EQ(loaded->Width, original.Width);
    EXPECT_EQ(loaded->Height, original.Height);
    EXPECT_EQ(loaded->Octaves, original.Octaves);
    EXPECT_NEAR(loaded->NoiseFrequency, original.NoiseFrequency, 1e-4f);
    EXPECT_NEAR(loaded->RadialFalloff, original.RadialFalloff, 1e-4f);
    EXPECT_NEAR(loaded->SeaLevel, original.SeaLevel, 1e-4f);
    EXPECT_NEAR(loaded->MoistureFrequency, original.MoistureFrequency, 1e-4f);
    EXPECT_NEAR(loaded->WorldSizeMeters, original.WorldSizeMeters, 1e-4f);
    EXPECT_NEAR(loaded->ElevationScaleMeters, original.ElevationScaleMeters, 1e-4f);
    EXPECT_EQ(loaded->PlanetSubdivisions, original.PlanetSubdivisions);
    EXPECT_NEAR(loaded->PlanetRadiusMeters, original.PlanetRadiusMeters, 1e-4f);
    EXPECT_NEAR(loaded->PlanetReliefMeters, original.PlanetReliefMeters, 1e-4f);
    EXPECT_NEAR(loaded->PolarIceLatitude, original.PolarIceLatitude, 1e-4f);
    EXPECT_NEAR(loaded->TargetOceanFraction, original.TargetOceanFraction, 1e-4f);
    EXPECT_EQ(loaded->Revision, original.Revision);
}

TEST(ProcgenWorldSpawnerTests, MeshBuilderProducesValidTerrainAndPlanetGeometry)
{
    Components::ProcgenWorld terrainComp{};
    terrainComp.Mode = static_cast<uint8_t>(WorldSpawnKind::WorldMapTerrain);
    terrainComp.Width = 24u;
    terrainComp.Height = 18u;
    const ProcgenWorldCpuMesh terrain = BuildProcgenWorld(terrainComp);
    ASSERT_NE(terrain.CpuMesh, nullptr);
    EXPECT_EQ(terrain.CpuMesh->Vertices.size(), 24u * 18u);
    EXPECT_EQ(terrain.CpuMesh->Indices.size(), 23u * 17u * 6u);
    EXPECT_NE(terrain.Revision, 0u);
    for (const auto idx : terrain.CpuMesh->Indices)
        EXPECT_LT(idx, terrain.CpuMesh->Vertices.size());
    for (const auto& v : terrain.CpuMesh->Vertices)
    {
        const float nLen = std::sqrt(
            v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-3f);
    }

    Components::ProcgenWorld planetComp{};
    planetComp.Mode = static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet);
    planetComp.PlanetSubdivisions = 2;
    const ProcgenWorldCpuMesh planet = BuildProcgenWorld(planetComp);
    ASSERT_NE(planet.CpuMesh, nullptr);
    EXPECT_GT(planet.CpuMesh->Vertices.size(), 100u);
    EXPECT_GT(planet.CpuMesh->Indices.size(), 300u);
    EXPECT_EQ(planet.CpuMesh->Indices.size() % 3u, 0u);
    EXPECT_NE(planet.Revision, terrain.Revision);
    for (const auto idx : planet.CpuMesh->Indices)
        EXPECT_LT(idx, planet.CpuMesh->Vertices.size());
    for (const auto& v : planet.CpuMesh->Vertices)
    {
        const float nLen = std::sqrt(
            v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-3f);
    }
}

TEST(ProcgenWorldSpawnerTests, HeadlessExtractionResolvesExternalMesh)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});
    Components::ProcgenWorld comp{};
    comp.Mode = static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet);
    comp.PlanetSubdivisions = 2;
    world.AddComponentImmediate(entity, comp);

    ProcgenWorldExtractionSystem system(nullptr);
    system.Update(world, 1.0f / 60.0f);

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    const bool found = Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProcgenWorldProviderId, world, entity, info);
    ASSERT_TRUE(found);
    ASSERT_NE(info.CpuMesh, nullptr);
    EXPECT_FALSE(info.CpuMesh->Vertices.empty());
    EXPECT_FALSE(info.CpuMesh->Indices.empty());
    EXPECT_EQ(info.GeometryRevision, HashProcgenWorld(comp));

    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProcgenWorldProviderId, world.GetWorldId(), entity, nullptr);
}

TEST(ProcgenWorldsTests, SpawnPlanetWrites1024x512TextureAndSupportsSubdivision5)
{
    const TestUtils::ScopedTempDir temp(
        TestUtils::MakeUniqueTempDirectory("procgen-worlds-planet-hires"));
    ECS::World world;
    ProcgenWorldsSettings settings;
    settings.Planet.Seed = 4096u;
    settings.Planet.Subdivisions = 5;
    settings.Sanitize();
    EXPECT_EQ(settings.Planet.Subdivisions, 5);

    const WorldSceneSpawnReport report = SpawnPlanetInWorld(
        world, settings, {}, temp.Path(), nullptr, nullptr);
    ASSERT_TRUE(report.RootEntity.IsValid());
    // Icosphere level 5: 10 * 4^5 + 2 = 10,242 vertices, 20 * 4^5 = 20,480 triangles.
    EXPECT_EQ(report.VertexCount, 10242);
    EXPECT_EQ(report.TriangleCount, 20480);

    const auto texPath = temp.Path() / "planet_4096_biomes.tga";
    ASSERT_TRUE(std::filesystem::is_regular_file(texPath));
    std::ifstream in(texPath, std::ios::binary);
    std::uint8_t header[18]{};
    ASSERT_TRUE(static_cast<bool>(in.read(reinterpret_cast<char*>(header), sizeof(header))));
    const std::uint32_t width = static_cast<std::uint32_t>(header[12]) |
                                (static_cast<std::uint32_t>(header[13]) << 8u);
    const std::uint32_t height = static_cast<std::uint32_t>(header[14]) |
                                 (static_cast<std::uint32_t>(header[15]) << 8u);
    EXPECT_EQ(width, 1024u);
    EXPECT_EQ(height, 512u);

    // World map texture uses std::max(512u, w * 4u) resolution.
    settings.WorldMap.Seed = 4097u;
    settings.WorldMap.Width = 40u;
    settings.WorldMap.Height = 28u;
    const WorldSceneSpawnReport mapReport = SpawnWorldMapInWorld(
        world, settings, {}, temp.Path(), nullptr, nullptr);
    ASSERT_TRUE(mapReport.RootEntity.IsValid());
    const auto mapTexPath = temp.Path() / "world_4097_biomes.tga";
    ASSERT_TRUE(std::filesystem::is_regular_file(mapTexPath));
    std::ifstream mapIn(mapTexPath, std::ios::binary);
    std::uint8_t mapHeader[18]{};
    ASSERT_TRUE(static_cast<bool>(mapIn.read(reinterpret_cast<char*>(mapHeader), sizeof(mapHeader))));
    const std::uint32_t mapW = static_cast<std::uint32_t>(mapHeader[12]) |
                               (static_cast<std::uint32_t>(mapHeader[13]) << 8u);
    const std::uint32_t mapH = static_cast<std::uint32_t>(mapHeader[14]) |
                               (static_cast<std::uint32_t>(mapHeader[15]) << 8u);
    EXPECT_EQ(mapW, 512u);
    EXPECT_EQ(mapH, 512u);
}

} // namespace
} // namespace GameEngine::ProcgenWorlds
