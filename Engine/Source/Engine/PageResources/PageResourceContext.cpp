#include "Engine/PageResources/PageResourceContext.h"

#include "Engine/PageResources/PageErrors.h"

#include "Assets/ModelAsset.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Hosting/HostViews.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>

namespace GameEngine::PageResources
{

namespace
{

constexpr uint32_t kFrameViewClears = 1u << 0;
constexpr uint32_t kMultisampledTargetSamples = 4;

GUID BuiltinPageMeshGuid(std::string_view name)
{
    using Engine::Renderer::PrimitiveGenerator;
    const GUID guid = PrimitiveGenerator::GuidFromName(name);
    const std::array<GUID, 4> pageMeshes = {PrimitiveGenerator::PlaneGuid(), PrimitiveGenerator::CubeGuid(),
                                            PrimitiveGenerator::SphereGuid(), PrimitiveGenerator::CapsuleGuid()};
    for (const GUID& mesh : pageMeshes)
    {
        if (mesh == guid)
            return guid;
    }
    return GUID::Null();
}

void RemoveSkinComponents(ECS::World& world, ECS::EntityHandle entity)
{
    if (world.HasComponent<Components::SkeletonRef>(entity))
        world.RemoveComponentImmediate<Components::SkeletonRef>(entity);
    if (world.HasComponent<Components::SkinnedMeshRenderer>(entity))
        world.RemoveComponentImmediate<Components::SkinnedMeshRenderer>(entity);
}

} // namespace

PageResourceContext::PageResourceContext(uint32_t namespaceId)
    : m_Resources(namespaceId), m_Textures(namespaceId)
{
}

PageResourceContext::~PageResourceContext()
{
    Shutdown();
}

void PageResourceContext::Attach(ECS::World* world, Engine::Renderer::RenderServices* renderServices, HostViews* hostViews)
{
    if (m_World == world && m_RenderServices == renderServices && m_HostViews == hostViews)
        return;
    Shutdown();
    m_World = world;
    m_RenderServices = renderServices;
    m_HostViews = hostViews;
}

void PageResourceContext::Shutdown()
{
    if (m_World)
    {
        for (const ECS::EntityHandle entity : m_OwnedEntities)
        {
            if (entity.IsValid() && m_World->IsValid(entity))
                m_World->DestroyEntityImmediate(entity);
        }
    }
    m_OwnedEntities.clear();

    Engine::Renderer::RenderTargetTextures* targets = m_HostViews ? &m_HostViews->Targets() : m_OwnedTargets.get();
    m_Textures.DestroyAll(m_RenderServices, targets);
    m_Resources.DestroyAll(m_RenderServices);
    m_OwnedTargets.reset();
    m_Skins.Clear();

    m_World = nullptr;
    m_RenderServices = nullptr;
    m_HostViews = nullptr;
}

Engine::Renderer::RenderTargetTextures* PageResourceContext::EnsureRenderTargets()
{
    if (m_HostViews)
        return &m_HostViews->Targets();
    if (!m_OwnedTargets && m_RenderServices)
        m_OwnedTargets = std::make_unique<Engine::Renderer::RenderTargetTextures>(*m_RenderServices);
    return m_OwnedTargets.get();
}

bool PageResourceContext::ResolveEntity(uint64_t id, std::string_view call, ECS::EntityHandle& outEntity) const
{
    if (!m_World)
    {
        SetLastError("{} has no attached world.", call);
        return false;
    }
    const ECS::EntityHandle entity = ECS::EntityHandle::FromBits(id);
    if (!entity.IsValid() || !m_World->IsValid(entity))
    {
        SetLastError("{}: entity {} does not exist (it was never created, or it was destroyed).", call,
                     entity.ToString());
        return false;
    }
    outEntity = entity;
    return true;
}

void PageResourceContext::TrackEntity(ECS::EntityHandle entity)
{
    if (entity.IsValid())
        m_OwnedEntities.push_back(entity);
}

void PageResourceContext::UntrackEntity(ECS::EntityHandle entity)
{
    auto it = std::find(m_OwnedEntities.begin(), m_OwnedEntities.end(), entity);
    if (it != m_OwnedEntities.end())
    {
        *it = m_OwnedEntities.back();
        m_OwnedEntities.pop_back();
    }
}

uint64_t PageResourceContext::CreateEntity(std::string_view call)
{
    if (!m_World)
    {
        SetLastError("{} has no attached world.", call);
        return 0;
    }
    const ECS::EntityHandle entity = m_World->CreateEntity();
    if (!entity.IsValid())
    {
        SetLastError("{}: the world could not create an entity.", call);
        return 0;
    }
    m_World->AddComponentImmediate(entity, Components::Transform{});
    TrackEntity(entity);
    return entity.Bits();
}

bool PageResourceContext::DestroyEntity(uint64_t entityId, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    std::vector<ECS::EntityHandle> doomed = Components::DescendantsOf(*m_World, entity);
    doomed.push_back(entity);
    for (const ECS::EntityHandle e : doomed)
    {
        UntrackEntity(e);
        m_World->DestroyEntityImmediate(e);
    }
    return true;
}

int32_t PageResourceContext::GetEntityBounds(uint64_t entityId, float* outSixFloats, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return kFailed;
    if (!outSixFloats)
    {
        SetLastError("{} needs an output buffer of six floats.", call);
        return kFailed;
    }
    const auto* bounds = m_World->GetComponent<Components::LocalBounds>(entity);
    if (!bounds)
        return 0;
    const auto& center = bounds->Box.center;
    const auto& extents = bounds->Box.halfExtents;
    outSixFloats[0] = center.x;
    outSixFloats[1] = center.y;
    outSixFloats[2] = center.z;
    outSixFloats[3] = extents.x;
    outSixFloats[4] = extents.y;
    outSixFloats[5] = extents.z;
    return 1;
}

int32_t PageResourceContext::GetEntityChildren(uint64_t entityId, uint64_t* out, uint32_t capacity,
                                               std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return kFailed;
    if (!out && capacity > 0)
    {
        SetLastError("{} needs an output buffer of {} entity ids.", call, capacity);
        return kFailed;
    }
    const std::vector<ECS::EntityHandle> children = Components::ChildrenOf(*m_World, entity);
    for (std::size_t i = 0; i < children.size() && i < capacity; ++i)
        out[i] = children[i].Bits();
    return static_cast<int32_t>(children.size());
}

bool PageResourceContext::SetEntityParent(uint64_t entityId, uint64_t parentId, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    ECS::EntityHandle parent;
    if (parentId != 0 && !ResolveEntity(parentId, call, parent))
        return false;
    if (!parent.IsValid())
    {
        if (m_World->HasComponent<Components::Parent>(entity))
            m_World->RemoveComponentImmediate<Components::Parent>(entity);
        return true;
    }
    if (parent == entity)
    {
        SetLastError("{}: an entity cannot be its own parent.", call);
        return false;
    }
    for (const ECS::EntityHandle descendant : Components::DescendantsOf(*m_World, entity))
    {
        if (descendant == parent)
        {
            SetLastError("{}: entity {} is a descendant of entity {}; parenting it there would make a cycle.", call,
                         parent.ToString(), entity.ToString());
            return false;
        }
    }
    m_World->AddComponentImmediate(entity, Components::Parent{parent});
    return true;
}

bool PageResourceContext::SetEntityBuiltinMesh(uint64_t entityId, std::string_view meshName, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    const GUID meshGuid = BuiltinPageMeshGuid(meshName);
    if (meshGuid.IsNull())
    {
        SetLastError("{}: '{}' is not a built-in mesh; use 'plane', 'cube', 'sphere' or 'capsule'.", call, meshName);
        return false;
    }
    if (!RequireRenderer(m_RenderServices, call))
        return false;
    using Engine::Renderer::PrimitiveGenerator;
    m_World->AddComponentImmediate(entity, PrimitiveGenerator::MakePrimitiveMeshRenderer(
                                               m_RenderServices, meshGuid, PrimitiveGenerator::DefaultMaterialGuid()));
    m_World->AddComponentImmediate(entity, PrimitiveGenerator::MakePrimitiveLocalBounds(m_RenderServices, meshGuid));
    return true;
}

bool PageResourceContext::SetEntityRenderer(uint64_t entityId, uint32_t mesh, uint32_t material, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    const GUID meshGuid = m_Resources.MeshGuid(mesh, call);
    const GUID materialGuid = meshGuid.IsNull() ? GUID::Null() : m_Resources.MaterialGuid(material, call);
    if (materialGuid.IsNull())
        return false;
    if (!RequireRenderer(m_RenderServices, call))
        return false;
    const Rendering::MeshGPUKey key{meshGuid, 0};
    const Rendering::MeshGPURegistry& meshes = m_RenderServices->GetMeshGPURegistry();
    const auto* gpuEntry = meshes.FindByKey(key);
    if (!gpuEntry)
    {
        SetLastError("{}: the renderer no longer holds mesh {}.", call, mesh);
        return false;
    }

    Components::MeshRenderer renderer{};
    if (const auto* previous = m_World->GetComponent<Components::MeshRenderer>(entity))
        renderer = *previous;
    renderer.meshId = 0;
    renderer.MeshNameId = 0;
    renderer.meshGpuHandleId = static_cast<uint64>(meshes.FindHandle(key));
    renderer.modelAssetGuid.Set(meshGuid);
    renderer.materialAssetGuid.Set(materialGuid);
    if (!m_World->HasComponent<Components::MeshRenderer>(entity))
        renderer.RenderLayers = Rendering::RenderLayerMask::Default();
    m_World->AddComponentImmediate(entity, renderer);

    Components::LocalBounds bounds{};
    bounds.Box = gpuEntry->bounds;
    m_World->AddComponentImmediate(entity, bounds);
    return true;
}

bool PageResourceContext::SetTransforms(const uint64_t* entityIds, uint32_t count, const double* positions,
                                        const float* bases, std::string_view call)
{
    constexpr std::size_t kBasisFloats = 9;
    if (!m_World)
    {
        SetLastError("{} has no attached world.", call);
        return false;
    }
    if (count == 0)
        return true;
    if (!entityIds || !positions || !bases)
    {
        SetLastError("{} needs the entity ids, the positions and the bases of {} entities.", call, count);
        return false;
    }
    const std::span<const double> positionValues(positions, std::size_t{count} * 3);
    const std::span<const float> basisValues(bases, std::size_t{count} * kBasisFloats);
    const auto isFinite = [](auto value) { return std::isfinite(value); };
    if (!std::all_of(positionValues.begin(), positionValues.end(), isFinite) ||
        !std::all_of(basisValues.begin(), basisValues.end(), isFinite))
    {
        SetLastError("{}: a position or basis value is not finite.", call);
        return false;
    }
    m_TransformScratch.resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!ResolveEntity(entityIds[i], call, m_TransformScratch[i]))
            return false;
        if (!m_World->GetComponent<Components::Transform>(m_TransformScratch[i]))
        {
            SetLastError("{}: entity {} has no Transform.", call, entityIds[i]);
            return false;
        }
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        Components::Transform* transform = m_World->GetComponentForWrite<Components::Transform>(m_TransformScratch[i]);
        transform->Position = {positionValues[3 * i], positionValues[3 * i + 1], positionValues[3 * i + 2]};
        std::copy_n(basisValues.data() + kBasisFloats * i, kBasisFloats, transform->Basis.Data());
    }
    return true;
}

