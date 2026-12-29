#include "CityTextures.h"
#include "ProcgenCitiesPipeline.h"
#include "ProcgenCitiesSceneBuilder.h"
#include "ProcgenCityComponent.h"
#include "ProcgenCityExtractionSystem.h"
#include "ProcgenCityMeshBuilder.h"
#include "ProcgenCitySceneSchema.h"

#include "Assets/ModelAsset.h"
#include "Components/Name.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ECSModules/Rendering/Systems/TransformHierarchySystem.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsInitSystem.h"
#include "PhysicsECS/Systems/PhysicsWorldHooks.h"
#include "Scene/SceneSchemaRegistry.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>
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

TEST(ProcgenCitiesTests, CrossroadHasOneContinuousSurfaceThroughJunction)
{
    Mathematics::Vector3 low{}, high{};
    std::istringstream input(BuildRoadNetworkObj(MakeCrossroadGraph(false), {}, low, high));
    EXPECT_FLOAT_EQ(low.y, high.y);
    std::vector<Mathematics::Vector2> vertices;
    float area = 0.0f;
    std::string line;
    while (std::getline(input, line))
    {
        std::istringstream row(line);
        std::string token;
        row >> token;
        if (token == "v")
        {
            Mathematics::Vector3 point;
            row >> point.x >> point.y >> point.z;
            vertices.emplace_back(point.x, point.z);
        }
        else if (token == "f")
        {
            Mathematics::Vector2 triangle[3];
            for (auto& vertex : triangle)
            {
                row >> token;
                const auto index = std::stoul(token) - 1;
                ASSERT_LT(index, vertices.size());
                vertex = vertices[index];
            }
            const float twiceArea = Cross2(triangle[2] - triangle[0], triangle[1] - triangle[0]);
            ASSERT_GT(twiceArea, 0.0f);
            area += twiceArea * 0.5f;
        }
    }
    // Two perpendicular streets, minus their shared rectangle, plus round ends and corner fillets.
    const float expected = 80.0f * (12.8f + 6.4f) - 12.8f * 6.4f + 3.141593f * (6.4f * 6.4f + 3.2f * 3.2f);
    EXPECT_NEAR(area, expected, 10.0f);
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

TEST(ProcgenCitiesTests, EveryWindowHasARecessedRoom)
{
    BuildingLot lot;
    lot.Footprint.HalfWidth = 7.0f;
    lot.Footprint.HalfDepth = 5.0f;
    const auto building = GenerateBuilding(lot, {}, 123u);
    std::size_t windows = 0;
    for (const auto& floor : building.Floors)
    {
        const auto corners = floor.Footprint.GetCorners();
        for (const auto& bay : floor.Bays)
        {
            if (bay.Kind != FacadeOpeningKind::Window)
                continue;
            ++windows;
            const auto start = corners[bay.WallIndex];
            const auto edge = corners[(bay.WallIndex + 1) % 4] - start;
            const auto along = edge / Length2(edge);
            const auto inward = PerpLeft(along);
            const float bottom = floor.BaseElevation + bay.SillHeight;
            int backTriangles = 0;
            for (std::size_t i = 0; i < building.Mesh.TriangleTags.size(); ++i)
            {
                if (building.Mesh.TriangleTags[i] != MeshPartTag::Window)
                    continue;
                const auto& p = building.Mesh.Positions[building.Mesh.Indices[i * 3]];
                const auto delta = Mathematics::Vector2(p.x, p.z) - start;
                if (std::abs(p.y - bottom) < 0.001f &&
                    std::abs(Dot2(delta, along) - bay.OffsetAlongWall) < 0.001f &&
                    Dot2(delta, inward) > 0.05f && Dot2(delta, inward) < 1.5f)
                    ++backTriangles;
            }
            ASSERT_EQ(backTriangles, 2);
        }
    }
    EXPECT_GT(windows, 0u);
}

TEST(ProcgenCitiesTests, DowntownSampleSpawnsAPopulatedDistrict)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-downtown"));
    ECS::World world;
    const CitySettings settings = DowntownSample();
    const auto city = GenerateCityPipeline(settings);
    for (const auto& node : city.Roads.Nodes)
        ASSERT_FLOAT_EQ(node.Elevation, 0.0f);
    EXPECT_GT(city.Metrics.ResidentialBlocks, 0u);
    EXPECT_GT(city.Metrics.CommercialBlocks, 0u);
    EXPECT_TRUE(VerifyLotsOverlapFree(city.BlocksAndLots.Lots, 0.0f));

    const auto report = SpawnCityInWorld(world, settings, {}, temp.Path(), {}, nullptr);
    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_GT(report.RoadSegmentsBuilt, 0);
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_sidewalks.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_trees.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_stones.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_leaves.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_grass.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_road.material"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_markings.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "city_2026_curbs.obj"));
    EXPECT_GE(report.BuildingsSpawned, 40);
    EXPECT_EQ(static_cast<std::size_t>(report.BuildingsSpawned), city.Buildings.size());
}

TEST(ProcgenCitiesTests, ZoningOneBlockPreservesNeighborsAndRoads)
{
    auto settings = DowntownSample();
    const auto original = GenerateCityPipeline(settings);
    ASSERT_FALSE(original.BlocksAndLots.Lots.empty());
    const auto& first = original.BlocksAndLots.Lots.front();
    auto& plan = settings.Lots;
    plan.PinCount = 1;
    plan.Pins[0] = {first.Footprint.Center.x, first.Footprint.Center.y, ZoneType::Park};
    const auto park = GenerateCityPipeline(settings);
    EXPECT_EQ(park.Metrics.ParkBlocks, original.Metrics.ParkBlocks + 1);
    EXPECT_EQ(park.Metrics.RoadSegments, original.Metrics.RoadSegments);
    EXPECT_LT(park.Metrics.Buildings, original.Metrics.Buildings);
    for (const auto& lot : park.BlocksAndLots.Lots)
    {
        ASSERT_NE(lot.BlockId, first.BlockId);
        ASSERT_LT(lot.Id, original.BlocksAndLots.Lots.size());
        const auto& before = original.BlocksAndLots.Lots[lot.Id];
        EXPECT_EQ(before.Zone, lot.Zone);
        EXPECT_FLOAT_EQ(before.Footprint.Center.x, lot.Footprint.Center.x);
        EXPECT_FLOAT_EQ(before.Footprint.Center.y, lot.Footprint.Center.y);
    }
    plan.Pins[0].Zone = first.Zone == ZoneType::Commercial ? ZoneType::Residential : ZoneType::Commercial;
    const auto changed = GenerateCityPipeline(settings);
    ASSERT_EQ(changed.Metrics.Buildings, original.Metrics.Buildings);
    EXPECT_EQ(changed.Buildings.front().Zone, plan.Pins[0].Zone);
    EXPECT_EQ(changed.BlocksAndLots.Blocks[first.BlockId].Zone, plan.Pins[0].Zone);
    plan.PinCount = 0;
    EXPECT_EQ(GenerateCityPipeline(settings).Buildings.front().Zone, first.Zone);
}

