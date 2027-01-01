#pragma once

#include "Engine/GameUI/GameplayPlaytest.h"

#include <filesystem>

namespace GameEngine
{
struct PlayerRunOptions;

/// An explicit desktop QA run. The report includes the plan that ran and the first
/// divergence. Only a successful exit with every requested output can pass.
class PlayerPlaytest
{
public:
    bool Load(const PlayerRunOptions& options);
    void Update(ECS::World* readyWorld, Input::InputSystem* input);
    bool Finished() const { return !m_Result.is_null(); }
    bool Passed() const { return Finished() && m_Result.at("passed").get<bool>(); }
    bool WriteReport(int exitCode, bool captured);

private:
    using Clock = GameplayPlaytest::Clock;
    std::filesystem::path m_Output;
    std::string m_Digest;
    double m_FixedFps = 0;
    Clock::time_point m_StartupDeadline;
    nlohmann::json m_Plan;
    nlohmann::json m_Result;
    std::optional<GameplayPlaytest> m_Run;
};
} // namespace GameEngine
