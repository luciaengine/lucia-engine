#pragma once

#include "Types/Types.h"

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::Animation
{

enum class SpriteGraphParamType : uint8
{
    Bool = 0,
    Int = 1,
    Float = 2,
    Trigger = 3,
};

enum class SpriteGraphCompareOp : uint8
{
    Equal = 0,
    NotEqual = 1,
    Greater = 2,
    GreaterOrEqual = 3,
    Less = 4,
    LessOrEqual = 5,
    IfTrue = 6,
    IfFalse = 7,
};

struct SpriteGraphParamDef
{
    std::string Name;
    SpriteGraphParamType Type = SpriteGraphParamType::Bool;
    float32 DefaultValue = 0.0f;
};

struct SpriteGraphCondition
{
    std::string Parameter;
    SpriteGraphCompareOp Op = SpriteGraphCompareOp::IfTrue;
    float32 Threshold = 0.0f;
};

struct SpriteGraphTransition
{
    std::string FromState; // empty or "*" matches any state
    std::string ToState;
    std::vector<SpriteGraphCondition> Conditions;
    bool HasExitTime = false;
    float32 NormalizedExitTime = 1.0f;
    int32 Priority = 0;
};

struct SpriteGraphState
{
    std::string Name;
    std::string AnimationName;
    float32 SpeedScale = 1.0f;
    bool Loop = true;
    bool FlipX = false;
    bool FlipY = false;
};

/**
 * @brief Lightweight parameter-driven state machine graph for 2D sprite
 * animations. Kept decoupled from Sprite2D and ECS so it can live cleanly in
 * the Animation module and serialize as JSON.
 */
struct SpriteAnimGraph
{
    std::string EntryState;
    std::vector<SpriteGraphParamDef> Parameters;
    std::vector<SpriteGraphState> States;
    std::vector<SpriteGraphTransition> Transitions;

    const SpriteGraphState* FindState(std::string_view name) const;
    nlohmann::json SaveToJson() const;
    static bool LoadFromJson(const nlohmann::json& doc, SpriteAnimGraph& outGraph, std::string* outError = nullptr);
};

class SpriteAnimGraphInstance
{
public:
    explicit SpriteAnimGraphInstance(const SpriteAnimGraph* graph = nullptr);

    void BindGraph(const SpriteAnimGraph* graph);
    void Reset(std::string_view stateName = {});

    void SetBool(const std::string& name, bool value);
    void SetInt(const std::string& name, int32 value);
    void SetFloat(const std::string& name, float32 value);
    void SetTrigger(const std::string& name);

    bool GetBool(const std::string& name) const;
    int32 GetInt(const std::string& name) const;
    float32 GetFloat(const std::string& name) const;

    /**
     * @brief Advances state clock and evaluates transitions by descending priority.
     * Returns true if a state transition occurred during this update.
     */
    bool Update(float32 deltaSeconds, float32 currentClipDurationSeconds = 0.0f);

    const std::string& CurrentStateName() const { return m_CurrentState; }
    const SpriteGraphState* CurrentState() const;
    float32 StateTimeSeconds() const { return m_StateTimeSeconds; }

private:
    bool EvaluateCondition(const SpriteGraphCondition& cond) const;
    void ConsumeTriggers(const SpriteGraphTransition& transition);

    const SpriteAnimGraph* m_Graph = nullptr;
    std::string m_CurrentState;
    float32 m_StateTimeSeconds = 0.0f;
    std::unordered_map<std::string, float32> m_Params;
};

} // namespace GameEngine::Animation
