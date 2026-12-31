#include "Engine/Rendering/ProceduralMeshInstanceService.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Common/MatrixUtils.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>

namespace GameEngine::Engine::Renderer
{
namespace
{

uint64_t HashFloatBits(uint64_t h, float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

GUID MakeEntityMeshGuid(std::string_view providerId, uint64_t worldId, uint64_t entityBits)
{
    const std::string key = (std::filesystem::path("procedural") / providerId /
                             std::to_string(worldId) / std::to_string(entityBits))
                                .generic_string();
    return GUID::Derive(GUID::Null(), key);
}

uint64_t ComputeMaterialHash(std::string_view providerId, const ProceduralMeshPayload& payload)
{
    uint64_t h = Hashing::Fnv1a64(providerId.data(), providerId.size());
    h = HashFloatBits(h, payload.BaseColor.x);
    h = HashFloatBits(h, payload.BaseColor.y);
    h = HashFloatBits(h, payload.BaseColor.z);
    h = HashFloatBits(h, payload.BaseColor.w);
    h = HashFloatBits(h, std::clamp(payload.Roughness, 0.04f, 1.0f));
    h = HashFloatBits(h, Math::Clamp01(payload.Metallic));
    h = Hashing::HashCombine(h, payload.DoubleSided ? 1ull : 0ull);
    return h == 0u ? 1ull : h;
}

} // namespace

ProceduralMeshInstanceService& ProceduralMeshInstanceService::Get()
{
    static ProceduralMeshInstanceService instance;
    return instance;
}

Mathematics::BoundingBox ProceduralMeshInstanceService::ComputeBoundingBox(const Mesh& mesh)
{
    Mathematics::BoundingBox bounds{};
    if (mesh.Vertices.empty())
        return bounds;

    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float minZ = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();
    float maxZ = std::numeric_limits<float>::lowest();

    for (const Vertex& v : mesh.Vertices)
    {
        minX = std::min(minX, v.Position[0]);
        minY = std::min(minY, v.Position[1]);
        minZ = std::min(minZ, v.Position[2]);
        maxX = std::max(maxX, v.Position[0]);
        maxY = std::max(maxY, v.Position[1]);
        maxZ = std::max(maxZ, v.Position[2]);
    }

    bounds.center = Mathematics::Vector3((minX + maxX) * 0.5f, (minY + maxY) * 0.5f, (minZ + maxZ) * 0.5f);
    bounds.halfExtents = Mathematics::Vector3(
        std::max(0.01f, (maxX - minX) * 0.5f),
        std::max(0.01f, (maxY - minY) * 0.5f),
        std::max(0.01f, (maxZ - minZ) * 0.5f));
    return bounds;
}

void ProceduralMeshInstanceService::RecomputeSmoothNormals(Mesh& mesh)
{
    for (Vertex& v : mesh.Vertices)
    {
        v.Normal[0] = 0.0f;
        v.Normal[1] = 0.0f;
        v.Normal[2] = 0.0f;
    }

    const size_t triCount = mesh.Indices.size() / 3u;
    for (size_t t = 0u; t < triCount; ++t)
    {
        const uint32_t i0 = mesh.Indices[t * 3u + 0u];
        const uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Vertices.size() || i1 >= mesh.Vertices.size() || i2 >= mesh.Vertices.size())
            continue;

        const float* p0 = mesh.Vertices[i0].Position;
        const float* p1 = mesh.Vertices[i1].Position;
        const float* p2 = mesh.Vertices[i2].Position;
        const float e1x = p1[0] - p0[0];
        const float e1y = p1[1] - p0[1];
        const float e1z = p1[2] - p0[2];
        const float e2x = p2[0] - p0[0];
        const float e2y = p2[1] - p0[1];
        const float e2z = p2[2] - p0[2];
        const float nx = e1y * e2z - e1z * e2y;
        const float ny = e1z * e2x - e1x * e2z;
        const float nz = e1x * e2y - e1y * e2x;

        for (uint32_t idx : {i0, i1, i2})
        {
            mesh.Vertices[idx].Normal[0] += nx;
            mesh.Vertices[idx].Normal[1] += ny;
            mesh.Vertices[idx].Normal[2] += nz;
        }
    }