uint32_t PageResourceContext::CreateMesh(const PageMeshData& data, std::string_view call)
{
    return m_Resources.CreateMesh(m_RenderServices, data, call);
}

bool PageResourceContext::DestroyMesh(uint32_t mesh, std::string_view call)
{
    return m_Resources.DestroyMesh(m_RenderServices, mesh, call);
}

uint32_t PageResourceContext::CreateMaterial(const PageMaterialParams& params, std::string_view call)
{
    return m_Resources.CreateMaterial(m_RenderServices, params, call);
}

bool PageResourceContext::UpdateMaterial(uint32_t material, const PageMaterialParams& params, std::string_view call)
{
    return m_Resources.UpdateMaterial(m_RenderServices, material, params, call);
}

bool PageResourceContext::DestroyMaterial(uint32_t material, std::string_view call)
{
    return m_Resources.DestroyMaterial(m_RenderServices, material, call);
}

uint32_t PageResourceContext::CreateTexture(const PageTextureDesc& desc, const uint8_t* pixels, uint32_t byteCount,
                                            std::string_view call)
{
    return m_Textures.Create(m_RenderServices, desc, pixels, byteCount, call);
}

bool PageResourceContext::UpdateTexture(uint32_t texture, const uint8_t* pixels, uint32_t byteCount,
                                        std::string_view call)
{
    bool replaced = false;
    if (!m_Textures.Update(m_RenderServices, texture, pixels, byteCount, call, replaced))
        return false;
    if (replaced && m_RenderServices)
        m_Resources.RebindTexture(*m_RenderServices, texture, m_Textures.GpuTexture(texture, call));
    return true;
}

