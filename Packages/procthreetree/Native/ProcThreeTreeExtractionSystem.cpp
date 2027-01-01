#include "ProcThreeTreeExtractionSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/Impostors/ImpostorBaker.h"
#include "Engine/Rendering/Impostors/ImpostorStage.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/Octahedral.h"
#include "Physics/PhysicsShapes.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeService.h"
#include "Rendering/Common/MatrixUtils.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

namespace GameEngine::ProcThreeTree
{
namespace
{

bool BasisEquals(const Mathematics::Matrix3x3& a, const Mathematics::Matrix3x3& b)
{
    for (int col = 0; col < 3; ++col)
    {
        for (int row = 0; row < 3; ++row)
        {
            if (std::abs(a[col][row] - b[col][row]) > 1e-6f)
                return false;
        }
    }
    return true;
}

bool WorldPosEquals(const Mathematics::WorldPosition& a, const Mathematics::WorldPosition& b)
{
    const double dx = a.X - b.X;
    const double dy = a.Y - b.Y;
    const double dz = a.Z - b.Z;
    return (dx * dx + dy * dy + dz * dz) <= 1e-8;
}

void SubmitPart(Engine::Renderer::RenderServices& renderServices,
                ECS::World& world,
                const std::vector<Rendering::ViewDesc>& views,
                const Components::WorldTransform& worldTransform,
                const Mathematics::BoundingBox& bounds,
                Rendering::MeshGPUHandle meshHandle,
                const GUID& materialGuid,
                const PlantPose& plant,
                float boundsInflation,
                bool updateGpuInstance,
                uint32_t& instanceIndex,
                bool& outInstanceMutated,
                std::vector<Engine::Renderer::WorldSubmissionRecord>& outSubmissions,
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
    const uint32_t materialIndex = material->GetGpuSceneMaterialIndex();
    if (materialIndex == 0xFFFFFFFFu)
        return;

    constexpr Rendering::RenderLayerMask kRenderLayers = Rendering::RenderLayerMask::Default();
    uint32_t instFlags = 0u;
    const bool needCreate = (instanceIndex == Rendering::GPUScene::kInvalidInstanceIndex);
    if (needCreate || updateGpuInstance)
    {
        const auto* meshEntry = renderServices.GetMeshGPURegistry().Find(meshHandle);
        if (!meshEntry)
            return;
        const uint32_t meshIndex = meshEntry->gpuMeshIndex;
        if (meshIndex == 0xFFFFFFFFu)
            return;

        Mathematics::Vector3Int sector;
        const Mathematics::Matrix4x4 localMatrix =
            Engine::Renderer::SectorLocalMatrix(worldTransform, sector);
        const float* elements = localMatrix.Data();

        Rendering::GPUInstance instance{};
        std::memcpy(instance.transform.Data(), elements, sizeof(float) * 16);
        std::memcpy(instance.prevTransform.Data(), elements, sizeof(float) * 16);
        Rendering::PackSector(sector.X, sector.Y, sector.Z, instance.sectorPacked[0], instance.sectorPacked[1]);

        bool mirrored = false;
        Rendering::Vector4 normalCol0;
        Rendering::MatrixUtils::ComputeNormalMatrixColumns(
            elements, normalCol0, instance.normalMatrixCol1, instance.normalMatrixCol2, &mirrored);
        instance.normalMatrixCol0 = Rendering::Vector3(normalCol0.x, normalCol0.y, normalCol0.z);

        instance.renderLayerMask = kRenderLayers.Bits;
        instance.meshIndex = meshIndex;
        instance.materialIndex = materialIndex;
        const uint32_t worldKey16 = Rendering::PackWorldKey16(world.GetWorldId());
        instance.flags = Rendering::kInstanceFlagCastsShadows | Rendering::kInstanceFlagReceivesShadows |
                         Rendering::DepthClassInstanceFlagBits(
                             renderServices.Materials().GetMaterialDepthClass(materialIndex)) |
                         (worldKey16 << 16);
        if (Engine::Renderer::MaterialDeformsVertices(*material) || boundsInflation > 0.0f)
            instance.flags |= Rendering::kInstanceFlagShadowDynamic;
        if (mirrored && Rendering::MirroredWindingEnabled())
            instance.flags |= Rendering::kInstanceFlagMirrored;
        instance.lodBias = 0.0f;
        instance.custom0 = Rendering::Vector4(plant.Palette[0], plant.Palette[1], plant.Palette[2], plant.Palette[3]);
        instance.boundingCenter = localMatrix.TransformPoint(bounds.center);
        const float sx = std::sqrt(elements[0] * elements[0] + elements[1] * elements[1] + elements[2] * elements[2]);
        const float sy = std::sqrt(elements[4] * elements[4] + elements[5] * elements[5] + elements[6] * elements[6]);
        const float sz = std::sqrt(elements[8] * elements[8] + elements[9] * elements[9] + elements[10] * elements[10]);
        instance.boundingRadius = (bounds.Radius() + boundsInflation) * std::max({sx, sy, sz});

        const std::span<const float> margins =
            renderServices.Materials().MaterialDeformationMarginSpanAsLastCulled();
        if (needCreate)
        {
            instanceIndex = scene->AddInstance(instance);
            if (instanceIndex != Rendering::GPUScene::kInvalidInstanceIndex)
                Engine::Renderer::AppendCasterRowChange(nullptr, instance, margins, changedCasters);
        }
        else if (instanceIndex < scene->GetInstances().size())
        {
            const Rendering::GPUInstance prev = scene->GetInstances()[instanceIndex];
            Engine::Renderer::AppendCasterRowChange(&prev, instance, margins, changedCasters);
            scene->UpdateInstance(instanceIndex, instance);
        }
        outInstanceMutated = true;
        instFlags = instance.flags;
    }
    else if (instanceIndex < scene->GetInstances().size())
    {
        instFlags = scene->GetInstances()[instanceIndex].flags;
    }
    else
    {
        return;
    }

    if (instanceIndex == Rendering::GPUScene::kInvalidInstanceIndex || views.empty())
        return;

    const uint64_t worldId = world.GetWorldId();
    for (const auto& view : views)
    {
        if (view.worldId != 0 && view.worldId != worldId)
            continue;
        if (!kRenderLayers.Intersects(view.ActiveRenderLayerMask()))
            continue;
        Engine::Renderer::WorldSubmissionRecord sub{};
        sub.viewId = view.id;
        sub.meshHandle = meshHandle;
        sub.material = material;
        sub.instanceIndex = instanceIndex;
        sub.renderLayerMask = kRenderLayers;
        sub.flags = instFlags;
        outSubmissions.push_back(sub);
    }
}

Mathematics::Quaternion RotationFromUpY(const Mathematics::Vector3& dir)
{
    const float len = dir.Length();
    if (len < 1e-5f)
        return Mathematics::Quaternion::Identity();
    const glm::vec3 u(dir.x / len, dir.y / len, dir.z / len);
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float d = glm::dot(up, u);
    if (d > 0.9999f)
        return Mathematics::Quaternion::Identity();
    if (d < -0.9999f)
        return Mathematics::Quaternion(glm::angleAxis(std::numbers::pi_v<float>, glm::vec3(1.0f, 0.0f, 0.0f)));
    const glm::vec3 axis = glm::normalize(glm::cross(up, u));
    return Mathematics::Quaternion(glm::angleAxis(std::acos(std::clamp(d, -1.0f, 1.0f)), axis));
}

void SyncColliders(ProcThreeTreeRuntimeState& state,
                   const Components::ProcThreeTree& comp,
                   const std::vector<CapsuleCollider>& colliders,
                   const Components::WorldTransform& xf)
{
    if (!comp.GenerateColliders || colliders.empty())
    {
        ReleaseCollider(state);
        return;
    }

    auto* pw = PhysicsECS::PhysicsWorldService::TryGet();
    if (!pw)
        return;

    const uint64_t gen = PhysicsECS::PhysicsWorldService::GetWorldGeneration();
    Components::Transform pose{};
    pose.Position = xf.Position;
    pose.Basis = xf.Basis;
    const Mathematics::Vector3 rawScale = pose.GetScale();
    const Mathematics::Vector3 absScale(
        std::max(0.01f, std::abs(rawScale.x)),
        std::max(0.01f, std::abs(rawScale.y)),
        std::max(0.01f, std::abs(rawScale.z)));
    const Mathematics::Quaternion worldRot = pose.GetRotation();
    const bool singleCapsule = colliders.size() == 1u;

    Mathematics::WorldPosition bodyPos = xf.Position;
    Mathematics::Quaternion bodyRot = worldRot;
    if (singleCapsule)
    {
        const CapsuleCollider& c = colliders.front();
        const Mathematics::Vector3 localCenter = (c.Start + c.End) * 0.5f;
        bodyPos = xf.Position + Mathematics::Vector3(xf.Basis.GetGLM() * static_cast<glm::vec3>(localCenter));
        bodyRot = Mathematics::Quaternion(worldRot.GetGLM() * RotationFromUpY(c.End - c.Start).GetGLM());
    }

    const bool scaleChanged =
        !state.HasColliderPose ||
        (state.ColliderScale - absScale).LengthSquared() > 1e-6f;
    if (!state.ColliderBody.IsValid() || state.ColliderWorldGen != gen || scaleChanged)
    {
        ReleaseCollider(state);
        Physics::ShapeHandle shape{};
        if (singleCapsule)
        {
            const CapsuleCollider& c = colliders.front();
            const float halfHeight = std::max(0.05f, (c.End - c.Start).Length() * 0.5f);
            const Physics::CapsuleShapeDef def{c.Radius, halfHeight, Physics::CapsuleAxis::Y};
            shape = pw->CreateShape(def.Scaled(absScale));
            if (!shape.IsValid())
                return;
        }
        else
        {
            constexpr std::size_t kMaxBranchCapsules = 64u;
            const std::size_t count = std::min(colliders.size(), kMaxBranchCapsules);
            Physics::CompoundShapeDef compound{};
            compound.children.reserve(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                const CapsuleCollider& c = colliders[i];
                const Mathematics::Vector3 scaledStart(
                    c.Start.x * absScale.x, c.Start.y * absScale.y, c.Start.z * absScale.z);
                const Mathematics::Vector3 scaledEnd(
                    c.End.x * absScale.x, c.End.y * absScale.y, c.End.z * absScale.z);
                const float radiusScale = std::max(absScale.x, absScale.z);
                const float radius = std::max(0.02f, c.Radius * radiusScale);
                const float halfHeight = std::max(0.05f, (scaledEnd - scaledStart).Length() * 0.5f);
                const Physics::CapsuleShapeDef def{radius, halfHeight, Physics::CapsuleAxis::Y};
                const Physics::ShapeHandle childShape = pw->CreateShape(def);
                if (!childShape.IsValid())
                    continue;
                state.ColliderChildShapes.push_back(childShape);
                Physics::CompoundShapeChild child{};
                child.shape = childShape;
                child.position = (scaledStart + scaledEnd) * 0.5f;
                child.rotation = RotationFromUpY(scaledEnd - scaledStart);
                child.bakedScale = Mathematics::Vector3(1.0f, 1.0f, 1.0f);
                compound.children.push_back(child);
            }
            if (compound.children.empty())
                return;
            shape = pw->CreateShape(compound);
            if (!shape.IsValid())
            {
                for (const Physics::ShapeHandle& child : state.ColliderChildShapes)
                    pw->DestroyShape(child);
                state.ColliderChildShapes.clear();
                return;
            }
        }

        Physics::BodySettings body{};
        body.position = bodyPos;
        body.rotation = bodyRot;
        body.shape = shape;
        body.motionType = Physics::MotionType::Static;
        body.layer = Physics::Layers::Static;
        const Physics::BodyHandle handle = pw->CreateBody(body);
        if (!handle.IsValid())
        {
            pw->DestroyShape(shape);
            for (const Physics::ShapeHandle& child : state.ColliderChildShapes)
                pw->DestroyShape(child);
            state.ColliderChildShapes.clear();
            return;
        }
        state.ColliderBody = handle;
        state.ColliderShape = shape;
        state.ColliderWorldGen = gen;
        state.ColliderPos = bodyPos;
        state.ColliderRot = bodyRot;
        state.ColliderScale = absScale;
        state.HasColliderPose = true;
        return;
    }

    const double dx = bodyPos.X - state.ColliderPos.X;
    const double dy = bodyPos.Y - state.ColliderPos.Y;
    const double dz = bodyPos.Z - state.ColliderPos.Z;
    const float posDistSq = static_cast<float>(dx * dx + dy * dy + dz * dz);
    const float rotDot = std::abs(glm::dot(bodyRot.GetGLM(), state.ColliderRot.GetGLM()));
    if (posDistSq > 1e-6f || rotDot < 0.999999f)
    {
        pw->SetBodyTransform(state.ColliderBody, Physics::Transform{bodyPos, bodyRot},
                             Physics::ActivationMode::DontActivate);
        state.ColliderPos = bodyPos;
        state.ColliderRot = bodyRot;
    }
}

bool IsImpostorMaterialReady(const Engine::Renderer::Material& material)
{
    if (!material.GetGraphicsPipelineId().IsValid())
        return false;
    for (uint32_t slot = 0; slot < Engine::Renderer::kTextureSlotArraySize; ++slot)
    {
        if (material.IsTextureAwaited(slot))
            return false;
    }
    return true;
}

} // namespace

ProcThreeTreeExtractionSystem::ProcThreeTreeExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

ProcThreeTreeExtractionSystem::~ProcThreeTreeExtractionSystem()
{
    ClearImpostorState();
}

void ProcThreeTreeExtractionSystem::UnlinkImpostor(VariantImpostorLink& link)
{
    if (m_RenderServices && !link.LinkedMeshes.empty())
        Engine::Renderer::ImpostorStage::Unlink(*m_RenderServices, link.LinkedMeshes);
    link.LinkedMeshes.clear();
    link.LinkedMaterial = 0xFFFFFFFFu;
    link.SwitchCoverage = -1.0f;
}

void ProcThreeTreeExtractionSystem::ClearImpostorState()
{
    if (m_RenderServices)
    {
        for (auto& [hash, link] : m_LinkedImpostors)
            UnlinkImpostor(link);
        if (Rendering::GPUScene* scene = m_RenderServices->GetGPUScene())
        {
            for (const auto& [instance, owner] : m_ImpostorOwners)
                scene->SetInstanceImpostorOwner(instance, Rendering::GPUScene::kNoImpostorOwner);
        }
    }
    m_LinkedImpostors.Clear();
    m_ImpostorOwners.Clear();
}

bool ProcThreeTreeExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (ProcThreeTreeService::Get().HasWorkForWorld(world.GetWorldId()) ||
        !m_LinkedImpostors.Empty() ||
        !m_ImpostorOwners.Empty())
        return true;
    return world.Query<ECS::Read<Components::ProcThreeTree>>().Count() != 0u;
}