    for (Vertex& v : mesh.Vertices)
    {
        const float lenSq = v.Normal[0] * v.Normal[0] +
                            v.Normal[1] * v.Normal[1] +
                            v.Normal[2] * v.Normal[2];
        if (lenSq > 1.0e-12f && std::isfinite(lenSq))
        {
            const float inv = 1.0f / std::sqrt(lenSq);
            v.Normal[0] *= inv;
            v.Normal[1] *= inv;
            v.Normal[2] *= inv;
        }
        else
        {
            v.Normal[0] = 0.0f;
            v.Normal[1] = 1.0f;
            v.Normal[2] = 0.0f;
        }
    }
}

GUID ProceduralMeshInstanceService::EnsureDefaultMaterial(std::string_view providerId,
                                                          RenderServices& renderServices,
                                                          const ProceduralMeshPayload& payload)
{
    if (!payload.MaterialOverrideGuid.IsNull())
        return payload.MaterialOverrideGuid;

    const uint64_t matHash = ComputeMaterialHash(providerId, payload);
    const GUID matGuid = GUID::Derive(
        GUID::Null(),
        (std::filesystem::path("procedural-material") / providerId / std::to_string(matHash))
            .generic_string());

    if (renderServices.Materials().Registry().Find(matGuid) != nullptr)
        return matGuid;

    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(std::string(providerId) + " Procedural");
    doc.doubleSided = payload.DoubleSided;
    doc.properties["baseColor"] = std::vector<float>{
        Math::Clamp01(payload.BaseColor.x),
        Math::Clamp01(payload.BaseColor.y),
        Math::Clamp01(payload.BaseColor.z),
        Math::Clamp01(payload.BaseColor.w)};
    doc.properties["roughness"] = std::clamp(payload.Roughness, 0.04f, 1.0f);
    doc.properties["metallic"] = Math::Clamp01(payload.Metallic);
    doc.properties["opacity"] = Math::Clamp01(payload.BaseColor.w);

    renderServices.Materials().RegisterMaterialFromDocument(matGuid, doc);
    return matGuid;
}

void ProceduralMeshInstanceService::ReleaseGpuEntry(Entry& entry, RenderServices* renderServices)
{
    if (renderServices)
    {
        if (auto* scene = renderServices->GetGPUScene())
        {
            if (entry.GpuInstanceIndex != Rendering::GPUScene::kInvalidInstanceIndex &&
                entry.GpuInstanceIndex < scene->GetInstances().size())
            {
                scene->RemoveInstance(entry.GpuInstanceIndex);
            }
            for (uint32_t idx : entry.GpuInstanceIndices)
            {
                if (idx != Rendering::GPUScene::kInvalidInstanceIndex &&
                    idx < scene->GetInstances().size())
                {
                    scene->RemoveInstance(idx);
                }
            }
        }
        if (!entry.MeshGuid.IsNull())
            renderServices->GetMeshGPURegistry().UnregisterModel(entry.MeshGuid);
    }
    entry.GpuInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    entry.GpuInstanceIndices.clear();
    entry.MeshGpuHandleId = 0u;
    entry.DeviceGeneration = 0u;
}

void ProceduralMeshInstanceService::UpsertEntityMesh(std::string_view providerId,
                                                     RenderServices* renderServices,
                                                     ECS::World& world,
                                                     ECS::EntityHandle entity,
                                                     const Components::WorldTransform& worldTransform,
                                                     const ProceduralMeshPayload& payload,
                                                     std::vector<ShadowCasterChangeSphere>* changedCasters)
{
    if (!entity.IsValid() || !payload.CpuMesh ||
        payload.CpuMesh->Vertices.empty() || payload.CpuMesh->Indices.empty())
    {
        ReleaseEntity(providerId, world.GetWorldId(), entity, renderServices);
        return;
    }

    const EntityKey key{std::string(providerId), world.GetWorldId(), entity.Bits()};
    const Mathematics::BoundingBox bounds =
        (payload.LocalBounds.halfExtents.LengthSquared() > 0.0f)
            ? payload.LocalBounds
            : ComputeBoundingBox(*payload.CpuMesh);

    const uint64_t currentDeviceGen =
        (renderServices && renderServices->GetDevice())
            ? renderServices->GetDevice()->GetDeviceRebuildGeneration()
            : 0u;

    std::lock_guard<std::mutex> lock(m_Mutex);
    Entry& entry = m_Entries.GetOrInsert(key);
    if (entry.MeshGuid.IsNull())
        entry.MeshGuid = MakeEntityMeshGuid(providerId, key.WorldId, key.EntityBits);

    const bool deviceChanged = renderServices && (entry.DeviceGeneration != currentDeviceGen);
    const bool geometryChanged = (entry.GeometryRevision != payload.GeometryRevision) ||
                                 (entry.CpuMesh != payload.CpuMesh) ||
                                 deviceChanged;

    entry.CpuMesh = payload.CpuMesh;
    entry.LocalBounds = bounds;
    entry.GeometryRevision = payload.GeometryRevision;
    entry.IsTreeOrFoliage = payload.IsTreeOrFoliage;

    if (!renderServices)
        return;

    auto* scene = renderServices->GetGPUScene();
    if (!scene)
        return;

    if (deviceChanged)
    {
        entry.GpuInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
        entry.MeshGpuHandleId = 0u;
        entry.DeviceGeneration = currentDeviceGen;
    }

    auto& meshRegistry = renderServices->GetMeshGPURegistry();
    Rendering::MeshGPUHandle meshHandle{};
    meshHandle.id = entry.MeshGpuHandleId;
    uint32_t gpuMeshIndex = 0xFFFFFFFFu;
    {
        Rendering::MeshGPURegistry::TableScope meshScope(meshRegistry);
        if (geometryChanged || !meshHandle.IsValid() || !meshRegistry.Find(meshHandle))
        {
            meshHandle = meshRegistry.RegisterSubmesh(
                Rendering::MeshGPUKey{entry.MeshGuid, 0u}, *entry.CpuMesh, true);
            entry.MeshGpuHandleId = meshHandle.id;
        }

        if (!meshHandle.IsValid())
            return;

        const auto* meshEntry = meshRegistry.Find(meshHandle);
        if (!meshEntry || meshEntry->gpuMeshIndex == 0xFFFFFFFFu)
            return;
        gpuMeshIndex = meshEntry->gpuMeshIndex;
    }

    const GUID defaultMatGuid = EnsureDefaultMaterial(providerId, *renderServices, payload);
    entry.DefaultMaterialGuid = defaultMatGuid;
    GUID matGuid = defaultMatGuid;
    if (const GUID* overrideGuid = m_EntityMaterialOverrides.Find(WorldEntityKey{key.WorldId, key.EntityBits});
        overrideGuid != nullptr && !overrideGuid->IsNull())
    {
        if (renderServices->Materials().Registry().Find(*overrideGuid) != nullptr)
            matGuid = *overrideGuid;
    }
    entry.MaterialGuid = matGuid;
    const Material* material = renderServices->Materials().Registry().Find(matGuid);
    if (!material || !material->GetGraphicsPipelineId().IsValid())
        return;

    const uint32_t materialIndex = material->GetGpuSceneMaterialIndex();
    if (materialIndex == 0xFFFFFFFFu)
        return;

    Mathematics::Vector3Int sector;
    const Mathematics::Matrix4x4 localMatrix = SectorLocalMatrix(worldTransform, sector);
    const float* elements = localMatrix.Data();

    Rendering::GPUInstance instance{};
    std::memcpy(instance.transform.Data(), elements, sizeof(float) * 16u);
    std::memcpy(instance.prevTransform.Data(), elements, sizeof(float) * 16u);
    Rendering::PackSector(sector.X, sector.Y, sector.Z, instance.sectorPacked[0], instance.sectorPacked[1]);

    bool mirrored = false;
    Rendering::Vector4 normalCol0;
    Rendering::MatrixUtils::ComputeNormalMatrixColumns(
        elements, normalCol0, instance.normalMatrixCol1, instance.normalMatrixCol2, &mirrored);
    instance.normalMatrixCol0 = Rendering::Vector3(normalCol0.x, normalCol0.y, normalCol0.z);

    const Rendering::RenderLayerMask renderLayers{
        payload.RenderLayerMaskBits != 0u ? payload.RenderLayerMaskBits : Rendering::RenderLayerMask::Default().Bits};
    instance.renderLayerMask = renderLayers.Bits;
    instance.meshIndex = gpuMeshIndex;
    instance.materialIndex = materialIndex;
    const uint32_t worldKey16 = Rendering::PackWorldKey16(world.GetWorldId());
    instance.flags = (payload.CastsShadows ? Rendering::kInstanceFlagCastsShadows : 0u) |
                     Rendering::kInstanceFlagReceivesShadows |
                     Rendering::DepthClassInstanceFlagBits(
                         renderServices->Materials().GetMaterialDepthClass(materialIndex)) |
                     (worldKey16 << 16u);
    if (MaterialDeformsVertices(*material))
        instance.flags |= Rendering::kInstanceFlagShadowDynamic;
    if (mirrored && Rendering::MirroredWindingEnabled())
        instance.flags |= Rendering::kInstanceFlagMirrored;
    instance.lodBias = payload.LodBias;
    instance.custom0 = Rendering::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
    instance.boundingCenter = localMatrix.TransformPoint(bounds.center);

    const float sx = std::sqrt(elements[0] * elements[0] + elements[1] * elements[1] + elements[2] * elements[2]);
    const float sy = std::sqrt(elements[4] * elements[4] + elements[5] * elements[5] + elements[6] * elements[6]);
    const float sz = std::sqrt(elements[8] * elements[8] + elements[9] * elements[9] + elements[10] * elements[10]);
    instance.boundingRadius = std::max(0.05f, bounds.Radius() * std::max({sx, sy, sz}));
    entry.WorldBoundingRadiusMeters = instance.boundingRadius;

    const std::span<const float> margins =
        renderServices->Materials().MaterialDeformationMarginSpanAsLastCulled();
    if (entry.GpuInstanceIndex == Rendering::GPUScene::kInvalidInstanceIndex ||
        entry.GpuInstanceIndex >= scene->GetInstances().size())
    {
        entry.GpuInstanceIndex = scene->AddInstance(instance);
        if (changedCasters && entry.GpuInstanceIndex != Rendering::GPUScene::kInvalidInstanceIndex)
            AppendCasterRowChange(nullptr, instance, margins, *changedCasters);
    }
    else
    {
        if (changedCasters)
        {
            const Rendering::GPUInstance prev = scene->GetInstances()[entry.GpuInstanceIndex];
            AppendCasterRowChange(&prev, instance, margins, *changedCasters);
        }
        scene->UpdateInstance(entry.GpuInstanceIndex, instance);
    }

    if (entry.GpuInstanceIndex == Rendering::GPUScene::kInvalidInstanceIndex)
        return;

    const auto& views = renderServices->Views().GetViews();
    if (views.empty())
        return;

    std::vector<WorldSubmissionRecord> subs;
    subs.reserve(views.size());
    for (const auto& view : views)
    {
        if (view.worldId != 0u && view.worldId != world.GetWorldId())
            continue;
        if (!renderLayers.Intersects(view.ActiveRenderLayerMask()))
            continue;
        WorldSubmissionRecord sub{};
        sub.viewId = view.id;
        sub.meshHandle = meshHandle;
        sub.material = material;
        sub.instanceIndex = entry.GpuInstanceIndex;
        sub.renderLayerMask = renderLayers;
        sub.flags = instance.flags;
        subs.push_back(sub);
    }
    if (!subs.empty())
        renderServices->SubmitWorldSubmissions(subs);
}

void ProceduralMeshInstanceService::UpsertEntityInstances(
    std::string_view providerId,
    RenderServices* renderServices,
    ECS::World& world,
    ECS::EntityHandle entity,
    const ProceduralMeshPayload& payload,
    std::span<const ProceduralInstanceTransform> instances)
{
    if (!entity.IsValid() || !payload.CpuMesh ||
        payload.CpuMesh->Vertices.empty() || payload.CpuMesh->Indices.empty() ||
        instances.empty())
    {
        ReleaseEntity(providerId, world.GetWorldId(), entity, renderServices);
        return;
    }

    const EntityKey key{std::string(providerId), world.GetWorldId(), entity.Bits()};
    const Mathematics::BoundingBox bounds =
        (payload.LocalBounds.halfExtents.LengthSquared() > 0.0f)
            ? payload.LocalBounds
            : ComputeBoundingBox(*payload.CpuMesh);

    const uint64_t currentDeviceGen =
        (renderServices && renderServices->GetDevice())
            ? renderServices->GetDevice()->GetDeviceRebuildGeneration()
            : 0u;

    std::lock_guard<std::mutex> lock(m_Mutex);
    Entry& entry = m_Entries.GetOrInsert(key);
    if (entry.MeshGuid.IsNull())
        entry.MeshGuid = MakeEntityMeshGuid(providerId, key.WorldId, key.EntityBits);

    const bool deviceChanged = renderServices && (entry.DeviceGeneration != currentDeviceGen);
    const bool geometryChanged = (entry.GeometryRevision != payload.GeometryRevision) ||
                                 (entry.CpuMesh != payload.CpuMesh) ||
                                 deviceChanged;

    entry.CpuMesh = payload.CpuMesh;
    entry.LocalBounds = bounds;
    entry.GeometryRevision = payload.GeometryRevision;
    entry.IsTreeOrFoliage = payload.IsTreeOrFoliage;

    if (!renderServices)
        return;

    auto* scene = renderServices->GetGPUScene();
    if (!scene)
        return;

    if (deviceChanged)
    {
        entry.GpuInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
        entry.GpuInstanceIndices.clear();
        entry.MeshGpuHandleId = 0u;
        entry.DeviceGeneration = currentDeviceGen;
    }
    if (entry.GpuInstanceIndex != Rendering::GPUScene::kInvalidInstanceIndex &&
        entry.GpuInstanceIndex < scene->GetInstances().size())
    {
        scene->RemoveInstance(entry.GpuInstanceIndex);
        entry.GpuInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    }

    auto& meshRegistry = renderServices->GetMeshGPURegistry();
    Rendering::MeshGPUHandle meshHandle{};
    meshHandle.id = entry.MeshGpuHandleId;
    uint32_t gpuMeshIndex = 0xFFFFFFFFu;
    {
        Rendering::MeshGPURegistry::TableScope meshScope(meshRegistry);
        if (geometryChanged || !meshHandle.IsValid() || !meshRegistry.Find(meshHandle))
        {
            meshHandle = meshRegistry.RegisterSubmesh(
                Rendering::MeshGPUKey{entry.MeshGuid, 0u}, *entry.CpuMesh, true);
            entry.MeshGpuHandleId = meshHandle.id;
        }
        if (!meshHandle.IsValid())
            return;
        const auto* meshEntry = meshRegistry.Find(meshHandle);
        if (!meshEntry || meshEntry->gpuMeshIndex == 0xFFFFFFFFu)
            return;
        gpuMeshIndex = meshEntry->gpuMeshIndex;
    }

    const GUID defaultMatGuid = EnsureDefaultMaterial(providerId, *renderServices, payload);
    entry.DefaultMaterialGuid = defaultMatGuid;
    GUID matGuid = defaultMatGuid;
    if (const GUID* overrideGuid = m_EntityMaterialOverrides.Find(WorldEntityKey{key.WorldId, key.EntityBits});
        overrideGuid != nullptr && !overrideGuid->IsNull())
    {
        if (renderServices->Materials().Registry().Find(*overrideGuid) != nullptr)
            matGuid = *overrideGuid;
    }
    entry.MaterialGuid = matGuid;
    const Material* material = renderServices->Materials().Registry().Find(matGuid);
    if (!material || !material->GetGraphicsPipelineId().IsValid())
        return;

    const uint32_t materialIndex = material->GetGpuSceneMaterialIndex();
    if (materialIndex == 0xFFFFFFFFu)
        return;

    const Rendering::RenderLayerMask renderLayers{
        payload.RenderLayerMaskBits != 0u ? payload.RenderLayerMaskBits : Rendering::RenderLayerMask::Default().Bits};
    const uint32_t worldKey16 = Rendering::PackWorldKey16(world.GetWorldId());
    uint32_t baseFlags = (payload.CastsShadows ? Rendering::kInstanceFlagCastsShadows : 0u) |
                         Rendering::kInstanceFlagReceivesShadows |
                         Rendering::DepthClassInstanceFlagBits(
                             renderServices->Materials().GetMaterialDepthClass(materialIndex)) |
                         (worldKey16 << 16u);
    if (MaterialDeformsVertices(*material))
        baseFlags |= Rendering::kInstanceFlagShadowDynamic;

    const float baseRadius = bounds.Radius();
    const size_t wantCount = instances.size();
    if (entry.GpuInstanceIndices.size() > wantCount)
    {
        for (size_t i = wantCount; i < entry.GpuInstanceIndices.size(); ++i)
        {
            const uint32_t idx = entry.GpuInstanceIndices[i];
            if (idx != Rendering::GPUScene::kInvalidInstanceIndex &&
                idx < scene->GetInstances().size())
            {
                scene->RemoveInstance(idx);
            }
        }
        entry.GpuInstanceIndices.resize(wantCount);
    }
    else if (entry.GpuInstanceIndices.size() < wantCount)
    {
        entry.GpuInstanceIndices.resize(wantCount, Rendering::GPUScene::kInvalidInstanceIndex);
    }

    float maxRadius = 0.5f;
    const auto& views = renderServices->Views().GetViews();
    std::vector<WorldSubmissionRecord> subs;
    subs.reserve(views.size() * wantCount);

    for (size_t i = 0; i < wantCount; ++i)
    {
        const auto& inst = instances[i];
        Mathematics::Vector3Int sector;
        const Mathematics::Matrix4x4 localMatrix = SectorLocalMatrix(inst.Transform, sector);
        const float* elements = localMatrix.Data();

        Rendering::GPUInstance gpuInst{};
        std::memcpy(gpuInst.transform.Data(), elements, sizeof(float) * 16u);
        std::memcpy(gpuInst.prevTransform.Data(), elements, sizeof(float) * 16u);
        Rendering::PackSector(sector.X, sector.Y, sector.Z, gpuInst.sectorPacked[0], gpuInst.sectorPacked[1]);

        bool mirrored = false;
        Rendering::Vector4 normalCol0;
        Rendering::MatrixUtils::ComputeNormalMatrixColumns(
            elements, normalCol0, gpuInst.normalMatrixCol1, gpuInst.normalMatrixCol2, &mirrored);
        gpuInst.normalMatrixCol0 = Rendering::Vector3(normalCol0.x, normalCol0.y, normalCol0.z);

        gpuInst.renderLayerMask = renderLayers.Bits;
        gpuInst.meshIndex = gpuMeshIndex;
        gpuInst.materialIndex = materialIndex;
        gpuInst.flags = baseFlags;
        if (mirrored && Rendering::MirroredWindingEnabled())
            gpuInst.flags |= Rendering::kInstanceFlagMirrored;
        gpuInst.lodBias = payload.LodBias;
        gpuInst.custom0 = Rendering::Vector4(inst.Custom0.x, inst.Custom0.y, inst.Custom0.z, inst.Custom0.w);
        gpuInst.boundingCenter = localMatrix.TransformPoint(bounds.center);

        const float sx = std::sqrt(elements[0] * elements[0] + elements[1] * elements[1] + elements[2] * elements[2]);
        const float sy = std::sqrt(elements[4] * elements[4] + elements[5] * elements[5] + elements[6] * elements[6]);
        const float sz = std::sqrt(elements[8] * elements[8] + elements[9] * elements[9] + elements[10] * elements[10]);
        gpuInst.boundingRadius = std::max(0.05f, baseRadius * std::max({sx, sy, sz}));
        maxRadius = std::max(maxRadius, gpuInst.boundingRadius);

        uint32_t slot = entry.GpuInstanceIndices[i];
        if (slot == Rendering::GPUScene::kInvalidInstanceIndex || slot >= scene->GetInstances().size())
        {
            slot = scene->AddInstance(gpuInst);
            entry.GpuInstanceIndices[i] = slot;
        }
        else
        {
            scene->UpdateInstance(slot, gpuInst);
        }
        if (slot == Rendering::GPUScene::kInvalidInstanceIndex)
            continue;

        for (const auto& view : views)
        {
            if (view.worldId != 0u && view.worldId != world.GetWorldId())
                continue;
            if (!renderLayers.Intersects(view.ActiveRenderLayerMask()))
                continue;
            WorldSubmissionRecord sub{};
            sub.viewId = view.id;
            sub.meshHandle = meshHandle;
            sub.material = material;
            sub.instanceIndex = slot;
            sub.renderLayerMask = renderLayers;
            sub.flags = gpuInst.flags;
            subs.push_back(sub);
        }
    }
    entry.WorldBoundingRadiusMeters = maxRadius;

    if (!subs.empty())
        renderServices->SubmitWorldSubmissions(subs);
}

void ProceduralMeshInstanceService::ReleaseEntity(std::string_view providerId,
                                                  uint64_t worldId,
                                                  ECS::EntityHandle entity,
                                                  RenderServices* renderServices)
{
    if (!entity.IsValid())
        return;
    const EntityKey key{std::string(providerId), worldId, entity.Bits()};
    std::lock_guard<std::mutex> lock(m_Mutex);
    Entry* entry = m_Entries.Find(key);
    if (entry == nullptr)
        return;
    ReleaseGpuEntry(*entry, renderServices);
    m_Entries.Erase(key);
    bool stillPresent = false;
    for (const auto& [otherKey, _] : m_Entries)
    {
        if (otherKey.WorldId == worldId && otherKey.EntityBits == entity.Bits())
        {
            stillPresent = true;
            break;
        }
    }
    if (!stillPresent)
        m_EntityMaterialOverrides.Erase(WorldEntityKey{worldId, entity.Bits()});
}

void ProceduralMeshInstanceService::ReleaseProvider(std::string_view providerId,
                                                    RenderServices* renderServices)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Entries.EraseIf([&](const EntityKey& key, Entry& entry)
    {
        if (key.ProviderId != providerId)
            return false;
        ReleaseGpuEntry(entry, renderServices);
        return true;
    });
}

