#include "PathfindingECS/Systems/NavigationMovementSystem.h"
#include "PathfindingECS/NavigationService.h"
#include "PathfindingECS/NavigationSurfaceRuntime.h"
#include "Components/Navigation/NavigationAgent.h"
#include "PathfindingECS/Components/NavigationAgentState.h"
#include "Components/Navigation/NavigationSurface.h"
#include "PathfindingECS/Systems/NavigationWorldHooks.h"
#include "Components/Transform.h"
#include "Components/TransformDirtyFeed.h"
#include "ECS/Query.h"
#include "Mathematics/Geometry.h"
#include "Pathfinding/NavigationWorld.h"
#include "Pathfinding/PathBuffer.h"
#include "Pathfinding/GridMap.h"
#include "Pathfinding/DetourNavMap.h"
#include "Pathfinding/ObstacleAvoidance.h"
#include "Pathfinding/PathfindingTypes.h"

#include <cmath>
#include <algorithm>

namespace GameEngine::PathfindingECS
{

namespace
{

constexpr float32 kReservationLookaheadSeconds = 1.5f;

void AdvanceWaypoints(Components::NavigationAgentState& state, const Pathfinding::PathBuffer& pathBuffer)
{
    Pathfinding::PathHandle pathHandle{state.PathIndex, state.PathGeneration};
    uint32 pointCount = pathBuffer.GetPointCount(pathHandle);

    state.CurrentPathPointIndex++;

    if (state.CurrentPathPointIndex >= pointCount)
    {
        // Arrived: the path's Status (Complete, or Partial for a path that
        // ends short of the destination) stays, so GetStatus reports Arrived.
        state.HasDestination = false;
        state.Velocity = {};
        return;
    }

    state.CurrentWaypoint = pathBuffer.GetPoint(pathHandle, state.CurrentPathPointIndex);
    const uint32 nextIdx = state.CurrentPathPointIndex + 1;
    state.NextWaypoint = nextIdx < pointCount ? pathBuffer.GetPoint(pathHandle, nextIdx) : state.CurrentWaypoint;
}

void ReserveFootprint(Pathfinding::GridMap& gridMap, uint32 cellX, uint32 cellZ,
                      uint32 agentId, float32 expirationTime, float32 agentRadius,
                      bool occupancy)
{
    const int32 r = static_cast<int32>(gridMap.FootprintRadiusInCells(agentRadius));
    for (int32 rdz = -r; rdz <= r; ++rdz)
    {
        for (int32 rdx = -r; rdx <= r; ++rdx)
        {
            const int32 rx = static_cast<int32>(cellX) + rdx;
            const int32 rz = static_cast<int32>(cellZ) + rdz;
            if (rx >= 0 && rz >= 0)
                gridMap.ReserveCell(static_cast<uint32>(rx), static_cast<uint32>(rz),
                                    agentId, expirationTime, occupancy);
        }
    }
}

void ReserveCellsAlongPath(const Components::NavigationAgent& agent,
                           Components::NavigationAgentState& state,
                           Pathfinding::NavigationWorld& navWorld,
                           const Mathematics::WorldPosition& position,
                           float32 currentTime)
{
    Pathfinding::NavMapHandle mapHandle{state.NavMapIndex, state.NavMapGeneration};
    auto* gridMap = navWorld.GetGridMap(mapHandle);
    if (!gridMap)
        return;

    // Drop the previous stamp first so cells the agent has left are not
    // taxed for the remaining reservation TTL.
    if (agent.AgentId != 0)
        gridMap->ClearReservationsForAgent(agent.AgentId);
    state.CellReservationOwner = 0;

    Pathfinding::PathHandle pathHandle{state.PathIndex, state.PathGeneration};
    auto& pathBuffer = navWorld.GetPathBuffer();
    uint32 pointCount = pathBuffer.GetPointCount(pathHandle);

    float32 lookaheadDist = agent.Speed * kReservationLookaheadSeconds;
    float32 accumulatedDist = 0.0f;
    Mathematics::WorldPosition previous = position;

    float32 expirationTime = currentTime + kReservationLookaheadSeconds;

    uint32 hereX = 0;
    uint32 hereZ = 0;
    if (gridMap->LocalToCell(gridMap->GetSettings().ToLocal(position), hereX, hereZ))
        ReserveFootprint(*gridMap, hereX, hereZ, agent.AgentId, expirationTime, agent.Radius, true);

    for (uint32 i = state.CurrentPathPointIndex; i < pointCount && accumulatedDist < lookaheadDist; ++i)
    {
        const Mathematics::WorldPosition point = pathBuffer.GetPoint(pathHandle, i);
        const Mathematics::Vector3 step = point - previous;
        accumulatedDist += std::sqrt(step.x * step.x + step.z * step.z);
        previous = point;

        uint32 cellX = 0;
        uint32 cellZ = 0;
        if (gridMap->LocalToCell(gridMap->GetSettings().ToLocal(point), cellX, cellZ))
            ReserveFootprint(*gridMap, cellX, cellZ, agent.AgentId, expirationTime, agent.Radius, false);
    }

    if (agent.AgentId != 0)
        state.CellReservationOwner = agent.AgentId;
}

void ReserveStandingCell(const Components::NavigationAgent& agent,
                         Components::NavigationAgentState& state,
                         Pathfinding::NavigationWorld& /*navWorld*/,
                         const Mathematics::WorldPosition& position,
                         float32 currentTime)
{
    StampNavigationAgentOccupancy(agent, state, position, currentTime);
}

// A crowd agent stalled below this fraction of its Speed makes no more progress to its goal.
constexpr float32 kCrowdStallSpeedFraction = 0.1f;
// How long a crowd agent stalls at its goal before it counts as arrived.
constexpr float32 kCrowdStallArrivalSeconds = 0.25f;

// True when the agent holds a slot in the current crowd. A handle from an earlier crowd names a slot
// that another agent may now hold.
bool HoldsCrowdAgent(const Components::NavigationAgentState& state, const Pathfinding::CrowdManager& crowd)
{
    return state.CrowdAgentHandle >= 0 && state.CrowdGeneration == crowd.GetGeneration();
}

// The end of a crowd agent's path: the destination, or the reachable point nearest it on a Partial
// path. Before the path is solved the end is the destination.
Mathematics::WorldPosition CrowdGoal(const Components::NavigationAgentState& state,
                                     const Pathfinding::PathBuffer& pathBuffer)
{
    const Pathfinding::PathHandle path{state.PathIndex, state.PathGeneration};
    const uint32 pointCount = pathBuffer.GetPointCount(path);
    if (pointCount > 0)
        return pathBuffer.GetPoint(path, pointCount - 1);
    return state.Destination;
}

// A crowd agent has arrived once it stands within its stopping distance, across, of its goal; or,
// when other agents stand there, once it has stood almost still for kCrowdStallArrivalSeconds with a
// straight line to its goal and a touching neighbor holding it off, one nearer the goal or one that
// arrived at the same goal (a group ordered to one point forms a pile there). Vertically it may be
// off by up to its height, the reach a path looks for the surface within.
bool ReachedCrowdGoal(const Components::NavigationAgent& agent, Components::NavigationAgentState& state,
                      const Pathfinding::PathBuffer& pathBuffer, const Pathfinding::CrowdManager& crowd,
                      const Mathematics::WorldPosition& position, float32 deltaTime)
{
    const Mathematics::Vector3 toGoal = CrowdGoal(state, pathBuffer) - position;
    const float32 distanceSq = toGoal.x * toGoal.x + toGoal.z * toGoal.z;
    if (std::abs(toGoal.y) > agent.Height)
    {
        state.CrowdStallSeconds = 0.0f;
        return false;
    }
    if (distanceSq <= agent.StoppingDistance * agent.StoppingDistance)
        return true;

    const float32 stallSpeed = kCrowdStallSpeedFraction * agent.Speed;
    const float32 speedSq = state.Velocity.x * state.Velocity.x + state.Velocity.z * state.Velocity.z;
    const bool stalled = speedSq <= stallSpeed * stallSpeed && crowd.IsAgentHeldOffGoal(state.CrowdAgentHandle);
    state.CrowdStallSeconds = stalled ? state.CrowdStallSeconds + deltaTime : 0.0f;
    return state.CrowdStallSeconds >= kCrowdStallArrivalSeconds;
}

// A peer may already overlap the agent when a spawn, teleport or another
// movement owner publishes its position. Only occupancy newly entered by this
// update is an obstruction: rejecting the existing footprint would repeatedly
// replan to the same start-cell centre without ever letting the agent leave.
// This value is local to one update; it grants no permission to reenter later.
struct StartingFootprint
{
    uint32 X = 0;
    uint32 Z = 0;
    uint32 Radius = 0;
    bool Valid = false;

