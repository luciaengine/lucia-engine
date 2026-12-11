#include "EZTreeECS/EZTreeService.h"

#include "Core/Engine.h"
#include "EZTreeECS/Components/EZTreeComponent.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <string>

namespace GameEngine::EZTreeECS
{
namespace
{

GUID VariantMeshKey(uint64 hash)
{
    return GUID::Derive(GUID::Null(), "engine/ez-tree/variant-mesh/" + std::to_string(hash));
}

uint32 CountLivePartRows(const TreeRuntimeState& state)
{
    constexpr uint32 kInvalidSlot = Rendering::GPUScene::kInvalidInstanceIndex;
    uint32 count = 0;
    if (state.BranchInstanceIndex != kInvalidSlot)
        ++count;
    if (state.LeafInstanceIndex != kInvalidSlot)
        ++count;
    if (state.TrellisInstanceIndex != kInvalidSlot)
        ++count;
    return count;
}

void ReleasePartInstance(const Rendering::GPUScene& scene,
                         std::span<const float> deformationMargins,
                         uint32& index,
                         std::array<uint32, 3>& slots,
                         std::size_t& slotCount,
                         std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters)
{
    if (index == Rendering::GPUScene::kInvalidInstanceIndex)
        return;
    assert(index < scene.GetInstances().size() &&
           "EZTree runtime row index exceeds GPUScene instance count");
    const Rendering::GPUInstance row = scene.GetInstances()[index];
    changedCasters.push_back(Engine::Renderer::EnclosingCasterSphere(row, row, 1.0f, deformationMargins));
    slots[slotCount++] = index;
    index = Rendering::GPUScene::kInvalidInstanceIndex;
}

void ReleaseMeshFrom(Engine::Renderer::RenderServices* renderServices, const GUID& key)
{
    if (!renderServices || key.IsNull())
        return;
    renderServices->GetMeshGPURegistry().UnregisterModel(key);
}

} // namespace

void ResetTreeComponentRuntimeFields(Components::EZTree& tree)
{
    constexpr uint32 kInvalidSlot = Rendering::GPUScene::kInvalidInstanceIndex;
    tree.RuntimeBranchInstanceIndex = kInvalidSlot;
    tree.RuntimeLeafInstanceIndex = kInvalidSlot;
    tree.RuntimeTrellisInstanceIndex = kInvalidSlot;
    tree.RuntimeMeshGuid.fill(0u);
    tree.RuntimeMeshHandleId = 0u;
    tree.RuntimeBranchMeshHandleId = 0u;
    tree.RuntimeLeafMeshHandleId = 0u;
    tree.RuntimeTrellisMeshHandleId = 0u;
    tree.RuntimeOptionsHash = 0u;
    tree.RuntimeMaterialHash = 0u;
    tree.RuntimeVertexCount = 0u;
    tree.RuntimeTriangleCount = 0u;
    tree.RuntimeBranchCount = 0u;
    tree.RuntimeMaterialsAwaitLoad = false;
}

void SyncTreeComponentRuntimeFields(Components::EZTree& tree, const TreeRuntimeState& state)
{
    tree.RuntimeOptionsHash = state.OptionsHash;
    tree.RuntimeMaterialHash = state.MaterialHash;
    tree.RuntimeMeshHandleId = state.CombinedMeshHandleId;
    tree.RuntimeBranchMeshHandleId = state.BranchMeshHandleId;
    tree.RuntimeLeafMeshHandleId = state.LeafMeshHandleId;
    tree.RuntimeTrellisMeshHandleId = state.TrellisMeshHandleId;
    tree.RuntimeBranchInstanceIndex = state.BranchInstanceIndex;
    tree.RuntimeLeafInstanceIndex = state.LeafInstanceIndex;
    tree.RuntimeTrellisInstanceIndex = state.TrellisInstanceIndex;
    std::copy(state.MeshGuid.GetData().begin(), state.MeshGuid.GetData().end(), tree.RuntimeMeshGuid.begin());
    tree.RuntimeMaterialsAwaitLoad = state.MaterialsAwaitLoad;
}

EZTreeService& EZTreeService::Get()
{
    static EZTreeService service;
    return service;
}

EZTreeService* EZTreeService::TryGet()
{
    return &Get();
}

void EZTreeService::Initialize(Engine::Renderer::RenderServices* renderServices)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    assert(m_TreeRuntimes.empty() && "EZTreeService::Initialize expects Shutdown before re-initializing");
    assert(m_PendingCasterChanges.Empty() && "EZTreeService::Initialize expects empty pending caster changes");
    m_RenderServices = renderServices;
    m_WarnedServiceDown.store(false, std::memory_order_release);
}

