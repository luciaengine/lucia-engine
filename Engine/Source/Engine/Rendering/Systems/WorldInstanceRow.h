#pragma once

// The GPUScene row of one drawn world instance and its per-view submissions: what every writer of world rows
// (RenderExtractionSystem's lanes, the far rows of FarDrawGroups) builds a row and its records with, so rows
// written by two writers from the same inputs hold the same bytes.

#include "Components/Animation/AnimatorRef.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "ECS/ChangeFilter.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/Systems/WorldInstanceUtils.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector3Int.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/RenderLayerMask.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Rendering
{
struct GPUFarSphere;
struct GPUInstance;
struct ViewDesc;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

/// The far sphere of a row with sector-local `matrix`: the sphere of `localCenter` and `localRadius` in the row's frame,
/// moved as BuildGpuInstancePayload moves a row's bounds, so a part on its root's frame and the root's far row hold the
/// same bytes. `lodBias` is the far decision's bias.
Rendering::GPUFarSphere MakeFarSphere(const Mathematics::Matrix4x4& matrix, const Mathematics::Vector3& localCenter,
                                      float localRadius, float lodBias);

/// An ordered hash of the views of `views` that draw world `worldId`: each view's id, world and active layers, then
/// their count. With `persistentOnly` the OnDemand views (probe captures, mirrors) are left out. A change of the hash is
/// a change of the views that a world's submissions name.
uint64 HashWorldViews(std::span<const Rendering::ViewDesc> views, uint64 worldId, bool persistentOnly);

/// `entity`'s component C when it has one and it is switched on; null otherwise.
template <typename C>
const C* EnabledComponent(const ECS::World& world, ECS::EntityHandle entity)
{
    const C* component = world.GetComponent<C>(entity);
    return component && world.IsComponentEnabled(entity, ECS::GetComponentTypeId<C>()) ? component : nullptr;
}

/// True when a chunk with component C took a write grant since `gate`. The gate takes `entrySampledVersion`, the
/// world's system version read before the caller's reads, so a write in the same run is seen by the next call.
template <typename C>
bool ColumnChangedSince(ECS::World& world, ECS::ChangeGate& gate, uint64 entrySampledVersion)
{
    const bool fired = world.Query<ECS::Read<C>>().template ColumnChangedSince<C>(gate);
    gate.LastRunVersion = entrySampledVersion;
    return fired;
}

/// Calls `visit.template operator()<C>()` for each component C whose holder's row changes each frame through a channel
/// that no change probe sees (a skin palette, an animation, morph weights): extraction prepares such a row again every
/// frame from its own components.
template <typename Visit>
void ForEachRefreshedEachFrameComponent(Visit&& visit)
{
    visit.template operator()<Components::SkinnedMeshRenderer>();
    visit.template operator()<Components::SkeletonRef>();
    visit.template operator()<Components::AnimatorRef>();
    visit.template operator()<Components::MorphTargetWeights>();
}

/// Whether extraction prepares the row of `entity` again every frame (ForEachRefreshedEachFrameComponent).
bool IsRefreshedEachFrame(const ECS::World& world, ECS::EntityHandle entity);

} // namespace GameEngine::Engine::Renderer
