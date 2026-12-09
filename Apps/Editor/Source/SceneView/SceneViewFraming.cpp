#include "SceneView/SceneViewFraming.h"

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Mathematics/Angle.h"
#include "Mathematics/VectorOps.h"
#include "Rendering/Common/Math.h"
#include "SceneView/SceneViewCameraRig.h"
#include "SceneView/SceneViewController.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

// The origin of the sector of `position`: the frame framing works in.
Mathematics::WorldPosition SectorOriginOf(const Mathematics::WorldPosition& position)
{
    Mathematics::Vector3Int sector;
    Mathematics::Vector3 local;
    position.ToSector(sector, local);
    return Mathematics::WorldPosition::FromSector(sector, Mathematics::Vector3{});
}

// The box of what `entity` draws, as offsets from `anchor`: its LocalBounds.
bool EntityWorldBounds(ECS::World& world, ECS::EntityHandle entity, const Mathematics::WorldPosition& anchor,
                       Mathematics::AABB& out)
{
    const auto* bounds = world.GetComponent<Components::LocalBounds>(entity);
    if (!bounds || bounds->Box.RadiusSquared() <= 0.0f)
        return false;

    const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
    if (!worldXf)
        return false;

    out = bounds->Box.TransformToAABB(worldXf->ToMatrix4x4(worldXf->GetPosition() - anchor).Data());
    return true;
}

void AccumulateWorldBounds(ECS::World& world, ECS::EntityHandle entity, SubtreeWorldBounds& out)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return;

    Mathematics::AABB aabb;
    if (!EntityWorldBounds(world, entity, out.Anchor, aabb))
        return;
    if (!out.HasBounds)
    {
        out.Box = aabb;
        out.HasBounds = true;
        return;
    }

    out.Box.min.x = std::min(out.Box.min.x, aabb.min.x);
    out.Box.min.y = std::min(out.Box.min.y, aabb.min.y);
    out.Box.min.z = std::min(out.Box.min.z, aabb.min.z);
    out.Box.max.x = std::max(out.Box.max.x, aabb.max.x);
    out.Box.max.y = std::max(out.Box.max.y, aabb.max.y);
    out.Box.max.z = std::max(out.Box.max.z, aabb.max.z);
}

} // namespace

bool ComputeSubtreeWorldBounds(ECS::World& world, ECS::EntityHandle root, SubtreeWorldBounds& out)
{
    out = {};
    if (!root.IsValid() || !world.IsValid(root))
        return false;

    // Fallback target for the no-bounds case. WorldTransform is the rendered
    // truth; the local Transform position covers entities the hierarchy
    // system has not visited yet.
    Mathematics::WorldPosition rootPosition{};
    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(root))
        rootPosition = worldXf->GetPosition();
    else if (const auto* xf = world.GetComponent<Components::Transform>(root))
        rootPosition = xf->GetPosition();
    out.Anchor = SectorOriginOf(rootPosition);
    out.FallbackPosition = out.Anchor + (rootPosition - out.Anchor);

    AccumulateWorldBounds(world, root, out);

    std::vector<ECS::EntityHandle> descendants;
    Components::DescendantsOf(world, root, descendants);
    for (ECS::EntityHandle descendant : descendants)
        AccumulateWorldBounds(world, descendant, out);

    return true;
}

SubtreeWorldBounds ComputeSceneWorldBounds(ECS::World& world)
{
    SubtreeWorldBounds out;
    for (auto* archetype : world.GetAllArchetypes())
    {
        if (!archetype)
            continue;
        for (const auto& entity : archetype->CollectEntities())
        {
            const auto* bounds = world.GetComponent<Components::LocalBounds>(entity);
            const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
            if (!bounds || bounds->Box.RadiusSquared() <= 0.0f || !worldXf)
                continue;
            if (!out.HasBounds)
                out.Anchor = SectorOriginOf(worldXf->GetPosition());
            AccumulateWorldBounds(world, entity, out);
        }
    }
    return out;
}

FramingTarget ComputeFramingTarget(const SubtreeWorldBounds& bounds)
{
    constexpr float kRadiusScale = 1.8f;
    constexpr float kMinimumDistance = 0.5f;
    constexpr float kNoBoundsDistance = 3.0f;
    if (!bounds.HasBounds)
        return {bounds.FallbackPosition, kNoBoundsDistance};
    return {bounds.Center(), std::max(bounds.Radius() * kRadiusScale, kMinimumDistance)};
}

