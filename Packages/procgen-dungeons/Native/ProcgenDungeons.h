#pragma once

#include "DungeonGenerator.h"
#include "GraphChainDecomposition.h"
#include "Grid2D.h"
#include "MarkovRewrite.h"
#include "RectilinearPartition.h"
#include "RoomConfigSpace.h"
#include "WaveFunctionCollapse.h"

#include <cstdint>
#include <string>

namespace GameEngine::ProcgenDungeons
{

// Trivially copyable settings snapshot edited by the native Procgen Dungeons panel.
struct ProcgenDungeonsSettings
{
    DungeonMode Mode = DungeonMode::PoissonRooms;
    int Seed = 1337;
    int MapWidth = 40;
    int MapHeight = 26;
    int TargetRooms = 8;
    float LoopEdgeRatio = 0.25f;
    float CavernFill = 0.46f;
    int CavernIterations = 4;
    int WfcWidth = 10;
    int WfcHeight = 8;
    int MarkovIterations = 64;
    int MaxChainSize = 4;
    bool MarkDoors = true;

    bool operator==(const ProcgenDungeonsSettings&) const = default;
    void Sanitize();
};

struct ProcgenDungeonsTelemetry
{
    int RoomCount = 0;
    int EdgeCount = 0;
    int LoopEdgeCount = 0;
    int WalkableCells = 0;
    int ReachableCells = 0;
    bool FullyReachable = false;
    bool WfcSucceeded = false;
    int WfcBacktracks = 0;
    int WfcRestarts = 0;
    int MarkovIterations = 0;
    bool MarkovConverged = false;
    int ChainCount = 0;
    bool ChainsValid = false;
    int ConfigSpaceSegmentCount = 0;
    int ConfigSpaceOffsetCount = 0;
    int PartitionRectangleCount = 0;
    int PartitionTheoreticalMin = 0;
    bool PartitionValid = false;
    std::string DungeonAsciiPreview;
};

// Runs all six procedural generation and layout solvers deterministically on the
// given settings and returns combined metrics plus a compact ASCII dungeon preview.
ProcgenDungeonsTelemetry EvaluateProcgenSuite(const ProcgenDungeonsSettings& settings);

} // namespace GameEngine::ProcgenDungeons
