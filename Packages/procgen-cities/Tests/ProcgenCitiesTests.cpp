#include "ProcgenCitiesPipeline.h"
#include "ProcgenCitiesSceneBuilder.h"

#include "Components/Rendering/MeshRenderer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "TestTempDir.h"

#include <gtest/gtest.h>
#include <filesystem>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

bool IsFiniteVec2(const Mathematics::Vector2& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y);
}

bool IsFiniteVec3(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

RoadGraph MakeCrossroadGraph(bool includeDiagonalCrossing)
{
    RoadGraph graph;
    auto addNode = [&](float x, float y) -> std::uint32_t {
        RoadNode n;
        n.Id = static_cast<std::uint32_t>(graph.Nodes.size());
        n.Position = Mathematics::Vector2(x, y);
        graph.Nodes.push_back(n);
        return n.Id;
    };
    auto addSeg = [&](std::uint32_t a, std::uint32_t b, RoadTier tier) {
        RoadSegment s;
        s.Id = static_cast<std::uint32_t>(graph.Segments.size());
        s.StartNode = a;
        s.EndNode = b;
        s.Tier = tier;
        graph.Segments.push_back(s);
    };

    const std::uint32_t center = addNode(0.0f, 0.0f);
    const std::uint32_t east = addNode(40.0f, 0.0f);
    const std::uint32_t west = addNode(-40.0f, 0.0f);
    const std::uint32_t north = addNode(0.0f, 40.0f);
    const std::uint32_t south = addNode(0.0f, -40.0f);
    addSeg(west, center, RoadTier::Highway);
    addSeg(center, east, RoadTier::Highway);
    addSeg(south, center, RoadTier::Local);
    addSeg(center, north, RoadTier::Local);

    if (includeDiagonalCrossing)
    {
        const std::uint32_t a = addNode(-20.0f, 15.0f);
        const std::uint32_t b = addNode(20.0f, 15.0f);
        addSeg(a, b, RoadTier::Local);
    }

    SnapAndSplitIntersections(graph, 2.0f);
    return graph;
}

TEST(ProcgenCitiesTests, TensorFieldProducesOrthogonalUnitAxes)
{
    RoadFieldParams params;
    params.GridAngleDegrees = 23.0f;
    params.RadialBlend = 0.45f;

    const TensorFieldSample sample = EvaluateTensorField(Mathematics::Vector2(30.0f, -18.0f), params);
    EXPECT_NEAR(Length2(sample.MajorDirection), 1.0f, 1e-5f);
    EXPECT_NEAR(Length2(sample.MinorDirection), 1.0f, 1e-5f);
    EXPECT_NEAR(Dot2(sample.MajorDirection, sample.MinorDirection), 0.0f, 1e-5f);
    EXPECT_GT(sample.Density, 0.0f);
    EXPECT_LE(sample.Density, 1.0f);
}

TEST(ProcgenCitiesTests, SnapAndSplitMergesCrossingSegmentsAndCloseNodes)
{
    RoadGraph graph;
    graph.Nodes.push_back({0u, Mathematics::Vector2(-20.0f, 0.0f), 0.0f, false, {}});
    graph.Nodes.push_back({1u, Mathematics::Vector2(20.0f, 0.0f), 0.0f, false, {}});
    graph.Nodes.push_back({2u, Mathematics::Vector2(0.0f, -20.0f), 0.0f, false, {}});
    graph.Nodes.push_back({3u, Mathematics::Vector2(0.0f, 20.0f), 0.0f, false, {}});
    graph.Nodes.push_back({4u, Mathematics::Vector2(0.4f, 20.3f), 0.0f, false, {}});
    graph.Nodes.push_back({5u, Mathematics::Vector2(18.0f, 20.3f), 0.0f, false, {}});

    graph.Segments.push_back({0u, 0u, 1u, RoadTier::Highway, false});
    graph.Segments.push_back({1u, 2u, 3u, RoadTier::Local, false});
    graph.Segments.push_back({2u, 4u, 5u, RoadTier::Local, false});

    SnapAndSplitIntersections(graph, 1.5f);

    EXPECT_TRUE(graph.ValidateConnectivity());
    EXPECT_GE(graph.CountIntersections(), 1u);
    EXPECT_GE(graph.Segments.size(), 5u);
}

TEST(ProcgenCitiesTests, RoadNetworkGrowsAndAvoidsWaterAndSteepSlopes)
{
    RoadFieldParams params;
    params.WorldRadius = 90.0f;
    params.HighwaySpacing = 36.0f;
    params.LocalSpacing = 18.0f;
    params.WaterLevel = 0.0f;
    params.MaxSlope = 0.3f;

    auto coastalTerrain = [](const Mathematics::Vector2& pos) -> TerrainSample {
        // West half is water; far north has an impassable cliff slope.
        if (pos.x < -10.0f)
            return {-2.0f, 0.05f};
        if (pos.y > 42.0f)
            return {6.0f, 0.9f};
        return {3.0f, 0.05f};
    };

    const RoadGraph graphA = GenerateRoadNetwork(params, 777u, coastalTerrain);
    const RoadGraph graphB = GenerateRoadNetwork(params, 777u, coastalTerrain);

    ASSERT_GT(graphA.Nodes.size(), 10u);
    ASSERT_GT(graphA.Segments.size(), 10u);
    EXPECT_TRUE(graphA.ValidateConnectivity());
    EXPECT_GT(graphA.CountIntersections(), 0u);

    // Determinism check.
    ASSERT_EQ(graphA.Nodes.size(), graphB.Nodes.size());
    ASSERT_EQ(graphA.Segments.size(), graphB.Segments.size());
    for (std::size_t i = 0; i < graphA.Nodes.size(); ++i)
    {
        EXPECT_FLOAT_EQ(graphA.Nodes[i].Position.x, graphB.Nodes[i].Position.x);
        EXPECT_FLOAT_EQ(graphA.Nodes[i].Position.y, graphB.Nodes[i].Position.y);
    }

    // Terrain constraint check: no generated node lies inside water or cliff zone.
    for (const RoadNode& node : graphA.Nodes)
    {
        EXPECT_TRUE(IsFiniteVec2(node.Position));
        EXPECT_GT(node.Position.x, -11.5f);
        EXPECT_LT(node.Position.y, 44.0f);
    }
}

TEST(ProcgenCitiesTests, BlockLotFillingExtractsBlocksAndPacksOverlapFreeLots)
{
    // Construct a clean 3x3 grid of road segments producing 4 closed square blocks.
    RoadGraph graph;
    constexpr int kGrid = 3;
    constexpr float kStep = 48.0f;
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            RoadNode n;
            n.Id = static_cast<std::uint32_t>(graph.Nodes.size());
            n.Position = Mathematics::Vector2((static_cast<float>(x) - 1.0f) * kStep, (static_cast<float>(y) - 1.0f) * kStep);
            graph.Nodes.push_back(n);
        }
    }
    auto idx = [](int x, int y) -> std::uint32_t { return static_cast<std::uint32_t>(y * kGrid + x); };
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            if (x + 1 < kGrid)
                graph.Segments.push_back({static_cast<std::uint32_t>(graph.Segments.size()), idx(x, y), idx(x + 1, y),
                                          y == 1 ? RoadTier::Highway : RoadTier::Local, false});
            if (y + 1 < kGrid)
                graph.Segments.push_back({static_cast<std::uint32_t>(graph.Segments.size()), idx(x, y), idx(x, y + 1),
                                          x == 1 ? RoadTier::Highway : RoadTier::Local, false});
        }
    }
    SnapAndSplitIntersections(graph, 1.0f);

    BlockLotParams lotParams;
    lotParams.ParkAreaThreshold = 100.0f;
    lotParams.SetbackFront = 1.5f;
    lotParams.SetbackSide = 1.0f;
    lotParams.MinLotWidth = 8.0f;
    lotParams.MaxLotWidth = 14.0f;
    lotParams.MinLotDepth = 8.0f;
    lotParams.MaxLotDepth = 12.0f;

    const BlockLotResult packed = GenerateBlocksAndLots(graph, lotParams, 42u);
    ASSERT_EQ(packed.Blocks.size(), 4u);
    ASSERT_GT(packed.Lots.size(), 4u);
    EXPECT_TRUE(VerifyLotsOverlapFree(packed.Lots, 0.0f));

    for (const CityBlock& block : packed.Blocks)
    {
        EXPECT_GT(PolygonSignedArea(block.OuterBoundary), 0.0f);
        EXPECT_GT(PolygonSignedArea(block.InsetBoundary), 0.0f);
        EXPECT_LT(PolygonSignedArea(block.InsetBoundary), PolygonSignedArea(block.OuterBoundary));
    }

    for (const BuildingLot& lot : packed.Lots)
    {
        const CityBlock& owner = packed.Blocks[lot.BlockId];
        for (const Mathematics::Vector2& corner : lot.Footprint.GetCorners())
            EXPECT_TRUE(PointInPolygon(owner.InsetBoundary, corner));
    }
}

