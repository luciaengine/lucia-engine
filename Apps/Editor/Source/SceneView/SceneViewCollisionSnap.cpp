#include "SceneView/SceneViewCollisionSnap.h"

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Rendering/LocalBounds.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "EditorChangeNotifications.h"
#include "Mathematics/Matrix3x3.h"
#include "Mathematics/VectorOps.h"
#include "Mathematics/Vector3F64.h"
#include "Physics/PhysicsQuery.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Picking/ScenePick.h"
#include "UndoRedo/MultiEntityComponentSnapshot.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace GameEngine::Editor
{
namespace
{
using Components::ComputeChainRotation;
using Components::ComputeParentWorldPose;
using Components::ComputeWorldPose;
using Components::DescendantsOf;
using Components::LocalBounds;
using Components::LocalTransformUnder;
using Components::Parent;
using Components::Transform;
using Components::WorldTransform;
using Mathematics::Matrix3x3;
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::Vector3F64;
using Mathematics::WorldPosition;
using Mathematics::WorldRay;

constexpr float kNormalEpsilonSq = 1.0e-8f;
constexpr float kMinProbeClearanceMeters = 0.25f;
constexpr float kLocalProbeLiftMinMeters = 0.5f;
constexpr double kPositionNoOpEpsilonSq = 1.0e-10;
constexpr float kBasisNoOpEpsilon = 1.0e-6f;

Vector3 NormalizeOrUp(const Vector3& v)
{
    const float lenSq = v.LengthSquared();
    if (!std::isfinite(lenSq) || lenSq <= kNormalEpsilonSq)
        return Vector3(0.0f, 1.0f, 0.0f);
    return v * (1.0f / std::sqrt(lenSq));
}

bool ContainsEntity(std::span<const ECS::EntityHandle> entities, ECS::EntityHandle target)
{
    return std::find(entities.begin(), entities.end(), target) != entities.end();
}

bool HasAncestorInList(ECS::World& world, ECS::EntityHandle entity,
                       std::span<const ECS::EntityHandle> candidates)
{
    ECS::EntityHandle current = entity;
    for (std::size_t depth = 0; depth < Components::kMaxHierarchyDepth; ++depth)
    {
        const Parent* parent = world.GetComponent<Parent>(current);
        if (!parent || !parent->Entity.IsValid())
            return false;
        if (ContainsEntity(candidates, parent->Entity))
            return true;
        current = parent->Entity;
    }
    return false;
}

Matrix3x3 TurnedBasis(const Quaternion& turn, const Matrix3x3& basis)
{
    return Transform::FromTRS(WorldPosition{}, turn, Vector3(1.0f, 1.0f, 1.0f)).Basis * basis;
}

// Computes the min and max signed projection of an entity's local bounds (and its descendants'
// bounds) along `axis` relative to `rootPose.Position`, after applying optional world-space `turn`.
bool ComputeBoundsProjectionAlongAxis(ECS::World& world,
                                      ECS::EntityHandle root,
                                      const WorldTransform& rootPose,
                                      const Quaternion& turn,
                                      const Vector3& axis,
                                      float& outMinProj,
                                      float& outMaxProj)
{
    bool found = false;
    float minProj = std::numeric_limits<float>::infinity();
    float maxProj = -std::numeric_limits<float>::infinity();

    const Matrix3x3 turnMatrix = Transform::FromTRS(WorldPosition{}, turn, Vector3(1.0f, 1.0f, 1.0f)).Basis;

    auto accumulateEntity = [&](ECS::EntityHandle e, const WorldTransform& entityPose)
    {
        const auto* bounds = world.GetComponent<LocalBounds>(e);
        if (!bounds)
            return;

        const Vector3& h = bounds->Box.halfExtents;
        if (h.x < 0.0f || h.y < 0.0f || h.z < 0.0f ||
            (h.x == 0.0f && h.y == 0.0f && h.z == 0.0f))
            return;

        const Vector3 relOrigin = entityPose.Position - rootPose.Position;
        const Vector3& c = bounds->Box.center;

        for (int sx = -1; sx <= 1; sx += 2)
        {
            for (int sy = -1; sy <= 1; sy += 2)
            {
                for (int sz = -1; sz <= 1; sz += 2)
                {
                    const Vector3 localCorner(c.x + static_cast<float>(sx) * h.x,
                                              c.y + static_cast<float>(sy) * h.y,
                                              c.z + static_cast<float>(sz) * h.z);
                    const Vector3 offset = relOrigin + entityPose.Basis.Transform(localCorner);
                    const Vector3 turnedOffset = turnMatrix.Transform(offset);
                    const float proj = Vector3::Dot(turnedOffset, axis);
                    minProj = std::min(minProj, proj);
                    maxProj = std::max(maxProj, proj);
                    found = true;
                }
            }
        }
    };

    accumulateEntity(root, rootPose);

    std::vector<ECS::EntityHandle> descendants;
    DescendantsOf(world, root, descendants);
    for (ECS::EntityHandle desc : descendants)
    {
        if (!world.IsValid(desc))
            continue;
        if (!world.GetComponent<LocalBounds>(desc))
            continue;
        accumulateEntity(desc, ComputeWorldPose(world, desc));
    }

    if (!found)
        return false;

    outMinProj = minProj;
    outMaxProj = maxProj;
    return true;
}

void PreviewWorldTransformPose(ECS::World& world, ECS::EntityHandle entity, const WorldTransform& pose)
{
    WorldTransform preview{};
    if (const auto* existing = world.GetComponent<WorldTransform>(entity))
        preview = *existing;
    if (std::memcmp(&preview, &pose, Components::kTransformPoseBytes) == 0 &&
        world.GetComponent<WorldTransform>(entity))
    {
        return;
    }
    preview.Position = pose.Position;
    preview.Basis = pose.Basis;
    ++preview.Version;
    world.AddComponentImmediate(entity, preview);
}

bool TransformDiffers(const Transform& a, const Transform& b)
{
    const double dx = a.Position.X - b.Position.X;
    const double dy = a.Position.Y - b.Position.Y;
    const double dz = a.Position.Z - b.Position.Z;
    if (dx * dx + dy * dy + dz * dz > kPositionNoOpEpsilonSq)
        return true;

    for (int col = 0; col < 3; ++col)
    {
        for (int row = 0; row < 3; ++row)
        {
            if (std::fabs(a.Basis[col][row] - b.Basis[col][row]) > kBasisNoOpEpsilon)
                return true;
        }
    }
    return false;
}

} // namespace

Quaternion ComputeSurfaceAlignTurn(const Vector3& fromUp, const Vector3& targetNormal)
{
    const Vector3 a = NormalizeOrUp(fromUp);
    const Vector3 b = NormalizeOrUp(targetNormal);
    const float dot = std::clamp(Vector3::Dot(a, b), -1.0f, 1.0f);

    if (dot >= 1.0f - 1.0e-6f)
        return Quaternion::Identity();

    if (dot <= -1.0f + 1.0e-6f)
    {
        // Opposite vectors: pick any stable orthogonal axis to flip 180 degrees.
        const Vector3 ref = (std::fabs(a.x) < 0.9f) ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 0.0f, 1.0f);
        const Vector3 ortho = NormalizeOrUp(Vector3::Cross(a, ref));
        return Quaternion::FromAxisAngle(ortho, Mathematics::Pi);
    }

    const Vector3 axis = Vector3::Cross(a, b);
    const float axisLen = std::sqrt(axis.LengthSquared());
    if (axisLen <= 1.0e-6f)
        return Quaternion::Identity();

    return Quaternion::FromAxisAngle(axis * (1.0f / axisLen), std::acos(dot)).Normalized();
}

