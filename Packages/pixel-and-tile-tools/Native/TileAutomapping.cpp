#include "TileAutomapping.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine::PixelAndTileTools
{
namespace
{

std::uint64_t SplitMix64(std::uint64_t value)
{
    value += 0x9e3779b97f4a7c15ull;
    value = (value ^ (value >> 30u)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27u)) * 0x94d049bb133111ebull;
    return value ^ (value >> 31u);
}

std::uint64_t HashCellEvent(std::uint64_t seed,
                            std::size_t ruleIndex,
                            int x,
                            int y,
                            std::uint64_t salt)
{
    std::uint64_t h = SplitMix64(seed);
    h = SplitMix64(h ^ static_cast<std::uint64_t>(ruleIndex));
    h = SplitMix64(h ^ static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)));
    h = SplitMix64(h ^ static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)));
    return SplitMix64(h ^ salt);
}

float UnitFloatFromHash(std::uint64_t hash)
{
    constexpr double kInv53 = 1.0 / 9007199254740992.0; // 2^53
    return static_cast<float>(static_cast<double>(hash >> 11u) * kInv53);
}

float SanitizeUnitProbability(float value)
{
    if (!std::isfinite(value))
        return 1.0f;
    return std::clamp(value, 0.0f, 1.0f);
}

float SanitizeWeight(float value)
{
    if (!std::isfinite(value) || value <= 0.0f)
        return 0.0f;
    return value;
}

} // namespace

bool CompiledTileCondition::Matches(TileId actualTile) const
{
    const bool found = std::binary_search(SortedTileIds.begin(), SortedTileIds.end(), actualTile);
    return (Op == TilePredicateOp::AnyOf) ? found : !found;
}

TileGridLayer::TileGridLayer(std::string name, int width, int height, TileId fill)
    : m_Name(std::move(name)),
      m_Width(std::max(0, width)),
      m_Height(std::max(0, height)),
      m_Cells(static_cast<std::size_t>(m_Width) * static_cast<std::size_t>(m_Height), fill)
{
}

bool TileGridLayer::InBounds(int x, int y) const
{
    return x >= 0 && y >= 0 && x < m_Width && y < m_Height;
}

TileId TileGridLayer::Get(int x, int y) const
{
    if (!InBounds(x, y))
        return kEmptyTileId;
    return m_Cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_Width) + static_cast<std::size_t>(x)];
}

bool TileGridLayer::Set(int x, int y, TileId value)
{
    if (!InBounds(x, y))
        return false;
    m_Cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_Width) + static_cast<std::size_t>(x)] = value;
    return true;
}

void TileGridLayer::Fill(TileId value)
{
    std::fill(m_Cells.begin(), m_Cells.end(), value);
}

TileMapDocument::TileMapDocument(int width, int height)
    : m_Width(std::max(0, width)),
      m_Height(std::max(0, height))
{
}

TileGridLayer& TileMapDocument::AddOrGetLayer(const std::string& name, TileId fill)
{
    if (const std::size_t* existing = m_LayerLookup.Find(name))
    {
        return m_Layers[*existing];
    }

    const std::size_t index = m_Layers.size();
    m_Layers.emplace_back(name, m_Width, m_Height, fill);
    const std::string key = name;
    m_LayerLookup.InsertOrAssign(key, index);
    return m_Layers.back();
}

TileGridLayer* TileMapDocument::FindLayer(const std::string& name)
{
    const std::size_t* index = m_LayerLookup.Find(name);
    if (!index)
        return nullptr;
    return &m_Layers[*index];
}

const TileGridLayer* TileMapDocument::FindLayer(const std::string& name) const
{
    const std::size_t* index = m_LayerLookup.Find(name);
    if (!index)
        return nullptr;
    return &m_Layers[*index];
}

bool TileMapDocument::TryFindLayerIndex(const std::string& name, std::size_t& outIndex) const
{
    const std::size_t* index = m_LayerLookup.Find(name);
    if (!index)
        return false;
    outIndex = *index;
    return true;
}

