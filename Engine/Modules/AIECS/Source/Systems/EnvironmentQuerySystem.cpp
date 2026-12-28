#include "AIECS/Systems/EnvironmentQuerySystem.h"

#include "Components/Navigation/NavigationSurface.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/WorldPosition.h"
#include "Pathfinding/INavigationMap.h"
#include "Pathfinding/NavigationWorld.h"
#include "Pathfinding/PathBuffer.h"
#include "PathfindingECS/NavigationService.h"
#include "PathfindingECS/NavigationSurfaceRuntime.h"

#include <cmath>
#include <utility>

namespace GameEngine::AIECS
{
namespace
{

constexpr float32 kDefaultNavSearchRadius = 2.0f;
constexpr float32 kDefaultAgentRadius = 0.5f;
constexpr float32 kDefaultAgentHeight = 1.8f;

Pathfinding::INavigationMap* FindPrimaryNavigationMap(ECS::World& world)
{
    Pathfinding::NavigationWorld* navWorld = PathfindingECS::NavigationService::TryGet();
    if (navWorld == nullptr)
        return nullptr;

    Pathfinding::INavigationMap* result = nullptr;
    world.Query<ECS::Read<Components::NavigationSurface>>().Each(
        [&world, navWorld, &result](ECS::EntityHandle, const Components::NavigationSurface& surface) {
            if (result != nullptr)
                return;
            const Pathfinding::NavMapHandle handle = PathfindingECS::ResolveNavigationSurfaceMap(world, surface);
            if (handle.IsValid())
                result = navWorld->GetMap(handle);
        });
    return result;
}

void PopulateWorldNavCallbacks(ECS::World& world, AI::EnvironmentQueryContext& context)
{
    if (context.NavMeshValidCallback && context.PathReachableCallback)
        return;

    Pathfinding::INavigationMap* navMap = FindPrimaryNavigationMap(world);
    if (navMap == nullptr)
        return;

    if (!context.NavMeshValidCallback)
    {
        context.NavMeshValidCallback = [navMap](const Mathematics::Vector3& point,
                                                Mathematics::Vector3& outProjected) {
            Mathematics::WorldPosition projected;
            if (!navMap->GetClosestNavigablePoint(Mathematics::WorldPosition::FromVector3(point),
                                                  kDefaultNavSearchRadius, projected))
                return false;
            outProjected = projected - Mathematics::WorldPosition{};
            return true;
        };
    }

    if (!context.PathReachableCallback)
    {
        context.PathReachableCallback = [navMap](const Mathematics::Vector3& origin,
                                                 const Mathematics::Vector3& candidate,
                                                 float32& outPathCost) {
            Pathfinding::PathRequest request;
            request.Start = Mathematics::WorldPosition::FromVector3(origin);
            request.End = Mathematics::WorldPosition::FromVector3(candidate);
            request.AgentRadius = kDefaultAgentRadius;
            request.AgentHeight = kDefaultAgentHeight;

            Pathfinding::PathBuffer buffer;
            Pathfinding::PathHandle handle;
            const Pathfinding::PathStatus status = navMap->FindPath(request, buffer, handle);
            if (status != Pathfinding::PathStatus::Complete || !handle.IsValid())
                return false;

            const uint32 pointCount = buffer.GetPointCount(handle);
            float32 length = 0.0f;
            for (uint32 i = 1u; i < pointCount; ++i)
            {
                const Mathematics::WorldPosition a = buffer.GetPoint(handle, i - 1u);
                const Mathematics::WorldPosition b = buffer.GetPoint(handle, i);
                length += (b - a).Length();
            }
            buffer.FreePath(handle);
            outPathCost = length;
            return true;
        };
    }
}

} // namespace

uint64 EnvironmentQuerySystem::EnqueueQuery(AI::EqsQuery query,
                                            AI::EnvironmentQueryContext context,
                                            QueryCallback onComplete)
{
    const uint64 id = m_NextRequestId++;
    m_Pending.push_back(PendingRequest{id, std::move(query), std::move(context), std::move(onComplete)});
    return id;
}

void EnvironmentQuerySystem::ClearPending()
{
    m_Pending.clear();
}

AI::EqsQueryResult EnvironmentQuerySystem::ExecuteWorldQuery(ECS::World& world,
                                                             const AI::EqsQuery& query,
                                                             AI::EnvironmentQueryContext context)
{
    PopulateWorldNavCallbacks(world, context);
    return AI::EnvironmentQuery::Execute(query, context);
}

void EnvironmentQuerySystem::Update(ECS::World& world, float32)
{
    if (m_Pending.empty())
        return;

    std::vector<PendingRequest> batch;
    batch.swap(m_Pending);

    for (PendingRequest& request : batch)
    {
        const AI::EqsQueryResult result = ExecuteWorldQuery(world, request.Query, std::move(request.Context));
        if (request.Callback)
            request.Callback(request.Id, result);
    }
}

} // namespace GameEngine::AIECS
