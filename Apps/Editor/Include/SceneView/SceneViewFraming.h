#pragma once

#include <cmath>

#include "Mathematics/Geometry.h"
#include "Mathematics/WorldPosition.h"

namespace GameEngine
{
struct SceneViewCameraPose;
namespace ECS
{
class World;
struct EntityHandle;
} // namespace ECS
} // namespace GameEngine

namespace GameEngine::Editor
{

// World bounds of an entity and all of its descendants, for camera
// framing. Multi-submesh model roots typically carry no LocalBounds of their
// own — the union over the Parent-linked subtree is what "frame this model"
// actually means.
struct SubtreeWorldBounds
{
    // The origin of the sector of the root's position: Box and FallbackPosition are offsets from it, so a far
    // root frames to the 32-bit rounding of its offset from that origin. In sector (0,0,0) it is the world origin.
    Mathematics::WorldPosition Anchor{};
    // Union of every LocalBounds in the subtree, as offsets from Anchor.
    // Only meaningful when HasBounds is true.
    Mathematics::AABB Box{};
    // Root's world position, rounded once as an offset from Anchor: the framing target when no node carries bounds.
    Mathematics::WorldPosition FallbackPosition{};
    bool HasBounds = false;

    Mathematics::WorldPosition Center() const { return Anchor + (Box.min + Box.max) * 0.5f; }

    // Radius of the bounding sphere enclosing Box.
    float Radius() const
    {
        const Mathematics::Vector3 halfExtents = (Box.max - Box.min) * 0.5f;
        return std::sqrt(Mathematics::Vector3::Dot(halfExtents, halfExtents));
    }
};

// The box of `root` and its descendants in the frame of the root's sector: the union of each LocalBounds. False
// when `root` is not valid; with no bounds, HasBounds is false and FallbackPosition is the root's.
bool ComputeSubtreeWorldBounds(ECS::World& world, ECS::EntityHandle root, SubtreeWorldBounds& out);

// The box of every entity with LocalBounds, for Frame All, in the frame of the sector of the first one found.
// HasBounds is false when no entity has bounds.
SubtreeWorldBounds ComputeSceneWorldBounds(ECS::World& world);

// What framing aims at: the point, and the distance from it for an orthographic or 2D view or a caller that
// gives none.
struct FramingTarget
{
    Mathematics::WorldPosition Target{};
    float Distance = 0.0f;
};

// The target of framing `bounds`: the box center at 1.8 times the box's radius (at least 0.5 m), or the root's
// position at 3 m when the subtree has no bounds.
FramingTarget ComputeFramingTarget(const SubtreeWorldBounds& bounds);

// The Scene View pose that looks along `direction` (from the camera toward the target,
// any length) at `target` from `distance` away, in the camera's yaw/pitch convention:
// look = (cos(pitch)cos(yaw), sin(pitch), cos(pitch)sin(yaw)), yaw 0 looking down +X.
// False, leaving `out` unchanged, when `direction` has no length.
bool ComputeLookAtPose(const Mathematics::WorldPosition& target, const Mathematics::Vector3& direction,
                       float distance, SceneViewCameraPose& out);

// The perspective pose that frames `bounds`, a box of offsets from `anchor`: every corner inside the view with a 10% margin,
// the box center as the orbit pivot, the yaw and pitch of `currentPose` kept. A flat box (one
// extent under a tenth of the largest) seen within 30 degrees of edge-on is viewed from 30 degrees
// off its plane instead: from the low side only when `currentPose` is past the box's low face,
// from the high side otherwise. `fieldOfViewDeg` is the vertical
// field of view in degrees, `aspect` the view's width over its height, and `nearClip` the
// closest the camera may come to any corner.
SceneViewCameraPose ComputePerspectiveFramingPose(const Mathematics::WorldPosition& anchor, const Mathematics::AABB& bounds,
                                                  const SceneViewCameraPose& currentPose,
                                                  float fieldOfViewDeg, float aspect, float nearClip);

// The Scene View's far clip for a camera `distance` from its orbit pivot: the configured
// `farClip`, or twice the distance when that is larger, so a framed object is never clipped.
float ExpandFarClipForFraming(float farClip, float distance);

} // namespace GameEngine::Editor