CollisionSnapHit RaycastCollisionSnapSurface(const WorldRay& ray,
                                             ECS::World& world,
                                             std::span<const ECS::EntityHandle> ignoreEntities,
                                             float maxDistance)
{
    CollisionSnapHit best{};
    const Vector3 dir = NormalizeOrUp(ray.Direction);
    const WorldRay normalizedRay{ray.Origin, dir};
    const float clampedMax = (maxDistance > 0.0f && std::isfinite(maxDistance)) ? maxDistance : 10000.0f;

    // 1. Physics colliders (skipping every ignored entity's physics body).
    if (auto* phys = PhysicsECS::PhysicsWorldService::TryGet())
    {
        std::vector<Physics::BodyHandle> ignoredBodies;
        ignoredBodies.reserve(ignoreEntities.size());
        for (ECS::EntityHandle ignored : ignoreEntities)
        {
            if (!ignored.IsValid() || !world.IsValid(ignored))
                continue;
            if (const auto* bodyComp = world.GetComponent<Components::PhysicsBody>(ignored);
                bodyComp && bodyComp->body.IsValid())
            {
                ignoredBodies.push_back(bodyComp->body);
            }
        }

        Physics::RayCastQuery q{};
        q.origin = normalizedRay.Origin;
        q.direction = normalizedRay.Direction;
        q.maxDistance = clampedMax;
        std::vector<Physics::RayCastResult> hits;
        if (phys->RayCastAll(q, hits, 64u))
        {
            for (const auto& h : hits)
            {
                if (!h.HasHit())
                    continue;
                if (std::find(ignoredBodies.begin(), ignoredBodies.end(), h.body) != ignoredBodies.end())
                    continue;
                if (!best.Hit || h.distance < best.Distance)
                {
                    best.Hit = true;
                    best.Position = h.hitPoint;
                    best.Normal = NormalizeOrUp(h.hitNormal);
                    best.Distance = h.distance;
                }
            }
        }
    }

    // 2. Scene meshes, primitives, and curved terrain via the shared scene pick path.
    Scene::PickOptions pickOpts{};
    pickOpts.IncludeMeshes = true;
    pickOpts.IncludeTerrain = true;
    pickOpts.IncludePrimitives = true;
    pickOpts.IncludeBoundsFallback = false;
    pickOpts.WaitForMeshBvh = true;
    pickOpts.MaxDistance = clampedMax;
    pickOpts.IgnoreEntities = ignoreEntities;

    const Scene::PickResult pick = Picking::PickScene(normalizedRay, world, pickOpts);
    if (pick.Hit && !pick.Best.MeshBvhPending)
    {
        if (!best.Hit || pick.Best.Distance < best.Distance)
        {
            best.Hit = true;
            best.Position = pick.Best.Point;
            best.Normal = NormalizeOrUp(pick.Best.WorldNormal);
            best.Distance = pick.Best.Distance;
        }
    }

    return best;
}