TEST(ProcgenCitiesTests, LaneGraphBuildsConnectedLanesTurnConnectorsAndMarkers)
{
    const RoadGraph graph = MakeCrossroadGraph(false);
    ASSERT_TRUE(graph.ValidateConnectivity());
    ASSERT_EQ(graph.CountIntersections(), 1u);

    LaneGraphParams rhsParams;
    rhsParams.RightHandTraffic = true;
    rhsParams.HighwayLanesPerDirection = 2;
    rhsParams.LocalLanesPerDirection = 1;
    rhsParams.ConnectorCurveSamples = 6;
    const LaneGraph rhs = GenerateLaneGraph(graph, rhsParams);

    // 2 highway segs * 2 dirs * 2 lanes = 8; 2 local segs * 2 dirs * 1 lane = 4; total = 12 lanes.
    EXPECT_EQ(rhs.Lanes.size(), 12u);
    EXPECT_GT(rhs.Connectors.size(), 8u);
    EXPECT_EQ(rhs.Crosswalks.size(), 4u);
    EXPECT_EQ(rhs.StopBars.size(), 2u); // Lower-priority local approaches receive stop bars.

    bool foundHighwayPriority = false;
    bool foundLeftOrRightTurn = false;
    for (const TurnConnector& conn : rhs.Connectors)
    {
        ASSERT_LT(conn.FromLaneId, rhs.Lanes.size());
        ASSERT_LT(conn.ToLaneId, rhs.Lanes.size());
        ASSERT_EQ(conn.Polyline.size(), static_cast<std::size_t>(rhsParams.ConnectorCurveSamples));
        if (conn.Priority == 3)
            foundHighwayPriority = true;
        if (conn.Kind == TurnKind::Left || conn.Kind == TurnKind::Right)
            foundLeftOrRightTurn = true;
        for (const Mathematics::Vector2& pt : conn.Polyline)
            EXPECT_TRUE(IsFiniteVec2(pt));
    }
    EXPECT_TRUE(foundHighwayPriority);
    EXPECT_TRUE(foundLeftOrRightTurn);

    // Verify flipping to left-hand traffic mirrors lane lateral offsets.
    LaneGraphParams lhsParams = rhsParams;
    lhsParams.RightHandTraffic = false;
    const LaneGraph lhs = GenerateLaneGraph(graph, lhsParams);
    ASSERT_EQ(lhs.Lanes.size(), rhs.Lanes.size());
    EXPECT_NEAR(rhs.Lanes[0].StartPos.y, -lhs.Lanes[0].StartPos.y, 1e-4f);
}

