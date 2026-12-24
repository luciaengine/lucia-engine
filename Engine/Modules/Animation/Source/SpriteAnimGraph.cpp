#include "Animation/SpriteAnimGraph.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Animation
{

const SpriteGraphState* SpriteAnimGraph::FindState(std::string_view name) const
{
    for (const auto& state : States)
    {
        if (state.Name == name)
            return &state;
    }
    return nullptr;
}

nlohmann::json SpriteAnimGraph::SaveToJson() const
{
    using nlohmann::json;
    json doc;
    doc["entryState"] = EntryState;

    json params = json::array();
    for (const auto& p : Parameters)
        params.push_back({{"name", p.Name}, {"type", static_cast<int>(p.Type)}, {"defaultValue", p.DefaultValue}});
    doc["parameters"] = std::move(params);

    json states = json::array();
    for (const auto& s : States)
    {
        states.push_back({{"name", s.Name},
                          {"animationName", s.AnimationName},
                          {"speedScale", s.SpeedScale},
                          {"loop", s.Loop},
                          {"flipX", s.FlipX},
                          {"flipY", s.FlipY}});
    }
    doc["states"] = std::move(states);

    json transitions = json::array();
    for (const auto& t : Transitions)
    {
        json conds = json::array();
        for (const auto& c : t.Conditions)
            conds.push_back({{"parameter", c.Parameter}, {"op", static_cast<int>(c.Op)}, {"threshold", c.Threshold}});
        transitions.push_back({{"fromState", t.FromState},
                               {"toState", t.ToState},
                               {"hasExitTime", t.HasExitTime},
                               {"normalizedExitTime", t.NormalizedExitTime},
                               {"priority", t.Priority},
                               {"conditions", std::move(conds)}});
    }
    doc["transitions"] = std::move(transitions);
    return doc;
}

bool SpriteAnimGraph::LoadFromJson(const nlohmann::json& doc, SpriteAnimGraph& outGraph, std::string* outError)
{
    if (!doc.is_object())
    {
        if (outError)
            *outError = "SpriteAnimGraph JSON root must be an object";
        return false;
    }

    SpriteAnimGraph graph;
    graph.EntryState = doc.value("entryState", std::string{});

    if (doc.contains("parameters") && doc["parameters"].is_array())
    {
        for (const auto& p : doc["parameters"])
        {
            if (!p.is_object())
                continue;
            SpriteGraphParamDef def{};
            def.Name = p.value("name", std::string{});
            def.Type = static_cast<SpriteGraphParamType>(p.value("type", 0));
            def.DefaultValue = p.value("defaultValue", 0.0f);
            graph.Parameters.push_back(std::move(def));
        }
    }

    if (doc.contains("states") && doc["states"].is_array())
    {
        for (const auto& s : doc["states"])
        {
            if (!s.is_object())
                continue;
            SpriteGraphState state{};
            state.Name = s.value("name", std::string{});
            state.AnimationName = s.value("animationName", state.Name);
            state.SpeedScale = s.value("speedScale", 1.0f);
            state.Loop = s.value("loop", true);
            state.FlipX = s.value("flipX", false);
            state.FlipY = s.value("flipY", false);
            graph.States.push_back(std::move(state));
        }
    }

    if (doc.contains("transitions") && doc["transitions"].is_array())
    {
        for (const auto& t : doc["transitions"])
        {
            if (!t.is_object())
                continue;
            SpriteGraphTransition tr{};
            tr.FromState = t.value("fromState", std::string{});
            tr.ToState = t.value("toState", std::string{});
            tr.HasExitTime = t.value("hasExitTime", false);
            tr.NormalizedExitTime = t.value("normalizedExitTime", 1.0f);
            tr.Priority = t.value("priority", 0);
            if (t.contains("conditions") && t["conditions"].is_array())
            {
                for (const auto& c : t["conditions"])
                {
                    if (!c.is_object())
                        continue;
                    SpriteGraphCondition cond{};
                    cond.Parameter = c.value("parameter", std::string{});
                    cond.Op = static_cast<SpriteGraphCompareOp>(c.value("op", static_cast<int>(SpriteGraphCompareOp::IfTrue)));
                    cond.Threshold = c.value("threshold", 0.0f);
                    tr.Conditions.push_back(std::move(cond));
                }
            }
            graph.Transitions.push_back(std::move(tr));
        }
    }

    outGraph = std::move(graph);
    return true;
}

SpriteAnimGraphInstance::SpriteAnimGraphInstance(const SpriteAnimGraph* graph)
{
    BindGraph(graph);
}

void SpriteAnimGraphInstance::BindGraph(const SpriteAnimGraph* graph)
{
    m_Graph = graph;
    m_Params.clear();
    if (m_Graph)
    {
        for (const auto& p : m_Graph->Parameters)
            m_Params[p.Name] = p.DefaultValue;
    }
    Reset();
}

void SpriteAnimGraphInstance::Reset(std::string_view stateName)
{
    m_StateTimeSeconds = 0.0f;
    if (!m_Graph)
    {
        m_CurrentState.clear();
        return;
    }
    if (!stateName.empty() && m_Graph->FindState(stateName))
    {
        m_CurrentState = std::string(stateName);
        return;
    }
    if (!m_Graph->EntryState.empty() && m_Graph->FindState(m_Graph->EntryState))
    {
        m_CurrentState = m_Graph->EntryState;
        return;
    }
    m_CurrentState = m_Graph->States.empty() ? std::string{} : m_Graph->States.front().Name;
}

void SpriteAnimGraphInstance::SetBool(const std::string& name, bool value) { m_Params[name] = value ? 1.0f : 0.0f; }
void SpriteAnimGraphInstance::SetInt(const std::string& name, int32 value) { m_Params[name] = static_cast<float32>(value); }
void SpriteAnimGraphInstance::SetFloat(const std::string& name, float32 value) { m_Params[name] = value; }
void SpriteAnimGraphInstance::SetTrigger(const std::string& name) { m_Params[name] = 1.0f; }

bool SpriteAnimGraphInstance::GetBool(const std::string& name) const { return GetFloat(name) > 0.5f; }
int32 SpriteAnimGraphInstance::GetInt(const std::string& name) const { return static_cast<int32>(std::lround(GetFloat(name))); }

float32 SpriteAnimGraphInstance::GetFloat(const std::string& name) const
{
    const auto it = m_Params.find(name);
    return it == m_Params.end() ? 0.0f : it->second;
}

const SpriteGraphState* SpriteAnimGraphInstance::CurrentState() const
{
    return m_Graph ? m_Graph->FindState(m_CurrentState) : nullptr;
}

bool SpriteAnimGraphInstance::EvaluateCondition(const SpriteGraphCondition& cond) const
{
    const float32 val = GetFloat(cond.Parameter);
    switch (cond.Op)
    {
        case SpriteGraphCompareOp::Equal: return std::abs(val - cond.Threshold) <= 1e-4f;
        case SpriteGraphCompareOp::NotEqual: return std::abs(val - cond.Threshold) > 1e-4f;
        case SpriteGraphCompareOp::Greater: return val > cond.Threshold;
        case SpriteGraphCompareOp::GreaterOrEqual: return val >= cond.Threshold;
        case SpriteGraphCompareOp::Less: return val < cond.Threshold;
        case SpriteGraphCompareOp::LessOrEqual: return val <= cond.Threshold;
        case SpriteGraphCompareOp::IfTrue: return val > 0.5f;
        case SpriteGraphCompareOp::IfFalse: return val <= 0.5f;
    }
    return false;
}

void SpriteAnimGraphInstance::ConsumeTriggers(const SpriteGraphTransition& transition)
{
    if (!m_Graph)
        return;
    for (const auto& cond : transition.Conditions)
    {
        for (const auto& def : m_Graph->Parameters)
        {
            if (def.Name == cond.Parameter && def.Type == SpriteGraphParamType::Trigger)
                m_Params[def.Name] = 0.0f;
        }
    }
}

bool SpriteAnimGraphInstance::Update(float32 deltaSeconds, float32 currentClipDurationSeconds)
{
    if (!m_Graph || m_CurrentState.empty())
        return false;

    const SpriteGraphState* active = CurrentState();
    const float32 speed = active ? std::abs(active->SpeedScale) : 1.0f;
    if (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f)
        m_StateTimeSeconds += deltaSeconds * speed;

    const SpriteGraphTransition* best = nullptr;
    for (const auto& tr : m_Graph->Transitions)
    {
        if (!tr.FromState.empty() && tr.FromState != "*" && tr.FromState != m_CurrentState)
            continue;
        if (tr.ToState.empty() || !m_Graph->FindState(tr.ToState))
            continue;
        if (tr.HasExitTime && currentClipDurationSeconds > 1e-4f)
        {
            const float32 normalized = m_StateTimeSeconds / currentClipDurationSeconds;
            if (normalized < tr.NormalizedExitTime)
                continue;
        }
        bool allMet = true;
        for (const auto& cond : tr.Conditions)
        {
            if (!EvaluateCondition(cond))
            {
                allMet = false;
                break;
            }
        }
        if (!allMet)
            continue;
        if (!best || tr.Priority > best->Priority)
            best = &tr;
    }

    if (!best)
        return false;

    ConsumeTriggers(*best);
    m_CurrentState = best->ToState;
    m_StateTimeSeconds = 0.0f;
    return true;
}

} // namespace GameEngine::Animation
