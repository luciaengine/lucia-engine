#include "WaveFunctionCollapse.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <vector>

namespace GameEngine::ProcgenDungeons
{
namespace
{

constexpr std::uint64_t kRestartSeedStride = 0x517CC1B727220A95ull;

void AppendUnique(std::vector<int>& list, int value)
{
    if (std::find(list.begin(), list.end(), value) == list.end())
        list.push_back(value);
}

struct NormalizedRuleset
{
    std::size_t TileCount = 0;
    std::vector<double> Weights;
    // Allowed[dir][tileA] is a boolean lookup vector over tileB.
    std::array<std::vector<std::vector<std::uint8_t>>, kCardinalCount> Allowed;
};

NormalizedRuleset NormalizeRuleset(const WfcRuleset& ruleset)
{
    NormalizedRuleset normalized;
    normalized.TileCount = ruleset.Tiles.size();
    normalized.Weights.resize(normalized.TileCount, 0.0);

    for (std::size_t d = 0; d < kCardinalCount; ++d)
    {
        normalized.Allowed[d].assign(normalized.TileCount,
                                     std::vector<std::uint8_t>(normalized.TileCount, 0u));
    }

    for (std::size_t i = 0; i < normalized.TileCount; ++i)
    {
        const double rawWeight = ruleset.Tiles[i].Weight;
        normalized.Weights[i] = (std::isfinite(rawWeight) && rawWeight > 0.0) ? rawWeight : 0.0;
        for (std::size_t d = 0; d < kCardinalCount; ++d)
        {
            for (const int neighbor : ruleset.Tiles[i].AllowedNeighbors[d])
            {
                if (neighbor >= 0 && static_cast<std::size_t>(neighbor) < normalized.TileCount)
                {
                    normalized.Allowed[d][i][static_cast<std::size_t>(neighbor)] = 1u;
                }
            }
        }
    }

    return normalized;
}

bool TryGetNeighborCoord(int x,
                         int y,
                         CardinalDirection direction,
                         const WfcConfig& config,
                         int& outX,
                         int& outY)
{
    const IntPoint delta = DirectionOffset(direction);
    int nx = x + delta.X;
    int ny = y + delta.Y;

    if (config.WrapHorizontal)
        nx = (nx % config.Width + config.Width) % config.Width;
    else if (nx < 0 || nx >= config.Width)
        return false;

    if (config.WrapVertical)
        ny = (ny % config.Height + config.Height) % config.Height;
    else if (ny < 0 || ny >= config.Height)
        return false;

    outX = nx;
    outY = ny;
    return true;
}

struct CellDomain
{
    std::vector<std::uint8_t> Possible;
    int Count = 0;
    double SumWeights = 0.0;
    double SumWeightLogWeight = 0.0;
};

struct SolverState
{
    int Width = 0;
    int Height = 0;
    std::size_t TileCount = 0;
    std::vector<CellDomain> Cells;
    std::vector<double> WeightLogWeight;
    int PropagationSteps = 0;

    std::size_t CellIndex(int x, int y) const
    {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(Width) +
               static_cast<std::size_t>(x);
    }

    bool RemoveTile(std::size_t cellIndex, int tile, const NormalizedRuleset& rules)
    {
        CellDomain& domain = Cells[cellIndex];
        if (!domain.Possible[static_cast<std::size_t>(tile)])
            return false;
        domain.Possible[static_cast<std::size_t>(tile)] = 0u;
        --domain.Count;
        domain.SumWeights -= rules.Weights[static_cast<std::size_t>(tile)];
        domain.SumWeightLogWeight -= WeightLogWeight[static_cast<std::size_t>(tile)];
        return true;
    }

    bool IsContradicted(std::size_t cellIndex) const
    {
        return Cells[cellIndex].Count <= 0;
    }

