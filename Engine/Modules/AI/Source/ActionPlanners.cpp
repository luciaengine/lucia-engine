#include "AI/ActionPlanners.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <unordered_map>
#include <utility>

namespace GameEngine::AI
{
namespace
{

constexpr uint32 kInvalidParent = std::numeric_limits<uint32>::max();
constexpr float32 kCostEpsilon = 1.0e-6f;

struct StateKeyHash
{
    size_t operator()(const GoapWorldState& state) const noexcept
    {
        uint64 h = state.Values ^ 0x9E3779B97F4A7C15ULL;
        h ^= (state.Mask + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u));
        return static_cast<size_t>(h);
    }
};

struct SearchNode
{
    GoapWorldState State;
    float32 GCost = 0.0f;
    uint32 Parent = kInvalidParent;
    uint32 ActionIndex = 0;
};

struct OpenEntry
{
    float32 FCost = 0.0f;
    float32 GCost = 0.0f;
    uint32 NodeIndex = 0;

    bool operator>(const OpenEntry& other) const
    {
        if (std::abs(FCost - other.FCost) > kCostEpsilon)
        {
            return FCost > other.FCost;
        }
        return GCost < other.GCost;
    }
};

float32 ComputeMinCostPerBit(std::span<const GoapAction> actions)
{
    float32 minCostPerBit = std::numeric_limits<float32>::infinity();
    for (const GoapAction& action : actions)
    {
        const uint32 effectCount = static_cast<uint32>(std::popcount(action.Effects.Mask));
        if (effectCount == 0)
        {
            continue;
        }
        const float32 cost = std::max(action.Cost, 0.0f);
        minCostPerBit = std::min(minCostPerBit, cost / static_cast<float32>(effectCount));
    }
    if (!std::isfinite(minCostPerBit))
    {
        return 0.0f;
    }
    return minCostPerBit;
}

uint32 CountMismatchedBits(const GoapWorldState& state, const GoapWorldState& target)
{
    return static_cast<uint32>(std::popcount((state.Values ^ target.Values) & target.Mask));
}

std::vector<uint32> ReconstructActions(const std::vector<SearchNode>& nodes, uint32 goalNodeIndex, bool reverse)
{
    std::vector<uint32> path;
    uint32 cursor = goalNodeIndex;
    while (cursor != kInvalidParent && nodes[cursor].Parent != kInvalidParent)
    {
        path.push_back(nodes[cursor].ActionIndex);
        cursor = nodes[cursor].Parent;
    }
    if (reverse)
    {
        std::reverse(path.begin(), path.end());
    }
    return path;
}

GoapPlanResult PlanForward(const GoapWorldState& startState,
                           const GoapWorldState& goalState,
                           std::span<const GoapAction> actions,
                           uint32 maxExpansions)
{
    GoapPlanResult result;
    if (startState.Satisfies(goalState))
    {
        result.Found = true;
        return result;
    }
    if (actions.empty() || maxExpansions == 0)
    {
        return result;
    }

    const float32 minCostPerBit = ComputeMinCostPerBit(actions);
    std::vector<SearchNode> nodes;
    nodes.push_back(SearchNode{startState, 0.0f, kInvalidParent, 0});

    std::unordered_map<GoapWorldState, float32, StateKeyHash> bestG;
    bestG.emplace(startState, 0.0f);

    std::priority_queue<OpenEntry, std::vector<OpenEntry>, std::greater<OpenEntry>> openSet;
    const float32 startH = static_cast<float32>(CountMismatchedBits(startState, goalState)) * minCostPerBit;
    openSet.push(OpenEntry{startH, 0.0f, 0});

    while (!openSet.empty())
    {
        const OpenEntry currentEntry = openSet.top();
        openSet.pop();

        const GoapWorldState currentState = nodes[currentEntry.NodeIndex].State;
        const float32 currentG = nodes[currentEntry.NodeIndex].GCost;

        auto bestIt = bestG.find(currentState);
        if (bestIt != bestG.end() && currentG > bestIt->second + kCostEpsilon)
        {
            continue;
        }

        if (currentState.Satisfies(goalState))
        {
            result.Found = true;
            result.TotalCost = currentG;
            result.ActionIndices = ReconstructActions(nodes, currentEntry.NodeIndex, true);
            return result;
        }

        if (result.ExpandedNodes >= maxExpansions)
        {
            return result;
        }
        ++result.ExpandedNodes;

        for (uint32 actionIndex = 0; actionIndex < static_cast<uint32>(actions.size()); ++actionIndex)
        {
            const GoapAction& action = actions[actionIndex];
            if (!currentState.Satisfies(action.Preconditions))
            {
                continue;
            }
            if (action.ProceduralPrecondition && !action.ProceduralPrecondition(currentState))
            {
                continue;
            }

            GoapWorldState nextState = currentState;
            nextState.Apply(action.Effects);
            if (nextState == currentState)
            {
                continue;
            }

            const float32 stepCost = std::max(action.Cost, 0.0f);
            const float32 nextG = currentG + stepCost;

            auto nextIt = bestG.find(nextState);
            if (nextIt != bestG.end() && nextG + kCostEpsilon >= nextIt->second)
            {
                continue;
            }

            bestG[nextState] = nextG;
            const uint32 nextNodeIndex = static_cast<uint32>(nodes.size());
            nodes.push_back(SearchNode{nextState, nextG, currentEntry.NodeIndex, actionIndex});

            const float32 h = static_cast<float32>(CountMismatchedBits(nextState, goalState)) * minCostPerBit;
            openSet.push(OpenEntry{nextG + h, nextG, nextNodeIndex});
        }
    }

    return result;
}

GoapPlanResult PlanBackward(const GoapWorldState& startState,
                            const GoapWorldState& goalState,
                            std::span<const GoapAction> actions,
                            uint32 maxExpansions)
{
    GoapPlanResult result;
    if (startState.Satisfies(goalState))
    {
        result.Found = true;
        return result;
    }
    if (actions.empty() || maxExpansions == 0)
    {
        return result;
    }

    const float32 minCostPerBit = ComputeMinCostPerBit(actions);
    const GoapWorldState initialNeeded{goalState.Values & goalState.Mask, goalState.Mask};

    std::vector<SearchNode> nodes;
    nodes.push_back(SearchNode{initialNeeded, 0.0f, kInvalidParent, 0});

    std::unordered_map<GoapWorldState, float32, StateKeyHash> bestG;
    bestG.emplace(initialNeeded, 0.0f);

    std::priority_queue<OpenEntry, std::vector<OpenEntry>, std::greater<OpenEntry>> openSet;
    const float32 startH = static_cast<float32>(CountMismatchedBits(startState, initialNeeded)) * minCostPerBit;
    openSet.push(OpenEntry{startH, 0.0f, 0});

    while (!openSet.empty())
    {
        const OpenEntry currentEntry = openSet.top();
        openSet.pop();

        const GoapWorldState needed = nodes[currentEntry.NodeIndex].State;
        const float32 currentG = nodes[currentEntry.NodeIndex].GCost;

        auto bestIt = bestG.find(needed);
        if (bestIt != bestG.end() && currentG > bestIt->second + kCostEpsilon)
        {
            continue;
        }

        if (startState.Satisfies(needed))
        {
            result.Found = true;
            result.TotalCost = currentG;
            // Backward regression builds actions from goal back toward start, so forward order needs no reverse.
            result.ActionIndices = ReconstructActions(nodes, currentEntry.NodeIndex, false);
            return result;
        }

        if (result.ExpandedNodes >= maxExpansions)
        {
            return result;
        }
        ++result.ExpandedNodes;

        for (uint32 actionIndex = 0; actionIndex < static_cast<uint32>(actions.size()); ++actionIndex)
        {
            const GoapAction& action = actions[actionIndex];
            const uint64 overlap = action.Effects.Mask & needed.Mask;
            if (overlap == 0)
            {
                continue;
            }
            // Action must not contradict any bit currently required.
            if (((action.Effects.Values ^ needed.Values) & overlap) != 0)
            {
                continue;
            }

            // Regress remaining requirements by removing what this action satisfies.
            uint64 regressedMask = needed.Mask & ~action.Effects.Mask;
            uint64 regressedValues = needed.Values & regressedMask;

            // Preconditions must be consistent with remaining unfulfilled requirements.
            const uint64 preOverlap = regressedMask & action.Preconditions.Mask;
            if (((regressedValues ^ action.Preconditions.Values) & preOverlap) != 0)
            {
                continue;
            }

            regressedMask |= action.Preconditions.Mask;
            regressedValues = (regressedValues & ~action.Preconditions.Mask) |
                              (action.Preconditions.Values & action.Preconditions.Mask);

            const GoapWorldState regressedState{regressedValues, regressedMask};
            if (regressedState == needed)
            {
                continue;
            }

            const float32 stepCost = std::max(action.Cost, 0.0f);
            const float32 nextG = currentG + stepCost;

            auto nextIt = bestG.find(regressedState);
            if (nextIt != bestG.end() && nextG + kCostEpsilon >= nextIt->second)
            {
                continue;
            }

            bestG[regressedState] = nextG;
            const uint32 nextNodeIndex = static_cast<uint32>(nodes.size());
            nodes.push_back(SearchNode{regressedState, nextG, currentEntry.NodeIndex, actionIndex});

            const float32 h = static_cast<float32>(CountMismatchedBits(startState, regressedState)) * minCostPerBit;
            openSet.push(OpenEntry{nextG + h, nextG, nextNodeIndex});
        }
    }

    return result;
}

bool CheckHtnPreconditions(const HtnWorldState& state,
                           const GoapWorldState& flagPreconditions,
                           const std::function<bool(const HtnWorldState&)>& customPrecondition)
{
    if (!state.Flags.Satisfies(flagPreconditions))
    {
        return false;
    }
    if (customPrecondition && !customPrecondition(state))
    {
        return false;
    }
    return true;
}

struct HtnSearchContext
{
    const HtnDomain& Domain;
    uint32 MaxDepth = 32;
    uint32 MaxSteps = 4096;
    uint32 Steps = 0;
    HtnPlanResult Result;
};

bool DecomposeRecursive(HtnSearchContext& context,
                        HtnWorldState& state,
                        std::vector<HtnTaskRef>& taskStack,
                        uint32 depth)
{
    if (taskStack.empty())
    {
        return true;
    }
    if (depth > context.MaxDepth || context.Steps >= context.MaxSteps)
    {
        return false;
    }
    ++context.Steps;

    const HtnTaskRef current = taskStack.back();
    taskStack.pop_back();

    if (current.Type == HtnTaskRef::Kind::Primitive)
    {
        const HtnPrimitiveTask* task = context.Domain.GetPrimitive(current.Index);
        if (task == nullptr || !CheckHtnPreconditions(state, task->Preconditions, task->CustomPrecondition))
        {
            taskStack.push_back(current);
            return false;
        }

        const HtnWorldState savedState = state;
        state.Flags.Apply(task->Effects);
        if (task->CustomEffect)
        {
            task->CustomEffect(state);
        }

        context.Result.PrimitiveTaskIndices.push_back(current.Index);
        if (DecomposeRecursive(context, state, taskStack, depth))
        {
            return true;
        }

        // Backtrack primitive application.
        context.Result.PrimitiveTaskIndices.pop_back();
        state = savedState;
        taskStack.push_back(current);
        ++context.Result.Backtracks;
        return false;
    }

    const HtnCompoundTask* compound = context.Domain.GetCompound(current.Index);
    if (compound == nullptr)
    {
        taskStack.push_back(current);
        return false;
    }

    for (const HtnMethod& method : compound->Methods)
    {
        if (!CheckHtnPreconditions(state, method.Preconditions, method.CustomPrecondition))
        {
            continue;
        }

        const HtnWorldState savedState = state;
        const size_t savedPlanSize = context.Result.PrimitiveTaskIndices.size();
        const size_t savedStackSize = taskStack.size();

        // Push subtasks in reverse so the first subtask sits on top of the stack.
        for (auto it = method.Subtasks.rbegin(); it != method.Subtasks.rend(); ++it)
        {
            taskStack.push_back(*it);
        }

        ++context.Result.Decompositions;
        if (DecomposeRecursive(context, state, taskStack, depth + 1))
        {
            return true;
        }

        // Backtrack failed method and restore state/stack/plan before trying the next method.
        taskStack.resize(savedStackSize);
        context.Result.PrimitiveTaskIndices.resize(savedPlanSize);
        state = savedState;
        ++context.Result.Backtracks;
    }

    taskStack.push_back(current);
    return false;
}

} // namespace