bool ProceduralMeshInstanceService::HasEntity(uint64_t worldId, ECS::EntityHandle entity) const
{
    if (!entity.IsValid())
        return false;
    const uint64_t bits = entity.Bits();
    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const auto& [key, _] : m_Entries)
    {
        if (key.WorldId == worldId && key.EntityBits == bits)
            return true;
    }
    return false;
}

GUID ProceduralMeshInstanceService::GetEntityMaterialOverride(uint64_t worldId, ECS::EntityHandle entity) const
{
    if (!entity.IsValid())
        return GUID::Null();
    std::lock_guard<std::mutex> lock(m_Mutex);
    const GUID* found = m_EntityMaterialOverrides.Find(WorldEntityKey{worldId, entity.Bits()});
    return found ? *found : GUID::Null();
}

bool ProceduralMeshInstanceService::SetEntityMaterialOverride(uint64_t worldId,
                                                              ECS::EntityHandle entity,
                                                              const GUID& materialGuid,
                                                              RenderServices* renderServices)
{
    if (!entity.IsValid())
        return false;
    const uint64_t bits = entity.Bits();
    std::lock_guard<std::mutex> lock(m_Mutex);

    bool foundAny = false;
    for (const auto& [key, _] : m_Entries)
    {
        if (key.WorldId == worldId && key.EntityBits == bits)
        {
            foundAny = true;
            break;
        }
    }
    if (!foundAny)
        return false;

    const WorldEntityKey overrideKey{worldId, bits};
    if (materialGuid.IsNull())
        m_EntityMaterialOverrides.Erase(overrideKey);
    else
        m_EntityMaterialOverrides.GetOrInsert(overrideKey) = materialGuid;

    if (!renderServices)
        return true;
    auto* scene = renderServices->GetGPUScene();
    if (!scene)
        return true;

    for (auto& [key, entry] : m_Entries)
    {
        if (key.WorldId != worldId || key.EntityBits != bits)
            continue;
        const GUID targetGuid = materialGuid.IsNull() ? entry.DefaultMaterialGuid : materialGuid;
        if (targetGuid.IsNull())
            continue;
        const Material* material = renderServices->Materials().Registry().Find(targetGuid);
        if (!material || !material->GetGraphicsPipelineId().IsValid())
            continue;
        const uint32_t materialIndex = material->GetGpuSceneMaterialIndex();
        if (materialIndex == 0xFFFFFFFFu)
            continue;
        entry.MaterialGuid = targetGuid;
        if (entry.GpuInstanceIndex == Rendering::GPUScene::kInvalidInstanceIndex ||
            entry.GpuInstanceIndex >= scene->GetInstances().size())
            continue;
        Rendering::GPUInstance updated = scene->GetInstances()[entry.GpuInstanceIndex];
        updated.materialIndex = materialIndex;
        const uint32_t depthClear = ~(Rendering::kInstanceFlagDepthMaterialDependent |
                                      Rendering::kInstanceFlagDepthDoubleSided);
        updated.flags = (updated.flags & depthClear) |
                        Rendering::DepthClassInstanceFlagBits(
                            renderServices->Materials().GetMaterialDepthClass(materialIndex));
        if (MaterialDeformsVertices(*material))
            updated.flags |= Rendering::kInstanceFlagShadowDynamic;
        scene->UpdateInstance(entry.GpuInstanceIndex, updated);
    }
    return true;
}