bool PageResourceContext::DestroyTexture(uint32_t texture, std::string_view call)
{
    if (!m_Textures.GpuTexture(texture, call).IsValid() || !RequireRenderer(m_RenderServices, call))
        return false;
    m_Resources.UnbindTexture(*m_RenderServices, texture);
    Engine::Renderer::RenderTargetTextures* targets = m_HostViews ? &m_HostViews->Targets() : m_OwnedTargets.get();
    return m_Textures.Destroy(m_RenderServices, targets, texture, call);
}

uint32_t PageResourceContext::CreateRenderTarget(const PageTextureDesc& desc, std::string_view call)
{
    return m_Textures.CreateRenderTarget(m_RenderServices, EnsureRenderTargets(), desc, call);
}

bool PageResourceContext::ResizeRenderTarget(uint32_t texture, uint32_t width, uint32_t height, std::string_view call)
{
    if (!m_Textures.ResizeRenderTarget(m_RenderServices, EnsureRenderTargets(), texture, width, height, call))
        return false;
    if (m_RenderServices)
        m_Resources.RebindTexture(*m_RenderServices, texture, m_Textures.GpuTexture(texture, call));
    return true;
}

bool PageResourceContext::SetMaterialTexture(uint32_t material, uint32_t slot, uint32_t texture,
                                             const PageTextureSampling& sampling, std::string_view call)
{
    Rendering::TextureHandle gpuTexture;
    if (texture != 0)
    {
        gpuTexture = m_Textures.GpuTexture(texture, call);
        if (!gpuTexture.IsValid())
            return false;
    }
    return m_Resources.SetMaterialTexture(m_RenderServices, material, slot, texture, gpuTexture, sampling, call);
}