CompiledRuleSet CompileAutomapRules(std::span<const AutomapRule> rules,
                                    const TileMapDocument& schema)
{
    CompiledRuleSet compiled;
    compiled.LayerNames.reserve(schema.LayerCount());
    for (std::size_t i = 0; i < schema.LayerCount(); ++i)
    {
        compiled.LayerNames.push_back(schema.LayerAt(i).Name());
    }

    for (std::size_t ruleIdx = 0; ruleIdx < rules.size(); ++ruleIdx)
    {
        const AutomapRule& rule = rules[ruleIdx];
        if (!rule.Enabled || rule.Conditions.empty() || rule.Outputs.empty())
        {
            ++compiled.SkippedRules;
            continue;
        }

        CompiledAutomapRule outRule;
        outRule.Name = rule.Name;
        outRule.OriginalIndex = ruleIdx;
        outRule.Priority = rule.Priority;
        outRule.Probability = SanitizeUnitProbability(rule.Probability);

        bool validRule = true;
        bool firstOffset = true;
        outRule.Conditions.reserve(rule.Conditions.size());
        for (const TileRuleCondition& cond : rule.Conditions)
        {
            std::size_t layerIndex = 0;
            if (!schema.TryFindLayerIndex(cond.LayerName, layerIndex))
            {
                validRule = false;
                break;
            }

            CompiledTileCondition compiledCond;
            compiledCond.LayerIndex = layerIndex;
            compiledCond.Offset = cond.Offset;
            compiledCond.Op = cond.Op;
            compiledCond.SortedTileIds = cond.TileIds;
            std::sort(compiledCond.SortedTileIds.begin(), compiledCond.SortedTileIds.end());
            compiledCond.SortedTileIds.erase(
                std::unique(compiledCond.SortedTileIds.begin(), compiledCond.SortedTileIds.end()),
                compiledCond.SortedTileIds.end());

            if (firstOffset)
            {
                outRule.MinConditionOffset = cond.Offset;
                outRule.MaxConditionOffset = cond.Offset;
                firstOffset = false;
            }
            else
            {
                outRule.MinConditionOffset.X = std::min(outRule.MinConditionOffset.X, cond.Offset.X);
                outRule.MinConditionOffset.Y = std::min(outRule.MinConditionOffset.Y, cond.Offset.Y);
                outRule.MaxConditionOffset.X = std::max(outRule.MaxConditionOffset.X, cond.Offset.X);
                outRule.MaxConditionOffset.Y = std::max(outRule.MaxConditionOffset.Y, cond.Offset.Y);
            }

            outRule.Conditions.push_back(std::move(compiledCond));
        }

        if (!validRule)
        {
            ++compiled.SkippedRules;
            continue;
        }

        for (const TileRuleOutput& output : rule.Outputs)
        {
            std::size_t layerIndex = 0;
            if (!schema.TryFindLayerIndex(output.LayerName, layerIndex))
            {
                validRule = false;
                break;
            }

            CompiledTileOutput compiledOut;
            compiledOut.LayerIndex = layerIndex;
            compiledOut.Offset = output.Offset;
            compiledOut.Value = output.Value;
            compiledOut.Scatter = output.Scatter;
            compiledOut.Weight = SanitizeWeight(output.Weight);

            if (!compiledOut.Scatter)
            {
                outRule.FixedOutputs.push_back(compiledOut);
                continue;
            }

            auto groupIt = std::find_if(
                outRule.ScatterGroups.begin(),
                outRule.ScatterGroups.end(),
                [&](const CompiledScatterGroup& group) {
                    return group.LayerIndex == compiledOut.LayerIndex && group.Offset == compiledOut.Offset;
                });
            if (groupIt == outRule.ScatterGroups.end())
            {
                CompiledScatterGroup group;
                group.LayerIndex = compiledOut.LayerIndex;
                group.Offset = compiledOut.Offset;
                group.TotalWeight = compiledOut.Weight;
                group.Candidates.push_back(compiledOut);
                outRule.ScatterGroups.push_back(std::move(group));
            }
            else
            {
                groupIt->TotalWeight += compiledOut.Weight;
                groupIt->Candidates.push_back(compiledOut);
            }
        }

        if (!validRule)
        {
            ++compiled.SkippedRules;
            continue;
        }

        compiled.Rules.push_back(std::move(outRule));
    }

    // Higher priority runs first; ties retain original declaration order.
    std::stable_sort(compiled.Rules.begin(), compiled.Rules.end(),
                     [](const CompiledAutomapRule& a, const CompiledAutomapRule& b) {
                         return a.Priority > b.Priority;
                     });
    return compiled;
}