TEST(ProcgenCitiesTests, SamplePlansHaveDistinctSkylinesAndGenerateWithoutTruncation)
{
    for (const auto& settings : {GardenSample(), HighRiseSample()})
    {
        const auto city = GenerateCityPipeline(settings);
        ASSERT_TRUE(city.Roads.ValidateConnectivity());
        EXPECT_TRUE(VerifyLotsOverlapFree(city.BlocksAndLots.Lots, 0.0f));
        ASSERT_GT(city.Buildings.size(), 10u);
        if (settings.RaceCircuit)
            EXPECT_GT(city.Metrics.CommercialBlocks, city.Metrics.ParkBlocks);
        else
            EXPECT_GT(city.Metrics.ParkBlocks, city.Metrics.CommercialBlocks);
        const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-plan"));
        ECS::World world;
        const auto report = SpawnCityInWorld(world, settings, {}, temp.Path(), {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid()) << report.Summary;
        EXPECT_EQ(static_cast<std::size_t>(report.BuildingsSpawned), city.Buildings.size());
        EXPECT_EQ(std::filesystem::exists(temp.Path() / "city_2026_curbs.obj"), settings.RaceCircuit);
    }
}

class CityDrivingTest : public testing::Test
{
    void SetUp() override
    {
        Physics::PhysicsWorldSettings settings{};
        settings.numThreads = 1;
        settings.maxBodies = 2048; // Two rails and a banked deck for each of 448 sections.
        settings.maxBodyPairs = 1024;
        settings.maxContactConstraints = 1024;
        PhysicsECS::PhysicsWorldService::Initialize(settings, nullptr);
    }

    void TearDown() override
    {
        PhysicsECS::PhysicsWorldService::Shutdown();
    }
};

TEST(ProcgenCitiesTests, CatalogHasTwentyUniquePopulatedPlans)
{
    ASSERT_EQ(static_cast<std::size_t>(CityPlan::DrawnCity), 20u);
    std::set<std::string> keys;
    std::set<std::uint32_t> seeds;
    for (std::size_t i = 0; i < kCityPresets.size(); ++i)
    {
        const auto plan = static_cast<CityPlan>(i);
        const auto settings = LoadCityPlan(plan);
        SCOPED_TRACE(kCityPresets[i].Key);
        EXPECT_TRUE(keys.insert(kCityPresets[i].Key).second);
        if (plan < CityPlan::DrawnCity)
            EXPECT_TRUE(seeds.insert(settings.Seed).second);
        EXPECT_EQ(settings.Plan, plan);
        EXPECT_EQ(settings.Circuit, kCityPresets[i].Circuit);
        if (!settings.RaceCircuit)
        {
            const auto city = GenerateCityPipeline(settings);
            EXPECT_GT(city.Buildings.size(), 10u);
            EXPECT_LE(city.Buildings.size(), 160u);
            EXPECT_TRUE(city.Roads.ValidateConnectivity());
            EXPECT_TRUE(VerifyLotsOverlapFree(city.BlocksAndLots.Lots, 0.0f));
        }
    }
}

TEST(ProcgenCitiesTests, SurfaceTilesRepeatDeterministicallyAndRespondToWear)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-road"));
    std::set<std::string> tiles;
    auto tile = [&](RoadSurface type, float wear) {
        const auto path = temp.Path() / "road.png";
        EXPECT_TRUE(WriteRoadSurface(path, type, wear, 784u));
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    for (std::size_t i = 0; i < kRoadSurfaceNames.size(); ++i)
        EXPECT_TRUE(tiles.insert(tile(static_cast<RoadSurface>(i), 0.5f)).second);
    EXPECT_TRUE(tiles.contains(tile(RoadSurface::Asphalt, 0.5f)));
    EXPECT_FALSE(tiles.contains(tile(RoadSurface::Asphalt, 0.9f)));
}

TEST(ProcgenCitiesTests, ReplacementLayersKeepTheirSitesAndClearTheCityRoads)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-verge"));
    CitySceneOverrides overrides;
    for (auto& asset : overrides.VergeAssets)
        asset = GUID::Generate();
    auto settings = LoadCityPlan(CityPlan::Downtown);
    settings.Coverage.fill(0.65f);
    const auto city = GenerateCityPipeline(settings);
    auto sites = [&] {
        ECS::World world;
        const auto report = SpawnCityInWorld(world, settings, overrides, temp.Path(), {}, nullptr);
        EXPECT_TRUE(report.RootEntity.IsValid());
        std::array<std::set<std::pair<float, float>>, kVergeLayers> result;
        world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::Transform>>().Each(
            [&](ECS::EntityHandle, const Components::MeshRenderer& mr, const Components::Transform& xf) {
                for (std::size_t i = 0; i < result.size(); ++i)
                {
                    if (mr.modelAssetGuid.ToGuid() != overrides.VergeAssets[i])
                        continue;
                    const Mathematics::Vector2 p(static_cast<float>(xf.Position.X), static_cast<float>(xf.Position.Z));
                    result[i].emplace(p.x, p.y);
                    for (const auto& road : city.Roads.Segments)
                    {
                        const auto a = city.Roads.Nodes[road.StartNode].Position;
                        const auto edge = city.Roads.Nodes[road.EndNode].Position - a;
                        const auto closest = a + edge * Math::Clamp01(Dot2(p - a, edge) / LengthSquared2(edge));
                        const float half = road.Tier == RoadTier::Highway ?
                            settings.Lanes.HighwayLanesPerDirection * settings.Lanes.LaneWidth :
                            settings.Lanes.LocalLanesPerDirection * settings.Lanes.LaneWidth;
                        EXPECT_GT(Distance2(p, closest), half + 3.7f);
                    }
                }
            });
        return result;
    };
    const auto before = sites();
    for (const auto& layer : before)
        EXPECT_FALSE(layer.empty());
    overrides.VergeAssets[1] = GUID::Generate();
    settings.Coverage[3] = 0;
    const auto after = sites();
    EXPECT_TRUE(after[3].empty());
    for (int i = 0; i < 3; ++i)
        EXPECT_EQ(before[i], after[i]);
}

std::vector<Mathematics::Vector2> DrawOval()
{
    std::vector<Mathematics::Vector2> stroke;
    for (int i = 0; i < 80; ++i)
    {
        const float angle = -i * 0.078539816f;
        stroke.emplace_back(260 * std::cos(angle), 158 * std::sin(angle) + 22 * std::sin(angle * 2));
    }
    return stroke;
}