bool ProceduralMeshInstanceService::ResolveExternalMesh(std::string_view providerId,
                                                        ECS::World& world,
                                                        ECS::EntityHandle entity,
                                                        ExternalProceduralMeshInfo& outInfo) const
{
    if (!entity.IsValid())
        return false;
    const EntityKey key{std::string(providerId), world.GetWorldId(), entity.Bits()};
    std::lock_guard<std::mutex> lock(m_Mutex);
    const Entry* entry = m_Entries.Find(key);
    if (entry == nullptr || !entry->CpuMesh)
        return false;
    outInfo.CpuMesh = entry->CpuMesh;
    outInfo.MeshGuid = entry->MeshGuid;
    outInfo.GeometryRevision = entry->GeometryRevision;
    outInfo.IsTreeOrFoliage = entry->IsTreeOrFoliage;
    outInfo.LocalBoundingRadiusMeters = std::max(0.05f, entry->LocalBounds.Radius());
    return true;
}

uint64_t ProceduralMeshInstanceService::GetMeshGpuHandleId(std::string_view providerId,
                                                           uint64_t worldId,
                                                           ECS::EntityHandle entity) const
{
    if (!entity.IsValid())
        return 0u;
    const EntityKey key{std::string(providerId), worldId, entity.Bits()};
    std::lock_guard<std::mutex> lock(m_Mutex);
    const Entry* entry = m_Entries.Find(key);
    return (entry != nullptr) ? entry->MeshGpuHandleId : 0u;
}

