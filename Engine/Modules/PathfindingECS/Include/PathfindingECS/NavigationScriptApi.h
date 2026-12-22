#pragma once

// The Navigation script API: what a game asks of a NavigationSurface and of a NavigationAgent. Every
// marked declaration is generated into the C# binding (Navigation, and entity.Navigation); a native
// script calls the same functions. Points and boxes are in world meters; +Y is up.

#include "ECS/ECS.h"
#include "Mathematics/WorldPosition.h"

#include <cstdint>
#include <span>

namespace GameEngine::ECS
{
class World;
} // namespace GameEngine::ECS

namespace GameEngine::Navigation
{

/// Where an agent's order stands.
// @ge-script
enum class AgentState : std::uint8_t
{
    /// The agent has no order: it was never given one, or ClearDestination dropped it.
    Idle = 0,
    /// The agent has an order and stands: its path comes on a later frame, or Reason names what
    /// it waits for.
    Waiting = 1,
    /// The agent walks its path to the destination.
    Walking = 2,
    /// The agent reached its destination, within its Stopping Distance. With PartialPath, it
    /// reached the reachable point nearest the destination.
    Arrived = 3,
    /// The agent cannot reach its destination; Reason says why. A NoRoute order tries again a few
    /// times a second.
    Failed = 4,
};

/// Why an agent waits or failed. None while it walks, has arrived or has no order, and while its
/// order waits only for its path.
// @ge-script
enum class StatusReason : std::uint8_t
{
    /// Nothing holds the order back.
    None = 0,
    /// The agent's Surface names an entity with no NavigationSurface, or Surface is empty and the
    /// scene has no surface or several. The order waits, and goes on once the agent has a surface.
    NoSurface = 1,
    /// The surface has no baked tiles yet. The order waits, and PendingTiles counts the tiles still to bake:
    /// 0 while the bake does not know its tile count yet (it waits for data, or measures fitted bounds).
    SurfaceNotBaked = 2,
    /// The destination has no walkable ground within 5 m above or below it and twice the agent's
    /// Radius across.
    DestinationOffSurface = 3,
    /// The agent stands too far from walkable ground.
    StartOffSurface = 4,
    /// No walkable ground connects the agent to the destination.
    NoRoute = 5,
    /// The agent has a dynamic physics body, which would fight the movement: make the body
    /// kinematic or remove it. The order waits, and goes on once the body is kinematic.
    DynamicBody = 6,
};

/// An agent's order: where it stands, why it waits or failed, whether its path ends short of the
/// destination, and how many surface tiles it waits for.
// @ge-script
struct AgentStatus
{
    /// Where the order stands.
    AgentState State = AgentState::Idle;
    /// Why the order waits or failed; None otherwise.
    StatusReason Reason = StatusReason::None;
    /// The path ends at the reachable point nearest the destination, not at the destination.
    bool PartialPath = false;
    /// The surface tiles left to bake while the order waits with SurfaceNotBaked; 0 otherwise, and 0 while
    /// the bake does not know its tile count yet (it waits for data, or measures fitted bounds).
    std::uint32_t PendingTiles = 0;
};

/// Orders the entity's NavigationAgent to walk to `worldPoint` (an exact world position), in place of
/// any order it has. The agent walks on the surface its Surface names, or on the only surface in the
/// scene when Surface is empty. The order is always stored: GetStatus says, on this frame and later
/// ones, whether it waits, walks, arrived or failed, and why. The destination moves onto the walkable
/// ground under or beside it; when there is none within 5 m above or below and twice the agent's
/// Radius across, the order fails with DestinationOffSurface. Returns false only when the entity has
/// no NavigationAgent.
// @ge-script @ge-context
bool SetDestination(ECS::World& world, ECS::EntityHandle agent, Mathematics::WorldPosition worldPoint);

/// Stops the entity's NavigationAgent where it stands and drops its order: the agent is Idle.
// @ge-script @ge-context
void ClearDestination(ECS::World& world, ECS::EntityHandle agent);

/// The order of the entity's NavigationAgent. Idle, with Reason None, when it has no order or the
/// entity has no agent. Read it each frame: an order is solved on a later frame than the one that
/// gave it.
// @ge-script @ge-context
AgentStatus GetStatus(ECS::World& world, ECS::EntityHandle agent);

/// Asks the entity's NavigationSurface to bake again from the current terrain, static collider
/// shapes and mesh renderers. The bake starts on the next frame; a mesh keeps its current tiles until
/// each new one is built. Returns false when the entity has no
/// NavigationSurface.
// @ge-script @ge-context
bool RequestBake(ECS::World& world, ECS::EntityHandle surface);

/// Rebakes the tiles under the box from `min` to `max` (exact world positions, any corner order; X and Z only)
/// for geometry that a game placed or moved. Terrain and carving obstacles need no call. A few tiles rebake
/// each frame; the old tiles serve until then. Returns false unless the entity has a Mesh-mode NavigationSurface.
// @ge-script @ge-context
bool MarkDirty(ECS::World& world, ECS::EntityHandle surface, Mathematics::WorldPosition min,
               Mathematics::WorldPosition max);

/// One waypoint along a solved navigation path, in exact world meters.
// @ge-script
struct NavPathPoint
{
    /// World-space waypoint position in meters.
    Mathematics::WorldPosition position;
};

/// Projects point onto the nearest navigable location on the NavigationSurface within searchRadius (meters).
/// When surface is Entity.None, uses the sole NavigationSurface in the world. False when no point is found.
// @ge-script @ge-script-try @ge-context
bool SamplePosition(ECS::World& world, ECS::EntityHandle surface, Mathematics::WorldPosition point,
                    Mathematics::WorldPosition& outPoint, float searchRadius = 5.0f);

/// True when point lies on or within radius (meters) of navigable ground on the NavigationSurface.
/// When surface is Entity.None, uses the sole NavigationSurface in the world.
// @ge-script @ge-context
bool IsPointNavigable(ECS::World& world, ECS::EntityHandle surface, Mathematics::WorldPosition point,
                      float radius = 0.5f);

/// Casts a line along the NavigationSurface from start to end. Returns true and sets hitPoint when an
/// obstacle or surface boundary blocks the segment; false when the segment is clear or unavailable.
// @ge-script @ge-script-try @ge-context
bool Raycast(ECS::World& world, ECS::EntityHandle surface, Mathematics::WorldPosition start,
             Mathematics::WorldPosition end, Mathematics::WorldPosition& hitPoint);

/// Solves a synchronous path from start to end on the NavigationSurface and writes waypoints into the span.
/// Returns the total number of waypoints (which may exceed the span length); 0 when no route exists.
// @ge-script @ge-context
std::int32_t FindPath(ECS::World& world, ECS::EntityHandle surface, Mathematics::WorldPosition start,
                      Mathematics::WorldPosition end, std::span<NavPathPoint> waypoints, float agentRadius = 0.5f);

} // namespace GameEngine::Navigation
