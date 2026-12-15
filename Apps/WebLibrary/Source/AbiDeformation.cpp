// Meshes a page deforms itself: skins it poses (ge_skin_create, ge_skin_destroy,
// ge_skin_set_pose, ge_entity_set_skin) and morph target weights (ge_entity_set_morph_weights)
// (Apps/WebLibrary/ts/src/abi.ts).

#include "AbiDeformation.h"

#include "AbiEntities.h"
#include "AbiErrors.h"
#include "AbiLifecycle.h"
#include "AbiQuery.h"
#include "AbiRenderResources.h"
#include "Engine/PageResources/PageSkins.h"

#include "Assets/ModelAsset.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"

#include <emscripten/emscripten.h>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace GameEngine::WebLibrary
{

namespace
{

using GameEngine::PageResources::PageSkin;
using GameEngine::PageResources::PageSkins;

PageSkins g_Skins;

/// The live entity of a call that writes components; false, with the last error, otherwise.
bool EntityForWrite(uint64_t entityId, std::string_view call, ECS::World*& outWorld, ECS::EntityHandle& outEntity)
{
    if (RefuseWhileQueryRuns(call))
        return false;
    outWorld = WorldForCall(call);
    return outWorld && ResolveEntity(*outWorld, entityId, call, outEntity);
}

/// The highest joint index the skinned mesh of `renderer` names, or -1 when its mesh has no
/// joints and weights. The last error names `call` when the renderer does not hold the mesh.
int64_t HighestJointOf(const Components::MeshRenderer& renderer, uint64_t entityId, std::string_view call)
{
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    if (!renderServices)
    {
        SetLastError("{} needs the renderer that ge_create brings up.", call);
        return -1;
    }
    const Rendering::MeshGPURegistry& meshes = renderServices->GetMeshGPURegistry();
    const Rendering::MeshGPURegistry::TableScope scope(meshes);
    const auto* entry = meshes.FindByKey({renderer.modelAssetGuid.ToGuid(), renderer.meshId});
    if (!entry || !entry->cpuMesh || !Rendering::IsSkinned(entry->vertexFlags))
    {
        SetLastError("{}: the mesh of entity {} has no joints and weights.", call, entityId);
        return -1;
    }
    const auto& joints = entry->cpuMesh->Joints0;
    return joints.empty() ? 0 : *std::max_element(joints.begin(), joints.end());
}

void RemoveSkin(ECS::World& world, ECS::EntityHandle entity)
{
    if (world.HasComponent<Components::SkeletonRef>(entity))
        world.RemoveComponentImmediate<Components::SkeletonRef>(entity);
    if (world.HasComponent<Components::SkinnedMeshRenderer>(entity))
        world.RemoveComponentImmediate<Components::SkinnedMeshRenderer>(entity);
}

} // namespace

void DropPageSkins()
{
    g_Skins.Clear();
}

} // namespace GameEngine::WebLibrary

using namespace GameEngine;
using namespace GameEngine::WebLibrary;

