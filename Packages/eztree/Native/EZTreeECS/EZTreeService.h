#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "EZTree/EZTreeGenerator.h"
#include "EZTreeECS/EZTreeVariantMaterials.h"
#include "Rendering/Core/GPUScene.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

namespace GameEngine
{
namespace Components
{
struct EZTree;
}

namespace Engine::Renderer
{
class RenderServices;
}

namespace EZTreeECS
{

/// One generated tree shared by every tree with equal options: its meshes, its
/// materials and its stats. Trees of one variant draw as instances of one batch.
struct TreeVariant
{
    uint64 Hash = 0;
    uint32 Slot = 0;
    uint32 RefCount = 0;
    GUID MeshKey;
    Rendering::MeshGPUHandle Combined;
    Rendering::MeshGPUHandle Branches;
    Rendering::MeshGPUHandle Leaves;
    Rendering::MeshGPUHandle Trellis;
    TreeVariantMaterials Materials;
    bool MaterialsReady = false;
    bool MaterialsAwaitLoad = false;
    Mathematics::BoundingBox Bounds{};
    float ImpostorRadius = 0.0f; // Largest vertex distance from Bounds.center: the impostor's sphere.
    uint32 VertexCount = 0;
    uint32 TriangleCount = 0;
    uint32 BranchCount = 0;
};

// The service tracks per-entity GPU rows and variant binding so world hooks can release them immediately.
struct TreeRuntimeState
{
    uint64 OptionsHash = 0;
    uint64 MaterialHash = 0;
    uint64 CombinedMeshHandleId = 0;
    uint64 BranchMeshHandleId = 0;
    uint64 LeafMeshHandleId = 0;
    uint64 TrellisMeshHandleId = 0;
    uint32 BranchInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    uint32 LeafInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    uint32 TrellisInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    GUID MeshGuid{};
    bool MaterialsAwaitLoad = false;
};

void ResetTreeComponentRuntimeFields(Components::EZTree& tree);
void SyncTreeComponentRuntimeFields(Components::EZTree& tree, const TreeRuntimeState& state);

/// Owns the tree variants and per-entity runtime bindings. A tree takes a reference to the
/// variant of its options hash and gives it back when its options change or the tree goes away;
/// the last reference frees the meshes and returns the slot. Thread safe.
class EZTreeService
{
public:
    static EZTreeService& Get();
    static EZTreeService* TryGet();

    void Initialize(Engine::Renderer::RenderServices* renderServices);
    void Shutdown();

    /// The variant of `hash`, generated from `options` when no tree holds it, with one
    /// more reference. Returns a copy: the table can grow under another thread.
    TreeVariant AcquireVariant(uint64 hash, const EZTree::TreeOptions& options);
    void ReleaseVariant(uint64 hash);
    /// The variant of `hash` without a new reference; Hash is 0 when no tree holds it.
    TreeVariant FindVariant(uint64 hash);
    /// Registers the materials of `hash` again at the next Refresh.
    void InvalidateMaterials(uint64 hash);

    /// Registers the materials again for every variant whose wind materials are not
    /// ready, and regenerates every mesh after an in-place device rebuild freed them.
    void Refresh(uint64 deviceRebuildGeneration);


    std::optional<TreeRuntimeState> FindTreeRuntime(uint64 worldId, ECS::EntityHandle entity) const;
    void StoreTreeRuntime(uint64 worldId, ECS::EntityHandle entity, const TreeRuntimeState& state);
    void EraseTreeRuntime(uint64 worldId, ECS::EntityHandle entity);

    // Removes live GPU scene rows in `state`, appends their departing shadow-caster spheres,
    // and resets the row indices. Returns the count of rows that could not be freed because
    // GPUScene was unavailable.
    uint32 ReleasePartInstances(Engine::Renderer::RenderServices& renderServices,
                                TreeRuntimeState& state,
                                std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters);

    // Shared full-release path used by extraction regeneration, component removal, and shutdown:
    // releases live GPU scene rows, unregisters the procedural mesh, and clears `state`.
    uint32 ReleaseTreeResources(Engine::Renderer::RenderServices& renderServices,
                                TreeRuntimeState& state,
                                std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters);

    // World removal hook entry point: removes ownership for `(worldId, entity)`, releases its
    // GPU resources, queues departing shadow-caster spheres for `worldId`, and clears `tree`.
    void ReleaseTreeForEntity(uint64 worldId, ECS::EntityHandle entity, Components::EZTree& tree);

    // Appends and clears any hook-queued shadow-caster spheres for `worldId`.
    void DrainPendingCasterChanges(uint64 worldId,
                                   std::vector<Engine::Renderer::ShadowCasterChangeSphere>& outChanges);

    std::optional<TreeRuntimeState> TakeTreeRuntime(uint64 worldId, ECS::EntityHandle entity);

private:
    struct TreeRuntimeKey
    {
        uint64 WorldId = 0;
        uint64 EntityBits = 0;

        bool operator==(const TreeRuntimeKey&) const = default;
    };

    struct TreeRuntimeKeyHash
    {
        std::size_t operator()(const TreeRuntimeKey& key) const noexcept
        {
            return static_cast<std::size_t>(
                Hashing::HashCombine(Hashing::SplitMix64(key.WorldId), Hashing::SplitMix64(key.EntityBits)));
        }
    };

    using RuntimeMap = FastHashMap<TreeRuntimeKey, TreeRuntimeState, TreeRuntimeKeyHash>;

    void Generate(TreeVariant& variant, const EZTree::TreeOptions& options);
    void FreeMeshes(TreeVariant& variant);
    Engine::Renderer::RenderServices* ResolveRenderServices() const;
    void QueuePendingCasterChanges(uint64 worldId,
                                   std::span<const Engine::Renderer::ShadowCasterChangeSphere> spheres);
    void ClearPendingCasterChanges(uint64 worldId);
    void WarnUnfreedOnServiceDown(uint32 unfreedRows, uint32 unfreedMeshes);

    mutable std::mutex m_Mutex;
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<uint64, TreeVariant> m_Variants;
    // Generation needs the options; a device rebuild regenerates from these.
    FlatMap<uint64, EZTree::TreeOptions> m_Options;
    std::vector<uint32> m_FreeSlots;
    uint32 m_NextSlot = 0;
    uint64 m_DeviceRebuildGeneration = 0;
    RuntimeMap m_TreeRuntimes;
    // A world that is not drained keeps at most three spheres per released tree until Shutdown.
    FlatMap<uint64, std::vector<Engine::Renderer::ShadowCasterChangeSphere>> m_PendingCasterChanges;
    std::atomic<bool> m_WarnedServiceDown{false};
};

} // namespace EZTreeECS
} // namespace GameEngine
