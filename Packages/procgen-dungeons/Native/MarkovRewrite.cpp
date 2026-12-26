#include "MarkovRewrite.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace GameEngine::ProcgenDungeons
{
namespace
{

Grid2D<int> RotateClockwise90(const Grid2D<int>& source)
{
    const int srcW = source.GetWidth();
    const int srcH = source.GetHeight();
    Grid2D<int> rotated(srcH, srcW, 0);
    for (int y = 0; y < srcH; ++y)
    {
        for (int x = 0; x < srcW; ++x)
        {
            rotated.At(srcH - 1 - y, x) = source.At(x, y);
        }
    }
    return rotated;
}

struct PatternVariant
{
    Grid2D<int> Input;
    Grid2D<int> Output;
};

struct CompiledRule
{
    std::size_t OriginalIndex = 0;
    int Priority = 0;
    double Weight = 1.0;
    std::vector<PatternVariant> Variants;
};

bool VariantAlreadyExists(const std::vector<PatternVariant>& list,
                          const Grid2D<int>& input,
                          const Grid2D<int>& output)
{
    for (const PatternVariant& existing : list)
    {
        if (existing.Input == input && existing.Output == output)
            return true;
    }
    return false;
}

std::vector<CompiledRule> CompileRules(const std::vector<MarkovRule>& rules)
{
    std::vector<CompiledRule> compiled;
    compiled.reserve(rules.size());

    for (std::size_t i = 0; i < rules.size(); ++i)
    {
        const MarkovRule& rule = rules[i];
        if (rule.Input.IsEmpty() || rule.Output.IsEmpty())
            continue;
        if (rule.Input.GetWidth() != rule.Output.GetWidth() ||
            rule.Input.GetHeight() != rule.Output.GetHeight())
            continue;

        const double weight = (std::isfinite(rule.Weight) && rule.Weight > 0.0) ? rule.Weight : 0.0;
        if (weight <= 0.0)
            continue;

        CompiledRule entry;
        entry.OriginalIndex = i;
        entry.Priority = rule.Priority;
        entry.Weight = weight;

        Grid2D<int> curIn = rule.Input;
        Grid2D<int> curOut = rule.Output;
        const int rotationCount = rule.AllowRotations ? 4 : 1;
        for (int r = 0; r < rotationCount; ++r)
        {
            if (!VariantAlreadyExists(entry.Variants, curIn, curOut))
                entry.Variants.push_back({curIn, curOut});
            if (r + 1 < rotationCount)
            {
                curIn = RotateClockwise90(curIn);
                curOut = RotateClockwise90(curOut);
            }
        }

        compiled.push_back(std::move(entry));
    }

    std::stable_sort(compiled.begin(), compiled.end(),
                     [](const CompiledRule& a, const CompiledRule& b) {
                         return a.Priority < b.Priority;
                     });

    return compiled;
}

struct RuleMatch
{
    std::size_t VariantIndex = 0;
    int OriginX = 0;
    int OriginY = 0;
};

bool MatchesAt(const Grid2D<int>& grid, const Grid2D<int>& pattern, int originX, int originY)
{
    const int patW = pattern.GetWidth();
    const int patH = pattern.GetHeight();
    for (int py = 0; py < patH; ++py)
    {
        for (int px = 0; px < patW; ++px)
        {
            const int expected = pattern.At(px, py);
            if (expected == kMarkovWildcard)
                continue;
            if (grid.At(originX + px, originY + py) != expected)
                return false;
        }
    }
    return true;
}

void FindAllMatches(const Grid2D<int>& grid,
                    const CompiledRule& rule,
                    std::vector<RuleMatch>& outMatches)
{
    outMatches.clear();
    const int gridW = grid.GetWidth();
    const int gridH = grid.GetHeight();

    for (std::size_t v = 0; v < rule.Variants.size(); ++v)
    {
        const Grid2D<int>& pattern = rule.Variants[v].Input;
        const int patW = pattern.GetWidth();
        const int patH = pattern.GetHeight();
        if (patW > gridW || patH > gridH)
            continue;

        for (int y = 0; y <= gridH - patH; ++y)
        {
            for (int x = 0; x <= gridW - patW; ++x)
            {
                if (MatchesAt(grid, pattern, x, y))
                    outMatches.push_back({v, x, y});
            }
        }
    }
}

void ApplyPattern(Grid2D<int>& grid, const Grid2D<int>& outputPattern, int originX, int originY)
{
    const int patW = outputPattern.GetWidth();
    const int patH = outputPattern.GetHeight();
    for (int py = 0; py < patH; ++py)
    {
        for (int px = 0; px < patW; ++px)
        {
            const int replacement = outputPattern.At(px, py);
            if (replacement == kMarkovWildcard)
                continue;
            grid.At(originX + px, originY + py) = replacement;
        }
    }
}

} // namespace

Grid2D<int> MakeIntGrid(int width, int height, const std::vector<int>& values)
{
    Grid2D<int> grid(width, height, 0);
    const std::size_t count = std::min(grid.Data().size(), values.size());
    for (std::size_t i = 0; i < count; ++i)
        grid.Data()[i] = values[i];
    return grid;
}

MarkovResult ApplyMarkovRewrite(const Grid2D<int>& initialGrid,
                                const std::vector<MarkovRule>& rules,
                                const MarkovConfig& config)
{
    MarkovResult result;
    result.Grid = initialGrid;
    result.AppliedRuleCounts.assign(rules.size(), 0);

    if (initialGrid.IsEmpty() || rules.empty() || config.MaxIterations <= 0)
    {
        result.Converged = initialGrid.IsEmpty() || rules.empty();
        return result;
    }

    const std::vector<CompiledRule> compiled = CompileRules(rules);
    if (compiled.empty())
    {
        result.Converged = true;
        return result;
    }

    // Build contiguous priority groups from the sorted rule list.
    struct PriorityGroup
    {
        std::size_t Begin = 0;
        std::size_t End = 0;
    };
    std::vector<PriorityGroup> groups;
    for (std::size_t i = 0; i < compiled.size();)
    {
        std::size_t j = i + 1;
        while (j < compiled.size() && compiled[j].Priority == compiled[i].Priority)
            ++j;
        groups.push_back({i, j});
        i = j;
    }

    DeterministicRng rng(config.Seed);
    std::vector<std::vector<RuleMatch>> groupMatches;

    for (int iter = 0; iter < config.MaxIterations; ++iter)
    {
        bool appliedAny = false;

        for (const PriorityGroup& group : groups)
        {
            const std::size_t groupSize = group.End - group.Begin;
            groupMatches.resize(groupSize);

            double totalWeight = 0.0;
            for (std::size_t offset = 0; offset < groupSize; ++offset)
            {
                const CompiledRule& rule = compiled[group.Begin + offset];
                FindAllMatches(result.Grid, rule, groupMatches[offset]);
                if (!groupMatches[offset].empty())
                    totalWeight += rule.Weight;
            }

            if (totalWeight <= 0.0)
                continue;

            // Weighted selection among matching rules inside this priority group.
            const double pick = rng.NextUnitDouble() * totalWeight;
            double accum = 0.0;
            std::size_t chosenOffset = 0;
            for (std::size_t offset = 0; offset < groupSize; ++offset)
            {
                if (groupMatches[offset].empty())
                    continue;
                chosenOffset = offset;
                accum += compiled[group.Begin + offset].Weight;
                if (pick <= accum)
                    break;
            }

            const CompiledRule& chosenRule = compiled[group.Begin + chosenOffset];
            const std::vector<RuleMatch>& matches = groupMatches[chosenOffset];
            const RuleMatch& chosenMatch = matches[rng.NextIndex(matches.size())];

            ApplyPattern(result.Grid,
                         chosenRule.Variants[chosenMatch.VariantIndex].Output,
                         chosenMatch.OriginX,
                         chosenMatch.OriginY);

            ++result.AppliedRuleCounts[chosenRule.OriginalIndex];
            ++result.IterationsExecuted;
            appliedAny = true;
            break;
        }

        if (!appliedAny)
        {
            result.Converged = true;
            return result;
        }
    }

    result.Converged = false;
    return result;
}

std::vector<MarkovRule> BuildSampleMarkovProgram()
{
    std::vector<MarkovRule> rules;

    // Priority 0: Carve 2-step corridors outward from a growth head (2) into solid wall (0).
    MarkovRule extend;
    extend.Name = "ExtendCorridor";
    extend.Priority = 0;
    extend.Weight = 2.0;
    extend.AllowRotations = true;
    extend.Input = MakeIntGrid(3, 1, {2, 0, 0});
    extend.Output = MakeIntGrid(3, 1, {1, 1, 2});
    rules.push_back(std::move(extend));

    // Priority 1: Retire stalled growth heads into floor tiles (1).
    MarkovRule retire;
    retire.Name = "RetireHead";
    retire.Priority = 1;
    retire.Weight = 1.0;
    retire.AllowRotations = false;
    retire.Input = MakeIntGrid(1, 1, {2});
    retire.Output = MakeIntGrid(1, 1, {1});
    rules.push_back(std::move(retire));

    // Priority 2: Place doorway/feature markers (3) inside narrow 1-tile horizontal/vertical arches.
    MarkovRule feature;
    feature.Name = "PlaceArchFeature";
    feature.Priority = 2;
    feature.Weight = 1.0;
    feature.AllowRotations = true;
    feature.Input = MakeIntGrid(3, 3, {
        0, 0, 0,
        1, 1, 1,
        0, 0, 0
    });
    feature.Output = MakeIntGrid(3, 3, {
        0, 0, 0,
        1, 3, 1,
        0, 0, 0
    });
    rules.push_back(std::move(feature));

    return rules;
}

} // namespace GameEngine::ProcgenDungeons