TEST(ProcgenCitiesTests, BuildingGrammarGeneratesSetbacksBaysAndAllRoofTypes)
{
    BuildingLot lot;
    lot.Zone = ZoneType::Residential;
    lot.Footprint.Center = Mathematics::Vector2(0.0f, 0.0f);
    lot.Footprint.AxisU = Mathematics::Vector2(1.0f, 0.0f);
    lot.Footprint.AxisV = Mathematics::Vector2(0.0f, 1.0f);
    lot.Footprint.HalfWidth = 7.0f;
    lot.Footprint.HalfDepth = 5.0f;

    BuildingGrammarParams params;
    params.ResidentialMinFloors = 6;
    params.ResidentialMaxFloors = 6;
    params.PodiumSetback = 0.6f;
    params.CrownSetback = 1.0f;
    params.BayWidth = 3.0f;
    params.EnableRoofVariety = true;

    bool sawFlat = false;
    bool sawGabled = false;
    bool sawHipped = false;

    for (std::uint32_t seed = 1u; seed <= 40u; ++seed)
    {
        lot.Id = seed;
        const GeneratedBuilding b = GenerateBuilding(lot, params, seed);
        ASSERT_EQ(b.Floors.size(), 6u);
        ASSERT_TRUE(b.Mesh.IsValid());

        EXPECT_EQ(b.Floors.front().Role, FloorRole::Podium);
        EXPECT_EQ(b.Floors[2].Role, FloorRole::Shaft);
        EXPECT_EQ(b.Floors.back().Role, FloorRole::Crown);
        EXPECT_LT(b.Floors[2].Footprint.HalfWidth, b.Floors.front().Footprint.HalfWidth);
        EXPECT_LT(b.Floors.back().Footprint.HalfWidth, b.Floors[2].Footprint.HalfWidth);

        bool sawDoorOnGround = false;
        bool sawWindow = false;
        for (const FacadeBay& bay : b.Floors.front().Bays)
        {
            if (bay.Kind == FacadeOpeningKind::Door)
                sawDoorOnGround = true;
            if (bay.Kind == FacadeOpeningKind::Window)
                sawWindow = true;
        }
        EXPECT_TRUE(sawDoorOnGround);
        EXPECT_TRUE(sawWindow);

        for (std::size_t i = 0; i < b.Mesh.Positions.size(); ++i)
        {
            EXPECT_TRUE(IsFiniteVec3(b.Mesh.Positions[i]));
            EXPECT_TRUE(IsFiniteVec3(b.Mesh.Normals[i]));
            EXPECT_NEAR(b.Mesh.Normals[i].Length(), 1.0f, 1e-3f);
        }

        if (b.Roof == RoofType::Flat)
            sawFlat = true;
        else if (b.Roof == RoofType::Gabled)
            sawGabled = true;
        else if (b.Roof == RoofType::Hipped)
            sawHipped = true;
    }

    EXPECT_TRUE(sawFlat);
    EXPECT_TRUE(sawGabled);
    EXPECT_TRUE(sawHipped);
}

