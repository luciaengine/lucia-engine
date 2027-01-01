#pragma once

#include "ECS/ECS.h"
#include "Mathematics/WorldPosition.h"

#include <chrono>
#include <nlohmann/json.hpp>
#include <optional>

namespace GameEngine
{
namespace Input { class InputSystem; }

/// One bounded encounter in the live or exported game. Input stays within
/// the gameplay HUD and the caller's game input sink.
class GameplayPlaytest
{
public:
    using Clock = std::chrono::steady_clock;

    static std::string Validate(const nlohmann::json& request, bool headless = false);
    GameplayPlaytest(nlohmann::json request, ECS::World& world, uint64_t epoch, uint64_t revision);
    void Update(ECS::World& world, uint64_t epoch, uint64_t revision, Input::InputSystem* input = nullptr);
    void Stop(std::string reason);
    bool Poll(nlohmann::json& result);

private:
    bool Evaluate(const nlohmann::json& step, ECS::World& world, Input::InputSystem* input);
    void Finish(bool passed, std::string reason);

    nlohmann::json m_Steps;
    nlohmann::json m_Events = nlohmann::json::array();
    nlohmann::json m_Observed;
    nlohmann::json m_Result;
    ECS::EntityHandleRun m_Run;
    uint64_t m_WorldGeneration;
    uint64_t m_GameplaySession;
    uint64_t m_Epoch;
    uint64_t m_Revision;
    Clock::time_point m_Deadline;
    size_t m_Index = 0;
    uint32_t m_Updates = 0;
    uint32_t m_StepStart = 0;
    uint32_t m_Checks = 0;
    ECS::EntityHandle m_MovingEntity;
    std::optional<Mathematics::WorldPosition> m_Start;
};
} // namespace GameEngine