TEST(ProcgenCitiesTests, TerrainQueryPreservesClosedCourseInsteadOfGrowingCityStreets)
{
    const auto settings = LoadCityPlan(CityPlan::Parkland);
    const auto plan = GenerateCityPipeline(settings, [](const Mathematics::Vector2& p) {
        return TerrainSample{12.0f + p.x * 0.02f, 0.02f};
    });
    ASSERT_EQ(plan.Roads.Segments.size(), 448u);
    for (const auto& road : plan.Roads.Segments)
    {
        ASSERT_TRUE(road.Circuit);
        const auto& node = plan.Roads.Nodes[road.StartNode];
        EXPECT_NEAR(node.Elevation, 12.0f + node.Position.x * 0.02f, 0.3f);
    }
}

TEST(ProcgenCitiesTests, RidgePassKeepsGradesContinuousAndLimitsTunnelsToDeepCuts)
{
    auto settings = LoadCityPlan(CityPlan::RidgePass);
    const auto road = GenerateCityPipeline(settings).Roads;
    ASSERT_EQ(road.Segments.size(), 448u);
    int covered = 0;
    float peakBank = 0;
    for (const auto& segment : road.Segments)
    {
        const auto& a = road.Nodes[segment.StartNode];
        const auto& b = road.Nodes[segment.EndNode];
        EXPECT_LE(std::abs(b.Elevation - a.Elevation), 0.061f * Distance2(a.Position, b.Position));
        EXPECT_LE(std::abs(b.CrossSlope - a.CrossSlope), 0.04f);
        peakBank = std::max(peakBank, std::abs(a.CrossSlope));
        if (segment.Tunnel)
        {
            ++covered;
            EXPECT_GE(std::min(a.CutDepth, b.CutDepth), settings.TunnelDepth);
        }
    }
    EXPECT_GT(peakBank, 0.07f);
    EXPECT_LT(peakBank, 0.106f);
    EXPECT_GT(covered, 2);
    EXPECT_LT(covered, 100);
    settings.TunnelDepth = 0;
    settings.BankDegrees = 0;
    const auto open = GenerateCityPipeline(settings).Roads;
    for (const auto& segment : open.Segments)
    {
        EXPECT_FALSE(segment.Tunnel);
        EXPECT_EQ(open.Nodes[segment.StartNode].CrossSlope, 0);
    }
}

TEST(ProcgenCitiesTests, AllCircuitPresetsCanBeEditedAndSubdivided)
{
    for (std::size_t i = 0; i < kCityPresets.size(); ++i)
    {
        const auto settings = LoadCityPlan(static_cast<CityPlan>(i));
        if (!settings.RaceCircuit)
            continue;
        SCOPED_TRACE(kCityPresets[i].Key);
        auto curve = EditableTrack(settings);
        EXPECT_EQ(CheckTrack(curve, settings), "");
        ASSERT_TRUE(SplitTrackBend(curve, 0, 0.5f));
        EXPECT_EQ(CheckTrack(curve, settings), "");
    }
}

TEST(ProcgenCitiesTests, EditedSplineDrivesRoadsAndCanResetToTheOriginalPlan)
{
    auto settings = LoadCityPlan(CityPlan::Parkland);
    const auto original = GenerateCityPipeline(settings);
    settings.Track = EditableTrack(settings);
    ASSERT_GT(settings.Track.Count, 3u);
    settings.Track.Knots[0].Position.x -= 24;
    ASSERT_TRUE(CheckTrack(settings.Track, settings).empty());
    const auto edited = GenerateCityPipeline(settings);
    ASSERT_EQ(edited.Roads.Nodes.size(), original.Roads.Nodes.size());
    EXPECT_NEAR(edited.Roads.Nodes[0].Position.x, original.Roads.Nodes[0].Position.x - 24, 0.1f);
    settings.Roads.WorldRadius *= 0.8f;
    const auto resized = GenerateCityPipeline(settings);
    EXPECT_NEAR(resized.Roads.Nodes[0].Position.x, edited.Roads.Nodes[0].Position.x * 0.8f, 0.1f);
    settings.Roads.WorldRadius = settings.Track.ReferenceRadius;
    settings.Track = {};
    EXPECT_EQ(GenerateCityPipeline(settings).Roads.Nodes[0].Position, original.Roads.Nodes[0].Position);
}

TEST_F(CityDrivingTest, DrawnVariantsKeepTheirOwnRoadMeshes)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-drawn"));
    ECS::World world;
    PhysicsECS::RegisterPhysicsWorldHooks(world);
    auto settings = LoadCityPlan(CityPlan::RaceTrack);
    settings.Track = FitTrackStroke(DrawOval(), settings);
    for (float scale : {1.0f, 1.1f, 1.0f})
    {
        settings.Roads.WorldRadius = settings.Track.ReferenceRadius * scale;
        ASSERT_TRUE(SpawnCityInWorld(world, settings, {}, temp.Path(), {}, nullptr).RootEntity.IsValid());
    }
    int roads = 0;
    for (const auto& entry : std::filesystem::directory_iterator(temp.Path()))
        if (entry.path().filename().string().ends_with("_roads.obj"))
            ++roads;
    EXPECT_EQ(roads, 2);
}

TEST(ProcgenCitiesTests, FreehandLoopClosesAndSplittingTheSeamKeepsItsShape)
{
    auto settings = LoadCityPlan(CityPlan::RaceTrack);
    auto curve = FitTrackStroke(DrawOval(), settings);
    ASSERT_TRUE(CheckTrack(curve, settings).empty());
    const auto points = SampleTrack(curve, 448);
    ASSERT_EQ(points.size(), 448u);
    EXPECT_GT(PolygonSignedArea(points), 0);
    ASSERT_TRUE(SplitTrackBend(curve, curve.Count - 1, 0.35f));
    const auto split = SampleTrack(curve, points.size());
    ASSERT_EQ(points.size(), split.size());
    for (std::size_t i = 0; i < points.size(); ++i)
        EXPECT_LT(Distance2(points[i], split[i]), 0.06f);
    EXPECT_FALSE(CheckTrack(FitTrackStroke({{0, 0}, {2, 0}}, settings), settings).empty());
    auto crossed = DrawOval();
    for (auto& p : crossed)
        p.y *= p.x / 110.0f;
    EXPECT_FALSE(CheckTrack(FitTrackStroke(crossed, settings), settings).empty());
    curve.Knots[0].Position.x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(CheckTrack(curve, settings).empty());
}

class CircuitDrivingTest : public CityDrivingTest, public testing::WithParamInterface<CityPlan>
{
};

