#include "ProcgenDungeons.h"

#include <algorithm>
#include <cstdint>

namespace GameEngine::ProcgenDungeons
{

void ProcgenDungeonsSettings::Sanitize()
{
    Seed = std::clamp(Seed, 1, 999999);
    MapWidth = std::clamp(MapWidth, 20, 120);
    MapHeight = std::clamp(MapHeight, 16, 96);
    TargetRooms = std::clamp(TargetRooms, 2, 32);
    LoopEdgeRatio = std::clamp(LoopEdgeRatio, 0.0f, 1.0f);
    CavernFill = std::clamp(CavernFill, 0.25f, 0.7f);
    CavernIterations = std::clamp(CavernIterations, 1, 8);
    WfcWidth = std::clamp(WfcWidth, 4, 24);
    WfcHeight = std::clamp(WfcHeight, 4, 20);
    MarkovIterations = std::clamp(MarkovIterations, 1, 512);
    MaxChainSize = std::clamp(MaxChainSize, 2, 10);
}

ProcgenDungeonsTelemetry EvaluateProcgenSuite(const ProcgenDungeonsSettings& rawSettings)
{
    ProcgenDungeonsSettings settings = rawSettings;
    settings.Sanitize();

    ProcgenDungeonsTelemetry telemetry;
    const std::uint64_t seed = static_cast<std::uint64_t>(settings.Seed);

    // 1. Connected Dungeon Generator
    DungeonConfig dungeonConfig;
    dungeonConfig.Mode = settings.Mode;
    dungeonConfig.Width = settings.MapWidth;
    dungeonConfig.Height = settings.MapHeight;
    dungeonConfig.Seed = seed;
    dungeonConfig.MinRoomSize = 4;
    dungeonConfig.MaxRoomSize = 9;
    dungeonConfig.TargetRoomCount = settings.TargetRooms;
    dungeonConfig.RoomPadding = 2;
    dungeonConfig.LoopEdgeRatio = settings.LoopEdgeRatio;
    dungeonConfig.CavernFillProbability = settings.CavernFill;
    dungeonConfig.CavernIterations = settings.CavernIterations;
    dungeonConfig.MarkDoors = settings.MarkDoors;

    const DungeonResult dungeon = GenerateDungeon(dungeonConfig);
    telemetry.RoomCount = static_cast<int>(dungeon.Rooms.size());
    telemetry.EdgeCount = static_cast<int>(dungeon.Edges.size());
    for (const DungeonEdge& edge : dungeon.Edges)
    {
        if (edge.IsLoopEdge)
            ++telemetry.LoopEdgeCount;
    }
    telemetry.WalkableCells = dungeon.Reachability.TotalWalkable;
    telemetry.ReachableCells = dungeon.Reachability.ReachableWalkable;
    telemetry.FullyReachable = dungeon.Reachability.FullyReachable;
    telemetry.DungeonAsciiPreview = FormatDungeonAscii(dungeon);

    // 2. Wave Function Collapse
    const WfcRuleset wfcRules = BuildSampleDungeonWfcRuleset();
    WfcConfig wfcConfig;
    wfcConfig.Width = settings.WfcWidth;
    wfcConfig.Height = settings.WfcHeight;
    wfcConfig.Seed = seed;
    wfcConfig.MaxRestarts = 12;
    wfcConfig.MaxBacktracks = 256;
    const WfcResult wfc = SolveWaveFunctionCollapse(wfcRules, wfcConfig);
    telemetry.WfcSucceeded = wfc.Succeeded;
    telemetry.WfcBacktracks = wfc.BacktracksUsed;
    telemetry.WfcRestarts = wfc.RestartsUsed;

    // 3. Markov Rewrite Rules
    Grid2D<int> markovGrid(9, 7, 0);
    markovGrid.At(1, 3) = 2; // Growth head
    markovGrid.At(4, 3) = 2;
    const std::vector<MarkovRule> markovRules = BuildSampleMarkovProgram();
    MarkovConfig markovConfig;
    markovConfig.MaxIterations = settings.MarkovIterations;
    markovConfig.Seed = seed;
    const MarkovResult markov = ApplyMarkovRewrite(markovGrid, markovRules, markovConfig);
    telemetry.MarkovIterations = markov.IterationsExecuted;
    telemetry.MarkovConverged = markov.Converged;

    // 4. Level Graph Chain Decomposition
    LevelGraph sampleGraph = BuildSampleLevelGraph();
    if (dungeon.Rooms.size() >= 2 && !dungeon.Edges.empty())
    {
        LevelGraph liveGraph;
        liveGraph.VertexCount = static_cast<int>(dungeon.Rooms.size());
        for (const DungeonEdge& edge : dungeon.Edges)
            liveGraph.AddEdge(edge.RoomA, edge.RoomB);
        const ChainDecompositionResult liveChains =
            DecomposeLevelGraphChains(liveGraph, 0, settings.MaxChainSize);
        if (liveChains.Valid)
        {
            telemetry.ChainCount = static_cast<int>(liveChains.Chains.size());
            telemetry.ChainsValid = true;
        }
    }
    if (!telemetry.ChainsValid)
    {
        const ChainDecompositionResult sampleChains =
            DecomposeLevelGraphChains(sampleGraph, 0, settings.MaxChainSize);
        telemetry.ChainCount = static_cast<int>(sampleChains.Chains.size());
        telemetry.ChainsValid = sampleChains.Valid;
    }

    // 5. Room Configuration Spaces
    RoomFootprint fixedRoom = MakeRectangularRoom(6, 6);
    fixedRoom.Rectangles.push_back({6, 4, 8, 6}); // L-wing constraining top door offsets
    fixedRoom.Doors.push_back({CardinalDirection::East, 6, 1, 4, 1, 1});
    fixedRoom.Doors.push_back({CardinalDirection::North, 6, 1, 5, 1, 1});

    RoomFootprint movingRoom = MakeRectangularRoom(4, 5);
    movingRoom.Doors.push_back({CardinalDirection::West, 0, 1, 3, 1, 1});
    movingRoom.Doors.push_back({CardinalDirection::South, 0, 1, 3, 1, 1});

    const std::vector<ConfigSpaceSegment> segments =
        ComputeRoomConfigurationSpace(fixedRoom, movingRoom);
    telemetry.ConfigSpaceSegmentCount = static_cast<int>(segments.size());
    for (const ConfigSpaceSegment& seg : segments)
        telemetry.ConfigSpaceOffsetCount += seg.OffsetCount();

    // 6. Rectilinear Polygon Partitioning
    const RectilinearPartitionResult partition =
        PartitionRectilinearPolygon(BuildSampleRectilinearPolygon());
    telemetry.PartitionRectangleCount = static_cast<int>(partition.Rectangles.size());
    telemetry.PartitionTheoreticalMin = partition.TheoreticalMinimumCount;
    telemetry.PartitionValid = partition.Valid;

    return telemetry;
}

} // namespace GameEngine::ProcgenDungeons