uint64_t ProceduralMeshInstanceService::GetGeometryRevision(std::string_view providerId,
                                                            uint64_t worldId,
                                                            ECS::EntityHandle entity) const
{
    if (!entity.IsValid())
        return 0u;
    const EntityKey key{std::string(providerId), worldId, entity.Bits()};
    std::lock_guard<std::mutex> lock(m_Mutex);
    const Entry* entry = m_Entries.Find(key);
    return (entry != nullptr) ? entry->GeometryRevision : 0u;
}

void ProceduralMeshInstanceService::CollectSurfaceBlendInstances(
    std::string_view providerId,
    ECS::World& world,
    std::vector<ExternalSurfaceBlendInstance>& outInstances) const
{
    const uint64_t worldId = world.GetWorldId();
    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const auto& [key, entry] : m_Entries)
    {
        if (key.ProviderId != providerId || key.WorldId != worldId)
            continue;
        if (entry.GpuInstanceIndex == Rendering::GPUScene::kInvalidInstanceIndex)
            continue;
        outInstances.push_back({
            ECS::EntityHandle::FromBits(key.EntityBits),
            entry.GpuInstanceIndex,
            entry.IsTreeOrFoliage,
            entry.WorldBoundingRadiusMeters});
    }
}

} // namespace GameEngine::Engine::Renderer
