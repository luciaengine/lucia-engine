#if !defined(GE_PLATFORM_MOBILE) && !defined(__EMSCRIPTEN__)

#include "Playtest/PlaytestInspector.h"

#include "Core/Engine.h"
#include "Core/PlaytestState.h"
#include "ECS/Entity.h"
#include "ECS/SimulationClock.h"
#include "Engine/Loading/SceneLoader.h"
#include "Engine/Rendering/Camera.h"
#include "Logger/Logger.h"
#include "Platform/Process.h"
#include "Types/PathUtils.h"
#include "Types/Utf8.h"

#include <nlohmann/json.hpp>

namespace GameEngine
{
namespace
{

// Keep absolute paths and workspace names out of the reply, including for a custom scene loader.
std::string SceneName(const std::filesystem::path& path)
{
    constexpr std::size_t kMaxSceneBytes = 2048;
    const std::string relative = PathToUtf8(path.lexically_normal());
    if (relative.size() <= kMaxSceneBytes && IsContainedRelativePath(relative))
        return relative;
    const auto filename = PathToUtf8(path.filename());
    if (filename.size() <= kMaxSceneBytes && IsContainedRelativePath(filename))
        return filename;
    return {};
}

nlohmann::json WorldSnapshot(const std::string& game, std::uint64_t frame)
{
    auto& engine = EngineCore::GetInstance();
    const auto& loader = engine.GetSceneLoader();
    constexpr std::size_t kMaxGameBytes = 1024;
    const auto name = game.substr(0, Utf8PrefixLength(game, kMaxGameBytes));
    nlohmann::json state{
        {"version", 1}, {"game", name}, {"pid", Platform::GetCurrentProcessId()}, {"frame", frame},
        {"scene", SceneName(loader.GetPrimaryScene())}, {"loading", loader.IsLoading()},
        {"camera", nullptr}, {"fields", nlohmann::json::object()}};

    if (auto* world = engine.GetPrimaryWorld())
    {
        const auto& clock = world->GetSimulationClock();
        state["tick"] = clock.GetTick();
        state["paused"] = clock.IsPaused();
        state["timeScale"] = clock.GetTimeScale();
        state["entityCount"] = world->GetEntityCount();
        if (const auto camera = Engine::Renderer::FindActiveCamera(*world))
        {
            const auto& eye = camera->Eye();
            state["camera"] = {{"position", {{"x", eye.X}, {"y", eye.Y}, {"z", eye.Z}}}};
        }
    }

    for (const auto& [key, value] : Debug::PlaytestState::Get().Snapshot())
        state["fields"][key] = value;
    return state;
}

} // namespace

std::unique_ptr<PlaytestInspector> PlaytestInspector::Start()
{
    auto inspector = std::make_unique<PlaytestInspector>();
    if (!inspector->m_Endpoint.Open())
    {
        Logger::Log::Warning("Player: cannot open a private playtest endpoint. Local inspection is disabled.");
        return {};
    }
    Debug::PlaytestState::Get().SetEnabled(true);
    Logger::Log::Info("Player: local playtest inspection enabled for process {}", Platform::GetCurrentProcessId());
    return inspector;
}

PlaytestInspector::~PlaytestInspector()
{
    Debug::PlaytestState::Get().SetEnabled(false);
}

void PlaytestInspector::Poll(const std::string& game, std::uint64_t frame)
{
    if (!m_Endpoint.HasReader())
        return;

    auto packet = WorldSnapshot(game, frame).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    packet.push_back('\n');
    m_Endpoint.Send(packet);
}

} // namespace GameEngine

#endif