void BuildCollisionSnapTargetsAndIgnoreSet(ECS::World& world,
                                           std::span<const ECS::EntityHandle> selection,
                                           std::vector<ECS::EntityHandle>& outTargets,
                                           std::vector<ECS::EntityHandle>& outIgnoreEntities)
{
    outTargets.clear();
    outIgnoreEntities.clear();

    std::vector<ECS::EntityHandle> uniqueValid;
    uniqueValid.reserve(selection.size());
    for (ECS::EntityHandle e : selection)
    {
        if (!e.IsValid() || !world.IsValid(e))
            continue;
        if (!world.GetComponent<Transform>(e))
            continue;
        if (!ContainsEntity(uniqueValid, e))
            uniqueValid.push_back(e);
    }

    outTargets.reserve(uniqueValid.size());
    for (ECS::EntityHandle e : uniqueValid)
    {
        if (!HasAncestorInList(world, e, uniqueValid))
            outTargets.push_back(e);
    }

    // Exclude every selected root and all descendants so sibling props never snap onto each other.
    outIgnoreEntities.reserve(uniqueValid.size() * 2u);
    std::vector<ECS::EntityHandle> descendants;
    for (ECS::EntityHandle root : outTargets)
    {
        if (!ContainsEntity(outIgnoreEntities, root))
            outIgnoreEntities.push_back(root);
        DescendantsOf(world, root, descendants);
        for (ECS::EntityHandle desc : descendants)
        {
            if (desc.IsValid() && !ContainsEntity(outIgnoreEntities, desc))
                outIgnoreEntities.push_back(desc);
        }
    }
}