void GoapWorldState::Set(uint32 bit, bool value)
{
    if (bit >= 64)
    {
        return;
    }
    const uint64 flag = 1ULL << bit;
    Mask |= flag;
    if (value)
    {
        Values |= flag;
    }
    else
    {
        Values &= ~flag;
    }
}

void GoapWorldState::Clear(uint32 bit)
{
    if (bit >= 64)
    {
        return;
    }
    const uint64 flag = 1ULL << bit;
    Mask &= ~flag;
    Values &= ~flag;
}

bool GoapWorldState::HasBit(uint32 bit) const
{
    if (bit >= 64)
    {
        return false;
    }
    return (Mask & (1ULL << bit)) != 0;
}

bool GoapWorldState::Get(uint32 bit) const
{
    if (bit >= 64)
    {
        return false;
    }
    return (Values & (1ULL << bit)) != 0;
}

bool GoapWorldState::Satisfies(const GoapWorldState& condition) const
{
    return (Values & condition.Mask) == (condition.Values & condition.Mask);
}

void GoapWorldState::Apply(const GoapWorldState& effects)
{
    Values = (Values & ~effects.Mask) | (effects.Values & effects.Mask);
    Mask |= effects.Mask;
}

GoapPlanResult GoapPlanner::Plan(const GoapWorldState& startState,
                                 const GoapWorldState& goalState,
                                 std::span<const GoapAction> actions,
                                 uint32 maxExpansions,
                                 GoapSearchMode mode)
{
    if (mode == GoapSearchMode::Backward)
    {
        return PlanBackward(startState, goalState, actions, maxExpansions);
    }
    return PlanForward(startState, goalState, actions, maxExpansions);
}