extern "C"
{

/// A skin of `jointCount` joints that the page poses with ge_skin_set_pose; its handle, or 0.
EMSCRIPTEN_KEEPALIVE uint32_t ge_skin_create(uint32_t jointCount)
{
    constexpr std::string_view kCall = "ge_skin_create";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return 0;
    return g_Skins.Create(jointCount, kCall);
}

/// Ends a skin handle. Entities bound to the skin keep its last pose until they lose it.
EMSCRIPTEN_KEEPALIVE int32_t ge_skin_destroy(uint32_t skin)
{
    constexpr std::string_view kCall = "ge_skin_destroy";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    return g_Skins.Destroy(skin, kCall) ? kOk : kFailed;
}

/// Writes the pose of a skin: `jointCount` column-major 4x4 skin matrices (PageSkins::SetPose).
/// Every entity bound to the skin draws the pose from the next frame.
EMSCRIPTEN_KEEPALIVE int32_t ge_skin_set_pose(uint32_t skin, const float* matrices, uint32_t jointCount)
{
    constexpr std::string_view kCall = "ge_skin_set_pose";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    return g_Skins.SetPose(skin, matrices, jointCount, kCall) ? kOk : kFailed;
}

/// Makes the skinned mesh of an entity follow `skin`; skin 0 returns the entity to its bind pose.
/// The entity must draw a mesh with joints and weights (ge_entity_set_renderer) whose joint
/// indices are all below the skin's joint count.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_set_skin(uint64_t entityId, uint32_t skin)
{
    constexpr std::string_view kCall = "ge_entity_set_skin";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    ECS::World* world = nullptr;
    ECS::EntityHandle entity;
    if (!EntityForWrite(entityId, kCall, world, entity))
        return kFailed;
    if (skin == 0)
    {
        RemoveSkin(*world, entity);
        return kOk;
    }
    const PageSkin* pageSkin = g_Skins.Find(skin, kCall);
    if (!pageSkin)
        return kFailed;
    const auto* renderer = world->GetComponent<Components::MeshRenderer>(entity);
    if (!renderer)
    {
        SetLastError("{}: entity {} draws no mesh; bind one with ge_entity_set_renderer first.", kCall, entityId);
        return kFailed;
    }
    const int64_t highestJoint = HighestJointOf(*renderer, entityId, kCall);
    if (highestJoint < 0)
        return kFailed;
    if (highestJoint >= pageSkin->JointCount)
    {
        SetLastError("{}: the mesh of entity {} names joint {}, and skin {} has {} joints.", kCall, entityId,
                     highestJoint, skin, pageSkin->JointCount);
        return kFailed;
    }
    const auto* current = world->GetComponent<Components::SkeletonRef>(entity);
    if (current && current->runtimeId == pageSkin->RuntimeId)
        return kOk;

    // The removal hook releases the reference the replaced SkeletonRef held.
    RemoveSkin(*world, entity);
    auto& store = Engine::Renderer::SkeletonStore::Instance();
    store.RetainRuntime(pageSkin->RuntimeId);
    Components::SkeletonRef reference{};
    reference.skeletonId = pageSkin->SkeletonId;
    reference.runtimeId = pageSkin->RuntimeId;
    reference.runtimeGeneration = store.GetRuntimeGeneration(pageSkin->RuntimeId);
    world->AddComponentImmediate(entity, reference);
    Components::SkinnedMeshRenderer skinned{};
    skinned.skeletonId = pageSkin->SkeletonId;
    world->AddComponentImmediate(entity, skinned);
    return kOk;
}

/// Writes the morph target weights of an entity's mesh: `count` weights, the rest 0. The engine
/// blends the mesh's morph targets (ge_mesh_create) into a mesh of the entity's own.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_set_morph_weights(uint64_t entityId, const float* weights, uint32_t count)
{
    constexpr std::string_view kCall = "ge_entity_set_morph_weights";
    constexpr uint32_t kMaxWeights = Components::MorphTargetWeights::kMaxWeights;
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    ECS::World* world = nullptr;
    ECS::EntityHandle entity;
    if (!EntityForWrite(entityId, kCall, world, entity))
        return kFailed;
    if (count > kMaxWeights || (count > 0 && !weights))
    {
        SetLastError("{} takes 0 to {} weights (got {}).", kCall, kMaxWeights, weights ? count : 0u);
        return kFailed;
    }
    if (!std::all_of(weights, weights + count, [](float weight) { return std::isfinite(weight); }))
    {
        SetLastError("{}: a weight is not finite.", kCall);
        return kFailed;
    }
    if (!world->HasComponent<Components::MorphTargetWeights>(entity))
        world->AddComponentImmediate(entity, Components::MorphTargetWeights{});
    const auto* current = world->GetComponent<Components::MorphTargetWeights>(entity);
    if (std::equal(weights, weights + count, current->weights) &&
        std::all_of(current->weights + count, current->weights + kMaxWeights, [](float weight) { return weight == 0.0f; }))
        return kOk;
    auto* morph = world->GetComponentForWrite<Components::MorphTargetWeights>(entity);
    std::copy_n(weights, count, morph->weights);
    std::fill(morph->weights + count, morph->weights + kMaxWeights, 0.0f);
    ++morph->version;
    return kOk;
}

} // extern "C"