bool ComputeLookAtPose(const Mathematics::WorldPosition& target, const Mathematics::Vector3& direction,
                       float distance, SceneViewCameraPose& out)
{
    const float length = std::sqrt(Mathematics::Vector3::Dot(direction, direction));
    if (length < 1.0e-6f)
        return false;
    const Mathematics::Vector3 look(direction.x / length, direction.y / length, direction.z / length);
    constexpr float kDegreesPerRadian = 180.0f / Mathematics::Pi;
    out.Position = target + look * -distance;
    out.YawDeg = std::atan2(look.z, look.x) * kDegreesPerRadian;
    out.PitchDeg = std::asin(look.y) * kDegreesPerRadian;
    out.Distance = distance;
    return true;
}

SceneViewCameraPose ComputePerspectiveFramingPose(const Mathematics::WorldPosition& anchor, const Mathematics::AABB& bounds,
                                                  const SceneViewCameraPose& currentPose,
                                                  float fieldOfViewDeg, float aspect, float nearClip)
{
    using Mathematics::Vector3;
    const auto box = Mathematics::BoundingBox::FromMinMax(bounds.min, bounds.max);
    const Vector3 center = box.center;
    const Vector3 halfExtents = box.halfExtents;
    const Mathematics::WorldPosition pivot = anchor + center;
    // The camera's offset from the box's low corner, so a far camera compares sides in a small frame.
    const Vector3 fromLowCorner = currentPose.Position - (anchor + bounds.min);
    Vector3 look = Vector3(CameraRig::LookDirection(currentPose.YawDeg, currentPose.PitchDeg));

    // A box whose thin side is under a tenth of its largest is flat: seen level, it fills a strip of
    // the view. A floor counts as flat with everything that stands on it below that share of its size.
    constexpr float kFlatThicknessRatio = 0.1f;
    // The sine of 30 degrees: a flat box is never viewed closer to edge-on than that.
    constexpr float kMinimumPlaneViewSine = 0.5f;
    const float flatThickness = std::max({halfExtents.x, halfExtents.y, halfExtents.z}) * kFlatThicknessRatio;
    for (size_t axis = 0; axis < 3; ++axis)
    {
        if (halfExtents[axis] > flatThickness ||
            halfExtents[(axis + 1) % 3] <= flatThickness ||
            halfExtents[(axis + 2) % 3] <= flatThickness ||
            std::abs(look[axis]) >= kMinimumPlaneViewSine)
            continue;

        look[axis] = 0.0f;
        look = look.NormalizeOrZero() * std::sqrt(1.0f - kMinimumPlaneViewSine * kMinimumPlaneViewSine);
        // Only a camera past the low face views from that side, so a camera standing among the
        // objects on a floor views the floor from above.
        look[axis] = fromLowCorner[axis] < 0.0f ? kMinimumPlaneViewSine : -kMinimumPlaneViewSine;
        break;
    }

    SceneViewCameraPose result = currentPose;
    // look is a unit vector here, so the pose is always set.
    ComputeLookAtPose(pivot, look, nearClip, result);
    // The fit reads only the size of each corner's offset along right and up, so the sign of the
    // pan basis does not matter.
    Mathematics::Vector3F64 rigRight;
    Mathematics::Vector3F64 rigUp;
    CameraRig::PanBasis(result.YawDeg, result.PitchDeg, rigRight, rigUp);
    const Vector3 right = Vector3(rigRight);
    const Vector3 up = Vector3(rigUp);
    look = Vector3(CameraRig::LookDirection(result.YawDeg, result.PitchDeg));

    constexpr float kFramingPadding = 1.1f;
    const float tanHalfVertical = std::tan(Mathematics::ToRadians(fieldOfViewDeg) * 0.5f);
    const float tanHalfHorizontal = tanHalfVertical * aspect;
    float distance = box.Radius() + nearClip;
    const Mathematics::AABB centeredBounds{halfExtents * -1.0f, halfExtents};
    for (const Vector3& offset : centeredBounds.Corners())
    {
        const float depth = Vector3::Dot(offset, look);
        distance = std::max({distance, nearClip - depth,
                             kFramingPadding * std::abs(Vector3::Dot(offset, right)) / tanHalfHorizontal - depth,
                             kFramingPadding * std::abs(Vector3::Dot(offset, up)) / tanHalfVertical - depth});
    }

    result.Position = CameraRig::OrbitCameraPosition(pivot, result.YawDeg, result.PitchDeg, distance);
    result.Distance = distance;
    return result;
}

float ExpandFarClipForFraming(float farClip, float distance)
{
    constexpr float kFarClipDistanceScale = 2.0f;
    return std::max(farClip, distance * kFarClipDistanceScale);
}

} // namespace GameEngine::Editor