uint32_t PageResourceContext::CreateSkin(uint32_t jointCount, std::string_view call)
{
    return m_Skins.Create(jointCount, call);
}

bool PageResourceContext::DestroySkin(uint32_t skin, std::string_view call)
{
    return m_Skins.Destroy(skin, call);
}

bool PageResourceContext::SetSkinPose(uint32_t skin, const float* matrices, uint32_t jointCount, std::string_view call)
{
    return m_Skins.SetPose(skin, matrices, jointCount, call);
}

bool PageResourceContext::SetEntitySkin(uint64_t entityId, uint32_t skin, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    if (skin == 0)
    {
        RemoveSkinComponents(*m_World, entity);
        return true;
    }
    const PageSkin* pageSkin = m_Skins.Find(skin, call);
    if (!pageSkin)
        return false;
    const auto* renderer = m_World->GetComponent<Components::MeshRenderer>(entity);
    if (!renderer)
    {
        SetLastError("{}: entity {} draws no mesh; bind one with ge_entity_set_renderer first.", call, entityId);
        return false;
    }
    if (!RequireRenderer(m_RenderServices, call))
        return false;
    const Rendering::MeshGPURegistry& meshes = m_RenderServices->GetMeshGPURegistry();
    const Rendering::MeshGPURegistry::TableScope tableScope(meshes);
    const auto* entry = meshes.FindByKey({renderer->modelAssetGuid.ToGuid(), renderer->meshId});
    if (!entry || !entry->cpuMesh || !Rendering::IsSkinned(entry->vertexFlags))
    {
        SetLastError("{}: the mesh of entity {} has no joints and weights.", call, entityId);
        return false;
    }
    const auto& joints = entry->cpuMesh->Joints0;
    const int64_t highestJoint = joints.empty() ? 0 : *std::max_element(joints.begin(), joints.end());
    if (highestJoint >= pageSkin->JointCount)
    {
        SetLastError("{}: the mesh of entity {} names joint {}, and skin {} has {} joints.", call, entityId,
                     highestJoint, skin, pageSkin->JointCount);
        return false;
    }
    const auto* current = m_World->GetComponent<Components::SkeletonRef>(entity);
    if (current && current->runtimeId == pageSkin->RuntimeId)
        return true;

    RemoveSkinComponents(*m_World, entity);
    auto& store = Engine::Renderer::SkeletonStore::Instance();
    store.RetainRuntime(pageSkin->RuntimeId);
    Components::SkeletonRef reference{};
    reference.skeletonId = pageSkin->SkeletonId;
    reference.runtimeId = pageSkin->RuntimeId;
    reference.runtimeGeneration = store.GetRuntimeGeneration(pageSkin->RuntimeId);
    m_World->AddComponentImmediate(entity, reference);
    Components::SkinnedMeshRenderer skinned{};
    skinned.skeletonId = pageSkin->SkeletonId;
    m_World->AddComponentImmediate(entity, skinned);
    return true;
}

