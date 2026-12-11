#include "EZTreeECS/Systems/EZTreeExtractionSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshGPUData.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/WindVolume.h"
#include "Components/Transform.h"
#include "ECS/Components.h"
#include "ECS/ECSTemplates.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EZTree/EZTreeOptions.h"
#include "EZTreeECS/Components/EZTreeComponent.h"
#include "EZTreeECS/EZTreeService.h"
#include "EZTreeECS/EZTreeVariantMaterials.h"
#include "Engine/Rendering/Impostors/ImpostorBaker.h"
#include "Engine/Rendering/Impostors/ImpostorStage.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Common/MatrixUtils.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Platform/Environment.h"
#include "Rendering/Core/GPUScene.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace GameEngine::EZTreeECS
{
namespace
{

void WriteGuidToArray(const GUID& guid, std::array<uint8, 16>& out)
{
    std::copy(guid.GetData().begin(), guid.GetData().end(), out.begin());
}

// The strongest wind the volumes of `world` can add at any point, m/s. A volume blends
// toward its own speed or adds it, so the sum bounds the resolved wind over the base.
float WindVolumeSpeedBound(ECS::World& world)
{
    float bound = 0.0f;
    world.Query<ECS::Read<Components::WindVolume>>().Each(
        [&bound](ECS::EntityHandle, const Components::WindVolume& volume)
        {
            bound += std::max(volume.Speed, 0.0f) * std::clamp(volume.Weight, 0.0f, 1.0f);
        });
    return bound;
}

void SubmitPart(Engine::Renderer::RenderServices& renderServices,
                ECS::World& world,
                [[maybe_unused]] ECS::EntityHandle entity,
                const Components::WorldTransform& worldTransform,
                const Components::LocalBounds& bounds,
                Rendering::MeshGPUHandle meshHandle,
                const GUID& materialGuid,
                float boundsInflation,
                uint32& instanceIndex,
                std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters)
{
    if (!meshHandle.IsValid())
        return;

    auto* scene = renderServices.GetGPUScene();
    if (!scene)
        return;

    const auto* material = renderServices.Materials().Registry().Find(materialGuid);
    if (!material || !material->GetGraphicsPipelineId().IsValid())
        return;

    const auto* meshEntry = renderServices.GetMeshGPURegistry().Find(meshHandle);
    if (!meshEntry)
        return;

    const uint32 meshIndex = meshEntry->gpuMeshIndex;
    const uint32 materialIndex = material->GetGpuSceneMaterialIndex();
    if (meshIndex == 0xFFFFFFFFu || materialIndex == 0xFFFFFFFFu)
        return;

    Mathematics::Vector3Int sector;
    const Mathematics::Matrix4x4 localMatrix = GameEngine::Engine::Renderer::SectorLocalMatrix(worldTransform, sector);
    const float* elements = localMatrix.Data();
    Rendering::GPUInstance instance{};
    std::memcpy(instance.transform.Data(), elements, sizeof(float) * 16);
    std::memcpy(instance.prevTransform.Data(), elements, sizeof(float) * 16);
    GameEngine::Rendering::PackSector(sector.X, sector.Y, sector.Z, instance.sectorPacked[0], instance.sectorPacked[1]);
    bool mirrored = false;
    Rendering::Vector4 normalColumn0;
    Rendering::MatrixUtils::ComputeNormalMatrixColumns(
        elements,
        normalColumn0,
        instance.normalMatrixCol1,
        instance.normalMatrixCol2,
        &mirrored);
    instance.normalMatrixCol0 = Rendering::Vector3(normalColumn0.x, normalColumn0.y, normalColumn0.z);
    // EZTree draws on the default layer (layer 0), shared by CPU submission and GPU culling.
    constexpr Rendering::RenderLayerMask kRenderLayers = Rendering::RenderLayerMask::Default();
    instance.renderLayerMask = kRenderLayers.Bits;
    instance.meshIndex = meshIndex;
    instance.materialIndex = materialIndex;
    const uint64 worldId = world.GetWorldId();
    const uint32 worldKey16 = Rendering::PackWorldKey16(worldId);
    // Match RenderExtractionSystem's flags: depth class, shadow-dynamic for deforming
    // materials, and mirrored winding parity.
    instance.flags = Rendering::kInstanceFlagCastsShadows | Rendering::kInstanceFlagReceivesShadows
        | Rendering::DepthClassInstanceFlagBits(
            renderServices.Materials().GetMaterialDepthClass(materialIndex))
        | (worldKey16 << 16);
    if (Engine::Renderer::MaterialDeformsVertices(*material) ||
        (Engine::Renderer::MaterialHasVertexModifier(*material) && boundsInflation > 0.0f))
        instance.flags |= Rendering::kInstanceFlagShadowDynamic;
    if (mirrored && Rendering::MirroredWindingEnabled())
        instance.flags |= Rendering::kInstanceFlagMirrored;
    instance.lodBias = 0.0f;
    instance.custom0 = Rendering::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
    // The bounding center is local to the sector in sectorPacked; each reader composes it.
    instance.boundingCenter = localMatrix.TransformPoint(bounds.Box.center);
    const float sx = std::sqrt(elements[0] * elements[0] + elements[1] * elements[1] + elements[2] * elements[2]);
    const float sy = std::sqrt(elements[4] * elements[4] + elements[5] * elements[5] + elements[6] * elements[6]);
    const float sz = std::sqrt(elements[8] * elements[8] + elements[9] * elements[9] + elements[10] * elements[10]);
    instance.boundingRadius = (bounds.Box.Radius() + boundsInflation) * std::max({sx, sy, sz});

    // The shadow caches see no other signal for this producer's rows than the changes it posts.
    const std::span<const float> deformationMargins =
        renderServices.Materials().MaterialDeformationMarginSpanAsLastCulled();
    if (instanceIndex == Rendering::GPUScene::kInvalidInstanceIndex)
    {
        instanceIndex = scene->AddInstance(instance);
        if (instanceIndex != Rendering::GPUScene::kInvalidInstanceIndex)
            Engine::Renderer::AppendCasterRowChange(nullptr, instance, deformationMargins, changedCasters);
    }
    else
    {
        assert(instanceIndex < scene->GetInstances().size() &&
               "EZTree runtime row index exceeds GPUScene instance count");
        const Rendering::GPUInstance previous = scene->GetInstances()[instanceIndex];
        Engine::Renderer::AppendCasterRowChange(&previous, instance, deformationMargins, changedCasters);
        scene->UpdateInstance(instanceIndex, instance);
    }
    // The GPU scene holds its row limit: the tree has no row and is not drawn.
    if (instanceIndex == Rendering::GPUScene::kInvalidInstanceIndex)
        return;

    const auto& views = renderServices.Views().GetViews();
    if (views.empty())
        return;

    std::vector<Engine::Renderer::WorldSubmissionRecord> submissions;
    submissions.reserve(views.size());
    for (const auto& view : views)
    {
        if (view.worldId != 0 && view.worldId != world.GetWorldId())
            continue;
        if (!kRenderLayers.Intersects(view.ActiveRenderLayerMask()))
            continue;

        Engine::Renderer::WorldSubmissionRecord sub{};
        sub.viewId = view.id;
        sub.meshHandle = meshHandle;
        sub.material = material;
        sub.instanceIndex = instanceIndex;
        sub.renderLayerMask = kRenderLayers;
        sub.flags = instance.flags;
        submissions.push_back(sub);
    }
    if (!submissions.empty())
        renderServices.SubmitWorldSubmissions(submissions);
}

TreeRuntimeState BuildTreeRuntimeState(const TreeVariant& variant, const Components::EZTree& tree)
{
    TreeRuntimeState state{};
    state.OptionsHash = variant.Hash;
    state.MaterialHash = variant.Hash;
    state.CombinedMeshHandleId = static_cast<uint64>(variant.Combined);
    state.BranchMeshHandleId = static_cast<uint64>(variant.Branches);
    state.LeafMeshHandleId = static_cast<uint64>(variant.Leaves);
    state.TrellisMeshHandleId = static_cast<uint64>(variant.Trellis);
    state.BranchInstanceIndex = tree.RuntimeBranchInstanceIndex;
    state.LeafInstanceIndex = tree.RuntimeLeafInstanceIndex;
    state.TrellisInstanceIndex = tree.RuntimeTrellisInstanceIndex;
    state.MeshGuid = variant.MeshKey;
    state.MaterialsAwaitLoad = tree.RuntimeMaterialsAwaitLoad;
    return state;
}

void ReleasePartInstances(Engine::Renderer::RenderServices& renderServices,
                          Components::EZTree& tree,
                          std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters)
{
    constexpr uint32 kInvalidSlot = Rendering::GPUScene::kInvalidInstanceIndex;
    auto* scene = renderServices.GetGPUScene();
    if (!scene)
    {
        tree.RuntimeBranchInstanceIndex = kInvalidSlot;
        tree.RuntimeLeafInstanceIndex = kInvalidSlot;
        tree.RuntimeTrellisInstanceIndex = kInvalidSlot;
        return;
    }

    const std::span<const float> margins = renderServices.Materials().MaterialDeformationMarginSpanAsLastCulled();
    std::array<uint32, 3> slots{};
    std::size_t slotCount = 0;
    for (uint32* index : {&tree.RuntimeBranchInstanceIndex,
                          &tree.RuntimeLeafInstanceIndex,
                          &tree.RuntimeTrellisInstanceIndex})
    {
        if (*index == kInvalidSlot)
            continue;
        assert(*index < scene->GetInstances().size() &&
               "EZTree runtime row index exceeds GPUScene instance count");
        const Rendering::GPUInstance row = scene->GetInstances()[*index];
        changedCasters.push_back(Engine::Renderer::EnclosingCasterSphere(row, row, 1.0f, margins));
        slots[slotCount++] = *index;
        *index = kInvalidSlot;
    }
    if (slotCount != 0)
        scene->RemoveInstances(std::span<const uint32>(slots.data(), slotCount));
}

std::array<uint32, 3> PartInstances(const Components::EZTree& tree)
{
    return {tree.RuntimeBranchInstanceIndex, tree.RuntimeLeafInstanceIndex, tree.RuntimeTrellisInstanceIndex};
}

// The parts of a variant that the impostor stage links to its card, the primary part first.
std::vector<Rendering::MeshGPUHandle> ImpostorParts(const TreeVariant& variant)
{
    std::vector<Rendering::MeshGPUHandle> parts;
    for (const Rendering::MeshGPUHandle part : {variant.Branches, variant.Leaves, variant.Trellis})
    {
        if (part.IsValid())
            parts.push_back(part);
    }
    return parts;
}

// A tree is one placement: its first linked part owns the impostor switch of every part, so the
// parts switch together. A part without an instance leaves the tree on its meshes.
void OwnPartInstances(Rendering::GPUScene& scene, const TreeVariant& variant, const Components::EZTree& tree)
{
    const std::pair<Rendering::MeshGPUHandle, uint32> parts[] = {
        {variant.Branches, tree.RuntimeBranchInstanceIndex},
        {variant.Leaves, tree.RuntimeLeafInstanceIndex},
        {variant.Trellis, tree.RuntimeTrellisInstanceIndex}};
    uint32 owner = Rendering::GPUScene::kNoImpostorOwner;
    for (const auto& [mesh, instance] : parts)
    {
        if (!mesh.IsValid())
            continue;
        if (instance == 0xFFFFFFFFu)
        {
            owner = Rendering::GPUScene::kNoImpostorOwner;
            break;
        }
        if (owner == Rendering::GPUScene::kNoImpostorOwner)
            owner = instance;
    }
    for (const auto& [mesh, instance] : parts)
    {
        if (mesh.IsValid() && instance != 0xFFFFFFFFu)
            scene.SetInstanceImpostorOwner(instance, owner);
    }
}

Engine::Renderer::ImpostorBakeRequest MakeImpostorBakeRequest(const TreeVariant& variant)
{
    Engine::Renderer::ImpostorBakeRequest request{};
    // The options hash fixes the meshes and the materials alike.
    request.Key.MeshHash = variant.Hash;
    request.Key.MaterialHash = variant.Hash;
    request.Key.Layout = Mathematics::OctahedralLayout::Hemisphere;
    request.Key.FilterMips = Platform::EnvironmentSwitchEnabled("GE_IMPOSTOR_FILTER_MIPS", false);
    request.Center = variant.Bounds.center;
    request.Radius = variant.ImpostorRadius;
    if (variant.Branches.IsValid())
        request.Parts.push_back({variant.Branches, variant.Materials.BarkStatic});
    if (variant.Leaves.IsValid())
        request.Parts.push_back({variant.Leaves, variant.Materials.LeavesStatic});
    if (variant.Trellis.IsValid())
        request.Parts.push_back({variant.Trellis, variant.Materials.Trellis});
    return request;
}

void WriteVariantToTree(const TreeVariant& variant, Components::EZTree& tree)
{
    tree.RuntimeOptionsHash = variant.Hash;
    tree.RuntimeMaterialHash = variant.Hash;
    tree.RuntimeMeshHandleId = static_cast<uint64>(variant.Combined);
    tree.RuntimeBranchMeshHandleId = static_cast<uint64>(variant.Branches);
    tree.RuntimeLeafMeshHandleId = static_cast<uint64>(variant.Leaves);
    tree.RuntimeTrellisMeshHandleId = static_cast<uint64>(variant.Trellis);
    WriteGuidToArray(variant.MeshKey, tree.RuntimeMeshGuid);
    tree.RuntimeVertexCount = variant.VertexCount;
    tree.RuntimeTriangleCount = variant.TriangleCount;
    tree.RuntimeBranchCount = variant.BranchCount;
    tree.RuntimeMaterialsAwaitLoad = variant.MaterialsAwaitLoad;
}

} // namespace

struct EZTreeExtractionSystem::FrameContext
{
    ECS::World& World;
    EZTreeService& Service;
    uint64 WorldId = 0;
    float VolumeSpeedBound = 0.0f;
    bool DeviceRebuilt = false;
    // The variants this pass has read, so each one is copied out of the service once.
    FlatMap<uint64, TreeVariant> Variants;
};

EZTreeExtractionSystem::EZTreeExtractionSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

EZTreeExtractionSystem::~EZTreeExtractionSystem()
{
    auto* service = EZTreeService::TryGet();
    if (!service)
        return;
    for (const auto& [key, binding] : m_Bindings)
    {
        if (binding.Hash != 0 &&
            !service->FindTreeRuntime(key.first, ECS::EntityHandle::FromBits(key.second)).has_value())
        {
            service->ReleaseVariant(binding.Hash);
        }
    }
}

void EZTreeExtractionSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    Rendering::IDevice* const device = m_RenderServices ? m_RenderServices->GetDevice() : nullptr;
    if (!device)
        return;

    auto* service = EZTreeService::TryGet();
    if (!service)
        return;

    // This system runs on a job worker: its wave holds several systems, and at
    // least one of them (MorphTarget) registers meshes too. Variant generation
    // registers four submeshes and SubmitPart dereferences a Find() pointer, so
    // the exclusion spans the whole pass, not each call.
    Rendering::MeshGPURegistry::TableScope registryScope(
        m_RenderServices->GetMeshGPURegistry());

    // An in-place device rebuild freed every submesh. The service regenerates the
    // variants; the trees drop their GPU instances and add them again below.
    const uint64 deviceGeneration = device->GetDeviceRebuildGeneration();
    const bool deviceRebuilt = deviceGeneration != m_LastDeviceRebuildGeneration && deviceGeneration != 0u;
    m_LastDeviceRebuildGeneration = deviceGeneration;
    service->Refresh(deviceGeneration);

    const uint64 worldId = world.GetWorldId();
    m_ChangedCasters.clear();
    service->DrainPendingCasterChanges(worldId, m_ChangedCasters);
    m_MadeBounds.clear();
    m_StaleMeshComponents.clear();

    ++m_UpdateStamp;
    FrameContext frame{world, *service, worldId, WindVolumeSpeedBound(world), deviceRebuilt, {}};
    // The rebuild freed the variant meshes and the atlases: unlink, and link again below.
    if (deviceRebuilt)
    {
        for (const auto& [hash, link] : m_ImpostorLinks)
            Engine::Renderer::ImpostorStage::Unlink(*m_RenderServices, link.Meshes);
        m_ImpostorLinks.Clear();
    }

    // Every tree is visited whatever its enable state: one that is switched off,
    // or whose entity is, releases the GPU instances this system gave it.
    world.Query<ECS::Write<Components::EZTree>,
                ECS::Optional<ECS::Disabled>,
                ECS::Optional<ECS::DisabledInHierarchy>,
                ECS::Optional<ECS::ComponentDisabled<Components::EZTree>>>()
        .IncludeDisabled()
        .Each([this, &frame](ECS::EntityHandle entity, Components::EZTree& tree, const ECS::Disabled* disabled,
                             const ECS::DisabledInHierarchy* inactive,
                             const ECS::ComponentDisabled<Components::EZTree>* treeOff)
        { ExtractTree(frame, entity, tree, !disabled && !inactive && !treeOff); });

    // The tree draws through this system, not through the mesh path. Deferred, because other systems
    // iterate this world in the same wave; the world applies them at its next ProcessCommands.
    for (const ECS::EntityHandle entity : m_StaleMeshComponents)
    {
        if (world.GetComponent<Components::MeshRenderer>(entity))
            world.RemoveComponent<Components::MeshRenderer>(entity);
        if (world.GetComponent<Components::MeshGPUData>(entity))
            world.RemoveComponent<Components::MeshGPUData>(entity);
    }
    for (const auto& [entity, madeBounds] : m_MadeBounds)
        world.AddComponent(entity, madeBounds);

    ReleaseUnseenTrees(frame.WorldId, *service);

    RequestImpostors(frame);

    // The render extraction posts in the same wave: this pass posts to its own stage.
    if (m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

void EZTreeExtractionSystem::RequestImpostors(FrameContext& frame)
{
    // A variant this pass did not read is released: its meshes, and their links, are gone.
    m_ImpostorLinks.EraseIf([&frame](uint64 hash, const ImpostorLink&) { return frame.Variants.Find(hash) == nullptr; });
    if (frame.Variants.Empty())
        return;
    auto& stage = m_RenderServices->EnsureFeature<Engine::Renderer::ImpostorStage>();
    stage.EnsureCardMesh(*m_RenderServices);
    auto& baker = m_RenderServices->EnsureFeature<Engine::Renderer::ImpostorBaker>();
    std::vector<const Engine::Renderer::Material*> cards;
    for (const auto& [hash, variant] : frame.Variants)
    {
        // A request each frame keeps the atlas in the baker's least-recently-used budget.
        const Engine::Renderer::ImpostorAtlas atlas = baker.Request(MakeImpostorBakeRequest(variant), *m_RenderServices);
        const Engine::Renderer::Material* card = Engine::Renderer::ImpostorStage::RegisterCardMaterial(
            *m_RenderServices, variant.Materials.Impostor, "Tree Generator Impostor", atlas, variant.Bounds.center,
            variant.ImpostorRadius, Engine::Renderer::ImpostorAtlasKey{}.FramesPerSide,
            Mathematics::OctahedralLayout::Hemisphere, Engine::Renderer::ImpostorCardSource::SceneInstance);
        ImpostorLink& link = m_ImpostorLinks.GetOrInsert(hash);
        const std::vector<uint32> meshes =
            card ? Engine::Renderer::ImpostorStage::PartMeshIndices(*m_RenderServices, ImpostorParts(variant))
                 : std::vector<uint32>{};
        if (!meshes.empty() && card->GetGpuSceneMaterialIndex() == link.CardMaterial && meshes == link.Meshes)
        {
            cards.push_back(card);
            continue;
        }
        // Not baked, evicted, the card pipeline is still building, or the parts changed.
        if (!link.Meshes.empty())
            Engine::Renderer::ImpostorStage::Unlink(*m_RenderServices, link.Meshes);
        link = ImpostorLink{};
        if (meshes.empty() || !stage.Link(*m_RenderServices, meshes, *card))
            continue;
        link.CardMaterial = card->GetGpuSceneMaterialIndex();
        link.Meshes = meshes;
        cards.push_back(card);
    }
    stage.SubmitCards(*m_RenderServices, frame.WorldId, cards);
}

void EZTreeExtractionSystem::ExtractTree(FrameContext& frame,
                                         ECS::EntityHandle entity,
                                         Components::EZTree& tree,
                                         bool active)
{
    if (frame.World.GetComponent<Components::MeshRenderer>(entity) ||
        frame.World.GetComponent<Components::MeshGPUData>(entity))
    {
        m_StaleMeshComponents.push_back(entity);
    }

    const uint64 hash = EZTree::HashOptions(tree.Options) ^ static_cast<uint64>(tree.RandomizeCounter);
    const BindingKey bindingKey{frame.WorldId, entity.Bits()};
    TreeBinding* binding = m_Bindings.Find(bindingKey);
    if (binding && !frame.Service.FindTreeRuntime(frame.WorldId, entity).has_value())
    {
        // A world hook (for example World::Clear / DeserializeWorld) already released this
        // entity's runtime and variant; re-acquire cleanly as a new binding.
        m_Bindings.Erase(bindingKey);
        binding = nullptr;
    }
    if (!binding)
    {
        if (std::optional<TreeRuntimeState> staleRuntime = frame.Service.TakeTreeRuntime(frame.WorldId, entity))
        {
            const uint64 staleHash = staleRuntime->OptionsHash;
            (void)frame.Service.ReleasePartInstances(*m_RenderServices, *staleRuntime, m_ChangedCasters);
            if (staleHash != 0)
                frame.Service.ReleaseVariant(staleHash);
        }
        // A tree this system has not seen holds no variant reference and no GPU
        // instance of this system, whatever its runtime fields say: they may be
        // bytes copied from another world.
        ReleaseVariantFields(tree);
        binding = &m_Bindings.InsertOrAssign(bindingKey, TreeBinding{});
    }
    binding->Stamp = m_UpdateStamp;
    if (frame.DeviceRebuilt)
    {
        ReleasePartInstances(*m_RenderServices, tree, m_ChangedCasters);
        binding->Instances = PartInstances(tree);
    }

    if (binding->Hash != hash)
    {
        if (binding->Hash != 0)
            frame.Service.ReleaseVariant(binding->Hash);
        const TreeVariant acquired = frame.Service.AcquireVariant(hash, tree.Options);
        binding->Hash = hash;
        frame.Variants.InsertOrAssign(hash, acquired);
        Components::LocalBounds bounds{};
        bounds.Box = acquired.Bounds;
        m_MadeBounds.emplace_back(entity, bounds);
    }
    else if (tree.RuntimeOptionsHash == 0)
    {
        // The editor marks a tree dirty with a zero hash. Equal options keep the
        // variant; the materials register again for edited material assets.
        frame.Service.InvalidateMaterials(hash);
    }

    const TreeVariant* variant = frame.Variants.Find(hash);
    if (!variant)
        variant = &frame.Variants.InsertOrAssign(hash, frame.Service.FindVariant(hash));
    WriteVariantToTree(*variant, tree);

    if (!active)
    {
        ReleasePartInstances(*m_RenderServices, tree, m_ChangedCasters);
        binding->Instances = PartInstances(tree);
        frame.Service.StoreTreeRuntime(frame.WorldId, entity, BuildTreeRuntimeState(*variant, tree));
        return;
    }

    const auto* worldTransform = frame.World.GetComponent<Components::WorldTransform>(entity);
    if (!worldTransform)
    {
        frame.Service.StoreTreeRuntime(frame.WorldId, entity, BuildTreeRuntimeState(*variant, tree));
        return;
    }

    // Every part has the same bounds and inflation, so every part has the same instance sphere and
    // the scatter switches all parts of a tree to its impostor card in the same frame. The wind
    // material's own envelope covers the authored wind in the cull kernels; the inflation holds only
    // what the wind volumes can add.
    Components::LocalBounds bounds{};
    bounds.Box = variant->Bounds;
    const float inflation = WindVolumeCullMargin(tree.Options, frame.VolumeSpeedBound);
    SubmitPart(*m_RenderServices, frame.World, entity, *worldTransform, bounds, variant->Branches,
               SelectBarkMaterial(*m_RenderServices, variant->Materials), inflation,
               tree.RuntimeBranchInstanceIndex, m_ChangedCasters);
    SubmitPart(*m_RenderServices, frame.World, entity, *worldTransform, bounds, variant->Leaves,
               SelectLeafMaterial(*m_RenderServices, variant->Materials), inflation,
               tree.RuntimeLeafInstanceIndex, m_ChangedCasters);
    SubmitPart(*m_RenderServices, frame.World, entity, *worldTransform, bounds, variant->Trellis,
               variant->Materials.Trellis, inflation, tree.RuntimeTrellisInstanceIndex, m_ChangedCasters);
    if (auto* scene = m_RenderServices->GetGPUScene())
        OwnPartInstances(*scene, *variant, tree);
    binding->Instances = PartInstances(tree);
    frame.Service.StoreTreeRuntime(frame.WorldId, entity, BuildTreeRuntimeState(*variant, tree));
}

void EZTreeExtractionSystem::ReleaseVariantFields(Components::EZTree& tree)
{
    tree.RuntimeOptionsHash = 0;
    tree.RuntimeMaterialHash = 0;
    tree.RuntimeBranchInstanceIndex = 0xFFFFFFFFu;
    tree.RuntimeLeafInstanceIndex = 0xFFFFFFFFu;
    tree.RuntimeTrellisInstanceIndex = 0xFFFFFFFFu;
}

void EZTreeExtractionSystem::ReleaseUnseenTrees(uint64 worldId, EZTreeService& service)
{
    // A tree the query did not visit this pass was destroyed or lost its component.
    m_Bindings.EraseIf([this, worldId, &service](const BindingKey& key, TreeBinding& binding)
    {
        if (key.first != worldId || binding.Stamp == m_UpdateStamp)
            return false;
        if (std::optional<TreeRuntimeState> runtime =
                service.TakeTreeRuntime(worldId, ECS::EntityHandle::FromBits(key.second)))
        {
            (void)service.ReleasePartInstances(*m_RenderServices, *runtime, m_ChangedCasters);
            if (binding.Hash != 0)
                service.ReleaseVariant(binding.Hash);
        }
        return true;
    });
}

} // namespace GameEngine::EZTreeECS