void EZTreeService::Shutdown()
{
    Engine::Renderer::RenderServices* renderServices = nullptr;
    RuntimeMap remaining;
    FlatMap<uint64, TreeVariant> remainingVariants;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        renderServices = m_RenderServices;
        m_RenderServices = nullptr;
        remaining.swap(m_TreeRuntimes);
        remainingVariants = std::move(m_Variants);
        m_Variants.Clear();
        m_Options.Clear();
        m_FreeSlots.clear();
        m_NextSlot = 0;
        m_DeviceRebuildGeneration = 0;
        m_PendingCasterChanges.Clear();
    }

    if (renderServices)
    {
        std::vector<Engine::Renderer::ShadowCasterChangeSphere> ignoredCasters;
        uint32 totalUnfreedRows = 0u;
        for (auto& [key, state] : remaining)
        {
            ignoredCasters.clear();
            totalUnfreedRows += ReleasePartInstances(*renderServices, state, ignoredCasters);
        }
        for (auto& [hash, variant] : remainingVariants)
            ReleaseMeshFrom(renderServices, variant.MeshKey);
        if (totalUnfreedRows != 0u)
            WarnUnfreedOnServiceDown(totalUnfreedRows, 0u);
    }
    else
    {
        uint32 totalUnfreedRows = 0u;
        uint32 totalUnfreedMeshes = 0u;
        for (const auto& [key, state] : remaining)
            totalUnfreedRows += CountLivePartRows(state);
        for (const auto& [hash, variant] : remainingVariants)
        {
            if (!variant.MeshKey.IsNull())
                ++totalUnfreedMeshes;
        }
        if (totalUnfreedRows != 0u || totalUnfreedMeshes != 0u)
            WarnUnfreedOnServiceDown(totalUnfreedRows, totalUnfreedMeshes);
    }

    m_WarnedServiceDown.store(false, std::memory_order_release);
}

TreeVariant EZTreeService::AcquireVariant(uint64 hash, const EZTree::TreeOptions& options)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (TreeVariant* existing = m_Variants.Find(hash))
    {
        ++existing->RefCount;
        return *existing;
    }

    TreeVariant variant{};
    variant.Hash = hash;
    if (m_FreeSlots.empty())
    {
        variant.Slot = m_NextSlot++;
    }
    else
    {
        variant.Slot = m_FreeSlots.back();
        m_FreeSlots.pop_back();
    }
    variant.RefCount = 1;
    variant.MeshKey = VariantMeshKey(hash);
    variant.Materials = VariantMaterialGuids(variant.Slot);
    Generate(variant, options);
    m_Options.InsertOrAssign(hash, options);
    return m_Variants.InsertOrAssign(hash, variant);
}

void EZTreeService::ReleaseVariant(uint64 hash)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    TreeVariant* variant = m_Variants.Find(hash);
    if (!variant || --variant->RefCount > 0)
        return;
    FreeMeshes(*variant);
    m_FreeSlots.push_back(variant->Slot);
    m_Variants.Erase(hash);
    m_Options.Erase(hash);
}

TreeVariant EZTreeService::FindVariant(uint64 hash)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const TreeVariant* variant = m_Variants.Find(hash);
    return variant ? *variant : TreeVariant{};
}

void EZTreeService::InvalidateMaterials(uint64 hash)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (TreeVariant* variant = m_Variants.Find(hash))
        variant->MaterialsReady = false;
}

void EZTreeService::Refresh(uint64 deviceRebuildGeneration)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_RenderServices)
        return;
    const bool deviceRebuilt = deviceRebuildGeneration != m_DeviceRebuildGeneration;
    m_DeviceRebuildGeneration = deviceRebuildGeneration;
    for (auto& [hash, variant] : m_Variants)
    {
        const EZTree::TreeOptions* options = m_Options.Find(hash);
        if (!options)
            continue;
        // An in-place device rebuild freed every submesh, but the keys still match.
        if (deviceRebuilt && deviceRebuildGeneration != 0)
        {
            Generate(variant, *options);
            continue;
        }
        if (variant.MaterialsReady && !(variant.MaterialsAwaitLoad && !AnyAuthoredMaterialLoading(*options)))
            continue;
        variant.MaterialsAwaitLoad =
            RegisterVariantMaterials(*m_RenderServices, variant.Materials, *options, variant.Bounds);
        variant.MaterialsReady = VariantMaterialsReady(*m_RenderServices, variant.Materials);
    }
}