bool ComputeEntityCollisionSnapPose(ECS::World& world,
                                    ECS::EntityHandle entity,
                                    const WorldTransform& currentWorldPose,
                                    const Quaternion& currentWorldRot,
                                    std::span<const ECS::EntityHandle> ignoreEntities,
                                    const CollisionSnapOptions& options,
                                    WorldTransform& outWorldPose,
                                    Quaternion& outWorldRot,
                                    Vector3* outSurfaceNormal)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return false;

    const auto castRay = [&](const WorldRay& ray, float maxDist) -> CollisionSnapHit
    {
        if (options.CustomRaycaster)
            return options.CustomRaycaster(ray, world, ignoreEntities, maxDist);
        return RaycastCollisionSnapSurface(ray, world, ignoreEntities, maxDist);
    };

    const Vector3 worldUp(0.0f, 1.0f, 0.0f);
    float unalignedMinY = 0.0f;
    float unalignedMaxY = 0.0f;
    const bool hasBounds = ComputeBoundsProjectionAlongAxis(
        world, entity, currentWorldPose, Quaternion::Identity(), worldUp, unalignedMinY, unalignedMaxY);

    // Probe downward first from just above the entity's top so indoor/cave ceilings overhead do not
    // intercept the snap ray; fall back to RayStartHeight above to recover props sunk under terrain.
    const float localProbeLift = std::max(hasBounds ? (unalignedMaxY + kMinProbeClearanceMeters) : kLocalProbeLiftMinMeters,
                                          kLocalProbeLiftMinMeters);
    const Vector3 downDir(0.0f, -1.0f, 0.0f);

    WorldRay localRay{currentWorldPose.Position + Vector3F64(0.0, static_cast<double>(localProbeLift), 0.0), downDir};
    CollisionSnapHit hit = castRay(localRay, options.MaxRayDistance);

    if (!hit.Hit && options.RayStartHeight > localProbeLift)
    {
        WorldRay recoveryRay{
            currentWorldPose.Position + Vector3F64(0.0, static_cast<double>(options.RayStartHeight), 0.0),
            downDir};
        hit = castRay(recoveryRay, options.MaxRayDistance + options.RayStartHeight);
    }

    if (!hit.Hit)
        return false;

    const Vector3 hitNormal = NormalizeOrUp(hit.Normal);
    Quaternion turn = Quaternion::Identity();
    if (options.AlignToNormal)
    {
        const Vector3 currentUp = NormalizeOrUp(currentWorldRot.Rotate(worldUp));
        turn = ComputeSurfaceAlignTurn(currentUp, hitNormal);
    }

    outWorldRot = (turn * currentWorldRot).Normalized();
    outWorldPose = currentWorldPose;
    if (options.AlignToNormal)
        outWorldPose.Basis = TurnedBasis(turn, currentWorldPose.Basis);

    // Rest the lowest point along the support direction flush on the hit surface.
    const Vector3 supportAxis = options.AlignToNormal ? hitNormal : worldUp;
    float bottomLift = 0.0f;
    if (options.UseBoundsBottom)
    {
        float minProj = 0.0f;
        float maxProj = 0.0f;
        if (ComputeBoundsProjectionAlongAxis(world, entity, currentWorldPose, turn, supportAxis, minProj, maxProj))
            bottomLift = -minProj;
    }

    const float totalLift = bottomLift + options.SurfaceOffset;
    outWorldPose.Position = hit.Position + Vector3F64(supportAxis) * static_cast<double>(totalLift);

    if (outSurfaceNormal)
        *outSurfaceNormal = hitNormal;
    return true;
}