    double ComputeEntropy(std::size_t cellIndex) const
    {
        const CellDomain& domain = Cells[cellIndex];
        if (domain.Count <= 1 || domain.SumWeights <= 0.0)
            return 0.0;
        return std::log(domain.SumWeights) - (domain.SumWeightLogWeight / domain.SumWeights);
    }

    int GetCollapsedTile(std::size_t cellIndex) const
    {
        const CellDomain& domain = Cells[cellIndex];
        if (domain.Count != 1)
            return -1;
        for (std::size_t t = 0; t < TileCount; ++t)
        {
            if (domain.Possible[t])
                return static_cast<int>(t);
        }
        return -1;
    }
};

struct BacktrackFrame
{
    std::vector<CellDomain> SnapshotCells;
    std::size_t CellIndex = 0;
    std::vector<int> RemainingTiles;
};

bool Propagate(SolverState& state,
               const NormalizedRuleset& rules,
               const WfcConfig& config,
               std::deque<std::size_t>& queue,
               std::vector<std::uint8_t>& inQueue)
{
    while (!queue.empty())
    {
        const std::size_t currentIndex = queue.front();
        queue.pop_front();
        inQueue[currentIndex] = 0u;

        if (state.IsContradicted(currentIndex))
            return false;

        const int cx = static_cast<int>(currentIndex % static_cast<std::size_t>(state.Width));
        const int cy = static_cast<int>(currentIndex / static_cast<std::size_t>(state.Width));
        const CellDomain& currentDomain = state.Cells[currentIndex];

        for (std::size_t d = 0; d < kCardinalCount; ++d)
        {
            const auto direction = static_cast<CardinalDirection>(d);
            int nx = 0;
            int ny = 0;
            if (!TryGetNeighborCoord(cx, cy, direction, config, nx, ny))
                continue;

            const std::size_t neighborIndex = state.CellIndex(nx, ny);
            bool neighborChanged = false;

            for (std::size_t nt = 0; nt < rules.TileCount; ++nt)
            {
                if (!state.Cells[neighborIndex].Possible[nt])
                    continue;

                bool supported = false;
                for (std::size_t ct = 0; ct < rules.TileCount; ++ct)
                {
                    if (currentDomain.Possible[ct] && rules.Allowed[d][ct][nt])
                    {
                        supported = true;
                        break;
                    }
                }

                if (!supported)
                {
                    state.RemoveTile(neighborIndex, static_cast<int>(nt), rules);
                    neighborChanged = true;
                    ++state.PropagationSteps;
                }
            }

            if (state.IsContradicted(neighborIndex))
                return false;

            if (neighborChanged && !inQueue[neighborIndex])
            {
                queue.push_back(neighborIndex);
                inQueue[neighborIndex] = 1u;
            }
        }
    }
    return true;
}

bool SelectLowestEntropyCell(const SolverState& state,
                             DeterministicRng& rng,
                             std::size_t& outCellIndex)
{
    double bestEntropy = std::numeric_limits<double>::infinity();
    bool found = false;

    for (std::size_t i = 0; i < state.Cells.size(); ++i)
    {
        const CellDomain& domain = state.Cells[i];
        if (domain.Count <= 1)
            continue;
        const double jitter = rng.NextUnitDouble() * 1e-6;
        const double entropy = state.ComputeEntropy(i) + jitter;
        if (!found || entropy < bestEntropy)
        {
            bestEntropy = entropy;
            outCellIndex = i;
            found = true;
        }
    }
    return found;
}

std::vector<int> BuildWeightedTileOrder(const CellDomain& domain,
                                        const NormalizedRuleset& rules,
                                        DeterministicRng& rng)
{
    struct ScoredTile
    {
        int Tile = 0;
        double Key = 0.0;
    };

    std::vector<ScoredTile> candidates;
    candidates.reserve(static_cast<std::size_t>(domain.Count));
    for (std::size_t t = 0; t < rules.TileCount; ++t)
    {
        if (!domain.Possible[t])
            continue;
        const double w = rules.Weights[t];
        // Weighted random order (exponential race / Efraimidis-Spirakis key).
        const double u = std::clamp(rng.NextUnitDouble(), 1e-12, 1.0 - 1e-12);
        const double key = (w > 0.0) ? (-std::log(u) / w) : (1e9 + u);
        candidates.push_back({static_cast<int>(t), key});
    }

    std::sort(candidates.begin(), candidates.end(), [](const ScoredTile& a, const ScoredTile& b) {
        if (a.Key != b.Key)
            return a.Key < b.Key;
        return a.Tile < b.Tile;
    });

    std::vector<int> order;
    order.reserve(candidates.size());
    for (const ScoredTile& item : candidates)
        order.push_back(item.Tile);
    return order;
}

void ForceCollapseToTile(SolverState& state,
                         std::size_t cellIndex,
                         int chosenTile,
                         const NormalizedRuleset& rules,
                         std::deque<std::size_t>& queue,
                         std::vector<std::uint8_t>& inQueue)
{
    for (std::size_t t = 0; t < rules.TileCount; ++t)
    {
        if (static_cast<int>(t) != chosenTile)
            state.RemoveTile(cellIndex, static_cast<int>(t), rules);
    }
    if (!inQueue[cellIndex])
    {
        queue.push_back(cellIndex);
        inQueue[cellIndex] = 1u;
    }
}

bool RunAttempt(const NormalizedRuleset& rules,
                const WfcConfig& config,
                std::uint64_t attemptSeed,
                WfcResult& outResult)
{
    SolverState state;
    state.Width = config.Width;
    state.Height = config.Height;
    state.TileCount = rules.TileCount;
    state.WeightLogWeight.resize(rules.TileCount, 0.0);

    double totalWeight = 0.0;
    double totalWeightLogWeight = 0.0;
    for (std::size_t t = 0; t < rules.TileCount; ++t)
    {
        const double w = rules.Weights[t];
        const double wlw = (w > 0.0) ? (w * std::log(w)) : 0.0;
        state.WeightLogWeight[t] = wlw;
        totalWeight += w;
        totalWeightLogWeight += wlw;
    }

    CellDomain initialDomain;
    initialDomain.Possible.assign(rules.TileCount, 1u);
    initialDomain.Count = static_cast<int>(rules.TileCount);
    initialDomain.SumWeights = totalWeight;
    initialDomain.SumWeightLogWeight = totalWeightLogWeight;

    const std::size_t totalCells =
        static_cast<std::size_t>(config.Width) * static_cast<std::size_t>(config.Height);
    state.Cells.assign(totalCells, initialDomain);

    std::deque<std::size_t> queue;
    std::vector<std::uint8_t> inQueue(totalCells, 0u);
    DeterministicRng rng(attemptSeed);

    // Seed initial propagation for rules with zero-support tiles.
    for (std::size_t i = 0; i < totalCells; ++i)
    {
        queue.push_back(i);
        inQueue[i] = 1u;
    }
    if (!Propagate(state, rules, config, queue, inQueue))
    {
        outResult.HitContradiction = true;
        outResult.PropagationSteps += state.PropagationSteps;
        return false;
    }

    std::vector<BacktrackFrame> stack;
    const int maxBacktracks = std::max(0, config.MaxBacktracks);
    int backtracksUsed = 0;

    while (true)
    {
        std::size_t nextCell = 0;
        if (!SelectLowestEntropyCell(state, rng, nextCell))
        {
            outResult.Tiles = Grid2D<int>(config.Width, config.Height, -1);
            for (std::size_t i = 0; i < totalCells; ++i)
            {
                const int x = static_cast<int>(i % static_cast<std::size_t>(config.Width));
                const int y = static_cast<int>(i / static_cast<std::size_t>(config.Width));
                outResult.Tiles.At(x, y) = state.GetCollapsedTile(i);
            }
            outResult.PropagationSteps += state.PropagationSteps;
            outResult.BacktracksUsed += backtracksUsed;
            outResult.Succeeded = true;
            return true;
        }

        std::vector<int> candidateOrder = BuildWeightedTileOrder(state.Cells[nextCell], rules, rng);
        if (candidateOrder.empty())
        {
            outResult.HitContradiction = true;
            outResult.PropagationSteps += state.PropagationSteps;
            outResult.BacktracksUsed += backtracksUsed;
            return false;
        }

        const int chosenTile = candidateOrder.front();
        candidateOrder.erase(candidateOrder.begin());

        BacktrackFrame frame;
        if (!candidateOrder.empty())
        {
            frame.SnapshotCells = state.Cells;
            frame.CellIndex = nextCell;
            frame.RemainingTiles = std::move(candidateOrder);
            stack.push_back(std::move(frame));
        }

        queue.clear();
        std::fill(inQueue.begin(), inQueue.end(), 0u);
        ForceCollapseToTile(state, nextCell, chosenTile, rules, queue, inQueue);

        bool consistent = Propagate(state, rules, config, queue, inQueue);
        while (!consistent)
        {
            outResult.HitContradiction = true;
            if (stack.empty() || backtracksUsed >= maxBacktracks)
            {
                outResult.PropagationSteps += state.PropagationSteps;
                outResult.BacktracksUsed += backtracksUsed;
                return false;
            }

            ++backtracksUsed;
            BacktrackFrame& top = stack.back();
            state.Cells = top.SnapshotCells;
            const int fallbackTile = top.RemainingTiles.front();
            top.RemainingTiles.erase(top.RemainingTiles.begin());
            const std::size_t targetCell = top.CellIndex;
            if (top.RemainingTiles.empty())
                stack.pop_back();

            queue.clear();
            std::fill(inQueue.begin(), inQueue.end(), 0u);
            ForceCollapseToTile(state, targetCell, fallbackTile, rules, queue, inQueue);
            consistent = Propagate(state, rules, config, queue, inQueue);
        }
    }
}

} // namespace

void WfcRuleset::Clear()
{
    Tiles.clear();
}

int WfcRuleset::AddTile(const std::string& name, double weight)
{
    WfcTileRule rule;
    rule.Name = name;
    rule.Weight = weight;
    const int index = static_cast<int>(Tiles.size());
    Tiles.push_back(std::move(rule));
    return index;
}

void WfcRuleset::AllowAdjacent(int tileA, CardinalDirection direction, int tileB)
{
    const int count = static_cast<int>(Tiles.size());
    if (tileA < 0 || tileA >= count || tileB < 0 || tileB >= count)
        return;
    AppendUnique(Tiles[static_cast<std::size_t>(tileA)].AllowedNeighbors[static_cast<std::size_t>(direction)], tileB);
    const auto opposite = OppositeDirection(direction);
    AppendUnique(Tiles[static_cast<std::size_t>(tileB)].AllowedNeighbors[static_cast<std::size_t>(opposite)], tileA);
}

WfcResult SolveWaveFunctionCollapse(const WfcRuleset& ruleset, const WfcConfig& config)
{
    WfcResult result;
    if (config.Width <= 0 || config.Height <= 0 || ruleset.Tiles.empty())
        return result;

    const NormalizedRuleset rules = NormalizeRuleset(ruleset);
    const int maxRestarts = std::max(0, config.MaxRestarts);

    result.Tiles = Grid2D<int>(config.Width, config.Height, -1);

    for (int attempt = 0; attempt <= maxRestarts; ++attempt)
    {
        result.RestartsUsed = attempt;
        const std::uint64_t attemptSeed =
            config.Seed + static_cast<std::uint64_t>(attempt) * kRestartSeedStride;
        if (RunAttempt(rules, config, attemptSeed, result))
            return result;
    }

    return result;
}

bool ValidateWfcAdjacency(const WfcRuleset& ruleset, const WfcConfig& config, const Grid2D<int>& grid)
{
    if (grid.GetWidth() != config.Width || grid.GetHeight() != config.Height)
        return false;

    const NormalizedRuleset rules = NormalizeRuleset(ruleset);
    for (int y = 0; y < grid.GetHeight(); ++y)
    {
        for (int x = 0; x < grid.GetWidth(); ++x)
        {
            const int tile = grid.At(x, y);
            if (tile < 0 || static_cast<std::size_t>(tile) >= rules.TileCount)
                return false;

            for (std::size_t d = 0; d < kCardinalCount; ++d)
            {
                const auto direction = static_cast<CardinalDirection>(d);
                int nx = 0;
                int ny = 0;
                if (!TryGetNeighborCoord(x, y, direction, config, nx, ny))
                    continue;
                const int neighbor = grid.At(nx, ny);
                if (neighbor < 0 || static_cast<std::size_t>(neighbor) >= rules.TileCount)
                    return false;
                if (!rules.Allowed[d][static_cast<std::size_t>(tile)][static_cast<std::size_t>(neighbor)])
                    return false;
            }
        }
    }
    return true;
}

WfcRuleset BuildSampleDungeonWfcRuleset()
{
    WfcRuleset rules;
    const int kWall = rules.AddTile("Wall", 3.0);
    const int kFloor = rules.AddTile("Floor", 4.0);
    const int kCorridorH = rules.AddTile("CorridorH", 1.5);
    const int kCorridorV = rules.AddTile("CorridorV", 1.5);
    const int kJunction = rules.AddTile("Junction", 1.0);
    const int kPillar = rules.AddTile("Pillar", 0.6);

    const CardinalDirection kN = CardinalDirection::North;
    const CardinalDirection kE = CardinalDirection::East;
    const CardinalDirection kS = CardinalDirection::South;
    const CardinalDirection kW = CardinalDirection::West;

    // Self adjacencies for solid wall and open floor regions.
    for (const CardinalDirection dir : {kN, kE, kS, kW})
    {
        rules.AllowAdjacent(kWall, dir, kWall);
        rules.AllowAdjacent(kFloor, dir, kFloor);
        rules.AllowAdjacent(kWall, dir, kFloor);
        rules.AllowAdjacent(kFloor, dir, kPillar);
    }

    // Horizontal corridors connect East/West to floors, corridors, or junctions.
    rules.AllowAdjacent(kCorridorH, kE, kCorridorH);
    rules.AllowAdjacent(kCorridorH, kE, kFloor);
    rules.AllowAdjacent(kCorridorH, kE, kJunction);
    rules.AllowAdjacent(kCorridorH, kW, kFloor);
    rules.AllowAdjacent(kCorridorH, kW, kJunction);
    rules.AllowAdjacent(kCorridorH, kN, kWall);
    rules.AllowAdjacent(kCorridorH, kS, kWall);

    // Vertical corridors connect North/South to floors, corridors, or junctions.
    rules.AllowAdjacent(kCorridorV, kN, kCorridorV);
    rules.AllowAdjacent(kCorridorV, kN, kFloor);
    rules.AllowAdjacent(kCorridorV, kN, kJunction);
    rules.AllowAdjacent(kCorridorV, kS, kFloor);
    rules.AllowAdjacent(kCorridorV, kS, kJunction);
    rules.AllowAdjacent(kCorridorV, kE, kWall);
    rules.AllowAdjacent(kCorridorV, kW, kWall);

    // Junctions connect cleanly in all directions.
    rules.AllowAdjacent(kJunction, kN, kFloor);
    rules.AllowAdjacent(kJunction, kS, kFloor);
    rules.AllowAdjacent(kJunction, kE, kFloor);
    rules.AllowAdjacent(kJunction, kW, kFloor);

    return rules;
}

} // namespace GameEngine::ProcgenDungeons
