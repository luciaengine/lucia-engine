#include "PlayerPlaytest.h"

#include "Core/StandardPaths.h"
#include "Engine/GameUI/PlaytestFiles.h"
#include "Logger/Logger.h"
#include "PlayerRunOptions.h"
#include "Types/PathUtils.h"

namespace GameEngine
{
bool PlayerPlaytest::Load(const PlayerRunOptions& options)
{
    std::error_code error;
    if (std::filesystem::exists(options.PlaytestOutputPath, error) || error ||
        (!options.PlaytestOutputPath.parent_path().empty()
         && !std::filesystem::is_directory(options.PlaytestOutputPath.parent_path(), error)))
    {
        Logger::Log::Error("Player: use a new --playtest-output file in an existing folder.");
        return false;
    }
    const auto reason = PlaytestFiles::Load(options.PlaytestPath, options.Headless, m_Plan, m_Digest);
    if (!reason.empty())
    {
        Logger::Log::Error("Player: invalid playtest '{}'. {}", PathToUtf8(options.PlaytestPath), reason);
        return false;
    }
    // A report directory is one isolated profile. Consecutive runs can
    // verify relaunches without ever touching the owner's saved game.
    const auto profile = options.PlaytestOutputPath.parent_path() / "PlaytestData";
    for (const auto& directory : {profile, profile / "Data", profile / "Cache", profile / "Saves"})
    {
        std::filesystem::create_directory(directory, error);
        if (error || !std::filesystem::is_directory(std::filesystem::symlink_status(directory, error)) || error)
        {
            Logger::Log::Error("Player: cannot create an isolated profile for this playtest.");
            return false;
        }
    }
    GameEngine::StandardPaths::SetPlaytestDirectory(profile);
    m_FixedFps = options.Headless ? options.HeadlessFps : 0;
    m_Output = options.PlaytestOutputPath;
    m_StartupDeadline = Clock::now() + std::chrono::seconds(90);
    return true;
}

void PlayerPlaytest::Update(ECS::World* readyWorld, Input::InputSystem* input)
{
    if (Finished())
        return;
    if (readyWorld)
    {
        if (!m_Run)
            m_Run.emplace(std::move(m_Plan), *readyWorld, 0, 0);
        m_Run->Update(*readyWorld, 0, 0, input);
    }
    else if (m_Run)
        m_Run->Stop("The playtest world is no longer available.");
    else if (Clock::now() >= m_StartupDeadline)
        m_Result = {{"passed", false}, {"reason", "The startup scene did not become ready."}};
    if (m_Run)
        m_Run->Poll(m_Result);
}

bool PlayerPlaytest::WriteReport(int exitCode, bool captured)
{
    if (!Finished() && m_Run)
    {
        m_Run->Stop("Player exited during the encounter.");
        m_Run->Poll(m_Result);
    }
    if (!Finished())
        m_Result = {{"passed", false}, {"reason", "Player exited before the encounter began."}};
    if (Passed() && (exitCode != 0 || !captured))
    {
        m_Result["passed"] = false;
        m_Result["reason"] = exitCode != 0 ? "Player exited with an error." : "A requested capture failed.";
    }
    m_Result["schemaVersion"] = 1;
    m_Result["planSha256"] = m_Digest;
    m_Result["headless"] = m_FixedFps > 0;
    if (m_FixedFps > 0)
        m_Result["fixedFps"] = m_FixedFps;
    m_Result["gameExitCode"] = exitCode;
    if (!PlaytestFiles::WriteNew(m_Output, m_Result.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n"))
    {
        Logger::Log::Error("Player: could not write a new playtest report '{}'.", PathToUtf8(m_Output));
        return false;
    }
    if (!Passed())
        Logger::Log::Error("Player: playtest failed. {}", m_Result.at("reason").get<std::string>());
    else
        Logger::Log::Info("Player: playtest passed. Report written to '{}'.", PathToUtf8(m_Output));
    return Passed();
}
} // namespace GameEngine