TEST(ProcgenCitiesTests, IrregularQuadGridMergesPairsAndRelaxationImprovesQuality)
{
    IrregularGridParams params;
    params.RingCount = 4;
    params.CellRadius = 6.0f;
    params.PairMergeProbability = 0.85f;
    params.RelaxationIterations = 30;
    params.LaplacianWeight = 0.5f;
    params.EdgeLengthWeight = 0.25f;
    params.PinBoundary = true;

    const IrregularQuadMesh mesh = GenerateIrregularQuadGrid(params, 9001u);

    ASSERT_GT(mesh.Vertices.size(), 40u);
    ASSERT_GT(mesh.Quads.size(), 40u);
    EXPECT_GT(mesh.MergedTrianglePairs, 0u);
    EXPECT_LT(mesh.RelaxedQuality.MeanAngleErrorDegrees, mesh.InitialQuality.MeanAngleErrorDegrees);

    for (const QuadFace& q : mesh.Quads)
    {
        const std::vector<Mathematics::Vector2> poly = {
            mesh.Vertices[q.Vertices[0]],
            mesh.Vertices[q.Vertices[1]],
            mesh.Vertices[q.Vertices[2]],
            mesh.Vertices[q.Vertices[3]]};
        EXPECT_GT(PolygonSignedArea(poly), 0.0f);
    }

    // Verify boundary pinning leaves boundary vertices untouched vs 0-iteration mesh.
    IrregularGridParams unrelaxed = params;
    unrelaxed.RelaxationIterations = 0;
    const IrregularQuadMesh base = GenerateIrregularQuadGrid(unrelaxed, 9001u);
    ASSERT_EQ(base.Vertices.size(), mesh.Vertices.size());
    for (std::size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        if (mesh.IsBoundary[i])
        {
            EXPECT_NEAR(mesh.Vertices[i].x, base.Vertices[i].x, 1e-5f);
            EXPECT_NEAR(mesh.Vertices[i].y, base.Vertices[i].y, 1e-5f);
        }
    }
}

TEST(ProcgenCitiesTests, ModularAssemblyIsDeterministicCollisionFreeAndBounded)
{
    ModularAssemblyParams params;
    params.MaxDepth = 5;
    params.MaxPieces = 32;
    params.BoundsHalfExtentX = 6;
    params.BoundsMinY = 0;
    params.BoundsMaxY = 8;
    params.BoundsHalfExtentZ = 6;
    params.TerminationBias = 0.15f;

    const ModularAssemblyResult a = AssembleModularStructure(params, 31415u);
    const ModularAssemblyResult b = AssembleModularStructure(params, 31415u);

    ASSERT_GT(a.Pieces.size(), 4u);
    EXPECT_LE(a.Pieces.size(), static_cast<std::size_t>(params.MaxPieces));
    EXPECT_TRUE(a.CollisionFree);
    EXPECT_TRUE(a.WithinBounds);
    EXPECT_EQ(a.OccupiedVoxels.size(), b.OccupiedVoxels.size());
    ASSERT_EQ(a.Pieces.size(), b.Pieces.size());

    std::set<IntVec3> seen;
    for (std::size_t i = 0; i < a.Pieces.size(); ++i)
    {
        EXPECT_EQ(a.Pieces[i].Name, b.Pieces[i].Name);
        EXPECT_EQ(a.Pieces[i].Origin, b.Pieces[i].Origin);
        EXPECT_EQ(a.Pieces[i].RotationStepsY, b.Pieces[i].RotationStepsY);
        EXPECT_LE(a.Pieces[i].Depth, params.MaxDepth);
        for (const IntVec3& v : a.Pieces[i].WorldVoxels)
        {
            EXPECT_GE(v.x, -params.BoundsHalfExtentX);
            EXPECT_LE(v.x, params.BoundsHalfExtentX);
            EXPECT_GE(v.y, params.BoundsMinY);
            EXPECT_LE(v.y, params.BoundsMaxY);
            EXPECT_GE(v.z, -params.BoundsHalfExtentZ);
            EXPECT_LE(v.z, params.BoundsHalfExtentZ);
            EXPECT_TRUE(seen.insert(v).second);
        }
    }
}

