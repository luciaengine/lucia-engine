#pragma once

#include "Grid2D.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ProcgenDungeons
{

// Defines a tile and its allowed neighbor lists in each cardinal direction.
// Adjacency[direction] holds the indices of tiles permitted directly adjacent in that direction.
struct WfcTileRule
{
    std::string Name;
    double Weight = 1.0;
    std::array<std::vector<int>, kCardinalCount> AllowedNeighbors;
};

struct WfcRuleset
{
    std::vector<WfcTileRule> Tiles;

    void Clear();
    int AddTile(const std::string& name, double weight = 1.0);
    // Adds a symmetric adjacency constraint: tileA has tileB in `direction`,
    // and tileB has tileA in OppositeDirection(direction).
    void AllowAdjacent(int tileA, CardinalDirection direction, int tileB);
};

struct WfcConfig
{
    int Width = 16;
    int Height = 12;
    std::uint64_t Seed = 1337u;
    int MaxRestarts = 16;
    int MaxBacktracks = 512;
    bool WrapHorizontal = false;
    bool WrapVertical = false;
};

struct WfcResult
{
    bool Succeeded = false;
    bool HitContradiction = false;
    int RestartsUsed = 0;
    int BacktracksUsed = 0;
    int PropagationSteps = 0;
    Grid2D<int> Tiles; // -1 if unsolved
};

// Weighted tile-adjacency Wave Function Collapse solver using Shannon entropy
// selection, AC-3 style arc-consistency propagation queue, deterministic RNG,
// contradiction detection, chronological backtracking, and restart fallback.
WfcResult SolveWaveFunctionCollapse(const WfcRuleset& ruleset, const WfcConfig& config);

// Verifies every adjacent cell pair in the output grid satisfies the ruleset.
bool ValidateWfcAdjacency(const WfcRuleset& ruleset, const WfcConfig& config, const Grid2D<int>& grid);

// Builds a balanced dungeon-tile ruleset (Floor, Wall, CorridorH, CorridorV, Junction, Pillar).
WfcRuleset BuildSampleDungeonWfcRuleset();

} // namespace GameEngine::ProcgenDungeons