INSTANTIATE_TEST_SUITE_P(GeneratedTracks, CircuitDrivingTest,
    testing::Values(CityPlan::Downtown, CityPlan::HighRise, CityPlan::CityCircuit,
                    CityPlan::Midtown, CityPlan::RaceTrack, CityPlan::Parkland,
                    CityPlan::Airfield, CityPlan::Valley, CityPlan::Endurance,
                    CityPlan::Countryside, CityPlan::Forest, CityPlan::Quarry,
                    CityPlan::Orchard, CityPlan::PineRun, CityPlan::DrawnCity, CityPlan::EditedCity,
                    CityPlan::DrawnTrack, CityPlan::RidgePass),
    [](const auto& info) { return kCityPresets[static_cast<std::size_t>(info.param)].Key; });

void DriveFlyingLap(const CitySettings& settings)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-lap"));
    ECS::World world;
    PhysicsECS::RegisterPhysicsWorldHooks(world);
    const auto report = SpawnCityInWorld(world, settings, {}, temp.Path(), {}, nullptr);
    ASSERT_TRUE(report.RootEntity.IsValid());
    if (settings.Plan == CityPlan::PineRun)
    {
        const auto canopy = temp.Path() / ("city_" + std::to_string(settings.Seed) + "_trees.obj");
        ASSERT_TRUE(std::filesystem::exists(canopy));
        EXPECT_LT(std::filesystem::file_size(canopy), 32u * 1024u * 1024u);
    }
    Engine::Renderer::TransformHierarchySystem hierarchy;
    hierarchy.Update(world, 0.016f);
    world.SwapLifecycleEvents();
    PhysicsECS::PhysicsInitSystem init;
    init.Update(world, 0.016f);

    std::vector<Mathematics::Vector2> route;
    std::vector<float> elevations;
    const auto city = GenerateCityPipeline(settings);
    ASSERT_TRUE(city.Roads.ValidateConnectivity());
    ASSERT_TRUE(VerifyLotsOverlapFree(city.BlocksAndLots.Lots, 0.0f));
    EXPECT_EQ(city.Buildings.empty(), settings.TrackOnly());
    EXPECT_EQ(static_cast<std::size_t>(report.BuildingsSpawned), city.Buildings.size());
    for (const auto& segment : city.Roads.Segments)
        if (segment.Circuit)
        {
            route.push_back(city.Roads.Nodes[segment.StartNode].Position);
            elevations.push_back(city.Roads.Nodes[segment.StartNode].Elevation);
        }
    ASSERT_GT(route.size(), 3u);

    auto& physics = PhysicsECS::PhysicsWorldService::Get();
    Physics::BoxShapeDef box;
    box.halfExtents = {0.9f, 0.3f, 2.0f};
    Physics::BodySettings body;
    body.shape = physics.CreateShape(box);
    body.mass = 1200.0f;
    body.allowSleep = false;
    body.position = {route[0].x, elevations[0] + 1.0, route[0].y};
    const auto start = route[1] - route[0];
    body.rotation = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, std::atan2(start.x, start.y));
    Physics::VehicleSettings car;
    car.chassisBody = physics.CreateBody(body);
    // Low chassis and short, damped suspension keep the inside tires loaded in fast bends.
    for (float z : {1.3f, -1.3f})
    {
        for (float x : {-0.85f, 0.85f})
        {
            Physics::WheelSettings wheel;
            wheel.position = {x, 0.18f, z};
            wheel.suspensionMinLength = 0.15f;
            wheel.suspensionMaxLength = 0.35f;
            wheel.suspensionFrequency = 2.8f;
            wheel.suspensionDamping = 0.85f;
            wheel.maxSteerAngleRadians = z > 0.0f ? 0.55f : 0.0f;
            car.wheels.push_back(wheel);
        }
    }
    Physics::VehicleDifferentialSettings rear;
    rear.leftWheel = 2;
    rear.rightWheel = 3;
    car.differentials.push_back(rear);
    const auto vehicle = physics.CreateVehicle(car);
    ASSERT_TRUE(vehicle.IsValid());

    // Limit corner speed by lateral acceleration, then work backward from each bend
    // using v² = u² + 2as. Include the finish seam when planning the braking points.
    const auto count = route.size();
    constexpr float kCornerAcceleration = 8.2f; // m/s²
    constexpr float kBrakingDeceleration = 4.2f;
    std::vector<float> limits(count, 36.0f);
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto incoming = route[i] - route[(i + count - 1) % count];
        const auto outgoing = route[(i + 1) % count] - route[i];
        ASSERT_GT(Length2(outgoing), 0.0f);
        const float curvature = 2.0f * std::abs(Cross2(incoming, outgoing)) /
            (Length2(incoming) * Length2(outgoing) * Length2(incoming + outgoing));
        // A crest reduces available tire load. Plan for the vertical curvature
        // over the same three points as the horizontal bend.
        const float uphill = (elevations[i] - elevations[(i + count - 1) % count]) / Length2(incoming);
        const float downhill = (elevations[(i + 1) % count] - elevations[i]) / Length2(outgoing);
        const float crest = std::max(0.0f, uphill - downhill) * 2 / (Length2(incoming) + Length2(outgoing));
        const float demand = curvature + kCornerAcceleration / 9.81f * crest;
        if (demand > 0.0f)
            limits[i] = std::min(limits[i], std::sqrt(kCornerAcceleration / demand));
    }
    for (std::size_t step = 2 * count; step > 0; --step)
    {
        const auto i = (step - 1) % count;
        const auto next = step % count;
        limits[i] = std::min(limits[i], std::sqrt(limits[next] * limits[next] +
            2.0f * kBrakingDeceleration * Length2(route[next] - route[i])));
    }

    // Only driver inputs move the car. Cross the start line at speed for a flying lap.
    std::size_t progress = 0;
    float steer = 0.0f;
    float flyingSpeedSum = 0.0f;
    float flyingPeak = 0.0f;
    int flyingTicks = 0;
    for (int tick = 0; tick < 27000 && progress < 2 * count; ++tick)
    {
        const auto pose = physics.GetBodyTransform(car.chassisBody);
        const Mathematics::Vector2 position(static_cast<float>(pose.position.X), static_cast<float>(pose.position.Z));
        const auto index = progress % count;
        const auto next = (index + 1) % count;
        const auto edge = route[next] - route[index];
        const float fraction = Dot2(position - route[index], edge) / Dot2(edge, edge);
        const auto closest = route[index] + edge * Math::Clamp01(fraction);
        const auto velocity = physics.GetLinearVelocity(car.chassisBody);
        const float speed = velocity.Length();
        const auto forward = pose.rotation.Rotate({0.0f, 0.0f, 1.0f});

        // Aim a constant time ahead even where the samples are unevenly spaced.
        float ahead = std::max(7.0f, speed * 0.55f);
        auto target = closest;
        auto waypoint = next;
        for (std::size_t visited = 0; visited < count; ++visited)
        {
            const auto delta = route[waypoint] - target;
            const float length = Length2(delta);
            if (length > ahead)
            {
                target = target + delta * (ahead / length);
                break;
            }
            ahead -= length;
            target = route[waypoint];
            waypoint = (waypoint + 1) % count;
        }
        const auto aim = target - position;
        const float steering = (aim.y * forward.x - aim.x * forward.z) / Length2(aim);
        const float desiredSteer = std::clamp(steering * 1.3f, -1.0f, 1.0f);
        steer += std::clamp(desiredSteer - steer, -0.025f, 0.025f);
        const float error = std::lerp(limits[index], limits[next], Math::Clamp01(fraction)) - speed;
        const float throttle = Math::Clamp01(0.35f + error * 0.45f);
        const float brake = Math::Clamp01((-error - 0.78f) * 0.28f);

        ASSERT_LT(Length2(position - closest), 1.5f) << "segment " << progress << " tick " << tick;
        if (tick >= 60) // Allow one second for the initial drop onto the suspension.
        {
            for (unsigned wheel = 0; wheel < 4; ++wheel)
                ASSERT_TRUE(physics.GetWheelState(vehicle, wheel).hasContact) << wheel << " at tick " << tick;
            // Measure bounce relative to the grade below the car.
            const float climb = (elevations[next] - elevations[index]) * speed / Length2(edge);
            ASSERT_LT(std::abs(velocity.y - climb), 0.25f) << tick;
            ASSERT_LT(std::abs(physics.GetAngularVelocity(car.chassisBody).y), 0.6f) << tick;
        }
        if (progress >= count)
        {
            ASSERT_GT(speed, 19.0f) << tick;
            flyingSpeedSum += speed;
            flyingPeak = std::max(flyingPeak, speed);
            ++flyingTicks;
        }
        physics.SetVehicleInput(vehicle, {throttle, steer, brake, 0.0f});
        physics.Step(1.0f / 60.0f, 1);
        if (fraction >= 1.0f)
            ++progress;
    }
    ASSERT_EQ(progress, 2 * count);
    ASSERT_GT(flyingTicks, 0);
    EXPECT_GT(flyingSpeedSum / static_cast<float>(flyingTicks), 25.0f); // Average above 90 km/h.
    EXPECT_GT(flyingPeak, 30.0f);
}