void ProcThreeTreeExtractionSystem::Update(ECS::World& world, float deltaTime)
{
    if (!m_RenderServices)
        return;
    auto* device = m_RenderServices->GetDevice();
    if (!device)
        return;

    const uint64_t deviceGen = device->GetDeviceRebuildGeneration();
    // The card shader samples its atlas through bindless indices. Keep the
    // mesh LODs on devices without those bindings and skip the unused bake.
    const bool canDrawCards = device->GetCapabilities().supportsBindlessResources &&
                              Engine::Renderer::ImpostorStage::IsEnabled();
    if (deviceGen != m_DeviceGeneration)
    {
        m_DeviceGeneration = deviceGen;
        m_LinkedImpostors.Clear();
        m_ImpostorOwners.Clear();
    }

    auto& service = ProcThreeTreeService::Get();
    Rendering::MeshGPURegistry::TableScope registryScope(m_RenderServices->GetMeshGPURegistry());
    service.Refresh(deviceGen);

    m_ChangedCasters.clear();
    m_Submissions.clear();
    service.DrainPendingCasterChanges(world.GetWorldId(), m_ChangedCasters);

    service.CommitCompletedVariantBuilds(/*maxCount=*/8u);

    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> madeBounds;

    struct WantedImpostorVariant
    {
        ProcThreeTreeRenderInfo Info;
        float SwitchCoverage = 0.0f;
    };
    FlatMap<uint64_t, WantedImpostorVariant> wantedImpostors;
    FlatMap<uint32_t, uint32_t> desiredOwners;

    const std::vector<ProcThreeTreeService::AsyncBuildResult> completedBuilds =
        service.TakeCompletedAsyncBuilds(world.GetWorldId(), /*maxCount=*/2u);
    for (const auto& result : completedBuilds)
    {
        if (!result.Entity.IsValid() || !world.IsValid(result.Entity))
            continue;
        auto* comp = world.GetComponent<Components::ProcThreeTree>(result.Entity);
        if (!comp)
            continue;
        const std::string recipeJson = GetRecipeJson(*comp);
        if (recipeJson.empty())
            continue;
        ProcThreeTreeRuntimeState state{};
        if (const auto existing = service.FindRuntime(world.GetWorldId(), result.Entity))
            state = *existing;
        if (!result.Succeeded)
        {
            service.ApplyAsyncBuildResult(result, state, *comp, recipeJson);
            continue;
        }
        const ProcThreeTreeVariant variant =
            service.ApplyAsyncBuildResult(result, state, *comp, recipeJson);
        if (variant.Hash != 0)
        {
            if (!result.InteractivePreview)
                ReleaseCollider(state);
            if (auto* scene = m_RenderServices->GetGPUScene())
            {
                const std::span<const float> margins =
                    m_RenderServices->Materials().MaterialDeformationMarginSpanAsLastCulled();
                constexpr uint32_t kInvalid = Rendering::GPUScene::kInvalidInstanceIndex;
                uint32_t dropSlots[3]{};
                std::size_t dropCount = 0;
                auto dropIfGone = [&](Rendering::MeshGPUHandle mesh, uint32_t& slot) {
                    if (!mesh.IsValid() && slot != kInvalid)
                    {
                        if (slot < scene->GetInstances().size())
                        {
                            const Rendering::GPUInstance row = scene->GetInstances()[slot];
                            m_ChangedCasters.push_back(
                                Engine::Renderer::EnclosingCasterSphere(row, row, 1.0f, margins));
                            dropSlots[dropCount++] = slot;
                        }
                        slot = kInvalid;
                    }
                };
                dropIfGone(variant.Wood, state.WoodInstanceIndex);
                dropIfGone(variant.CutWood, state.CutWoodInstanceIndex);
                dropIfGone(variant.Foliage, state.FoliageInstanceIndex);
                if (dropCount != 0)
                    scene->RemoveInstances(std::span<const uint32_t>(dropSlots, dropCount));
            }
            state.LastDataId = comp->DataId;
            state.LastDataRevision = GetRecipeRevision(*comp);
            state.LastCompSettingsHash = ComputeComponentSettingsHash(*comp);
            state.HasSubmittedTransform = false;
            state.ColliderTransformDirty = true;
            service.StoreRuntime(world.GetWorldId(), result.Entity, state);
            Components::LocalBounds newBounds{};
            newBounds.Box = variant.Bounds;
            madeBounds.emplace_back(result.Entity, newBounds);
        }
    }

    const auto& views = m_RenderServices->Views().GetViews();
    const uint64_t pwGen = PhysicsECS::PhysicsWorldService::GetWorldGeneration();

    world.Query<ECS::Write<Components::ProcThreeTree>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, Components::ProcThreeTree& comp,
            const Components::WorldTransform& xf)
        {
            ProcThreeTreeRuntimeState state{};
            const bool hadRuntime = [&] {
                if (const auto existing = service.FindRuntime(world.GetWorldId(), entity))
                {
                    state = *existing;
                    return true;
                }
                return false;
            }();
            bool stateDirty = !hadRuntime;

            const uint64_t dataRevision = GetRecipeRevision(comp);
            const uint64_t compSettingsHash = ComputeComponentSettingsHash(comp);
            bool affectsTextures = true;
            const bool isInteractive =
                IsInteractivePreview(comp, &affectsTextures) ||
                service.IsInteractivePreview(world.GetWorldId(), entity, &affectsTextures);

            const bool inputsChanged =
                (state.VariantHash == 0) ||
                (state.LastDataId != comp.DataId) ||
                (state.LastDataRevision != dataRevision) ||
                (state.LastCompSettingsHash != compSettingsHash) ||
                (state.IsPreview && !isInteractive) ||
                isInteractive;

            if (inputsChanged)
            {
                const std::string recipeJson = GetRecipeJson(comp);
                if (recipeJson.empty())
                    return;

                const uint64_t desiredHash = ComputeVariantHash(comp, recipeJson);
                if (state.VariantHash != desiredHash)
                {
                    if (service.TryUpdateWindInPlace(world.GetWorldId(), entity, state, desiredHash, comp, recipeJson))
                    {
                        state.LastDataId = comp.DataId;
                        state.LastDataRevision = dataRevision;
                        state.LastCompSettingsHash = compSettingsHash;
                        state.HasSubmittedTransform = false;
                        stateDirty = true;
                    }
                    else
                    {
                        const ProcThreeTreeVariant cached =
                            !isInteractive ? service.TryAcquireCachedVariant(desiredHash) : ProcThreeTreeVariant{};
                        if (cached.Hash != 0)
                        {
                            if (state.VariantHash != 0 && !state.IsPreview)
                                service.ReleaseVariant(state.VariantHash);
                            if (state.IsPreview)
                                service.ReleasePreviewResources(world.GetWorldId(), entity);
                            ReleaseCollider(state);
                            if (auto* scene = m_RenderServices->GetGPUScene())
                            {
                                const std::span<const float> margins =
                                    m_RenderServices->Materials().MaterialDeformationMarginSpanAsLastCulled();
                                constexpr uint32_t kInvalid = Rendering::GPUScene::kInvalidInstanceIndex;
                                uint32_t dropSlots[3]{};
                                std::size_t dropCount = 0;
                                auto dropIfGone = [&](Rendering::MeshGPUHandle mesh, uint32_t& slot) {
                                    if (!mesh.IsValid() && slot != kInvalid)
                                    {
                                        if (slot < scene->GetInstances().size())
                                        {
                                            const Rendering::GPUInstance row = scene->GetInstances()[slot];
                                            m_ChangedCasters.push_back(
                                                Engine::Renderer::EnclosingCasterSphere(row, row, 1.0f, margins));
                                            dropSlots[dropCount++] = slot;
                                        }
                                        slot = kInvalid;
                                    }
                                };
                                dropIfGone(cached.Wood, state.WoodInstanceIndex);
                                dropIfGone(cached.CutWood, state.CutWoodInstanceIndex);
                                dropIfGone(cached.Foliage, state.FoliageInstanceIndex);
                                if (dropCount != 0)
                                    scene->RemoveInstances(std::span<const uint32_t>(dropSlots, dropCount));
                            }
                            state.VariantHash = desiredHash;
                            state.LastDataId = comp.DataId;
                            state.LastDataRevision = dataRevision;
                            state.LastCompSettingsHash = compSettingsHash;
                            state.IsPreview = false;
                            state.HasFullMaps = true;
                            state.MeshGuid = cached.MeshKey;
                            state.CombinedMeshHandleId = static_cast<uint64_t>(cached.Combined);
                            state.WoodMeshHandleId = static_cast<uint64_t>(cached.Wood);
                            state.CutWoodMeshHandleId = static_cast<uint64_t>(cached.CutWood);
                            state.FoliageMeshHandleId = static_cast<uint64_t>(cached.Foliage);
                            state.HasSubmittedTransform = false;
                            state.ColliderTransformDirty = true;
                            stateDirty = true;
                            Components::LocalBounds newBounds{};
                            newBounds.Box = cached.Bounds;
                            madeBounds.emplace_back(entity, newBounds);
                        }
                        else if (state.VariantHash != 0)
                        {
                            const uint64_t textureHash = ComputeTextureHash(recipeJson);
                            const bool hasCachedTextures = service.HasTextureSet(textureHash);
                            const bool generateMaps =
                                !hasCachedTextures && (!isInteractive || affectsTextures || !state.HasFullMaps);
                            service.EnqueueAsyncBuild(world.GetWorldId(), entity, desiredHash, comp, recipeJson,
                                                      isInteractive, generateMaps);
                        }
                        else
                        {
                            const uint64_t textureHash = ComputeTextureHash(recipeJson);
                            const bool hasCachedTextures = service.HasTextureSet(textureHash);
                            service.EnqueueAsyncBuild(world.GetWorldId(), entity, desiredHash, comp, recipeJson,
                                                      /*interactivePreview=*/false,
                                                      /*generateMaps=*/!hasCachedTextures);
                            return;
                        }
                    }
                }
                else
                {
                    if (state.LastDataId != comp.DataId || state.LastDataRevision != dataRevision ||
                        state.LastCompSettingsHash != compSettingsHash)
                    {
                        state.LastDataId = comp.DataId;
                        state.LastDataRevision = dataRevision;
                        state.LastCompSettingsHash = compSettingsHash;
                        stateDirty = true;
                    }
                    if (state.IsPreview && !isInteractive)
                    {
                        const uint64_t textureHash = ComputeTextureHash(recipeJson);
                        const bool generateMaps = !service.HasTextureSet(textureHash);
                        service.EnqueueAsyncBuild(world.GetWorldId(), entity, desiredHash, comp, recipeJson,
                                                  false, generateMaps);
                    }
                }
            }

            ProcThreeTreeRenderInfo info{};
            if (!service.FindRuntimeRenderInfo(world.GetWorldId(), entity, state, info))
                return;

            float windInflate = 0.0f;
            if (comp.WindEnabled && !info.IsRigid && comp.WindStrength > 0.0001f)
            {
                float effectiveWindMag = comp.WindStrength;
                if (comp.UseSceneWindVolumes)
                {
                    const float angleRad = comp.WindDirectionDeg * (std::numbers::pi_v<float> / 180.0f);
                    Engine::Renderer::ResolvedWind baseWind{};
                    baseWind.VelocityX = std::cos(angleRad);
                    baseWind.VelocityZ = -std::sin(angleRad);
                    const Engine::Renderer::ResolvedWind resolved =
                        Engine::Renderer::WindVolumeResolver::ResolveAt(world, xf.Position, baseWind);
                    const float resolvedMag =
                        std::sqrt(resolved.VelocityX * resolved.VelocityX +
                                  resolved.VelocityY * resolved.VelocityY +
                                  resolved.VelocityZ * resolved.VelocityZ) *
                        comp.WindStrength;
                    effectiveWindMag = std::max(effectiveWindMag, resolvedMag);
                }
                windInflate = effectiveWindMag * 0.40f;
            }

            // A shared mesh can serve seedlings planted at different times. Never alter the
            // authored transform or rebuild geometry and textures as the season advances.
            const bool reset = info.Cycle != state.Cycle;
            if (reset)
            {
                state.Cycle = info.Cycle;
                state.ElapsedSeconds = 0;
                state.ColliderGrowth = -1;
                stateDirty = true;
            }
            const auto& cycle = state.Cycle;
            const bool advancing = cycle.YearSeconds > 0 || state.ElapsedSeconds < cycle.GrowSeconds;
            if (advancing && deltaTime > 0)
            {
                state.ElapsedSeconds += deltaTime;
                stateDirty = true;
            }
            const PlantPose plant = cycle.At(state.ElapsedSeconds);
            Components::WorldTransform grown = xf;
            if (plant.Height < 1)
            {
                grown.Basis[0] *= plant.Spread;
                grown.Basis[1] *= plant.Height;
                grown.Basis[2] *= plant.Spread;
            }
            const bool transformChanged =
                !state.HasSubmittedTransform ||
                !WorldPosEquals(xf.Position, state.LastSubmittedPos) ||
                !BasisEquals(grown.Basis, state.LastSubmittedBasis);
            const bool updateGpuInstance =
                transformChanged || reset || (advancing && cycle.YearSeconds > 0) ||
                (std::abs(windInflate - state.LastSubmittedWindInflate) > 1e-4f) ||
                (state.LastSubmittedWoodMesh != info.Wood) ||
                (state.LastSubmittedCutWoodMesh != info.CutWood) ||
                (state.LastSubmittedFoliageMesh != info.Foliage) ||
                (state.LastSubmittedDeviceGen != deviceGen);

            bool instanceMutated = false;
            SubmitPart(*m_RenderServices, world, views, grown, info.Bounds, info.Wood,
                       info.WoodMaterialGuid, plant, windInflate, updateGpuInstance,
                       state.WoodInstanceIndex, instanceMutated, m_Submissions, m_ChangedCasters);
            SubmitPart(*m_RenderServices, world, views, grown, info.Bounds, info.CutWood,
                       info.CutWoodMaterialGuid, plant, windInflate, updateGpuInstance,
                       state.CutWoodInstanceIndex, instanceMutated, m_Submissions, m_ChangedCasters);
            SubmitPart(*m_RenderServices, world, views, grown, info.Bounds, info.Foliage,
                       info.FoliageMaterialGuid, plant, windInflate, updateGpuInstance,
                       state.FoliageInstanceIndex, instanceMutated, m_Submissions, m_ChangedCasters);

            if (updateGpuInstance || instanceMutated)
            {
                const bool moved = !state.HasSubmittedTransform || !WorldPosEquals(xf.Position, state.LastSubmittedPos) ||
                                   !BasisEquals(xf.Basis, state.LastAuthoredBasis);
                state.HasSubmittedTransform = true;
                state.LastSubmittedPos = xf.Position;
                state.LastAuthoredBasis = xf.Basis;
                state.LastSubmittedBasis = grown.Basis;
                state.LastSubmittedWindInflate = windInflate;
                state.LastSubmittedWoodMesh = info.Wood;
                state.LastSubmittedCutWoodMesh = info.CutWood;
                state.LastSubmittedFoliageMesh = info.Foliage;
                state.LastSubmittedDeviceGen = deviceGen;
                // Physics shapes are rebuilt only when the change in size is meaningful.
                if (moved || std::abs(plant.Spread - state.ColliderGrowth) >= 0.025f ||
                    (plant.Spread == 1 && state.ColliderGrowth != 1))
                    state.ColliderTransformDirty = true;
                stateDirty = true;
            }

            if (canDrawCards && comp.ImpostorEnabled && !isInteractive && !info.IsGrassTile && !cycle.Animated())
            {
                std::size_t expectedParts = 0;
                std::array<uint32_t, 3> entityInstances{};
                std::size_t instanceCount = 0;
                auto trackPart = [&](Rendering::MeshGPUHandle handle, uint32_t instanceIdx) {
                    if (!handle.IsValid())
                        return;
                    ++expectedParts;
                    if (instanceIdx != Rendering::GPUScene::kInvalidInstanceIndex && instanceCount < entityInstances.size())
                        entityInstances[instanceCount++] = instanceIdx;
                };
                trackPart(info.Wood, state.WoodInstanceIndex);
                trackPart(info.CutWood, state.CutWoodInstanceIndex);
                trackPart(info.Foliage, state.FoliageInstanceIndex);

                if (expectedParts > 0 && instanceCount == expectedParts)
                {
                    const uint32_t owner = entityInstances[0];
                    for (std::size_t i = 0; i < instanceCount; ++i)
                        desiredOwners.InsertOrAssign(entityInstances[i], owner);

                    constexpr float kDefaultProcThreeTreeImpostorCoverage = 0.22f;
                    const float coverage =
                        comp.ImpostorScreenHeightPercent > 0u
                            ? static_cast<float>(std::clamp<uint32_t>(comp.ImpostorScreenHeightPercent, 1u, 100u)) /
                                  100.0f
                            : kDefaultProcThreeTreeImpostorCoverage;
                    if (WantedImpostorVariant* existing = wantedImpostors.Find(info.Hash))
                        existing->SwitchCoverage = std::max(existing->SwitchCoverage, coverage);
                    else
                        wantedImpostors.InsertOrAssign(info.Hash, WantedImpostorVariant{info, coverage});
                }
            }

            if (!isInteractive)
            {
                const bool needColliderSync =
                    (!comp.GenerateColliders && state.ColliderBody.IsValid()) ||
                    (comp.GenerateColliders && info.HasColliders &&
                     (!state.ColliderBody.IsValid() || state.ColliderWorldGen != pwGen ||
                      state.ColliderTransformDirty));
                if (needColliderSync)
                {
                    const std::vector<CapsuleCollider> colliders =
                        comp.GenerateColliders
                            ? service.FindRuntimeColliders(world.GetWorldId(), entity, state)
                            : std::vector<CapsuleCollider>{};
                    SyncColliders(state, comp, colliders, grown);
                    state.ColliderGrowth = plant.Spread;
                    state.ColliderTransformDirty = false;
                    stateDirty = true;
                }
            }

            if (stateDirty)
                service.StoreRuntime(world.GetWorldId(), entity, state);

            if (stateDirty ||
                comp.RuntimeVariantHash != state.VariantHash ||
                comp.RuntimeWoodInstanceIndex != state.WoodInstanceIndex ||
                comp.RuntimeCutWoodInstanceIndex != state.CutWoodInstanceIndex ||
                comp.RuntimeFoliageInstanceIndex != state.FoliageInstanceIndex)
            {
                SyncComponentRuntimeFields(comp, state, info);
            }
        });

    if (!m_Submissions.empty())
        m_RenderServices->SubmitWorldSubmissions(m_Submissions);

    for (const auto& [entity, bounds] : madeBounds)
    {
        world.AddComponent(entity, bounds);
    }

    if (Rendering::GPUScene* gpuScene = m_RenderServices->GetGPUScene())
    {
        for (const auto& [instIdx, owner] : m_ImpostorOwners)
        {
            if (!desiredOwners.Find(instIdx))
                gpuScene->SetInstanceImpostorOwner(instIdx, Rendering::GPUScene::kNoImpostorOwner);
        }
        for (const auto& [instIdx, owner] : desiredOwners)
        {
            if (const uint32_t* prev = m_ImpostorOwners.Find(instIdx); !prev || *prev != owner)
                gpuScene->SetInstanceImpostorOwner(instIdx, owner);
        }
        m_ImpostorOwners = std::move(desiredOwners);
    }

    std::vector<uint64_t> staleLinks;
    for (auto& [hash, link] : m_LinkedImpostors)
    {
        if (!wantedImpostors.Find(hash))
        {
            UnlinkImpostor(link);
            staleLinks.push_back(hash);
        }
    }
    for (uint64_t hash : staleLinks)
        m_LinkedImpostors.Erase(hash);

    if (!wantedImpostors.Empty())
    {
        auto& stage = m_RenderServices->EnsureFeature<Engine::Renderer::ImpostorStage>();
        stage.EnsureCardMesh(*m_RenderServices);
        auto& baker = m_RenderServices->EnsureFeature<Engine::Renderer::ImpostorBaker>();
        const auto& materials = m_RenderServices->Materials().Registry();
        std::vector<const Engine::Renderer::Material*> cards;

        for (const auto& [hash, wanted] : wantedImpostors)
        {
            const ProcThreeTreeRenderInfo& info = wanted.Info;
            Engine::Renderer::ImpostorBakeRequest request{};
            request.Key.MeshHash = (info.GeometryHash != 0) ? info.GeometryHash : info.Hash;
            request.Key.MaterialHash = Hashing::kFnv1a64OffsetBasis;
            request.Key.Layout = Mathematics::OctahedralLayout::Hemisphere;
            request.Center = info.Bounds.center;
            request.Radius = std::max(0.05f, info.Bounds.Radius());

            std::vector<Rendering::MeshGPUHandle> partHandles;
            partHandles.reserve(3);
            bool allReady = true;
            bool hasTwoSidedCutout = false;
            bool hasSubsurface = false;
            auto appendPart = [&](Rendering::MeshGPUHandle handle, const GUID& matGuid) {
                if (!handle.IsValid())
                    return;
                const auto* mat = !matGuid.IsNull() ? materials.Find(matGuid) : nullptr;
                if (!mat || !IsImpostorMaterialReady(*mat))
                {
                    allReady = false;
                    return;
                }
                request.Key.MaterialHash = Hashing::Fnv1a64(
                    matGuid.GetData().data(), matGuid.GetData().size(), request.Key.MaterialHash);
                request.Key.MaterialHash = Hashing::HashCombine(request.Key.MaterialHash, mat->GetContentRevision());
                request.Key.MaterialHash = Hashing::HashCombine(request.Key.MaterialHash, mat->GetVersion());
                request.Parts.push_back({handle, matGuid});
                partHandles.push_back(handle);
                hasTwoSidedCutout |= mat->IsDoubleSided() && mat->GetAlphaMode() == MaterialAlphaMode::Mask;
                const Rendering::MaterialKeyword partKeywords = mat->GetVariantKey().materialKeywords;
                hasSubsurface |= Rendering::HasKeyword(partKeywords, Rendering::MaterialKeyword::Subsurface) ||
                                 Rendering::HasKeyword(partKeywords, Rendering::MaterialKeyword::DiffuseTransmission);
            };
            appendPart(info.Wood, info.WoodMaterialGuid);
            appendPart(info.CutWood, info.CutWoodMaterialGuid);
            appendPart(info.Foliage, info.FoliageMaterialGuid);

            if (!allReady || request.Parts.empty())
            {
                if (auto* link = m_LinkedImpostors.Find(hash))
                    UnlinkImpostor(*link);
                continue;
            }

            // Start compiling Surfaces/impostor.glsl asynchronously while the atlas bakes so the
            // first switch frame does not stall waiting on card PSOs.
            stage.PrewarmCardMaterial(*m_RenderServices, Engine::Renderer::ImpostorCardSource::Plant,
                                      hasSubsurface);
            const Engine::Renderer::ImpostorAtlas atlas = baker.Request(request, *m_RenderServices);
            const float normalCoherenceWeight = hasTwoSidedCutout ? 0.65f : 1.0f;
            const GUID cardGuid = GUID::Derive(info.MeshKey, "procthreetree-impostor-card");
            const Engine::Renderer::Material* card =
                Engine::Renderer::ImpostorStage::RegisterCardMaterial(
                    *m_RenderServices, cardGuid, "ProcThreeTree Impostor", atlas,
                    request.Center, request.Radius, request.Key.FramesPerSide,
                    request.Key.Layout, Engine::Renderer::ImpostorCardSource::Plant,
                    normalCoherenceWeight, hasSubsurface,
                    materials.Find(info.Foliage.IsValid() ? info.FoliageMaterialGuid : info.WoodMaterialGuid));
            const std::vector<uint32_t> meshes =
                card ? Engine::Renderer::ImpostorStage::PartMeshIndices(*m_RenderServices, partHandles)
                     : std::vector<uint32_t>{};
            if (!card || meshes.empty())
            {
                if (auto* link = m_LinkedImpostors.Find(hash))
                    UnlinkImpostor(*link);
                continue;
            }

            VariantImpostorLink& link = m_LinkedImpostors.GetOrInsert(hash);
            if (link.LinkedMaterial != card->GetGpuSceneMaterialIndex() ||
                link.LinkedMeshes != meshes ||
                link.SwitchCoverage != wanted.SwitchCoverage)
            {
                UnlinkImpostor(link);
                if (!stage.Link(*m_RenderServices, meshes, *card, wanted.SwitchCoverage))
                    continue;
                link.LinkedMaterial = card->GetGpuSceneMaterialIndex();
                link.LinkedMeshes = meshes;
                link.SwitchCoverage = wanted.SwitchCoverage;
            }
            cards.push_back(card);
        }

        stage.SubmitCards(*m_RenderServices, world.GetWorldId(), cards);
    }

    if (service.HasIdleResources())
        service.SweepUnusedVariants();

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(world.GetWorldId(), m_ChangedCasters);
}

} // namespace GameEngine::ProcThreeTree
