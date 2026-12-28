#pragma once

#include "AI/EnvironmentQuery.h"
#include "ECS/Systems.h"
#include "Types/Types.h"

#include <functional>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::AIECS
{

/// Executes spatial Environment Query System (EQS) requests inside an ECS::World,
/// automatically binding NavMeshValidity and PathReachable callbacks to live NavigationSurface maps
/// when callers do not supply custom overrides.
class EnvironmentQuerySystem : public ECS::ISystem
{
public:
    using QueryCallback = std::function<void(uint64 requestId, const AI::EqsQueryResult& result)>;

    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "EnvironmentQuerySystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }

    /// Queues a query to be executed during the next Update call against the live world.
    uint64 EnqueueQuery(AI::EqsQuery query, AI::EnvironmentQueryContext context, QueryCallback onComplete);
    void ClearPending();
    size_t GetPendingCount() const { return m_Pending.size(); }

    /// Executes `query` synchronously, populating missing navmesh callbacks from the world's NavigationSurface.
    static AI::EqsQueryResult ExecuteWorldQuery(ECS::World& world,
                                                const AI::EqsQuery& query,
                                                AI::EnvironmentQueryContext context);

private:
    struct PendingRequest
    {
        uint64 Id = 0u;
        AI::EqsQuery Query;
        AI::EnvironmentQueryContext Context;
        QueryCallback Callback;
    };

    uint64 m_NextRequestId = 1u;
    std::vector<PendingRequest> m_Pending;
};

} // namespace GameEngine::AIECS