bool PageResourceContext::SetEntityMorphWeights(uint64_t entityId, const float* weights, uint32_t count,
                                                std::string_view call)
{
    constexpr uint32_t kMaxWeights = Components::MorphTargetWeights::kMaxWeights;
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    if (count > kMaxWeights || (count > 0 && !weights))
    {
        SetLastError("{} takes 0 to {} weights (got {}).", call, kMaxWeights, weights ? count : 0u);
        return false;
    }
    if (!std::all_of(weights, weights + count, [](float weight) { return std::isfinite(weight); }))
    {
        SetLastError("{}: a weight is not finite.", call);
        return false;
    }
    if (!m_World->HasComponent<Components::MorphTargetWeights>(entity))
        m_World->AddComponentImmediate(entity, Components::MorphTargetWeights{});
    const auto* current = m_World->GetComponent<Components::MorphTargetWeights>(entity);
    if (std::equal(weights, weights + count, current->weights) &&
        std::all_of(current->weights + count, current->weights + kMaxWeights, [](float weight) { return weight == 0.0f; }))
        return true;
    auto* morph = m_World->GetComponentForWrite<Components::MorphTargetWeights>(entity);
    std::copy_n(weights, count, morph->weights);
    std::fill(morph->weights + count, morph->weights + kMaxWeights, 0.0f);
    ++morph->version;
    return true;
}

bool PageResourceContext::AddComponent(uint64_t entityId, uint64_t typeId, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    const PageComponent* component = FindPageComponent(typeId);
    if (!component)
    {
        SetLastError("{}: {} is not a component this engine reflects; ge_reflection_json lists the ones it does.",
                     call, typeId);
        return false;
    }
    if (m_World->HasComponent(entity, typeId))
    {
        SetLastError("{}: entity {} already has a {}.", call, entity.ToString(), component->Name);
        return false;
    }
    if (!ECS::ComponentFactory::Create(*m_World, entity, typeId))
    {
        SetLastError("{}: {} cannot be added by its type id in this engine build.", call, component->Name);
        return false;
    }
    return true;
}