TEST(ProcgenCitiesTests, FullPipelineAndInvalidParameterSanitization)
{
    CitySettings settings;
    settings.Seed = 2026u;
    settings.Roads.WorldRadius = 110.0f;
    settings.Roads.GridAngleDegrees = std::numeric_limits<float>::quiet_NaN();
    settings.QuadGrid.PairMergeProbability = 9.0f;
    settings.Buildings.RoofPitch = -std::numeric_limits<float>::infinity();
    settings.Modular.MaxPieces = 9999;

    const CityGenerationResult result = GenerateCityPipeline(settings);
    EXPECT_TRUE(result.Roads.ValidateConnectivity());
    EXPECT_TRUE(VerifyLotsOverlapFree(result.BlocksAndLots.Lots, 0.0f));
    EXPECT_TRUE(result.Modular.CollisionFree);
    EXPECT_TRUE(result.Modular.WithinBounds);

    EXPECT_GT(result.Metrics.RoadSegments, 0u);
    EXPECT_GT(result.Metrics.Blocks, 0u);
    EXPECT_GT(result.Metrics.Lots, 0u);
    EXPECT_GT(result.Metrics.Lanes, 0u);
    EXPECT_GT(result.Metrics.TurnConnectors, 0u);
    EXPECT_GT(result.Metrics.Buildings, 0u);
    EXPECT_GT(result.Metrics.BuildingTriangles, 0u);
    EXPECT_GT(result.Metrics.QuadGridFaces, 0u);
    EXPECT_GT(result.Metrics.ModularPieces, 0u);
    EXPECT_TRUE(std::isfinite(result.Metrics.QuadMeanAngleErrorDeg));
}

TEST(ProcgenCitiesTests, SpawnCityInWorldCreatesRoadsBuildingsAndParks)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-cities-spawn"));
    ECS::World world;
    CitySettings settings;
    settings.Seed = 4242u;
    settings.Roads.WorldRadius = 110.0f;
    CitySceneOverrides overrides;
    overrides.MaxBuildings = 20;

    std::size_t registeredCount = 0;
    const CitySceneSpawnReport report = SpawnCityInWorld(
        world, settings, overrides, temp.Path(),
        [&](const std::vector<std::filesystem::path>& files) { registeredCount = files.size(); },
        nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_GT(report.RoadSegmentsBuilt, 0);
    EXPECT_GT(report.BuildingsSpawned, 0);
    EXPECT_EQ(report.ReplacedBuildingsSpawned, 0);
    EXPECT_GT(registeredCount, 0u);
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "city_4242_roads.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "city_road.material"));
    EXPECT_FALSE(report.Summary.empty());
}

TEST(ProcgenCitiesTests, SpawnCityInWorldAppliesCommercialAndResidentialObjectOverrides)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-cities-overrides"));
    ECS::World world;
    CitySettings settings;
    settings.Seed = 4242u;
    settings.Roads.WorldRadius = 110.0f;

    const GUID commercialGuid = GUID::Generate();
    const GUID residentialGuid = GUID::Generate();
    CitySceneOverrides overrides;
    overrides.CommercialBuildingAsset = commercialGuid;
    overrides.ResidentialBuildingAsset = residentialGuid;
    overrides.MaxBuildings = 15;

    const CitySceneSpawnReport report = SpawnCityInWorld(
        world, settings, overrides, temp.Path(), nullptr, nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_GT(report.BuildingsSpawned, 0);
    EXPECT_EQ(report.ReplacedBuildingsSpawned, report.BuildingsSpawned);

    int overrideMatches = 0;
    world.Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&](ECS::EntityHandle, const Components::MeshRenderer& mr) {
            const GUID g = mr.modelAssetGuid.ToGuid();
            if (g == commercialGuid || g == residentialGuid)
                ++overrideMatches;
        });
    EXPECT_EQ(overrideMatches, report.BuildingsSpawned);

    // No per-building OBJ files should be generated when both zones are overridden.
    for (const auto& file : report.WrittenFiles)
        EXPECT_EQ(file.filename().string().find("_bldg_"), std::string::npos);
}

} // namespace
} // namespace GameEngine::ProcgenCities
