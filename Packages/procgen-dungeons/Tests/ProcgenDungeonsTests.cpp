#include "ProcgenDungeonComponent.h"
#include "ProcgenDungeonExtractionSystem.h"
#include "ProcgenDungeonMeshBuilder.h"
#include "ProcgenDungeonSceneSchema.h"
#include "ProcgenDungeons.h"
#include "ProcgenDungeonsSceneBuilder.h"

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

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

using namespace GameEngine::ProcgenDungeons;

namespace
{

int CountValue(const Grid2D<int>& grid, int value)
{
    int count = 0;
    for (const int cell : grid.Data())
    {
        if (cell == value)
            ++count;
    }
    return count;
}

TEST(ProcgenDungeonsTests, Wfc_SampleRulesetRespectsAdjacencyAndDeterminism)
{
    const WfcRuleset rules = BuildSampleDungeonWfcRuleset();
    WfcConfig config;
    config.Width = 12;
    config.Height = 10;
    config.Seed = 4242u;
    config.MaxRestarts = 12;
    config.MaxBacktracks = 256;

    const WfcResult first = SolveWaveFunctionCollapse(rules, config);
    ASSERT_TRUE(first.Succeeded);
    EXPECT_TRUE(ValidateWfcAdjacency(rules, config, first.Tiles));

    const WfcResult replay = SolveWaveFunctionCollapse(rules, config);
    ASSERT_TRUE(replay.Succeeded);
    EXPECT_EQ(first.Tiles, replay.Tiles);

    WfcConfig otherConfig = config;
    otherConfig.Seed = 9001u;
    const WfcResult different = SolveWaveFunctionCollapse(rules, otherConfig);
    ASSERT_TRUE(different.Succeeded);
    EXPECT_TRUE(ValidateWfcAdjacency(rules, otherConfig, different.Tiles));
    EXPECT_NE(first.Tiles, different.Tiles);
}

TEST(ProcgenDungeonsTests, Wfc_CheckerboardAndImpossibleContradiction)
{
    // Strict checkerboard: tile 0 only touches tile 1 and vice versa.
    WfcRuleset checker;
    const int a = checker.AddTile("Light", 1.0);
    const int b = checker.AddTile("Dark", 1.0);
    for (const CardinalDirection dir : {CardinalDirection::North, CardinalDirection::East,
                                        CardinalDirection::South, CardinalDirection::West})
    {
        checker.AllowAdjacent(a, dir, b);
    }

    WfcConfig checkerConfig;
    checkerConfig.Width = 8;
    checkerConfig.Height = 8;
    checkerConfig.Seed = 77u;
    checkerConfig.WrapHorizontal = true;
    checkerConfig.WrapVertical = true;

    const WfcResult checkerResult = SolveWaveFunctionCollapse(checker, checkerConfig);
    ASSERT_TRUE(checkerResult.Succeeded);
    EXPECT_TRUE(ValidateWfcAdjacency(checker, checkerConfig, checkerResult.Tiles));

    // Odd-width toroidal checkerboard is mathematically unsatisfiable and must report contradiction.
    WfcConfig oddWrapConfig = checkerConfig;
    oddWrapConfig.Width = 5;
    oddWrapConfig.Height = 5;
    oddWrapConfig.MaxRestarts = 2;
    oddWrapConfig.MaxBacktracks = 32;
    const WfcResult impossible = SolveWaveFunctionCollapse(checker, oddWrapConfig);
    EXPECT_FALSE(impossible.Succeeded);
    EXPECT_TRUE(impossible.HitContradiction);
}

TEST(ProcgenDungeonsTests, Markov_PriorityOrderingAndWildcardPassthrough)
{
    // Grid contains value 1 at (0,0) and 5 (wildcard-preserved) at (1,0).
    Grid2D<int> initial = MakeIntGrid(2, 1, {1, 5});

    MarkovRule lowPriorityConvert;
    lowPriorityConvert.Name = "ConvertOneToTwo";
    lowPriorityConvert.Priority = 1;
    lowPriorityConvert.Weight = 1.0;
    lowPriorityConvert.AllowRotations = false;
    lowPriorityConvert.Input = MakeIntGrid(2, 1, {1, kMarkovWildcard});
    lowPriorityConvert.Output = MakeIntGrid(2, 1, {2, kMarkovWildcard});

    MarkovRule highPriorityStep;
    highPriorityStep.Name = "ConvertTwoToThree";
    highPriorityStep.Priority = 0;
    highPriorityStep.Weight = 1.0;
    highPriorityStep.AllowRotations = false;
    highPriorityStep.Input = MakeIntGrid(1, 1, {2});
    highPriorityStep.Output = MakeIntGrid(1, 1, {3});

    MarkovConfig config;
    config.MaxIterations = 10;
    config.Seed = 123u;

    const MarkovResult result = ApplyMarkovRewrite(initial, {lowPriorityConvert, highPriorityStep}, config);
    EXPECT_TRUE(result.Converged);
    EXPECT_EQ(result.IterationsExecuted, 2);
    EXPECT_EQ(result.AppliedRuleCounts[0], 1);
    EXPECT_EQ(result.AppliedRuleCounts[1], 1);
    EXPECT_EQ(result.Grid.At(0, 0), 3);
    EXPECT_EQ(result.Grid.At(1, 0), 5); // Wildcard passthrough preserved
}

TEST(ProcgenDungeonsTests, Markov_RotationMatchingAndIterationCap)
{
    // Vertical pattern (2 over 0) should match horizontal rule (2 left of 0) only when rotations are allowed.
    Grid2D<int> vertical = MakeIntGrid(1, 2, {2, 0});

    MarkovRule rule;
    rule.Name = "StepHorizontal";
    rule.Priority = 0;
    rule.Weight = 1.0;
    rule.AllowRotations = false;
    rule.Input = MakeIntGrid(2, 1, {2, 0});
    rule.Output = MakeIntGrid(2, 1, {1, 2});

    MarkovConfig config;
    config.MaxIterations = 8;
    config.Seed = 99u;

    const MarkovResult noRot = ApplyMarkovRewrite(vertical, {rule}, config);
    EXPECT_TRUE(noRot.Converged);
    EXPECT_EQ(noRot.IterationsExecuted, 0);
    EXPECT_EQ(noRot.Grid, vertical);

    rule.AllowRotations = true;
    const MarkovResult withRot = ApplyMarkovRewrite(vertical, {rule}, config);
    EXPECT_TRUE(withRot.Converged);
    EXPECT_EQ(withRot.IterationsExecuted, 1);
    EXPECT_EQ(withRot.Grid.At(0, 0), 1);
    EXPECT_EQ(withRot.Grid.At(0, 1), 2);

    // Iteration cap stops an oscillating rule deterministically.
    MarkovRule flipA;
    flipA.Input = MakeIntGrid(1, 1, {0});
    flipA.Output = MakeIntGrid(1, 1, {1});
    MarkovRule flipB;
    flipB.Input = MakeIntGrid(1, 1, {1});
    flipB.Output = MakeIntGrid(1, 1, {0});
    MarkovConfig capped;
    capped.MaxIterations = 5;
    capped.Seed = 5u;
    const MarkovResult cappedResult = ApplyMarkovRewrite(MakeIntGrid(1, 1, {0}), {flipA, flipB}, capped);
    EXPECT_FALSE(cappedResult.Converged);
    EXPECT_EQ(cappedResult.IterationsExecuted, 5);
}

TEST(ProcgenDungeonsTests, Markov_SampleProgramConvergesDeterministically)
{
    Grid2D<int> grid(9, 7, 0);
    grid.At(1, 3) = 2;
    grid.At(4, 3) = 2;

    const std::vector<MarkovRule> rules = BuildSampleMarkovProgram();
    MarkovConfig config;
    config.MaxIterations = 128;
    config.Seed = 2026u;

    const MarkovResult first = ApplyMarkovRewrite(grid, rules, config);
    const MarkovResult second = ApplyMarkovRewrite(grid, rules, config);
    EXPECT_TRUE(first.Converged);
    EXPECT_GT(first.IterationsExecuted, 0);
    EXPECT_EQ(first.Grid, second.Grid);
    EXPECT_EQ(CountValue(first.Grid, 2), 0); // All growth heads retired
    EXPECT_GT(CountValue(first.Grid, 1), 0); // Corridors carved
}

TEST(ProcgenDungeonsTests, Dungeon_AllModesGuaranteeFullReachabilityAndDeterminism)
{
    const DungeonMode modes[3] = {
        DungeonMode::BspRooms,
        DungeonMode::PoissonRooms,
        DungeonMode::CellularCavern
    };
    const std::uint64_t seeds[3] = {101u, 1337u, 9009u};

    for (const DungeonMode mode : modes)
    {
        for (const std::uint64_t seed : seeds)
        {
            DungeonConfig config;
            config.Mode = mode;
            config.Width = 40;
            config.Height = 30;
            config.Seed = seed;
            config.MinRoomSize = 4;
            config.MaxRoomSize = 8;
            config.TargetRoomCount = 9;
            config.LoopEdgeRatio = 0.3f;

            const DungeonResult first = GenerateDungeon(config);
            const DungeonReachabilityStats verified = VerifyDungeonReachability(first);
            EXPECT_GT(verified.TotalWalkable, 0);
            EXPECT_TRUE(verified.FullyReachable) << "Mode=" << static_cast<int>(mode) << " Seed=" << seed;
            EXPECT_TRUE(verified.EndReachable) << "Mode=" << static_cast<int>(mode) << " Seed=" << seed;
            EXPECT_EQ(verified.ReachableWalkable, verified.TotalWalkable);
            EXPECT_FALSE(first.Rooms.empty());

            const DungeonResult replay = GenerateDungeon(config);
            EXPECT_EQ(first.Grid, replay.Grid);
            EXPECT_EQ(first.StartPoint, replay.StartPoint);
            EXPECT_EQ(first.EndPoint, replay.EndPoint);
        }
    }
}

TEST(ProcgenDungeonsTests, Dungeon_ZeroLoopRatioProducesSpanningTree)
{
    DungeonConfig config;
    config.Mode = DungeonMode::PoissonRooms;
    config.Width = 48;
    config.Height = 36;
    config.Seed = 555u;
    config.TargetRoomCount = 8;
    config.LoopEdgeRatio = 0.0f;

    const DungeonResult dungeon = GenerateDungeon(config);
    ASSERT_GE(dungeon.Rooms.size(), 2u);
    EXPECT_EQ(dungeon.Edges.size(), dungeon.Rooms.size() - 1u);
    for (const DungeonEdge& edge : dungeon.Edges)
        EXPECT_FALSE(edge.IsLoopEdge);
    EXPECT_TRUE(dungeon.Reachability.FullyReachable);
}

TEST(ProcgenDungeonsTests, ChainDecomposition_SampleGraphCompleteAndOutwardOrdered)
{
    const LevelGraph graph = BuildSampleLevelGraph();
    const ChainDecompositionResult result = DecomposeLevelGraphChains(graph, 0, 4);

    ASSERT_TRUE(result.Valid);
    EXPECT_TRUE(ValidateChainDecomposition(graph, result));
    EXPECT_GE(result.Chains.size(), 3u);
    EXPECT_EQ(result.Chains.front().Kind, ChainKind::Cycle);

    // Every edge must be assigned to exactly one chain.
    std::size_t edgeTotal = 0;
    for (const GraphChain& chain : result.Chains)
        edgeTotal += chain.Edges.size();
    EXPECT_EQ(edgeTotal, graph.Edges.size());
}

TEST(ProcgenDungeonsTests, ChainDecomposition_PureTreeAndCompleteGraphChords)
{
    LevelGraph tree;
    tree.VertexCount = 5;
    tree.AddEdge(0, 1);
    tree.AddEdge(1, 2);
    tree.AddEdge(1, 3);
    tree.AddEdge(3, 4);

    const ChainDecompositionResult treeDecomp = DecomposeLevelGraphChains(tree, 0, 3);
    ASSERT_TRUE(treeDecomp.Valid);
    EXPECT_TRUE(ValidateChainDecomposition(tree, treeDecomp));
    for (const GraphChain& chain : treeDecomp.Chains)
        EXPECT_EQ(chain.Kind, ChainKind::TreePath);

    LevelGraph complete4;
    complete4.VertexCount = 4;
    for (int i = 0; i < 4; ++i)
    {
        for (int j = i + 1; j < 4; ++j)
            complete4.AddEdge(i, j);
    }

    const ChainDecompositionResult k4Decomp = DecomposeLevelGraphChains(complete4, 0, 4);
    ASSERT_TRUE(k4Decomp.Valid);
    EXPECT_TRUE(ValidateChainDecomposition(complete4, k4Decomp));
    std::size_t k4Edges = 0;
    for (const GraphChain& chain : k4Decomp.Chains)
        k4Edges += chain.Edges.size();
    EXPECT_EQ(k4Edges, 6u);
}

TEST(ProcgenDungeonsTests, ConfigSpace_DoorAlignmentAndZeroOverlapOnAllOffsets)
{
    RoomFootprint fixedRoom = MakeRectangularRoom(6, 6);
    fixedRoom.Doors.push_back({CardinalDirection::East, 6, 2, 4, 1, 1});

    RoomFootprint movingRoom = MakeRectangularRoom(4, 5);
    movingRoom.Doors.push_back({CardinalDirection::West, 0, 1, 3, 1, 1});

    const std::vector<ConfigSpaceSegment> segments =
        ComputeRoomConfigurationSpace(fixedRoom, movingRoom);
    ASSERT_EQ(segments.size(), 1u);
    EXPECT_FALSE(segments[0].IsHorizontal);
    EXPECT_EQ(segments[0].Start, (IntPoint{6, 0}));
    EXPECT_EQ(segments[0].End, (IntPoint{6, 2}));
    EXPECT_EQ(segments[0].OffsetCount(), 3);

    for (int y = segments[0].Start.Y; y <= segments[0].End.Y; ++y)
    {
        const IntPoint offset{6, y};
        EXPECT_TRUE(segments[0].ContainsOffset(offset));
        EXPECT_FALSE(AreRoomFootprintsOverlapping(fixedRoom, movingRoom, offset));
        EXPECT_TRUE(AreDoorsAlignedAtOffset(fixedRoom.Doors[0], movingRoom.Doors[0], offset));
    }
    EXPECT_FALSE(AreDoorsAlignedAtOffset(fixedRoom.Doors[0], movingRoom.Doors[0], {6, -1}));
    EXPECT_FALSE(AreDoorsAlignedAtOffset(fixedRoom.Doors[0], movingRoom.Doors[0], {6, 3}));
}

TEST(ProcgenDungeonsTests, ConfigSpace_LShapeCarvesOutOverlappingOffsetsAndRejectsMismatch)
{
    RoomFootprint fixedRoom = MakeRectangularRoom(6, 6);
    fixedRoom.Rectangles.push_back({6, 5, 8, 6}); // Wing blocks y >= 1 for moving room height 5
    fixedRoom.Doors.push_back({CardinalDirection::East, 6, 2, 4, 2, 1});
    fixedRoom.Doors.push_back({CardinalDirection::North, 6, 1, 4, 9, 1}); // Different socket type

    RoomFootprint movingRoom = MakeRectangularRoom(4, 5);
    movingRoom.Doors.push_back({CardinalDirection::West, 0, 1, 3, 2, 1});
    movingRoom.Doors.push_back({CardinalDirection::South, 0, 1, 3, 3, 1}); // Socket mismatch (3 != 9)

    const std::vector<ConfigSpaceSegment> segments =
        ComputeRoomConfigurationSpace(fixedRoom, movingRoom);
    ASSERT_EQ(segments.size(), 1u);
    EXPECT_EQ(segments[0].Start, (IntPoint{6, 0}));
    EXPECT_EQ(segments[0].End, (IntPoint{6, 0}));
    EXPECT_FALSE(AreRoomFootprintsOverlapping(fixedRoom, movingRoom, {6, 0}));
    EXPECT_TRUE(AreRoomFootprintsOverlapping(fixedRoom, movingRoom, {6, 1}));
}

TEST(ProcgenDungeonsTests, RectilinearPartition_BasicShapesHitExactMinimumCount)
{
    // Rectangle: 0 concave -> 1 rectangle.
    const RectilinearPartitionResult rect =
        PartitionRectilinearPolygon({{0, 0}, {8, 0}, {8, 5}, {0, 5}});
    ASSERT_TRUE(rect.Valid);
    EXPECT_EQ(rect.ConcaveVertexCount, 0);
    EXPECT_EQ(rect.Rectangles.size(), 1u);
    EXPECT_EQ(rect.PolygonArea, 40);

    // L-shape: 1 concave -> 2 rectangles.
    const RectilinearPartitionResult lShape =
        PartitionRectilinearPolygon({{0, 0}, {6, 0}, {6, 3}, {3, 3}, {3, 6}, {0, 6}});
    ASSERT_TRUE(lShape.Valid);
    EXPECT_EQ(lShape.ConcaveVertexCount, 1);
    EXPECT_EQ(lShape.Rectangles.size(), 2u);
    EXPECT_EQ(lShape.PolygonArea, 27);

    // T-shape: 2 concave, 0 good chords -> 3? Wait: T has 2 concave corners sharing top horizontal chord!
    // Vertical bar [2,4]x[0,4] joined to top bar [0,6]x[4,6]. Concave at (2,4) & (4,4) -> 1 good chord -> 2 rects!
    const RectilinearPartitionResult tShape =
        PartitionRectilinearPolygon({{2, 0}, {4, 0}, {4, 4}, {6, 4}, {6, 6}, {0, 6}, {0, 4}, {2, 4}});
    ASSERT_TRUE(tShape.Valid);
    EXPECT_EQ(tShape.ConcaveVertexCount, 2);
    EXPECT_EQ(tShape.MaxIndependentSetSize, 1);
    EXPECT_EQ(tShape.TheoreticalMinimumCount, 2);
    EXPECT_EQ(tShape.Rectangles.size(), 2u);
    EXPECT_EQ(tShape.PolygonArea, 20);
}

TEST(ProcgenDungeonsTests, RectilinearPartition_CrossShapeUsesGoodChordsAndNormalizesWinding)
{
    // Plus / Cross shape (CW winding input to test auto-normalization).
    const std::vector<IntPoint> crossCW = {
        {2, 0}, {2, 2}, {0, 2}, {0, 4}, {2, 4}, {2, 6},
        {4, 6}, {4, 4}, {6, 4}, {6, 2}, {4, 2}, {4, 0}
    };
    const RectilinearPartitionResult cross = PartitionRectilinearPolygon(crossCW);
    ASSERT_TRUE(cross.Valid);
    EXPECT_EQ(cross.PolygonArea, 20);
    EXPECT_EQ(cross.ConcaveVertexCount, 4);
    EXPECT_EQ(cross.GoodChordCount, 4);
    EXPECT_EQ(cross.MaxIndependentSetSize, 2);
    EXPECT_EQ(cross.TheoreticalMinimumCount, 3);
    EXPECT_EQ(cross.Rectangles.size(), 3u);
    EXPECT_TRUE(ValidateRectilinearPartition(cross));
}

TEST(ProcgenDungeonsTests, RectilinearPartition_SamplePolygonAndRejectsNonRectilinear)
{
    const RectilinearPartitionResult sample =
        PartitionRectilinearPolygon(BuildSampleRectilinearPolygon());
    ASSERT_TRUE(sample.Valid);
    EXPECT_EQ(sample.PolygonArea, 76);
    EXPECT_EQ(sample.ConcaveVertexCount, 3);
    EXPECT_EQ(sample.Rectangles.size(), static_cast<std::size_t>(sample.TheoreticalMinimumCount));
    EXPECT_EQ(sample.Rectangles.size(), 4u);

    const RectilinearPartitionResult diagonal =
        PartitionRectilinearPolygon({{0, 0}, {4, 0}, {2, 3}});
    EXPECT_FALSE(diagonal.Valid);
}

TEST(ProcgenDungeonsTests, SuiteTelemetry_AllSixSolversReportValidMetrics)
{
    ProcgenDungeonsSettings settings;
    settings.Mode = DungeonMode::PoissonRooms;
    settings.Seed = 1337;
    const ProcgenDungeonsTelemetry telemetry = EvaluateProcgenSuite(settings);

    EXPECT_TRUE(telemetry.FullyReachable);
    EXPECT_GT(telemetry.RoomCount, 1);
    EXPECT_TRUE(telemetry.WfcSucceeded);
    EXPECT_TRUE(telemetry.MarkovConverged);
    EXPECT_TRUE(telemetry.ChainsValid);
    EXPECT_GT(telemetry.ConfigSpaceOffsetCount, 0);
    EXPECT_TRUE(telemetry.PartitionValid);
    EXPECT_EQ(telemetry.PartitionRectangleCount, telemetry.PartitionTheoreticalMin);
    EXPECT_FALSE(telemetry.DungeonAsciiPreview.empty());
}

TEST(ProcgenDungeonsTests, SpawnDungeonInWorldCreatesFloorsWallsDoorsAndMarkers)
{
    const GameEngine::TestUtils::ScopedTempDir temp(
        GameEngine::TestUtils::MakeUniqueTempDirectory("procgen-dungeons-spawn"));
    GameEngine::ECS::World world;
    ProcgenDungeonsSettings settings;
    settings.Mode = DungeonMode::PoissonRooms;
    settings.Seed = 1337;
    settings.MarkDoors = true;
    DungeonSceneOverrides overrides;

    std::size_t registeredCount = 0;
    const DungeonSceneSpawnReport report = SpawnDungeonInWorld(
        world, settings, overrides, temp.Path(),
        [&](const std::vector<std::filesystem::path>& files) { registeredCount = files.size(); },
        nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_GT(report.WalkableTiles, 0);
    EXPECT_GT(report.WallTiles, 0);
    EXPECT_GT(registeredCount, 0u);
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "dungeon_1337_floor.obj"));
    EXPECT_TRUE(std::filesystem::is_regular_file(temp.Path() / "dungeon_1337_walls.obj"));
    EXPECT_FALSE(report.Summary.empty());
}