bool PageResourceContext::RemoveComponent(uint64_t entityId, uint64_t typeId, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    const PageComponent* component = FindPageComponent(typeId);
    if (!component)
    {
        SetLastError("{}: {} is not a component this engine reflects; ge_reflection_json lists the ones it does.",
                     call, typeId);
        return false;
    }
    if (!m_World->HasComponent(entity, typeId))
    {
        SetLastError("{}: entity {} has no {}.", call, entity.ToString(), component->Name);
        return false;
    }
    if (!m_World->RemoveComponentByTypeIdImmediate(entity, typeId))
    {
        SetLastError("{}: {} could not be removed from entity {}.", call, component->Name, entity.ToString());
        return false;
    }
    return true;
}

int32_t PageResourceContext::HasComponent(uint64_t entityId, uint64_t typeId, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return kFailed;
    if (!FindPageComponent(typeId))
    {
        SetLastError("{}: {} is not a component this engine reflects; ge_reflection_json lists the ones it does.",
                     call, typeId);
        return kFailed;
    }
    return m_World->HasComponent(entity, typeId) ? 1 : 0;
}

bool PageResourceContext::GetField(uint64_t entityId, uint64_t typeId, uint32_t fieldId, uint8_t* out,
                                   uint32_t outCapacity, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    const PageComponent* component = FindPageComponent(typeId);
    if (!component)
    {
        SetLastError("{}: {} is not a component this engine reflects; ge_reflection_json lists the ones it does.",
                     call, typeId);
        return false;
    }
    if (fieldId >= component->Fields.size())
    {
        SetLastError("{}: {} has {} fields; field {} does not exist.", call, component->Name,
                     component->Fields.size(), fieldId);
        return false;
    }
    std::size_t outSize = 0;
    bool read = m_World->ReadComponentBytes(entity, typeId, m_ComponentScratch.data(), m_ComponentScratch.size(), outSize);
    if (read && outSize > m_ComponentScratch.size())
    {
        m_ComponentScratch.resize(outSize);
        read = m_World->ReadComponentBytes(entity, typeId, m_ComponentScratch.data(), m_ComponentScratch.size(), outSize);
    }
    if (!read)
    {
        SetLastError("{}: entity {} has no {}.", call, entity.ToString(), component->Name);
        return false;
    }
    const ECS::FieldInfo* field = component->Fields[fieldId];
    if (static_cast<size_t>(field->Offset) + field->Size > outSize)
    {
        SetLastError("{}: {}.{} lies outside the component's bytes.", call, component->Name, field->Name);
        return false;
    }
    if (!out || outCapacity < field->Size)
    {
        SetLastError("{} needs an output buffer of {} bytes.", call, field->Size);
        return false;
    }
    std::memcpy(out, m_ComponentScratch.data() + field->Offset, field->Size);
    return true;
}