CollisionSnapSummary SnapEntitiesToCollisionSurface(ECS::World& world,
                                                    std::span<const ECS::EntityHandle> selection,
                                                    const CollisionSnapOptions& options,
                                                    UndoRedoService* undo,
                                                    EditorChangeNotifications* notifications)
{
    CollisionSnapSummary summary{};

    std::vector<ECS::EntityHandle> targets;
    std::vector<ECS::EntityHandle> ignoreEntities;
    BuildCollisionSnapTargetsAndIgnoreSet(world, selection, targets, ignoreEntities);
    summary.RequestedCount = targets.size();
    if (targets.empty())
        return summary;

    struct PlannedUpdate
    {
        ECS::EntityHandle Entity{};
        Transform NewLocal{};
        WorldTransform NewWorld{};
        Quaternion NewWorldRot{};
        Vector3 SurfaceNormal{0.0f, 1.0f, 0.0f};
    };

    std::vector<PlannedUpdate> updates;
    updates.reserve(targets.size());
    summary.Entities.reserve(targets.size());

    for (ECS::EntityHandle entity : targets)
    {
        const Transform* existingLocal = world.GetComponent<Transform>(entity);
        if (!existingLocal)
            continue;

        const WorldTransform currentWorld = ComputeWorldPose(world, entity);
        const Quaternion currentRot = ComputeChainRotation(world, entity);
        const bool hasParent = world.GetComponent<Parent>(entity) != nullptr;
        const WorldTransform parentWorld = hasParent ? ComputeParentWorldPose(world, entity) : WorldTransform{};

        WorldTransform snappedWorld{};
        Quaternion snappedRot{};
        Vector3 surfaceNormal{0.0f, 1.0f, 0.0f};

        CollisionSnapEntityResult entry{};
        entry.Entity = entity;
        if (ComputeEntityCollisionSnapPose(world, entity, currentWorld, currentRot, ignoreEntities, options,
                                           snappedWorld, snappedRot, &surfaceNormal))
        {
            Transform nextLocal = *existingLocal;
            if (options.AlignToNormal)
            {
                nextLocal = LocalTransformUnder(snappedWorld, hasParent ? &parentWorld : nullptr);
            }
            else
            {
                nextLocal.Position = Components::LocalPositionUnder(parentWorld, snappedWorld.Position);
            }

            if (TransformDiffers(*existingLocal, nextLocal))
            {
                updates.push_back(PlannedUpdate{entity, nextLocal, snappedWorld, snappedRot, surfaceNormal});
            }
            entry.Snapped = true;
            entry.Position = snappedWorld.Position;
            entry.SurfaceNormal = surfaceNormal;
            ++summary.SnappedCount;
        }
        summary.Entities.push_back(entry);
    }

    if (updates.empty())
        return summary;

    std::vector<ECS::EntityHandle> modifiedEntities;
    modifiedEntities.reserve(updates.size());
    for (const auto& u : updates)
        modifiedEntities.push_back(u.Entity);

    auto applyUpdates = [&]()
    {
        for (const auto& u : updates)
        {
            (void)Editor::TeleportPhysicsBody(&world, u.Entity, u.NewWorld.Position, u.NewWorldRot);
            world.AddComponentImmediate(u.Entity, u.NewLocal);
            PreviewWorldTransformPose(world, u.Entity, u.NewWorld);
            if (notifications)
            {
                notifications->NotifyComponentChanged(
                    {&world, u.Entity, ECS::GetComponentTypeId<Transform>(),
                     EditorChangeNotifications::ChangeKind::Commit});
            }
        }
    };

    if (undo)
    {
        auto target = MultiEntityUndo::MakeComponentSnapshotTarget(
            &world, modifiedEntities, ECS::GetComponentTypeId<Transform>(), notifications);
        const char* label = options.AlignToNormal ? "Snap & Align to Surface" : "Snap to Surface";
        auto edit = undo->BeginInteractiveEdit(label, std::move(target));
        applyUpdates();
        edit.Commit();
    }
    else
    {
        applyUpdates();
    }

    return summary;
}

} // namespace GameEngine::Editor
