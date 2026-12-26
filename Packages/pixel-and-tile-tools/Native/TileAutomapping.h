#pragma once

#include "Types/FlatMap.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::PixelAndTileTools
{

using TileId = std::int32_t;
inline constexpr TileId kEmptyTileId = -1;

struct GridCoord
{
    int X = 0;
    int Y = 0;

    constexpr GridCoord() = default;
    constexpr GridCoord(int x, int y) : X(x), Y(y) {}

    constexpr bool operator==(const GridCoord&) const = default;
};

enum class TilePredicateOp : std::uint8_t
{
    AnyOf = 0,
    NoneOf = 1
};

struct TileRuleCondition
{
    std::string LayerName;
    GridCoord Offset;
    TilePredicateOp Op = TilePredicateOp::AnyOf;
    std::vector<TileId> TileIds;
};

struct TileRuleOutput
{
    std::string LayerName;
    GridCoord Offset;
    TileId Value = kEmptyTileId;
    bool Scatter = false;
    float Weight = 1.0f;
};

struct AutomapRule
{
    std::string Name;
    bool Enabled = true;
    float Probability = 1.0f;
    int Priority = 0;
    std::vector<TileRuleCondition> Conditions;
    std::vector<TileRuleOutput> Outputs;
};

struct CompiledTileCondition
{
    std::size_t LayerIndex = 0;
    GridCoord Offset;
    TilePredicateOp Op = TilePredicateOp::AnyOf;
    std::vector<TileId> SortedTileIds;

    bool Matches(TileId actualTile) const;
};

struct CompiledTileOutput
{
    std::size_t LayerIndex = 0;
    GridCoord Offset;
    TileId Value = kEmptyTileId;
    bool Scatter = false;
    float Weight = 1.0f;
};

struct CompiledScatterGroup
{
    std::size_t LayerIndex = 0;
    GridCoord Offset;
    std::vector<CompiledTileOutput> Candidates;
    float TotalWeight = 0.0f;
};

struct CompiledAutomapRule
{
    std::string Name;
    std::size_t OriginalIndex = 0;
    int Priority = 0;
    float Probability = 1.0f;
    GridCoord MinConditionOffset;
    GridCoord MaxConditionOffset;
    std::vector<CompiledTileCondition> Conditions;
    std::vector<CompiledTileOutput> FixedOutputs;
    std::vector<CompiledScatterGroup> ScatterGroups;
};

struct CompiledRuleSet
{
    std::vector<CompiledAutomapRule> Rules;
    std::vector<std::string> LayerNames;
    std::size_t SkippedRules = 0;
};

class TileGridLayer
{
public:
    TileGridLayer() = default;
    TileGridLayer(std::string name, int width, int height, TileId fill = kEmptyTileId);

    const std::string& Name() const { return m_Name; }
    int Width() const { return m_Width; }
    int Height() const { return m_Height; }
    const std::vector<TileId>& Cells() const { return m_Cells; }

    bool InBounds(int x, int y) const;
    TileId Get(int x, int y) const;
    bool Set(int x, int y, TileId value);
    void Fill(TileId value);

private:
    std::string m_Name;
    int m_Width = 0;
    int m_Height = 0;
    std::vector<TileId> m_Cells;
};

class TileMapDocument
{
public:
    TileMapDocument() = default;
    TileMapDocument(int width, int height);

    int Width() const { return m_Width; }
    int Height() const { return m_Height; }
    std::size_t LayerCount() const { return m_Layers.size(); }

    TileGridLayer& AddOrGetLayer(const std::string& name, TileId fill = kEmptyTileId);
    TileGridLayer* FindLayer(const std::string& name);
    const TileGridLayer* FindLayer(const std::string& name) const;
    bool TryFindLayerIndex(const std::string& name, std::size_t& outIndex) const;
    TileGridLayer& LayerAt(std::size_t index) { return m_Layers[index]; }
    const TileGridLayer& LayerAt(std::size_t index) const { return m_Layers[index]; }

private:
    int m_Width = 0;
    int m_Height = 0;
    // deque keeps TileGridLayer references/pointers stable across AddOrGetLayer calls.
    std::deque<TileGridLayer> m_Layers;
    FlatMap<std::string, std::size_t> m_LayerLookup;
};

struct AutomapRunSettings
{
    std::uint64_t Seed = 1337ull;
    bool OutOfBoundsAsEmpty = true;
    bool SnapshotInputs = true;
    bool EnableScatter = true;
};

struct AutomapResult
{
    std::size_t RulesEvaluated = 0;
    std::size_t MatchesFound = 0;
    std::size_t TilesStamped = 0;
    std::size_t ScatterChoices = 0;
};

CompiledRuleSet CompileAutomapRules(std::span<const AutomapRule> rules,
                                    const TileMapDocument& schema);
AutomapResult ApplyAutomapRules(TileMapDocument& map,
                                const CompiledRuleSet& compiled,
                                const AutomapRunSettings& settings = {});

} // namespace GameEngine::PixelAndTileTools