void EZTreeService::Generate(TreeVariant& variant, const EZTree::TreeOptions& options)
{
    EZTree::Generator generator;
    const EZTree::GeneratedTree tree = generator.Generate(options);
    variant.Bounds = tree.bounds;
    float radiusSquared = 0.0f;
    for (const auto& vertex : tree.combined.Vertices)
    {
        const Mathematics::Vector3 offset = Mathematics::Vector3(vertex.Position[0], vertex.Position[1], vertex.Position[2]) - tree.bounds.center;
        radiusSquared = std::max(radiusSquared, Mathematics::Vector3::Dot(offset, offset));
    }
    variant.ImpostorRadius = std::sqrt(radiusSquared);
    variant.VertexCount = static_cast<uint32>(tree.combined.Vertices.size());
    variant.TriangleCount = static_cast<uint32>(tree.combined.Indices.size() / 3u);
    variant.BranchCount = tree.stats.generatedBranchCount;
    if (!m_RenderServices)
        return;

    auto& meshes = m_RenderServices->GetMeshGPURegistry();
    // The combined mesh keeps its CPU copy: the scene raycast and the software trace read it.
    variant.Combined = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 0u}, tree.combined, true);
    variant.Branches = {};
    variant.Leaves = {};
    variant.Trellis = {};
    if (!tree.branches.Vertices.empty() && !tree.branches.Indices.empty())
        variant.Branches = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 1u}, tree.branches);
    if (!tree.leaves.Vertices.empty() && !tree.leaves.Indices.empty())
        variant.Leaves = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 2u}, tree.leaves);
    if (!tree.trellis.Vertices.empty() && !tree.trellis.Indices.empty())
        variant.Trellis = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 3u}, tree.trellis);

    variant.MaterialsAwaitLoad =
        RegisterVariantMaterials(*m_RenderServices, variant.Materials, options, variant.Bounds);
    variant.MaterialsReady = VariantMaterialsReady(*m_RenderServices, variant.Materials);
}

void EZTreeService::FreeMeshes(TreeVariant& variant)
{
    ReleaseMeshFrom(m_RenderServices, variant.MeshKey);
    variant.Combined = {};
    variant.Branches = {};
    variant.Leaves = {};
    variant.Trellis = {};
}

std::optional<TreeRuntimeState> EZTreeService::FindTreeRuntime(uint64 worldId, ECS::EntityHandle entity) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto found = m_TreeRuntimes.find(TreeRuntimeKey{worldId, entity.Bits()});
    if (found == m_TreeRuntimes.end())
        return std::nullopt;
    return found->second;
}

void EZTreeService::StoreTreeRuntime(uint64 worldId, ECS::EntityHandle entity, const TreeRuntimeState& state)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_TreeRuntimes.insert_or_assign(TreeRuntimeKey{worldId, entity.Bits()}, state);
}

void EZTreeService::EraseTreeRuntime(uint64 worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_TreeRuntimes.erase(TreeRuntimeKey{worldId, entity.Bits()});
}

uint32 EZTreeService::ReleasePartInstances(Engine::Renderer::RenderServices& renderServices,
                                           TreeRuntimeState& state,
                                           std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters)
{
    constexpr uint32 kInvalidSlot = Rendering::GPUScene::kInvalidInstanceIndex;
    auto* scene = renderServices.GetGPUScene();
    if (!scene)
    {
        const uint32 unfreedRows = CountLivePartRows(state);
        state.BranchInstanceIndex = kInvalidSlot;
        state.LeafInstanceIndex = kInvalidSlot;
        state.TrellisInstanceIndex = kInvalidSlot;
        return unfreedRows;
    }

    const std::span<const float> margins = renderServices.Materials().MaterialDeformationMarginSpanAsLastCulled();
    std::array<uint32, 3> slots{};
    std::size_t slotCount = 0;
    ReleasePartInstance(*scene, margins, state.BranchInstanceIndex, slots, slotCount, changedCasters);
    ReleasePartInstance(*scene, margins, state.LeafInstanceIndex, slots, slotCount, changedCasters);
    ReleasePartInstance(*scene, margins, state.TrellisInstanceIndex, slots, slotCount, changedCasters);
    if (slotCount != 0)
        scene->RemoveInstances(std::span<const uint32>(slots.data(), slotCount));
    return 0u;
}