TEST_P(CircuitDrivingTest, FourWheelVehicleCompletesFlyingLapAtRacePace)
{
    DriveFlyingLap(LoadCityPlan(GetParam()));
}

TEST_F(CityDrivingTest, GradedCityLevelsAllFourApproachesAndCarriesAFlyingLap)
{
    auto settings = LoadCityPlan(CityPlan::DrawnCity);
    settings.Terrain = TrackTerrain::Hills;
    settings.BankDegrees = 5;
    const auto graph = GenerateCityPipeline(settings).Roads;
    int junctions = 0;
    for (const auto& road : graph.Segments)
    {
        if (!road.Circuit)
            continue;
        const auto& a = graph.Nodes[road.StartNode];
        const auto& b = graph.Nodes[road.EndNode];
        EXPECT_LE(std::abs(a.Elevation - b.Elevation), Distance2(a.Position, b.Position) * 0.061f);
        if (a.SegmentIds.size() > 2)
        {
            EXPECT_FLOAT_EQ(a.CrossSlope, 0);
            EXPECT_FLOAT_EQ(a.Elevation, graph.Nodes.front().Elevation);
            ++junctions;
        }
    }
    ASSERT_EQ(junctions, 4);
    DriveFlyingLap(settings);
}

TEST(ProcgenCitiesTests, SceneTerrainNeedsGroundBeforeWritingAssets)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-missing-ground"));
    ECS::World world;
    auto settings = LoadCityPlan(CityPlan::RidgePass);
    settings.Terrain = TrackTerrain::Scene;
    const auto report = SpawnCityInWorld(world, settings, {}, temp.Path(), {}, nullptr);
    EXPECT_FALSE(report.RootEntity.IsValid());
    EXPECT_TRUE(report.WrittenFiles.empty());
    EXPECT_NE(report.Summary.find("terrain"), std::string::npos);
}

TEST_F(CityDrivingTest, FreehandLoopSupportsFlyingLaps)
{
    auto settings = LoadCityPlan(CityPlan::RaceTrack);
    settings.Track = FitTrackStroke(DrawOval(), settings);
    ASSERT_GT(settings.Track.Count, 0u);
    DriveFlyingLap(settings);
}

TEST_F(CityDrivingTest, PullingOutAFreehandCityCornerKeepsTheBendFast)
{
    auto settings = LoadCityPlan(CityPlan::Downtown);
    auto stroke = DrawOval();
    for (auto& point : stroke)
        point.x *= 0.82f;
    settings.Track = FitTrackStroke(stroke, settings);
    auto& corner = settings.Track.Knots[0].Position;
    corner = corner + Mathematics::Vector2(29, -7);
    SmoothTrack(settings.Track);
    ASSERT_EQ(CheckTrack(settings.Track, settings), "");
    DriveFlyingLap(settings);
}

TEST_F(CityDrivingTest, EditedCityCircuitSupportsFlyingLaps)
{
    auto settings = LoadCityPlan(CityPlan::Downtown);
    settings.Track = EditableTrack(settings);
    settings.Track.Knots[0].Position.x += 8;
    SmoothTrack(settings.Track);
    DriveFlyingLap(settings);
}

TEST_F(CityDrivingTest, AdjustedBezierHandleSupportsFlyingLaps)
{
    auto settings = LoadCityPlan(CityPlan::Parkland);
    settings.Track = EditableTrack(settings);
    settings.Track.Knots[0].Outgoing.y = 5;
    settings.Track.Knots[0].Incoming.y = -2.4f;
    DriveFlyingLap(settings);
}