AutomapResult ApplyAutomapRules(TileMapDocument& map,
                                const CompiledRuleSet& compiled,
                                const AutomapRunSettings& settings)
{
    AutomapResult result;
    if (map.Width() <= 0 || map.Height() <= 0 || compiled.Rules.empty())
        return result;

    // Optional immutable snapshot guarantees rule order never corrupts input predicates mid-pass.
    std::vector<TileGridLayer> inputSnapshot;
    if (settings.SnapshotInputs)
    {
        inputSnapshot.reserve(map.LayerCount());
        for (std::size_t i = 0; i < map.LayerCount(); ++i)
        {
            inputSnapshot.push_back(map.LayerAt(i));
        }
    }

    const auto readTile = [&](std::size_t layerIndex, int x, int y, bool& outInBounds) -> TileId {
        if (layerIndex >= map.LayerCount())
        {
            outInBounds = false;
            return kEmptyTileId;
        }
        const TileGridLayer& layer = settings.SnapshotInputs ? inputSnapshot[layerIndex] : map.LayerAt(layerIndex);
        outInBounds = layer.InBounds(x, y);
        return outInBounds ? layer.Get(x, y) : kEmptyTileId;
    };

    for (const CompiledAutomapRule& rule : compiled.Rules)
    {
        ++result.RulesEvaluated;
        if (rule.Probability <= 0.0f)
            continue;

        for (int anchorY = 0; anchorY < map.Height(); ++anchorY)
        {
            for (int anchorX = 0; anchorX < map.Width(); ++anchorX)
            {
                bool allMatch = true;
                for (const CompiledTileCondition& cond : rule.Conditions)
                {
                    bool inBounds = false;
                    const TileId actual = readTile(
                        cond.LayerIndex,
                        anchorX + cond.Offset.X,
                        anchorY + cond.Offset.Y,
                        inBounds);
                    if (!inBounds && !settings.OutOfBoundsAsEmpty)
                    {
                        allMatch = false;
                        break;
                    }
                    if (!cond.Matches(actual))
                    {
                        allMatch = false;
                        break;
                    }
                }
                if (!allMatch)
                    continue;

                if (rule.Probability < 1.0f)
                {
                    const float roll = UnitFloatFromHash(
                        HashCellEvent(settings.Seed, rule.OriginalIndex, anchorX, anchorY, 0xA11CEu));
                    if (roll > rule.Probability)
                        continue;
                }

                ++result.MatchesFound;

                for (const CompiledTileOutput& output : rule.FixedOutputs)
                {
                    if (output.LayerIndex >= map.LayerCount())
                        continue;
                    if (map.LayerAt(output.LayerIndex).Set(anchorX + output.Offset.X,
                                                           anchorY + output.Offset.Y,
                                                           output.Value))
                    {
                        ++result.TilesStamped;
                    }
                }

                if (!settings.EnableScatter)
                    continue;

                for (std::size_t g = 0; g < rule.ScatterGroups.size(); ++g)
                {
                    const CompiledScatterGroup& group = rule.ScatterGroups[g];
                    if (group.Candidates.empty() || group.LayerIndex >= map.LayerCount())
                        continue;

                    std::size_t chosenIndex = 0;
                    if (group.Candidates.size() > 1 && group.TotalWeight > 0.0f)
                    {
                        const std::uint64_t salt =
                            0x5CA77E2000ull + (static_cast<std::uint64_t>(g) << 16u) +
                            static_cast<std::uint64_t>(group.LayerIndex);
                        const float pick =
                            UnitFloatFromHash(HashCellEvent(settings.Seed, rule.OriginalIndex, anchorX, anchorY, salt)) *
                            group.TotalWeight;
                        float running = 0.0f;
                        for (std::size_t c = 0; c < group.Candidates.size(); ++c)
                        {
                            running += group.Candidates[c].Weight;
                            if (pick <= running || c + 1u == group.Candidates.size())
                            {
                                chosenIndex = c;
                                break;
                            }
                        }
                    }

                    const CompiledTileOutput& chosen = group.Candidates[chosenIndex];
                    if (map.LayerAt(chosen.LayerIndex).Set(anchorX + chosen.Offset.X,
                                                           anchorY + chosen.Offset.Y,
                                                           chosen.Value))
                    {
                        ++result.TilesStamped;
                        ++result.ScatterChoices;
                    }
                }
            }
        }
    }

    return result;
}

} // namespace GameEngine::PixelAndTileTools