uint32 EZTreeService::ReleaseTreeResources(Engine::Renderer::RenderServices& renderServices,
                                           TreeRuntimeState& state,
                                           std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters)
{
    const uint32 unfreedRows = ReleasePartInstances(renderServices, state, changedCasters);
    state.MeshGuid = GUID::Null();
    state.CombinedMeshHandleId = 0u;
    state.BranchMeshHandleId = 0u;
    state.LeafMeshHandleId = 0u;
    state.TrellisMeshHandleId = 0u;
    state.OptionsHash = 0u;
    state.MaterialHash = 0u;
    state.MaterialsAwaitLoad = false;
    return unfreedRows;
}

void EZTreeService::ReleaseTreeForEntity(uint64 worldId, ECS::EntityHandle entity, Components::EZTree& tree)
{
    std::optional<TreeRuntimeState> state = TakeTreeRuntime(worldId, entity);
    if (state.has_value())
    {
        const uint64 variantHash = state->OptionsHash;
        if (Engine::Renderer::RenderServices* renderServices = ResolveRenderServices())
        {
            std::vector<Engine::Renderer::ShadowCasterChangeSphere> releasedCasters;
            releasedCasters.reserve(3u);
            const uint32 unfreedRows = ReleaseTreeResources(*renderServices, *state, releasedCasters);
            if (unfreedRows != 0u)
            {
                ClearPendingCasterChanges(worldId);
                WarnUnfreedOnServiceDown(unfreedRows, 0u);
            }
            else if (!releasedCasters.empty())
            {
                QueuePendingCasterChanges(worldId, releasedCasters);
            }
        }
        else
        {
            const uint32 unfreedRows = CountLivePartRows(*state);
            ClearPendingCasterChanges(worldId);
            WarnUnfreedOnServiceDown(unfreedRows, variantHash != 0 ? 1u : 0u);
        }
        if (variantHash != 0)
            ReleaseVariant(variantHash);
    }
    ResetTreeComponentRuntimeFields(tree);
}

void EZTreeService::DrainPendingCasterChanges(uint64 worldId,
                                              std::vector<Engine::Renderer::ShadowCasterChangeSphere>& outChanges)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto* queued = m_PendingCasterChanges.Find(worldId);
    if (!queued)
        return;
    outChanges.insert(outChanges.end(), queued->begin(), queued->end());
    m_PendingCasterChanges.Erase(worldId);
}

Engine::Renderer::RenderServices* EZTreeService::ResolveRenderServices() const
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_RenderServices)
            return m_RenderServices;
    }
    return EngineCore::GetInstance().GetRenderServices();
}

std::optional<TreeRuntimeState> EZTreeService::TakeTreeRuntime(uint64 worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto found = m_TreeRuntimes.find(TreeRuntimeKey{worldId, entity.Bits()});
    if (found == m_TreeRuntimes.end())
        return std::nullopt;
    TreeRuntimeState state = found->second;
    m_TreeRuntimes.erase(found);
    return state;
}

void EZTreeService::QueuePendingCasterChanges(uint64 worldId,
                                              std::span<const Engine::Renderer::ShadowCasterChangeSphere> spheres)
{
    if (spheres.empty())
        return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto& queue = m_PendingCasterChanges.GetOrInsert(worldId);
    queue.insert(queue.end(), spheres.begin(), spheres.end());
}

void EZTreeService::ClearPendingCasterChanges(uint64 worldId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_PendingCasterChanges.Erase(worldId);
}

void EZTreeService::WarnUnfreedOnServiceDown(uint32 unfreedRows, uint32 unfreedMeshes)
{
    if (unfreedRows == 0u && unfreedMeshes == 0u)
        return;
    bool expected = false;
    if (!m_WarnedServiceDown.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return;
    Logger::Log::Warning(
        "[EZTree] RenderServices is unavailable during tree release; {} GPU scene row(s) and {} mesh(es) "
        "could not be freed (further warnings suppressed until RenderServices restarts)",
        unfreedRows, unfreedMeshes);
}

} // namespace GameEngine::EZTreeECS
