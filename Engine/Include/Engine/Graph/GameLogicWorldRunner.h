#pragma once

#include "AssetCore/GUID.h"
#include "Graph/GameLogicGraphExecutor.h"
#include "Graph/GraphModel.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine
{

/// Executes Components::GameLogicGraphRef graphs live against an ECS::World in both
/// Editor Play Mode and the standalone Player (Desktop, Steam Deck, WebAssembly).
class GameLogicWorldRunner
{
public:
    static constexpr int kMaxTrackedGamepads = 4;

    GameLogicWorldRunner();
    ~GameLogicWorldRunner();

    void Start(ECS::World& world);
    void Tick(ECS::World& world, float deltaSeconds);
    void Stop();

    const GameLogicExecutionTrace* GetLatestTrace(const GUID& guid,
                                                  const std::filesystem::path& path = {}) const;

private:
    struct CachedGraph
    {
        Graph::Model Model;
        std::filesystem::path SourcePath;
        std::unordered_set<std::string> GlobalVariableNames;
        bool Valid = false;
    };

    struct EntityInstanceState
    {
        GUID GraphGuid;
        std::unordered_map<std::string, std::string> Variables;
        bool Started = false;
    };

    struct ButtonSubscription
    {
        std::uint64_t InstanceId = 0;
        std::uint64_t EventId = 0;
        std::uint64_t TokenKey = 0;
    };

    const CachedGraph* LoadOrGetGraph(const GUID& guid);
    void UnregisterButtonSubscriptions();
    void SnapshotGamepadButtons(std::array<std::uint32_t, kMaxTrackedGamepads>& outMasks) const;
    void ExecuteForEntity(ECS::World& world,
                          std::uint64_t entityKey,
                          const GUID& guid,
                          const CachedGraph& cached,
                          EntityInstanceState& state,
                          float deltaSeconds,
                          const std::array<std::uint32_t, kMaxTrackedGamepads>& currentButtons,
                          const std::array<std::uint32_t, kMaxTrackedGamepads>& previousButtons,
                          const std::unordered_set<std::string>& frameClickedButtons);

    GameLogicGraphExecutor m_Executor;
    std::unordered_map<std::string, CachedGraph> m_GraphCache;
    std::unordered_map<std::uint64_t, EntityInstanceState> m_EntityStates;
    std::unordered_map<std::string, std::string> m_GlobalVariables;
    std::unordered_map<std::string, ButtonSubscription> m_ButtonSubscriptions;
    std::shared_ptr<std::unordered_set<std::string>> m_PendingClickedButtons;
    std::unordered_map<std::string, GameLogicExecutionTrace> m_TracesByGuid;
    std::unordered_map<std::string, GameLogicExecutionTrace> m_TracesByPath;
    std::array<std::uint32_t, kMaxTrackedGamepads> m_PrevGamepadButtons{};
    float m_ElapsedSeconds = 0.0f;
};

} // namespace GameEngine
