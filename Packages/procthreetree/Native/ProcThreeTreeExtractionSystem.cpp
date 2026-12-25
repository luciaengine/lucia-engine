#include "ProcThreeTreeExtractionSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Physics/PhysicsShapes.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeService.h"
#include "Rendering/Common/MatrixUtils.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

namespace GameEngine::ProcThreeTree
{
namespace
{

void SubmitPart(Engine::Renderer::RenderServices& renderServices,
                ECS::World& world,
                const Components::WorldTransform& worldTransform,
                const Mathematics::BoundingBox& bounds,
                Rendering::MeshGPUHandle meshHandle,
                const GUID& materialGuid,
                float boundsInflation,
                uint32_t& instanceIndex,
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

    const uint32_t meshIndex = meshEntry->gpuMeshIndex;
    const uint32_t materialIndex = material->GetGpuSceneMaterialIndex();
    if (meshIndex == 0xFFFFFFFFu || materialIndex == 0xFFFFFFFFu)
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

    constexpr Rendering::RenderLayerMask kRenderLayers = Rendering::RenderLayerMask::Default();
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
    instance.custom0 = Rendering::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
    instance.boundingCenter = localMatrix.TransformPoint(bounds.center);
    const float sx = std::sqrt(elements[0] * elements[0] + elements[1] * elements[1] + elements[2] * elements[2]);
    const float sy = std::sqrt(elements[4] * elements[4] + elements[5] * elements[5] + elements[6] * elements[6]);
    const float sz = std::sqrt(elements[8] * elements[8] + elements[9] * elements[9] + elements[10] * elements[10]);
    instance.boundingRadius = (bounds.Radius() + boundsInflation) * std::max({sx, sy, sz});

    const std::span<const float> margins =
        renderServices.Materials().MaterialDeformationMarginSpanAsLastCulled();
    if (instanceIndex == Rendering::GPUScene::kInvalidInstanceIndex)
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

    if (instanceIndex == Rendering::GPUScene::kInvalidInstanceIndex)
        return;

    const auto& views = renderServices.Views().GetViews();
    if (views.empty())
        return;

    std::vector<Engine::Renderer::WorldSubmissionRecord> subs;
    subs.reserve(views.size());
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
        subs.push_back(sub);
    }
    if (!subs.empty())
        renderServices.SubmitWorldSubmissions(subs);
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
                   const ProcThreeTreeVariant& variant,
                   const Components::WorldTransform& xf)
{
    if (!comp.GenerateColliders || variant.Colliders.empty())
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
    const bool singleCapsule = variant.Colliders.size() == 1u;

    Mathematics::WorldPosition bodyPos = xf.Position;
    Mathematics::Quaternion bodyRot = worldRot;
    if (singleCapsule)
    {
        const CapsuleCollider& c = variant.Colliders.front();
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
            const CapsuleCollider& c = variant.Colliders.front();
            const float halfHeight = std::max(0.05f, (c.End - c.Start).Length() * 0.5f);
            const Physics::CapsuleShapeDef def{c.Radius, halfHeight, Physics::CapsuleAxis::Y};
            shape = pw->CreateShape(def.Scaled(absScale));
            if (!shape.IsValid())
                return;
        }
        else
        {
            constexpr std::size_t kMaxBranchCapsules = 64u;
            const std::size_t count = std::min(variant.Colliders.size(), kMaxBranchCapsules);
            Physics::CompoundShapeDef compound{};
            compound.children.reserve(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                const CapsuleCollider& c = variant.Colliders[i];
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

} // namespace

ProcThreeTreeExtractionSystem::ProcThreeTreeExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

ProcThreeTreeExtractionSystem::~ProcThreeTreeExtractionSystem() = default;

void ProcThreeTreeExtractionSystem::Update(ECS::World& world, float /*deltaTime*/)
{
    if (!m_RenderServices)
        return;
    auto* device = m_RenderServices->GetDevice();
    if (!device)
        return;

    auto& service = ProcThreeTreeService::Get();
    Rendering::MeshGPURegistry::TableScope registryScope(m_RenderServices->GetMeshGPURegistry());
    service.Refresh(device->GetDeviceRebuildGeneration());

    m_ChangedCasters.clear();
    service.DrainPendingCasterChanges(world.GetWorldId(), m_ChangedCasters);

    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> madeBounds;

    const std::vector<ProcThreeTreeService::AsyncBuildResult> completedBuilds =
        service.TakeCompletedAsyncBuilds(world.GetWorldId());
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
        service.ReleasePartInstances(*m_RenderServices, state, m_ChangedCasters);
        const ProcThreeTreeVariant variant =
            service.ApplyAsyncBuildResult(result, state, *comp, recipeJson);
        if (variant.Hash != 0)
        {
            service.StoreRuntime(world.GetWorldId(), result.Entity, state);
            Components::LocalBounds newBounds{};
            newBounds.Box = variant.Bounds;
            madeBounds.emplace_back(result.Entity, newBounds);
        }
    }

    world.Query<ECS::Write<Components::ProcThreeTree>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, Components::ProcThreeTree& comp,
            const Components::WorldTransform& xf)
        {
            const std::string recipeJson = GetRecipeJson(comp);
            if (recipeJson.empty())
                return;

            const uint64_t desiredHash = ComputeVariantHash(comp, recipeJson);
            ProcThreeTreeRuntimeState state{};
            if (const auto existing = service.FindRuntime(world.GetWorldId(), entity))
                state = *existing;

            bool affectsTextures = true;
            const bool isInteractive =
                IsInteractivePreview(comp, &affectsTextures) ||
                service.IsInteractivePreview(world.GetWorldId(), entity, &affectsTextures);

            if (state.VariantHash != desiredHash)
            {
                if (!service.TryUpdateWindInPlace(world.GetWorldId(), entity, state, desiredHash, comp, recipeJson))
                {
                    if (state.VariantHash != 0)
                    {
                        const bool generateMaps = !isInteractive || affectsTextures || !state.HasFullMaps;
                        service.EnqueueAsyncBuild(world.GetWorldId(), entity, desiredHash, comp, recipeJson,
                                                  isInteractive, generateMaps);
                    }
                    else
                    {
                        service.ReleasePartInstances(*m_RenderServices, state, m_ChangedCasters);
                        const ProcThreeTreeVariant variant =
                            service.AcquireVariant(desiredHash, comp, recipeJson);
                        state.VariantHash = desiredHash;
                        state.IsPreview = false;
                        state.HasFullMaps = true;
                        state.MeshGuid = variant.MeshKey;
                        state.CombinedMeshHandleId = static_cast<uint64_t>(variant.Combined);
                        state.WoodMeshHandleId = static_cast<uint64_t>(variant.Wood);
                        state.CutWoodMeshHandleId = static_cast<uint64_t>(variant.CutWood);
                        state.FoliageMeshHandleId = static_cast<uint64_t>(variant.Foliage);
                        SyncComponentRuntimeFields(comp, state, variant);
                        Components::LocalBounds newBounds{};
                        newBounds.Box = variant.Bounds;
                        madeBounds.emplace_back(entity, newBounds);
                    }
                }
            }
            else if (state.IsPreview && !isInteractive)
            {
                service.EnqueueAsyncBuild(world.GetWorldId(), entity, desiredHash, comp, recipeJson,
                                          false, true);
            }

            const ProcThreeTreeVariant variant =
                service.FindRuntimeVariant(world.GetWorldId(), entity, state);
            if (variant.Hash == 0)
                return;

            float windInflate = 0.0f;
            if (comp.WindEnabled && comp.WindStrength > 0.0001f)
            {
                float effectiveWindMag = comp.WindStrength * 1.15f;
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
                        comp.WindStrength * 1.15f;
                    effectiveWindMag = std::max(effectiveWindMag, resolvedMag);
                }
                windInflate = effectiveWindMag * 0.40f;
            }
            SubmitPart(*m_RenderServices, world, xf, variant.Bounds, variant.Wood,
                       variant.WoodMaterialGuid, windInflate, state.WoodInstanceIndex, m_ChangedCasters);
            SubmitPart(*m_RenderServices, world, xf, variant.Bounds, variant.CutWood,
                       variant.CutWoodMaterialGuid, windInflate, state.CutWoodInstanceIndex, m_ChangedCasters);
            SubmitPart(*m_RenderServices, world, xf, variant.Bounds, variant.Foliage,
                       variant.FoliageMaterialGuid, windInflate, state.FoliageInstanceIndex, m_ChangedCasters);
            if (!isInteractive)
                SyncColliders(state, comp, variant, xf);

            service.StoreRuntime(world.GetWorldId(), entity, state);
            SyncComponentRuntimeFields(comp, state, variant);
        });

    for (const auto& [entity, bounds] : madeBounds)
    {
        world.AddComponent(entity, bounds);
    }

    service.SweepUnusedVariants();

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(world.GetWorldId(), m_ChangedCasters);
}

} // namespace GameEngine::ProcThreeTree