TEST_F(CityDrivingTest, CircuitClosesWithClearWheelPathsAndFourCityConnections)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-circuit"));
    ECS::World world;
    PhysicsECS::RegisterPhysicsWorldHooks(world);
    auto settings = DowntownSample();
    const auto report = SpawnCityInWorld(world, settings, {}, temp.Path(), {}, nullptr);
    ASSERT_TRUE(report.RootEntity.IsValid());
    Engine::Renderer::TransformHierarchySystem hierarchy;
    hierarchy.Update(world, 0.016f);
    world.SwapLifecycleEvents();
    PhysicsECS::PhysicsInitSystem init;
    init.Update(world, 0.016f);

    const auto city = GenerateCityPipeline(settings);
    ASSERT_TRUE(city.Roads.ValidateConnectivity());
    const RoadSegment* first = nullptr;
    const RoadSegment* previous = nullptr;
    int junctions = 0;
    float distance = 0.0f;
    for (const auto& segment : city.Roads.Segments)
    {
        if (!segment.Circuit)
            continue;
        if (!first)
            first = &segment;
        if (previous)
            ASSERT_EQ(previous->EndNode, segment.StartNode);
        previous = &segment;
        const auto& a = city.Roads.Nodes[segment.StartNode];
        const auto& b = city.Roads.Nodes[segment.EndNode];
        junctions += a.IsIntersection ? 1 : 0;
        distance += Length2(b.Position - a.Position);
        for (float lateral : {-5.0f, 0.0f, 5.0f})
        {
            const auto point = a.Position + a.CircuitRight * lateral;
            Physics::RayCastQuery ray{};
            ray.origin = Physics::WorldPosition{point.x, 50.0, point.y};
            ray.direction = Physics::Vector3(0.0f, -1.0f, 0.0f);
            ray.maxDistance = 51.0f;
            Physics::RayCastResult hit{};
            ASSERT_TRUE(PhysicsECS::PhysicsWorldService::Get().RayCast(ray, hit)) << a.Id;
            ASSERT_NEAR(hit.hitPoint.Y, static_cast<double>(kGroundClearance), 0.001) << a.Id;
        }
    }
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(previous->EndNode, first->StartNode);
    EXPECT_EQ(junctions, 4);
    EXPECT_GT(distance, 900.0f);
    settings.RaceCircuit = false;
    const auto streets = GenerateCityPipeline(settings);
    for (const auto& segment : streets.Roads.Segments)
        EXPECT_FALSE(segment.Circuit);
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
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "city_4242_road.material"));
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

TEST(ProcgenCitySpawnerTests, SchemaRoundTripPreservesFields)
{
    RegisterProcgenCitySceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("ProcgenCity");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle src = world.CreateEntity();
    Components::ProcgenCity original{};
    original.Seed = 7777u;
    original.Plan = static_cast<uint8_t>(CityPlan::HighRise);
    original.Surface = static_cast<uint8_t>(RoadSurface::Concrete);
    original.Circuit = static_cast<uint8_t>(CircuitStyle::CityCircuit);
    original.RaceCircuit = true;
    original.WorldRadius = 150.0f;
    original.GridAngleDegrees = 25.0f;
    original.StreetBend = 0.35f;
    original.RadialBlend = 0.55f;
    original.HighwaySpacing = 54.0f;
    original.LocalSpacing = 26.0f;
    original.HighwayHalfWidth = 6.0f;
    original.LocalHalfWidth = 3.2f;
    original.RoadThickness = 0.4f;
    original.FloorHeight = 3.8f;
    original.CommercialMinFloors = 5;
    original.CommercialMaxFloors = 14;
    original.ResidentialMinFloors = 2;
    original.ResidentialMaxFloors = 6;
    original.MaxBuildings = 42;
    original.CastsShadows = false;
    original.Revision = 4u;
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

    const auto* loaded = world.GetComponent<Components::ProcgenCity>(dst);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Seed, original.Seed);
    EXPECT_EQ(loaded->Plan, original.Plan);
    EXPECT_EQ(loaded->Surface, original.Surface);
    EXPECT_EQ(loaded->Circuit, original.Circuit);
    EXPECT_EQ(loaded->RaceCircuit, original.RaceCircuit);
    EXPECT_NEAR(loaded->WorldRadius, original.WorldRadius, 1e-4f);
    EXPECT_NEAR(loaded->GridAngleDegrees, original.GridAngleDegrees, 1e-4f);
    EXPECT_NEAR(loaded->StreetBend, original.StreetBend, 1e-4f);
    EXPECT_NEAR(loaded->RadialBlend, original.RadialBlend, 1e-4f);
    EXPECT_NEAR(loaded->HighwaySpacing, original.HighwaySpacing, 1e-4f);
    EXPECT_NEAR(loaded->LocalSpacing, original.LocalSpacing, 1e-4f);
    EXPECT_NEAR(loaded->HighwayHalfWidth, original.HighwayHalfWidth, 1e-4f);
    EXPECT_NEAR(loaded->LocalHalfWidth, original.LocalHalfWidth, 1e-4f);
    EXPECT_NEAR(loaded->RoadThickness, original.RoadThickness, 1e-4f);
    EXPECT_NEAR(loaded->FloorHeight, original.FloorHeight, 1e-4f);
    EXPECT_EQ(loaded->CommercialMinFloors, original.CommercialMinFloors);
    EXPECT_EQ(loaded->CommercialMaxFloors, original.CommercialMaxFloors);
    EXPECT_EQ(loaded->ResidentialMinFloors, original.ResidentialMinFloors);
    EXPECT_EQ(loaded->ResidentialMaxFloors, original.ResidentialMaxFloors);
    EXPECT_EQ(loaded->MaxBuildings, original.MaxBuildings);
    EXPECT_EQ(loaded->CastsShadows, original.CastsShadows);
    EXPECT_EQ(loaded->Revision, original.Revision);
}

TEST(ProcgenCitySpawnerTests, MeshBuilderProducesValid3DGeometry)
{
    Components::ProcgenCity comp{};
    comp.Seed = 2026u;
    comp.WorldRadius = 90.0f;
    comp.MaxBuildings = 24;

    const ProcgenCityCpuMesh built = BuildProcgenCity(comp);
    ASSERT_NE(built.CpuMesh, nullptr);
    EXPECT_GT(built.CpuMesh->Vertices.size(), 12u);
    EXPECT_GT(built.CpuMesh->Indices.size(), 18u);
    EXPECT_EQ(built.CpuMesh->Indices.size() % 3u, 0u);
    EXPECT_NE(built.Revision, 0u);
    EXPECT_GT(built.LocalBounds.halfExtents.x, 1.0f);
    EXPECT_GT(built.LocalBounds.halfExtents.y, 0.05f);
    EXPECT_GT(built.LocalBounds.halfExtents.z, 1.0f);

    for (const auto idx : built.CpuMesh->Indices)
        EXPECT_LT(idx, built.CpuMesh->Vertices.size());

    for (const auto& v : built.CpuMesh->Vertices)
    {
        const float nLen = std::sqrt(
            v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-3f);
    }
}

TEST(ProcgenCitySpawnerTests, HeadlessExtractionResolvesExternalMesh)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});
    Components::ProcgenCity comp{};
    comp.Seed = 3030u;
    comp.WorldRadius = 80.0f;
    comp.MaxBuildings = 12;
    world.AddComponentImmediate(entity, comp);

    ProcgenCityExtractionSystem system(nullptr);
    system.Update(world, 1.0f / 60.0f);

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    const bool found = Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProcgenCityProviderId, world, entity, info);
    ASSERT_TRUE(found);
    ASSERT_NE(info.CpuMesh, nullptr);
    EXPECT_FALSE(info.CpuMesh->Vertices.empty());
    EXPECT_FALSE(info.CpuMesh->Indices.empty());
    EXPECT_EQ(info.GeometryRevision, HashProcgenCity(comp));

    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProcgenCityProviderId, world.GetWorldId(), entity, nullptr);
}