TEST(ProcgenDungeonsTests, SpawnDungeonInWorldUsesCustomFloorWallAndDoorOverrides)
{
    const GameEngine::TestUtils::ScopedTempDir temp(
        GameEngine::TestUtils::MakeUniqueTempDirectory("procgen-dungeons-overrides"));
    GameEngine::ECS::World world;
    ProcgenDungeonsSettings settings;
    settings.Mode = DungeonMode::BspRooms;
    settings.Seed = 777;
    settings.MapWidth = 24;
    settings.MapHeight = 20;
    settings.TargetRooms = 5;
    settings.MarkDoors = true;

    const GameEngine::GUID floorGuid = GameEngine::GUID::Generate();
    const GameEngine::GUID wallGuid = GameEngine::GUID::Generate();
    const GameEngine::GUID doorGuid = GameEngine::GUID::Generate();
    const GameEngine::GUID startGuid = GameEngine::GUID::Generate();
    const GameEngine::GUID endGuid = GameEngine::GUID::Generate();
    DungeonSceneOverrides overrides;
    overrides.FloorTileAsset = floorGuid;
    overrides.WallTileAsset = wallGuid;
    overrides.DoorAsset = doorGuid;
    overrides.StartPropAsset = startGuid;
    overrides.EndPropAsset = endGuid;

    const DungeonSceneSpawnReport report = SpawnDungeonInWorld(
        world, settings, overrides, temp.Path(), nullptr, nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_EQ(report.ReplacedInstances, report.WalkableTiles + report.WallTiles + report.DoorsSpawned + 2);

    int floorMatches = 0;
    int wallMatches = 0;
    int startMatches = 0;
    int endMatches = 0;
    world.Query<GameEngine::ECS::Read<GameEngine::Components::MeshRenderer>>().Each(
        [&](GameEngine::ECS::EntityHandle, const GameEngine::Components::MeshRenderer& mr) {
            const GameEngine::GUID g = mr.modelAssetGuid.ToGuid();
            if (g == floorGuid) ++floorMatches;
            else if (g == wallGuid) ++wallMatches;
            else if (g == startGuid) ++startMatches;
            else if (g == endGuid) ++endMatches;
        });
    EXPECT_EQ(floorMatches, report.WalkableTiles);
    EXPECT_EQ(wallMatches, report.WallTiles);
    EXPECT_EQ(startMatches, 1);
    EXPECT_EQ(endMatches, 1);
}

TEST(ProcgenDungeonSpawnerTests, SchemaRoundTripPreservesFields)
{
    RegisterProcgenDungeonSceneSchemas();
    const auto* schema = GameEngine::Scene::SceneSchemaRegistry::Find("ProcgenDungeon");
    ASSERT_NE(schema, nullptr);

    GameEngine::ECS::World world;
    const GameEngine::ECS::EntityHandle src = world.CreateEntity();
    GameEngine::Components::ProcgenDungeon original{};
    original.Mode = static_cast<uint8_t>(DungeonMode::BspRooms);
    original.MarkDoors = false;
    original.CastsShadows = false;
    original.Seed = 4242;
    original.MapWidth = 36;
    original.MapHeight = 28;
    original.TargetRooms = 7;
    original.LoopEdgeRatio = 0.45f;
    original.CavernFill = 0.52f;
    original.CavernIterations = 5;
    original.TileSize = 4.0f;
    original.WallHeight = 5.0f;
    original.FloorThickness = 0.5f;
    original.Revision = 3u;
    world.AddComponentImmediate(src, original);

    std::vector<std::string> lines;
    schema->Serialize(world, src, GameEngine::Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const GameEngine::ECS::EntityHandle dst = world.CreateEntity();
    GameEngine::Scene::SceneReadContext readCtx{};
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

    const auto* loaded = world.GetComponent<GameEngine::Components::ProcgenDungeon>(dst);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Mode, original.Mode);
    EXPECT_EQ(loaded->MarkDoors, original.MarkDoors);
    EXPECT_EQ(loaded->CastsShadows, original.CastsShadows);
    EXPECT_EQ(loaded->Seed, original.Seed);
    EXPECT_EQ(loaded->MapWidth, original.MapWidth);
    EXPECT_EQ(loaded->MapHeight, original.MapHeight);
    EXPECT_EQ(loaded->TargetRooms, original.TargetRooms);
    EXPECT_NEAR(loaded->LoopEdgeRatio, original.LoopEdgeRatio, 1e-4f);
    EXPECT_NEAR(loaded->CavernFill, original.CavernFill, 1e-4f);
    EXPECT_EQ(loaded->CavernIterations, original.CavernIterations);
    EXPECT_NEAR(loaded->TileSize, original.TileSize, 1e-4f);
    EXPECT_NEAR(loaded->WallHeight, original.WallHeight, 1e-4f);
    EXPECT_NEAR(loaded->FloorThickness, original.FloorThickness, 1e-4f);
    EXPECT_EQ(loaded->Revision, original.Revision);
}

TEST(ProcgenDungeonSpawnerTests, MeshBuilderProducesValid3DGeometry)
{
    GameEngine::Components::ProcgenDungeon comp{};
    comp.Seed = 1337;
    comp.MapWidth = 28;
    comp.MapHeight = 20;
    comp.TargetRooms = 6;

    const ProcgenDungeonCpuMesh built = BuildProcgenDungeon(comp);
    ASSERT_NE(built.CpuMesh, nullptr);
    EXPECT_GT(built.CpuMesh->Vertices.size(), 24u);
    EXPECT_GT(built.CpuMesh->Indices.size(), 36u);
    EXPECT_EQ(built.CpuMesh->Indices.size() % 3u, 0u);
    EXPECT_NE(built.Revision, 0u);
    EXPECT_GT(built.LocalBounds.halfExtents.x, 0.5f);
    EXPECT_GT(built.LocalBounds.halfExtents.y, 0.5f);
    EXPECT_GT(built.LocalBounds.halfExtents.z, 0.5f);

    for (const auto idx : built.CpuMesh->Indices)
        EXPECT_LT(idx, built.CpuMesh->Vertices.size());

    for (const auto& v : built.CpuMesh->Vertices)
    {
        const float nLen = std::sqrt(
            v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-3f);
    }
}

TEST(ProcgenDungeonSpawnerTests, HeadlessExtractionResolvesExternalMesh)
{
    GameEngine::ECS::World world;
    const GameEngine::ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, GameEngine::Components::Transform{});
    GameEngine::Components::ProcgenDungeon comp{};
    comp.Seed = 999;
    comp.MapWidth = 24;
    comp.MapHeight = 18;
    comp.TargetRooms = 5;
    world.AddComponentImmediate(entity, comp);

    ProcgenDungeonExtractionSystem system(nullptr);
    system.Update(world, 1.0f / 60.0f);

    GameEngine::Engine::Renderer::ExternalProceduralMeshInfo info{};
    const bool found = GameEngine::Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProcgenDungeonProviderId, world, entity, info);
    ASSERT_TRUE(found);
    ASSERT_NE(info.CpuMesh, nullptr);
    EXPECT_FALSE(info.CpuMesh->Vertices.empty());
    EXPECT_FALSE(info.CpuMesh->Indices.empty());
    EXPECT_EQ(info.GeometryRevision, HashProcgenDungeon(comp));

    GameEngine::Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProcgenDungeonProviderId, world.GetWorldId(), entity, nullptr);
}

