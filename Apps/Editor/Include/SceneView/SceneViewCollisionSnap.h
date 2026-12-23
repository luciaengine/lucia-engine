#pragma once

#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Mathematics/WorldRay.h"

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace GameEngine::Editor
{
class EditorChangeNotifications;
class UndoRedoService;

/// Result of a downward collision raycast for surface snapping.
struct CollisionSnapHit
{
    bool Hit = false;
    Mathematics::WorldPosition Position{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float Distance = 0.0f;
};

/// Optional raycast hook (used by deterministic tests or custom surfaces).
/// When unset, queries PhysicsWorldService (filtering out ignored entities) and Picking::PickScene.
using CollisionSnapRaycaster = std::function<CollisionSnapHit(
    const Mathematics::WorldRay& ray,
    ECS::World& world,
    std::span<const ECS::EntityHandle> ignoreEntities,
    float maxDistance)>;

/// Configuration for single- and multi-entity 3D collision-based snapping.
struct CollisionSnapOptions
{
    bool AlignToNormal = false;      ///< Rotate entity +Y up axis to the hit surface normal, preserving heading.
    bool UseBoundsBottom = true;     ///< Rest the lowest local-bounds point on the surface instead of the pivot.
    float SurfaceOffset = 0.0f;      ///< Extra lift along the hit normal (meters).
    float RayStartHeight = 50.0f;    ///< Fallback ray lift above the entity to recover sunken props onto terrain/meshes.
    float MaxRayDistance = 10000.0f; ///< Maximum downward ray distance (meters).
    CollisionSnapRaycaster CustomRaycaster{};
};

/// Per-entity outcome of a multi-entity collision snap operation.
struct CollisionSnapEntityResult
{
    ECS::EntityHandle Entity{};
    bool Snapped = false;
    Mathematics::WorldPosition Position{};
    Mathematics::Vector3 SurfaceNormal{0.0f, 1.0f, 0.0f};
};

/// Aggregate outcome of SnapEntitiesToCollisionSurface.
struct CollisionSnapSummary
{
    std::size_t RequestedCount = 0;
    std::size_t SnappedCount = 0;
    std::vector<CollisionSnapEntityResult> Entities;
};

/// Shortest-arc quaternion that rotates unit direction `fromUp` onto unit direction `targetNormal`.
Mathematics::Quaternion ComputeSurfaceAlignTurn(const Mathematics::Vector3& fromUp,
                                                const Mathematics::Vector3& targetNormal);

/// Casts `ray` against physics bodies (skipping ignored entities) and scene meshes/terrain,
/// returning the nearest non-ignored surface hit.
CollisionSnapHit RaycastCollisionSnapSurface(const Mathematics::WorldRay& ray,
                                             ECS::World& world,
                                             std::span<const ECS::EntityHandle> ignoreEntities,
                                             float maxDistance = 10000.0f);

/// Deduplicates root-most transform targets from `selection` (skipping entities whose ancestor is
/// also selected) and fills `outIgnoreEntities` with every selected entity and all descendants so
/// multi-selected props never snap onto themselves or each other.
void BuildCollisionSnapTargetsAndIgnoreSet(ECS::World& world,
                                           std::span<const ECS::EntityHandle> selection,
                                           std::vector<ECS::EntityHandle>& outTargets,
                                           std::vector<ECS::EntityHandle>& outIgnoreEntities);

/// Computes the snapped world pose and rotation for `entity` starting from `currentWorldPose`.
/// Returns false when no non-ignored surface lies beneath the entity.
bool ComputeEntityCollisionSnapPose(ECS::World& world,
                                    ECS::EntityHandle entity,
                                    const Components::WorldTransform& currentWorldPose,
                                    const Mathematics::Quaternion& currentWorldRot,
                                    std::span<const ECS::EntityHandle> ignoreEntities,
                                    const CollisionSnapOptions& options,
                                    Components::WorldTransform& outWorldPose,
                                    Mathematics::Quaternion& outWorldRot,
                                    Mathematics::Vector3* outSurfaceNormal = nullptr);

/// Snaps every root-most entity in `selection` onto the underlying collision surface (curved
/// terrain, meshes, or physics colliders) in a single atomic undo/redo transaction.
/// Records no history entry when nothing moved.
CollisionSnapSummary SnapEntitiesToCollisionSurface(ECS::World& world,
                                                    std::span<const ECS::EntityHandle> selection,
                                                    const CollisionSnapOptions& options = {},
                                                    UndoRedoService* undo = nullptr,
                                                    EditorChangeNotifications* notifications = nullptr);

} // namespace GameEngine::Editor