TEST(ProcgenCitiesTests, NormalCityGeneratesSceneryHousesAndCachedPbrDefaults)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-city-pbr-scenery"));
    ECS::World world;
    CitySettings settings = LoadCityPlan(CityPlan::Garden);
    settings.RaceCircuit = false;
    settings.Coverage = {0.8f, 0.7f, 0.7f, 0.8f};

    CitySceneOverrides overrides;
    overrides.MaxBuildings = 24;

    const CitySceneSpawnReport report = SpawnCityInWorld(
        world, settings, overrides, temp.Path(), {}, nullptr);
    ASSERT_TRUE(report.RootEntity.IsValid()) << report.Summary;
    EXPECT_FALSE(settings.RaceCircuit);

    const std::string prefix = "city_" + std::to_string(settings.Seed);
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_trees.obj")));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_stones.obj")));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_leaves.obj")));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_grass.obj")));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_houses.obj")));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_roofs.obj")));

    const auto defaultsDir = temp.Path() / "Defaults";
    for (const char* name : {"default_road", "default_building", "default_commercial", "default_roof",
                             "default_sidewalk", "default_grass", "default_stone", "default_bark",
                             "default_foliage", "default_leaves"})
    {
        EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / (std::string(name) + "_albedo.png"))) << name;
        EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / (std::string(name) + "_normal.png"))) << name;
        EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / (std::string(name) + "_roughness.png"))) << name;
        EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / (std::string(name) + ".material"))) << name;
    }
    EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / "default_tree.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / "default_stone.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / "default_leaves.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / "default_grass.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(defaultsDir / "default_house.obj"));

    // Calling EnsureCityDefaultAssets a second time reuses cached files without rewriting them.
    const CityDefaultAssets cached = EnsureCityDefaultAssets(defaultsDir, nullptr, nullptr);
    EXPECT_TRUE(cached.WrittenFiles.empty());
    EXPECT_FALSE(cached.RoadMaterial.IsNull());
    EXPECT_FALSE(cached.BuildingMaterial.IsNull());
    EXPECT_FALSE(cached.CommercialMaterial.IsNull());
    EXPECT_FALSE(cached.RoofMaterial.IsNull());
    EXPECT_FALSE(cached.SidewalkMaterial.IsNull());
    EXPECT_FALSE(cached.GrassMaterial.IsNull());
    EXPECT_FALSE(cached.FoliageMaterial.IsNull());
    EXPECT_FALSE(cached.LeavesMaterial.IsNull());
    EXPECT_FALSE(cached.TreeProp.IsNull());
    EXPECT_FALSE(cached.HouseProp.IsNull());
}

TEST(ProcgenCitiesTests, BuildingObjNonAtlasUsesFaceAlignedUvsOnAllWallsAndRoofs)
{
    BuildingLot lot{};
    lot.Id = 7u;
    lot.Zone = ZoneType::Residential;
    const float angle = 0.52f; // ~30 degrees rotated lot
    lot.Footprint.Center = {12.0f, -8.0f};
    lot.Footprint.HalfWidth = 6.0f;
    lot.Footprint.HalfDepth = 5.0f;
    lot.Footprint.AxisU = {std::cos(angle), std::sin(angle)};
    lot.Footprint.AxisV = {-std::sin(angle), std::cos(angle)};

    BuildingGrammarParams params{};
    params.ResidentialMinFloors = 3;
    params.ResidentialMaxFloors = 3;
    params.EnableRoofVariety = true;

    GeneratedBuilding flatBldg{};
    bool foundFlat = false;
    for (std::uint32_t seed = 1u; seed < 50u; ++seed)
    {
        GeneratedBuilding candidate = GenerateBuilding(lot, params, seed);
        if (candidate.Roof == RoofType::Flat && candidate.Mesh.IsValid())
        {
            flatBldg = std::move(candidate);
            foundFlat = true;
            break;
        }
    }
    ASSERT_TRUE(foundFlat);

    Mathematics::Vector3 bMin{}, bMax{};
    const std::string obj = BuildBuildingObj(
        flatBldg, lot.Footprint.Center, bMin, bMax, /*useAtlas=*/false);

    std::vector<Mathematics::Vector2> uvs;
    std::vector<Mathematics::Vector3> norms;
    std::istringstream in(obj);
    std::string line;
    while (std::getline(in, line))
    {
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "vt")
        {
            float u = 0.0f, v = 0.0f;
            ls >> u >> v;
            uvs.emplace_back(u, v);
        }
        else if (tag == "vn")
        {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            ls >> x >> y >> z;
            norms.emplace_back(x, y, z);
        }
    }
    ASSERT_EQ(uvs.size(), norms.size());
    ASSERT_GT(uvs.size(), 12u);

    auto checkSpread = [](float minVal, float maxVal, const char* label) {
        EXPECT_GT(maxVal - minVal, 0.25f) << label;
    };

    float roofMinU = 1e9f, roofMaxU = -1e9f, roofMinV = 1e9f, roofMaxV = -1e9f;
    int roofVerts = 0;
    struct WallGroup
    {
        Mathematics::Vector3 Normal;
        float MinU = 1e9f, MaxU = -1e9f, MinV = 1e9f, MaxV = -1e9f;
    };
    std::vector<WallGroup> walls;

    for (std::size_t i = 0; i < norms.size(); ++i)
    {
        const auto& n = norms[i];
        const auto& uv = uvs[i];
        if (n.y > 0.75f)
        {
            ++roofVerts;
            roofMinU = std::min(roofMinU, uv.x);
            roofMaxU = std::max(roofMaxU, uv.x);
            roofMinV = std::min(roofMinV, uv.y);
            roofMaxV = std::max(roofMaxV, uv.y);
        }
        else if (std::abs(n.y) < 0.25f)
        {
            bool matched = false;
            for (auto& g : walls)
            {
                if (Mathematics::Vector3::Dot(g.Normal, n) > 0.98f)
                {
                    g.MinU = std::min(g.MinU, uv.x);
                    g.MaxU = std::max(g.MaxU, uv.x);
                    g.MinV = std::min(g.MinV, uv.y);
                    g.MaxV = std::max(g.MaxV, uv.y);
                    matched = true;
                    break;
                }
            }
            if (!matched)
                walls.push_back({n, uv.x, uv.x, uv.y, uv.y});
        }
    }

    ASSERT_GT(roofVerts, 0);
    checkSpread(roofMinU, roofMaxU, "flat roof U");
    checkSpread(roofMinV, roofMaxV, "flat roof V");
    ASSERT_GE(walls.size(), 4u);
    for (std::size_t i = 0; i < walls.size(); ++i)
    {
        checkSpread(walls[i].MinU, walls[i].MaxU, "wall U");
        checkSpread(walls[i].MinV, walls[i].MaxV, "wall V");
    }
}

