#pragma once

#include "AssetCore/GUID.h"
#include "Graph/GameLogicGraphExecutor.h"
#include "Graph/GraphModel.h"

#include <cstdint>
#include <filesystem>
#include <unordered_map>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Editor
{

/// Executes Components::GameLogicGraphRef graphs live during Play Mode and
/// captures the latest execution trace per graph for visual highlighting.
class GameLogicPlayModeRunner
{
public:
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
        bool Valid = false;
    };

    struct EntityInstanceState
    {
        GUID GraphGuid;
        std::unordered_map<std::string, std::string> Variables;
        bool Started = false;
    };

    const CachedGraph* LoadOrGetGraph(const GUID& guid);
    void ExecuteForEntity(ECS::World& world,
                          std::uint64_t entityKey,
                          const GUID& guid,
                          const CachedGraph& cached,
                          EntityInstanceState& state,
                          float deltaSeconds);

    GameLogicGraphExecutor m_Executor;
    std::unordered_map<std::string, CachedGraph> m_GraphCache;
    std::unordered_map<std::uint64_t, EntityInstanceState> m_EntityStates;
    std::unordered_map<std::string, GameLogicExecutionTrace> m_TracesByGuid;
    std::unordered_map<std::string, GameLogicExecutionTrace> m_TracesByPath;
    float m_ElapsedSeconds = 0.0f;
};

} // namespace GameEngine::Editor