uint32 HtnDomain::AddPrimitive(HtnPrimitiveTask task)
{
    const uint32 index = static_cast<uint32>(m_Primitives.size());
    m_Primitives.push_back(std::move(task));
    return index;
}

uint32 HtnDomain::AddCompound(HtnCompoundTask task)
{
    const uint32 index = static_cast<uint32>(m_Compounds.size());
    m_Compounds.push_back(std::move(task));
    return index;
}

const HtnPrimitiveTask* HtnDomain::GetPrimitive(uint32 index) const
{
    return (index < m_Primitives.size()) ? &m_Primitives[index] : nullptr;
}

const HtnCompoundTask* HtnDomain::GetCompound(uint32 index) const
{
    return (index < m_Compounds.size()) ? &m_Compounds[index] : nullptr;
}

HtnCompoundTask* HtnDomain::GetCompound(uint32 index)
{
    return (index < m_Compounds.size()) ? &m_Compounds[index] : nullptr;
}

HtnPlanResult HtnPlanner::Plan(const HtnDomain& domain,
                               const HtnWorldState& initialState,
                               uint32 rootCompoundIndex,
                               uint32 maxDepth,
                               uint32 maxSteps)
{
    if (domain.GetCompound(rootCompoundIndex) == nullptr)
    {
        return {};
    }

    HtnSearchContext context{domain, maxDepth, maxSteps, 0, {}};
    HtnWorldState workingState = initialState;
    std::vector<HtnTaskRef> taskStack;
    taskStack.push_back(HtnTaskRef::Compound(rootCompoundIndex));

    context.Result.Found = DecomposeRecursive(context, workingState, taskStack, 0);
    if (!context.Result.Found)
    {
        context.Result.PrimitiveTaskIndices.clear();
    }
    return context.Result;
}

} // namespace GameEngine::AI