TEST(ProcgenCitiesTests, FlatCityAppliesFiveMillimeterGroundClearanceAndSmoothHillsTerrain)
{
    // 1. Flat city: 5mm clearance above y=0 and split building roofs/windows/trim when overriding material.
    {
        const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-city-flat-lift"));
        ECS::World world;
        CitySettings settings = LoadCityPlan(CityPlan::Downtown);
        settings.RaceCircuit = false;
        CitySceneOverrides overrides;
        overrides.MaxBuildings = 12;
        overrides.BuildingMaterialAsset = GUID::Derive(GUID::Null(), "test-override-mat");

        const CitySceneSpawnReport report = SpawnCityInWorld(world, settings, overrides, temp.Path(), {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid()) << report.Summary;

        const std::string prefix = "city_" + std::to_string(settings.Seed);
        EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_building_roofs.obj")));
        EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_building_windows.obj")));
        EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / (prefix + "_building_trim.obj")));

        bool sawDrivingSurface = false;
        bool sawBuilding = false;
        world.Query<ECS::Read<Components::Name>, ECS::Read<Components::Transform>>().Each(
            [&](ECS::EntityHandle, const Components::Name& name, const Components::Transform& xf) {
                const std::string_view label(name.value);
                if (label == "Driving Surface")
                {
                    sawDrivingSurface = true;
                    EXPECT_NEAR(static_cast<float>(xf.Position.Y) + 0.5f, kGroundClearance, 1e-4f);
                }
                else if (label.rfind("Building_", 0) == 0)
                {
                    sawBuilding = true;
                    EXPECT_NEAR(static_cast<float>(xf.Position.Y), kGroundClearance, 1e-4f);
                }
            });
        EXPECT_TRUE(sawDrivingSurface);
        EXPECT_TRUE(sawBuilding);
    }

    // 2. Hills circuit: shared-vertex indexed terrain mesh with smooth non-axis-aligned normals.
    {
        const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("procgen-city-smooth-hills"));
        ECS::World world;
        CitySettings settings = LoadCityPlan(CityPlan::RaceTrack);
        settings.Terrain = TrackTerrain::Hills;
        CitySceneOverrides overrides;
        overrides.MaxBuildings = 8;

        const CitySceneSpawnReport report = SpawnCityInWorld(world, settings, overrides, temp.Path(), {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid()) << report.Summary;

        std::filesystem::path landscapePath;
        for (const auto& file : report.WrittenFiles)
        {
            if (file.filename().string().find("_landscape.obj") != std::string::npos)
            {
                landscapePath = file;
                break;
            }
        }
        ASSERT_FALSE(landscapePath.empty());
        std::ifstream in(landscapePath);
        ASSERT_TRUE(in.is_open());

        std::size_t vertCount = 0;
        std::size_t faceCount = 0;
        std::size_t slopedNorms = 0;
        std::string line;
        while (std::getline(in, line))
        {
            if (line.rfind("v ", 0) == 0)
                ++vertCount;
            else if (line.rfind("f ", 0) == 0)
                ++faceCount;
            else if (line.rfind("vn ", 0) == 0)
            {
                std::istringstream ls(line.substr(3));
                float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                ls >> nx >> ny >> nz;
                if (ny < 0.99f)
                    ++slopedNorms;
            }
        }
        ASSERT_GT(vertCount, 6000u);
        EXPECT_GT(faceCount * 3u, vertCount * 4u);
        EXPECT_GT(slopedNorms, 100u);
    }
}

TEST(ProcgenCitySpawnerTests, MeshBuilderIncludesVariedGeometryAndReactsToIntAndFloatEdits)
{
    Components::ProcgenCity base{};
    EXPECT_FLOAT_EQ(base.RoadThickness, 0.02f);
    base.Seed = 2026u;
    base.WorldRadius = 110.0f;
    base.FloorHeight = 3.2f;
    base.CommercialMaxFloors = 8;
    base.ResidentialMaxFloors = 4;
    base.MaxBuildings = 24;

    const ProcgenCityCpuMesh meshA = BuildProcgenCity(base);
    const ProcgenCityCpuMesh meshARepeat = BuildProcgenCity(base);
    ASSERT_NE(meshA.CpuMesh, nullptr);
    ASSERT_NE(meshARepeat.CpuMesh, nullptr);
    EXPECT_GE(meshA.LocalBounds.center.y - meshA.LocalBounds.halfExtents.y, 0.0049f);
    EXPECT_EQ(meshA.Revision, meshARepeat.Revision);
    EXPECT_EQ(meshA.CpuMesh->Vertices.size(), meshARepeat.CpuMesh->Vertices.size());
    EXPECT_EQ(meshA.CpuMesh->Indices.size(), meshARepeat.CpuMesh->Indices.size());

    // Int edit (MaxBuildings) changes revision and geometry deterministically.
    const CityGenerationResult baseCity = GenerateCityPipeline(ToCitySettings(base));
    ASSERT_GT(baseCity.Buildings.size(), 1u);
    Components::ProcgenCity intEdited = base;
    intEdited.MaxBuildings = 1;
    const ProcgenCityCpuMesh meshInt = BuildProcgenCity(intEdited);
    ASSERT_NE(meshInt.CpuMesh, nullptr);
    EXPECT_NE(meshInt.Revision, meshA.Revision);
    EXPECT_NE(meshInt.CpuMesh->Indices.size(), meshA.CpuMesh->Indices.size());

    // Float edit (FloorHeight) changes revision and building height bounds deterministically.
    Components::ProcgenCity floatEdited = base;
    floatEdited.FloorHeight = 5.0f;
    const ProcgenCityCpuMesh meshFloat = BuildProcgenCity(floatEdited);
    ASSERT_NE(meshFloat.CpuMesh, nullptr);
    EXPECT_NE(meshFloat.Revision, meshA.Revision);
    EXPECT_GT(meshFloat.LocalBounds.halfExtents.y, meshA.LocalBounds.halfExtents.y);

    // Park trees/canopies and pitched roofs yield sloped/non-axis-aligned normals.
    bool sawSlopedNormal = false;
    for (const auto& v : meshA.CpuMesh->Vertices)
    {
        const float nLen = std::sqrt(
            v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-3f);
        if (std::fabs(v.Normal[1]) > 0.15f && std::fabs(v.Normal[1]) < 0.95f)
            sawSlopedNormal = true;
    }
    EXPECT_TRUE(sawSlopedNormal);
}

} // namespace
} // namespace GameEngine::ProcgenCities