bool PageResourceContext::SetField(uint64_t entityId, uint64_t typeId, uint32_t fieldId, const uint8_t* value,
                                   uint32_t valueSize, std::string_view call)
{
    ECS::EntityHandle entity;
    if (!ResolveEntity(entityId, call, entity))
        return false;
    const PageComponent* component = FindPageComponent(typeId);
    if (!component)
    {
        SetLastError("{}: {} is not a component this engine reflects; ge_reflection_json lists the ones it does.",
                     call, typeId);
        return false;
    }
    if (fieldId >= component->Fields.size())
    {
        SetLastError("{}: {} has {} fields; field {} does not exist.", call, component->Name,
                     component->Fields.size(), fieldId);
        return false;
    }
    std::size_t outSize = 0;
    bool read = m_World->ReadComponentBytes(entity, typeId, m_ComponentScratch.data(), m_ComponentScratch.size(), outSize);
    if (read && outSize > m_ComponentScratch.size())
    {
        m_ComponentScratch.resize(outSize);
        read = m_World->ReadComponentBytes(entity, typeId, m_ComponentScratch.data(), m_ComponentScratch.size(), outSize);
    }
    if (!read)
    {
        SetLastError("{}: entity {} has no {}.", call, entity.ToString(), component->Name);
        return false;
    }
    const ECS::FieldInfo* field = component->Fields[fieldId];
    if (static_cast<size_t>(field->Offset) + field->Size > outSize)
    {
        SetLastError("{}: {}.{} lies outside the component's bytes.", call, component->Name, field->Name);
        return false;
    }
    if (!value || valueSize < field->Size)
    {
        SetLastError("{} needs the field's {} bytes.", call, field->Size);
        return false;
    }
    if (ECS::HasAnyFlag(field->Flags, ECS::FieldFlags::ReadOnly))
    {
        SetLastError("{}: {} is read-only.", call, field->Name);
        return false;
    }
    if (field->Type == ECS::FieldTypeId::String && std::memchr(value, 0, field->Size) == nullptr)
    {
        SetLastError("{}: {} holds at most {} bytes of UTF-8 including its terminating NUL.", call, field->Name,
                     field->Size);
        return false;
    }
    std::memcpy(m_ComponentScratch.data() + field->Offset, value, field->Size);
    if (!m_World->SetComponentBytesImmediate(entity, typeId, m_ComponentScratch.data(), outSize))
    {
        SetLastError("{}: the engine refused the new value of {}.", call, field->Name);
        return false;
    }
    return true;
}

bool PageResourceContext::RecordFrameView(uint64_t cameraEntityId, uint32_t target, uint32_t flags,
                                          const int32_t viewport[4], const int32_t scissor[4], const float clear[4],
                                          uint32_t samples, std::string_view call)
{
    if ((flags & ~kFrameViewClears) != 0)
    {
        SetLastError("{}: flags {} name no option; 1 clears the destination, 0 composites over it.", call, flags);
        return false;
    }
    const Mathematics::RectInt viewportRect{viewport[0], viewport[1], viewport[2], viewport[3]};
    if (viewportRect.Width <= 0 || viewportRect.Height <= 0)
    {
        SetLastError("{}: the viewport {}x{} is empty; give it a width and a height.", call, viewportRect.Width,
                     viewportRect.Height);
        return false;
    }
    const Mathematics::RectInt scissorRect{scissor[0], scissor[1], scissor[2], scissor[3]};
    if (scissorRect.Width < 0 || scissorRect.Height < 0)
    {
        SetLastError("{}: the scissor {}x{} has a negative size.", call, scissorRect.Width, scissorRect.Height);
        return false;
    }
    if (target != 0 && samples != 1 && samples != kMultisampledTargetSamples)
    {
        SetLastError("{}: a render target's view draws at 1 or 4 samples, not {}.", call, samples);
        return false;
    }
    ECS::EntityHandle camera;
    if (!ResolveEntity(cameraEntityId, call, camera))
        return false;
    if (!m_World->HasComponent<Components::Camera>(camera))
    {
        SetLastError("{}: entity {} has no Camera.", call, camera.ToString());
        return false;
    }

    // Without HostViews (e.g. direct Editor SceneView world injection), we still validate everything cleanly.
    if (!m_HostViews)
        return true;

    HostViewRecord record{};
    record.Camera = camera;
    if (target != 0)
    {
        record.Target = m_Textures.RenderTarget(target, call);
        if (!record.Target.IsValid())
            return false;
    }
    record.Viewport = viewportRect;
    if (!scissorRect.IsEmpty())
        record.Scissor = scissorRect;
    if ((flags & kFrameViewClears) != 0)
        record.Clear = ColorLinear{clear[0], clear[1], clear[2], clear[3]};
    record.Samples = samples;
    m_HostViews->Record(record);
    return true;
}

} // namespace GameEngine::PageResources
