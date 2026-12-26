#pragma once

#include "Grid2D.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ProcgenDungeons
{

constexpr int kMarkovWildcard = -1;

// Ordered probabilistic 2D subgrid pattern rewrite rule.
// Rules with lower Priority values execute before rules with higher values.
// Within the highest-priority group that has at least one match, a matching rule
// is chosen according to Weight and applied at one randomly selected match location.
struct MarkovRule
{
    std::string Name;
    int Priority = 0;
    double Weight = 1.0;
    bool AllowRotations = true;
    Grid2D<int> Input;
    Grid2D<int> Output;
};

struct MarkovConfig
{
    int MaxIterations = 256;
    std::uint64_t Seed = 1337u;
};

struct MarkovResult
{
    Grid2D<int> Grid;
    int IterationsExecuted = 0;
    bool Converged = false;
    std::vector<int> AppliedRuleCounts;
};

// Executes ordered probabilistic 2D grid rewrite rules until no rule matches
// or MaxIterations is reached.
MarkovResult ApplyMarkovRewrite(const Grid2D<int>& initialGrid,
                                const std::vector<MarkovRule>& rules,
                                const MarkovConfig& config);

// Builds a sample dungeon growth/detailing Markov rewrite program:
//   0 = Wall, 1 = Floor, 2 = GrowthHead, 3 = Door/Feature
std::vector<MarkovRule> BuildSampleMarkovProgram();

// Helper to create a small Grid2D<int> from row-major values.
Grid2D<int> MakeIntGrid(int width, int height, const std::vector<int>& values);

} // namespace GameEngine::ProcgenDungeons