    bool Contains(uint32 x, uint32 z) const
    {
        return Valid && std::abs(static_cast<int64>(x) - X) <= Radius &&
               std::abs(static_cast<int64>(z) - Z) <= Radius;
    }
};

bool NewCellOccupiedByOther(const Pathfinding::GridMap& grid, uint32 x, uint32 z,
                            const StartingFootprint& start, uint32 agentId, float32 currentTime)
{
    return !start.Contains(x, z) && grid.IsOccupiedByOther(x, z, agentId, currentTime);
}

bool NewPositionOccupiedByOther(const Pathfinding::GridMap& grid, const Mathematics::WorldPosition& position,
                                const StartingFootprint& start, uint32 agentId, float32 currentTime)
{
    uint32 cx = 0;
    uint32 cz = 0;
    if (!grid.LocalToCell(grid.GetSettings().ToLocal(position), cx, cz))
        return false;
    return NewCellOccupiedByOther(grid, cx, cz, start, agentId, currentTime);
}

// The segment, at height 0, clears every blocked cell outside `openCells` by
// `radius`. A zero radius has no swept test to exempt cells from, so it takes
// Raycast's line and forgives a first hit inside `openCells`.
bool SegmentClearOfWalls(const Pathfinding::GridMap& grid, const Mathematics::WorldPosition& from,
                         const Mathematics::WorldPosition& to, float32 radius,
                         const Pathfinding::GridMap::CellRange* openCells)
{
    const Pathfinding::GridSettings& settings = grid.GetSettings();
    const Mathematics::WorldPosition start{from.X, 0.0, from.Z};
    const Mathematics::WorldPosition end{to.X, 0.0, to.Z};
    if (radius > 0.0f)
        return grid.IsSegmentClear(settings.ToLocal(start), settings.ToLocal(end), radius, openCells);

    Mathematics::WorldPosition hit;
    if (!grid.Raycast(start, end, hit))
        return true;
    uint32 hitCx = 0, hitCz = 0;
    return openCells && grid.LocalToCell(settings.ToLocal(hit), hitCx, hitCz) &&
           openCells->Contains(static_cast<int32>(hitCx), static_cast<int32>(hitCz));
}

} // anonymous namespace

// The agents are visited with read access to their Transform and WorldTransform, and an agent that
// moved this update is written afterwards through a write grant of its own. A visit with write
// access stamps every visited chunk's column (Query.h), which would make every agent's
// WorldTransform look changed every frame to each Changed<WorldTransform> consumer, the physics
// step's kinematic bodies and HLODSelectSystem among them, also at rest.
void NavigationMovementSystem::Update(ECS::World& world, float32 deltaTime)
{
    auto* navWorld = NavigationService::TryGet();
    if (!navWorld)
        return;

    m_AccumulatedTime += deltaTime;
    auto& pathBuffer = navWorld->GetPathBuffer();
    auto& crowd = navWorld->GetCrowdManager();

    // Step the crowd simulation first so position/velocity reads below
    // reflect the latest state. Running this after reads would introduce
    // a 1-frame lag where agents appear stationary on their first frame.
    if (crowd.IsInitialized())
    {
        crowd.Update(deltaTime);
    }

    // Dynamic-obstacle application lives in NavigationSurfaceSystem: dynamic-blocked
    // is an unsynchronized GridMap field that path solves read, so its writes
    // sit behind that system's HasActivePathJobs gate. This system only reads
    // map content (Raycast / IsCellBlocked) and writes reservations, after the
    // pathfinding system's solves have finished.

    // Manage crowd agent lifecycle for navmesh-based agents
    if (crowd.IsInitialized())
    {
        world.Query<ECS::Read<Components::NavigationAgent>,
                    ECS::Write<Components::NavigationAgentState>,
                    ECS::Read<Components::WorldTransform>>().Each(
            [&](ECS::EntityHandle /*e*/, const Components::NavigationAgent& agent,
                Components::NavigationAgentState& state,
                const Components::WorldTransform& wt)
            {
                Pathfinding::NavMapHandle mapHandle{state.NavMapIndex, state.NavMapGeneration};
                bool isNavMeshAgent = (navWorld->GetDetourNavMap(mapHandle) != nullptr);
                if (!isNavMeshAgent)
                    return;

                // The crowd steers toward the destination once BindNavigationAgents has checked it
                // (moved it onto the ground, or refused it). PathDirty stays set: it is the request
                // NavigationPathfindingSystem serves, and one the solve budget deferred is still queued.
                const bool steers = state.HasDestination && !state.DestinationUnchecked;
                const bool arrived = state.Status == Pathfinding::PathStatus::Complete ||
                                     state.Status == Pathfinding::PathStatus::Partial;

                // A crowd started again (a new-layout bake) holds none of the old agents. A walking
                // agent is added again and steers to its destination; an arrived one is added again
                // at its own position and marked arrived at its destination.
                bool rejoinsArrived = false;
                if (state.CrowdAgentHandle >= 0 && !HoldsCrowdAgent(state, crowd))
                {
                    rejoinsArrived = !state.HasDestination && arrived;
                    state.CrowdAgentHandle = -1;
                }

                if (state.CrowdAgentHandle < 0 && (steers || rejoinsArrived))
                {
                    Pathfinding::CrowdAgentParams params;
                    params.Radius = agent.Radius;
                    params.Height = agent.Height;
                    params.MaxSpeed = agent.Speed;
                    params.MaxAcceleration = agent.Acceleration;
                    params.AvoidanceQuality = static_cast<Pathfinding::ObstacleAvoidanceQuality>(agent.AvoidanceQuality);
                    params.SeparationWeight = agent.SeparationWeight;

                    state.CrowdAgentHandle = crowd.AddAgent(wt.GetPosition(), params);
                    state.CrowdGeneration = crowd.GetGeneration();
                    state.CrowdStallSeconds = 0.0f;
                    if (state.CrowdAgentHandle >= 0)
                    {
                        crowd.SetAgentTarget(state.CrowdAgentHandle, state.Destination);
                        state.CrowdOrder = state.Order;
                        if (rejoinsArrived)
                            crowd.MarkAgentArrived(state.CrowdAgentHandle);
                    }
                    return;
                }

                // A new order: the crowd agent takes its destination. The order number, not
                // PathDirty, tells: the path solve clears PathDirty earlier in the frame.
                if (state.CrowdAgentHandle >= 0 && steers && state.CrowdOrder != state.Order)
                {
                    crowd.SetAgentTarget(state.CrowdAgentHandle, state.Destination);
                    state.CrowdOrder = state.Order;
                    state.CrowdStallSeconds = 0.0f;
                }

                // An arrived agent stays in the crowd as a stationary member, so a group's pile keeps
                // its place; ClearDestination, a refused order or a failed one removes it.
                if (state.CrowdAgentHandle >= 0 && !state.HasDestination && !arrived)
                {
                    crowd.RemoveAgent(state.CrowdAgentHandle);
                    state.CrowdAgentHandle = -1;
                }
            });
    }

    // Move agents along their paths
    m_Moves.clear();
    world.Query<ECS::Read<Components::NavigationAgent>,
                ECS::Write<Components::NavigationAgentState>,
                ECS::Read<Components::Transform>,
                ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle e, const Components::NavigationAgent& agent,
            Components::NavigationAgentState& state,
            const Components::Transform& /*xf*/,
            const Components::WorldTransform& wt)
        {
            const Mathematics::WorldPosition agentPosition = wt.GetPosition();
            // Halt / arrival: drop the lookahead corridor but keep a body
            // stamp on the cell the agent is standing in so others cannot
            // walk through idle units.
            if (!state.HasDestination)
            {
                // An arrived crowd agent keeps its place and yields to a push: the crowd moves it.
                if (HoldsCrowdAgent(state, crowd) && crowd.IsAgentActive(state.CrowdAgentHandle))
                {
                    QueueMove(e, wt, crowd.GetAgentPosition(state.CrowdAgentHandle));
                    return;
                }
                ReserveStandingCell(agent, state, *navWorld, agentPosition, m_AccumulatedTime);
                return;
            }

            // Detour crowd-based movement: when the agent has a valid crowd handle,
            // read position and velocity from the crowd simulation instead of steering manually.
            if (HoldsCrowdAgent(state, crowd))
            {
                if (crowd.IsInitialized() && crowd.IsAgentActive(state.CrowdAgentHandle))
                {
                    const Mathematics::WorldPosition crowdPosition = crowd.GetAgentPosition(state.CrowdAgentHandle);
                    QueueMove(e, wt, crowdPosition);

                    state.Velocity = crowd.GetAgentVelocity(state.CrowdAgentHandle);
                    if (ReachedCrowdGoal(agent, state, pathBuffer, crowd, crowdPosition, deltaTime))
                    {
                        // Arrived: the crowd agent stays in the crowd, stationary.
                        crowd.MarkAgentArrived(state.CrowdAgentHandle);
                        state.HasDestination = false;
                        state.Velocity = {};
                    }
                    return; // crowd handles movement
                }
            }

            const Pathfinding::PathStatus status = state.Status;
            if (status != Pathfinding::PathStatus::Complete &&
                status != Pathfinding::PathStatus::Partial)
            {
                // No path to follow (queued for a solve, Failed): the agent
                // stands, so it reports no velocity.
                state.Velocity = {};
                if (status == Pathfinding::PathStatus::Failed)
                    ReserveStandingCell(agent, state, *navWorld, agentPosition, m_AccumulatedTime);
                return;
            }

            // Proximity check: verify the upcoming path is still walkable.
            // If any cell on the way to the next few waypoints is now blocked
            // (obstacle placed, etc.), trigger immediate re-pathing instead of
            // waiting for the replan timer.
            //
            // Sweeps the agent's body from its position along consecutive
            // waypoints (GridMap::IsSegmentClear, the test the path smoother
            // keeps shortcuts to), so a body pushed off its route that would
            // clip a blocked cell re-paths, and the cells between endpoints of
            // a smoothed straight segment are covered. A hex grid sweeps the
            // line, as Raycast does: IsSegmentClear models a hex cell as a
            // rectangle, and its rows are only sqrt(3)/4 of a cell from a cell
            // centre, so a body wider than that re-paths a valid route every
            // frame and never moves. For large agents, also checks the full
            // footprint at each waypoint, the cell clearance A* solves with.
            Pathfinding::NavMapHandle proxyMapHandle{state.NavMapIndex, state.NavMapGeneration};
            auto* proxyGridMap = navWorld->GetGridMap(proxyMapHandle);
            StartingFootprint startFootprint;
            if (proxyGridMap)
            {
                startFootprint.Valid = proxyGridMap->LocalToCell(
                    proxyGridMap->GetSettings().ToLocal(agentPosition), startFootprint.X, startFootprint.Z);
                startFootprint.Radius = proxyGridMap->FootprintRadiusInCells(agent.Radius);
            }
            if (proxyGridMap && !state.PathDirty)
            {
                Pathfinding::PathHandle proxyPath{state.PathIndex, state.PathGeneration};
                uint32 proxyPointCount = pathBuffer.GetPointCount(proxyPath);
                constexpr uint32 kLookaheadPoints = 5;
                uint32 checkEnd = std::min(state.CurrentPathPointIndex + kLookaheadPoints, proxyPointCount);

                uint32 destCx = 0;
                uint32 destCz = 0;
                const bool destOk = proxyGridMap->LocalToCell(proxyGridMap->GetSettings().ToLocal(state.Destination),
                                                              destCx, destCz);

                // The ring around an open dest cell counts as open: the dest's obstacle stamp and
                // the ground off the grid next to it. A blocked cell beyond the ring is a real wall.
                Pathfinding::GridMap::CellRange destRing;
                const bool destRingOpen = destOk && !proxyGridMap->IsCellBlocked(destCx, destCz);
                if (destRingOpen)
                {
                    destRing.MinX = static_cast<int32>(destCx) - 1;
                    destRing.MinZ = static_cast<int32>(destCz) - 1;
                    destRing.MaxX = static_cast<int32>(destCx) + 1;
                    destRing.MaxZ = static_cast<int32>(destCz) + 1;
                }
                const float32 sweepRadius =
                    proxyGridMap->GetSettings().Type == Pathfinding::GridType::Square ? agent.Radius : 0.0f;

                Mathematics::WorldPosition rayStart = agentPosition;
                for (uint32 pi = state.CurrentPathPointIndex; pi < checkEnd && !state.PathDirty; ++pi)
                {
                    const Mathematics::WorldPosition point = pathBuffer.GetPoint(proxyPath, pi);
                    if (!SegmentClearOfWalls(*proxyGridMap, rayStart, point, sweepRadius,
                                             destRingOpen ? &destRing : nullptr))
                    {
                        state.PathDirty = true;
                        break;
                    }
                    rayStart = point;

                    uint32 cellX = 0, cellZ = 0;
                    if (!proxyGridMap->LocalToCell(proxyGridMap->GetSettings().ToLocal(point), cellX, cellZ))
                        continue;
                    // Same dest-occupancy rule as A*: a body on the dest cell
                    // is a stand-off, not a wall. PathDirty here livelocks a
                    // dest-allowed close (smoothed paths put dest in the
                    // first few lookahead points). The last-step refuse still
                    // stands off instead of entering that cell.
                    const bool destCell = destOk && cellX == destCx && cellZ == destCz;
                    if (!destCell &&
                        NewCellOccupiedByOther(*proxyGridMap, cellX, cellZ, startFootprint,
                                               agent.AgentId, m_AccumulatedTime))
                    {
                        state.PathDirty = true;
                        break;
                    }
                    if (startFootprint.Radius == 0)
                        continue;

                    const int32 r = static_cast<int32>(startFootprint.Radius);
                    for (int32 dz = -r; dz <= r && !state.PathDirty; ++dz)
                    {
                        for (int32 dx = -r; dx <= r && !state.PathDirty; ++dx)
                        {
                            const int32 fx = static_cast<int32>(cellX) + dx;
                            const int32 fz = static_cast<int32>(cellZ) + dz;
                            if (fx < 0 || fz < 0)
                                continue;
                            const bool destFoot =
                                destOk &&
                                static_cast<uint32>(fx) == destCx &&
                                static_cast<uint32>(fz) == destCz;
                            if (proxyGridMap->IsCellBlocked(static_cast<uint32>(fx), static_cast<uint32>(fz)) ||
                                (!destFoot &&
                                 NewCellOccupiedByOther(*proxyGridMap, static_cast<uint32>(fx),
                                                        static_cast<uint32>(fz), startFootprint,
                                                        agent.AgentId, m_AccumulatedTime)))
                                state.PathDirty = true;
                        }
                    }
                }
            }

            Mathematics::Vector3 direction = state.CurrentWaypoint - agentPosition;
            float32 distSq = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;
            float32 stoppingDistSq = agent.StoppingDistance * agent.StoppingDistance;

            // Check if we have reached the current waypoint (squared distance avoids sqrt)
            if (distSq < stoppingDistSq)
            {
                AdvanceWaypoints(state, pathBuffer);
                if (!state.HasDestination)
                {
                    ReserveStandingCell(agent, state, *navWorld, agentPosition, m_AccumulatedTime);
                    return;
                }

                direction = state.CurrentWaypoint - agentPosition;
                distSq = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;
            }

            // Normalize direction (sqrt needed here but only once per agent per frame)
            if (distSq > 1e-12f)
                direction = direction * (1.0f / std::sqrt(distSq));

            const float32 t = std::min(1.0f, agent.Acceleration * deltaTime);
            state.Velocity = Mathematics::Lerp(state.Velocity, direction * agent.Speed, t);
            const Mathematics::WorldPosition next = agentPosition + state.Velocity * deltaTime;

            if (proxyGridMap &&
                NewPositionOccupiedByOther(*proxyGridMap, next, startFootprint, agent.AgentId, m_AccumulatedTime))
            {
                uint32 destCx = 0;
                uint32 destCz = 0;
                uint32 nextCx = 0;
                uint32 nextCz = 0;
                const Pathfinding::GridSettings& grid = proxyGridMap->GetSettings();
                const bool destCell = proxyGridMap->LocalToCell(grid.ToLocal(state.Destination), destCx, destCz) &&
                                      proxyGridMap->LocalToCell(grid.ToLocal(next), nextCx, nextCz) &&
                                      destCx == nextCx && destCz == nextCz;
                state.Velocity = {};
                if (destCell)
                    state.HasDestination = false;
                else
                    state.PathDirty = true;
                ReserveStandingCell(agent, state, *navWorld, agentPosition, m_AccumulatedTime);
                return;
            }

            QueueMove(e, wt, next);

            // Reserve cells along path for grid-based agents
            Pathfinding::NavMapHandle mapHandle{state.NavMapIndex, state.NavMapGeneration};
            if (navWorld->GetGridMap(mapHandle))
            {
                if (state.PathDirty)
                {
                    ReserveStandingCell(agent, state, *navWorld, next, m_AccumulatedTime);
                }
                else
                {
                    ReserveCellsAlongPath(agent, state, *navWorld, next, m_AccumulatedTime);
                }
            }
        });

    WriteMoves(world);

    // Clear expired reservations on all grid maps using the current accumulated time
    world.Query<ECS::Read<Components::NavigationSurface>>().Each(
        [&](ECS::EntityHandle /*e*/, const Components::NavigationSurface& source)
        {
            auto* gridMap = ResolveNavigationSurfaceGrid(world, source);
            if (gridMap)
            {
                gridMap->ClearExpiredReservations(m_AccumulatedTime);
            }
        });

}

void NavigationMovementSystem::QueueMove(ECS::EntityHandle entity, const Components::WorldTransform& current,
                                         const Mathematics::WorldPosition& position)
{
    if (position != current.GetPosition())
        m_Moves.push_back({entity, position});
}

// Local Transform and WorldTransform are written together: TransformHierarchySystem rebuilds world
// from local on topology changes, so a world-only write would snap the agent home.
void NavigationMovementSystem::WriteMoves(ECS::World& world) const
{
    for (const AgentMove& move : m_Moves)
    {
        auto* xf = world.GetComponentForWrite<Components::Transform>(move.Entity);
        auto* wt = world.GetComponentForWrite<Components::WorldTransform>(move.Entity);
        if (!xf || !wt)
            continue;
        xf->Position = move.Position;
        wt->Position = xf->Position;
        Components::BumpWorldTransform(world, move.Entity, *wt);
    }
}

} // namespace GameEngine::PathfindingECS