TEST(ProcgenDungeonSpawnerTests, MeshBuilderReactsDeterministicallyToIntAndFloatEdits)
{
    GameEngine::Components::ProcgenDungeon base{};
    base.Seed = 1337;
    base.MapWidth = 28;
    base.MapHeight = 20;
    base.TargetRooms = 5;
    base.TileSize = 2.0f;
    base.WallHeight = 3.0f;

    const ProcgenDungeonCpuMesh meshA = BuildProcgenDungeon(base);
    const ProcgenDungeonCpuMesh meshARepeat = BuildProcgenDungeon(base);
    ASSERT_NE(meshA.CpuMesh, nullptr);
    ASSERT_NE(meshARepeat.CpuMesh, nullptr);
    EXPECT_EQ(meshA.Revision, meshARepeat.Revision);
    EXPECT_EQ(meshA.CpuMesh->Indices.size(), meshARepeat.CpuMesh->Indices.size());

    GameEngine::Components::ProcgenDungeon intEdited = base;
    intEdited.TargetRooms = 10;
    const ProcgenDungeonCpuMesh meshInt = BuildProcgenDungeon(intEdited);
    ASSERT_NE(meshInt.CpuMesh, nullptr);
    EXPECT_NE(meshInt.Revision, meshA.Revision);

    GameEngine::Components::ProcgenDungeon floatEdited = base;
    floatEdited.WallHeight = 6.0f;
    const ProcgenDungeonCpuMesh meshFloat = BuildProcgenDungeon(floatEdited);
    ASSERT_NE(meshFloat.CpuMesh, nullptr);
    EXPECT_NE(meshFloat.Revision, meshA.Revision);
    EXPECT_GT(meshFloat.LocalBounds.halfExtents.y, meshA.LocalBounds.halfExtents.y);
}

} // namespace
