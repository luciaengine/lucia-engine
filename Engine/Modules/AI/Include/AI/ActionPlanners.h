#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::AI
{

/// Compact 64-bit boolean world-state representation for GOAP and HTN planners.
/// `Mask` tracks which property bits are specified or required; `Values` holds their boolean values.
struct GoapWorldState
{
    uint64 Values = 0;
    uint64 Mask = 0;

    void Set(uint32 bit, bool value);
    void Clear(uint32 bit);
    bool HasBit(uint32 bit) const;
    bool Get(uint32 bit) const;

    /// Returns true when every bit set in `condition.Mask` matches `condition.Values`.
    bool Satisfies(const GoapWorldState& condition) const;

    /// Overwrites every bit specified in `effects.Mask` with `effects.Values`.
    void Apply(const GoapWorldState& effects);

    bool operator==(const GoapWorldState& other) const
    {
        return Values == other.Values && Mask == other.Mask;
    }
};

struct GoapAction
{
    std::string Name;
    float32 Cost = 1.0f;
    GoapWorldState Preconditions;
    GoapWorldState Effects;
    /// Optional runtime predicate evaluated against the current state (used in Forward mode).
    std::function<bool(const GoapWorldState&)> ProceduralPrecondition;
};

enum class GoapSearchMode : uint8
{
    Forward = 0,
    Backward = 1,
};

struct GoapPlanResult
{
    bool Found = false;
    float32 TotalCost = 0.0f;
    uint32 ExpandedNodes = 0;
    /// Indices into the actions span supplied to Plan(), ordered from first to last action.
    std::vector<uint32> ActionIndices;
};

/// Clean-room A* Goal-Oriented Action Planner supporting forward progression and backward regression.
class GoapPlanner
{
public:
    static GoapPlanResult Plan(const GoapWorldState& startState,
                               const GoapWorldState& goalState,
                               std::span<const GoapAction> actions,
                               uint32 maxExpansions = 1024,
                               GoapSearchMode mode = GoapSearchMode::Forward);
};

/// World state used by the HTN planner, combining fast 64-bit boolean flags with optional integer counters.
struct HtnWorldState
{
    GoapWorldState Flags;
    FlatMap<uint32, int32> Counters;

    void SetCounter(uint32 key, int32 value) { Counters.InsertOrAssign(key, value); }
    int32 GetCounter(uint32 key, int32 defaultValue = 0) const
    {
        const int32* found = Counters.Find(key);
        return (found != nullptr) ? *found : defaultValue;
    }
};

struct HtnTaskRef
{
    enum class Kind : uint8
    {
        Primitive = 0,
        Compound = 1,
    };

    Kind Type = Kind::Primitive;
    uint32 Index = 0;

    static HtnTaskRef Primitive(uint32 index) { return HtnTaskRef{Kind::Primitive, index}; }
    static HtnTaskRef Compound(uint32 index) { return HtnTaskRef{Kind::Compound, index}; }
};

struct HtnPrimitiveTask
{
    std::string Name;
    GoapWorldState Preconditions;
    std::function<bool(const HtnWorldState&)> CustomPrecondition;
    GoapWorldState Effects;
    std::function<void(HtnWorldState&)> CustomEffect;
};

struct HtnMethod
{
    std::string Name;
    GoapWorldState Preconditions;
    std::function<bool(const HtnWorldState&)> CustomPrecondition;
    std::vector<HtnTaskRef> Subtasks;
};

struct HtnCompoundTask
{
    std::string Name;
    /// Methods evaluated in priority order; the first whose decomposition succeeds is selected.
    std::vector<HtnMethod> Methods;
};

class HtnDomain
{
public:
    uint32 AddPrimitive(HtnPrimitiveTask task);
    uint32 AddCompound(HtnCompoundTask task);

    const HtnPrimitiveTask* GetPrimitive(uint32 index) const;
    const HtnCompoundTask* GetCompound(uint32 index) const;
    HtnCompoundTask* GetCompound(uint32 index);

    const std::vector<HtnPrimitiveTask>& GetPrimitives() const { return m_Primitives; }
    const std::vector<HtnCompoundTask>& GetCompounds() const { return m_Compounds; }

private:
    std::vector<HtnPrimitiveTask> m_Primitives;
    std::vector<HtnCompoundTask> m_Compounds;
};

struct HtnPlanResult
{
    bool Found = false;
    uint32 Decompositions = 0;
    uint32 Backtracks = 0;
    /// Indices into HtnDomain::GetPrimitives(), ordered from first to last execution step.
    std::vector<uint32> PrimitiveTaskIndices;
};

/// Clean-room recursive Hierarchical Task Network (HTN) planner with continuation backtracking.
class HtnPlanner
{
public:
    static HtnPlanResult Plan(const HtnDomain& domain,
                              const HtnWorldState& initialState,
                              uint32 rootCompoundIndex,
                              uint32 maxDepth = 32,
                              uint32 maxSteps = 4096);
};

} // namespace GameEngine::AI
