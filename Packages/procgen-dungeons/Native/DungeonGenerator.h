#pragma once

#include "Grid2D.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ProcgenDungeons
{

enum class DungeonMode : std::uint8_t
{
    BspRooms = 0,
    PoissonRooms = 1,
    CellularCavern = 2
};

constexpr std::string_view DungeonModeLabel(DungeonMode mode)
{
    switch (mode)
    {
    case DungeonMode::BspRooms:
        return "BSP Rooms";
    case DungeonMode::PoissonRooms:
        return "Poisson + Delaunay/MST";
    case DungeonMode::CellularCavern:
        return "Cellular Cavern";
    }
    return "Unknown";
}

enum class DungeonCell : std::uint8_t
{
    Wall = 0,
    Floor = 1,
    Corridor = 2,
    Door = 3,
    Start = 4,
    End = 5
};

inline bool IsWalkableDungeonCell(DungeonCell cell)
{
    return cell != DungeonCell::Wall;
}

struct DungeonRoom
{
    int Id = 0;
    IntRect Bounds;
    IntPoint Center() const { return Bounds.Center(); }
};

struct DungeonEdge
{
    int RoomA = 0;
    int RoomB = 0;
    bool IsLoopEdge = false;
};

struct DungeonConfig
{
    DungeonMode Mode = DungeonMode::PoissonRooms;
    int Width = 48;
    int Height = 36;
    std::uint64_t Seed = 1337u;
    int MinRoomSize = 5;
    int MaxRoomSize = 10;
    int TargetRoomCount = 10;
    int RoomPadding = 2;
    float LoopEdgeRatio = 0.25f;
    float CavernFillProbability = 0.46f;
    int CavernIterations = 4;
    bool MarkDoors = true;

    bool operator==(const DungeonConfig&) const = default;
    void Sanitize();
};

struct DungeonReachabilityStats
{
    int TotalWalkable = 0;
    int ReachableWalkable = 0;
    bool FullyReachable = false;
    bool EndReachable = false;
};

struct DungeonResult
{
    Grid2D<DungeonCell> Grid;
    std::vector<DungeonRoom> Rooms;
    std::vector<DungeonEdge> Edges;
    IntPoint StartPoint;
    IntPoint EndPoint;
    int StartRoomId = -1;
    int EndRoomId = -1;
    DungeonReachabilityStats Reachability;
};

// Clean-room multi-mode dungeon generator (BSP rooms, Poisson rooms with
// Delaunay triangulation + MST + loop edges + A* corridors, and cellular-automata
// caverns) guaranteeing 100% walkability reachability from the start cell.
DungeonResult GenerateDungeon(const DungeonConfig& config);

// Runs BFS from dungeon.StartPoint across all walkable cells to verify connectivity.
DungeonReachabilityStats VerifyDungeonReachability(const DungeonResult& dungeon);

// Formats a compact ASCII map of the dungeon for editor previews and diagnostics.
std::string FormatDungeonAscii(const DungeonResult& dungeon);

} // namespace GameEngine::ProcgenDungeons
