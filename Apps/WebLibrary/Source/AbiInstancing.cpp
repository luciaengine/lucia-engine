// Bulk instanced draws straight into GPUScene without ECS entities:
// ge_instance_batch_create, ge_instance_batch_set_transforms,
// ge_instance_batch_set_colors, ge_instance_batch_set_shadows,
// ge_instance_batch_destroy (Apps/WebLibrary/ts/src/abi.ts).

#include "AbiInstancing.h"

#include "AbiEntities.h"
#include "AbiErrors.h"
#include "AbiLifecycle.h"
#include "AbiRenderResources.h"

#include "AssetCore/GUID.h"
#include "ECS/Entity.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix4x4.h"
#include "Rendering/Common/MatrixUtils.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Types/ScopedSubscription.h"

#include <emscripten/emscripten.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::WebLibrary
{
namespace
{

constexpr Rendering::RenderLayerMask kDefaultRenderLayers = Rendering::RenderLayerMask::Default();

struct InstanceBatch
{
    uint32_t Id = 0;
    Rendering::MeshGPUHandle MeshHandle{};
    GUID MeshGuid = GUID::Null();
    GUID MaterialGuid = GUID::Null();
    uint32_t GpuMeshIndex = 0xFFFFFFFFu;
    uint32_t MaterialIndex = 0xFFFFFFFFu;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t WorldId = 0;
    uint32_t WorldKey16 = 0;
    uint32_t BaseFlags = 0;
    bool CastShadows = true;
    bool ReceiveShadows = true;
    bool HasTransforms = false;
    bool MaterialReady = false;
    std::vector<uint32_t> Slots;
    std::vector<Rendering::GPUScene::InstanceWrite> Writes;
};

std::unordered_map<uint32_t, InstanceBatch> g_Batches;
uint32_t g_NextBatchId = 1;
ScopedSubscription g_ProducerSub;
Engine::Renderer::RenderServices* g_ProducerServices = nullptr;
std::vector<Engine::Renderer::WorldSubmissionRecord> g_Submissions;
std::vector<Rendering::ViewId> g_LastViewIds;
uint64_t g_SubmissionRevision = 0x4000000000000002ull;
bool g_SubmissionsDirty = true;

void MarkSubmissionsDirty()
{
    g_SubmissionsDirty = true;
}

uint32_t ComputeBaseFlags(const Engine::Renderer::RenderServices& renderServices,
                          const Engine::Renderer::Material& material,
                          uint32_t materialIndex, uint32_t worldKey16,
                          bool castShadows, bool receiveShadows)
{
    uint32_t flags = (castShadows ? Rendering::kInstanceFlagCastsShadows : 0u) |
                     (receiveShadows ? Rendering::kInstanceFlagReceivesShadows : 0u) |
                     Rendering::DepthClassInstanceFlagBits(
                         renderServices.Materials().GetMaterialDepthClass(materialIndex)) |
                     (worldKey16 << 16u);
    if (Engine::Renderer::MaterialDeformsVertices(material))
        flags |= Rendering::kInstanceFlagShadowDynamic;
    return flags;
}

void RunInline(size_t count, FunctionRef<void(size_t, size_t)> body)
{
    body(0u, count);
}

void EmitInstanceBatches()
{
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    if (!renderServices || g_Batches.empty())
        return;

    const auto& views = renderServices->Views().GetViews();
    if (views.empty())
        return;

    bool viewsChanged = views.size() != g_LastViewIds.size();
    if (!viewsChanged)
    {
        for (size_t i = 0; i < views.size(); ++i)
        {
            if (views[i].id != g_LastViewIds[i])
            {
                viewsChanged = true;
                break;
            }
        }
    }

    if (viewsChanged || g_SubmissionsDirty)
    {
        g_LastViewIds.clear();
        g_LastViewIds.reserve(views.size());
        for (const auto& view : views)
            g_LastViewIds.push_back(view.id);

        size_t totalRecords = 0;
        for (const auto& [_, batch] : g_Batches)
            totalRecords += batch.Slots.size() * views.size();

        g_Submissions.clear();
        g_Submissions.reserve(totalRecords);
        bool anyPending = false;

        // Emit sorted by (view, batch) so CpuDrawStreamBuilder sees contiguous GPUScene slots
        // sharing one (meshHandle, material) pointer pair per batch.
        for (const auto& view : views)
        {
            if (!kDefaultRenderLayers.Intersects(view.ActiveRenderLayerMask()))
                continue;
            for (auto& [_, batch] : g_Batches)
            {
                if (view.worldId != 0u && view.worldId != batch.WorldId)
                    continue;
                const Engine::Renderer::Material* material =
                    renderServices->Materials().Registry().Find(batch.MaterialGuid);
                if (!material || !material->GetGraphicsPipelineId().IsValid())
                {
                    anyPending = true;
                    continue;
                }
                const uint32_t matIdx = material->GetGpuSceneMaterialIndex();
                if (matIdx == 0xFFFFFFFFu)
                {
                    anyPending = true;
                    continue;
                }
                if (!batch.MaterialReady || batch.MaterialIndex != matIdx)
                {
                    batch.MaterialIndex = matIdx;
                    batch.BaseFlags = ComputeBaseFlags(*renderServices, *material, matIdx, batch.WorldKey16,
                                                       batch.CastShadows, batch.ReceiveShadows);
                    if (Rendering::GPUScene* scene = renderServices->GetGPUScene())
                    {
                        const std::vector<Rendering::GPUInstance>& existing = scene->GetInstances();
                        const uint32_t count = static_cast<uint32_t>(batch.Slots.size());
                        for (uint32_t i = 0; i < count; ++i)
                        {
                            const uint32_t slot = batch.Slots[i];
                            Rendering::GPUInstance inst = existing[slot];
                            inst.materialIndex = matIdx;
                            inst.flags = batch.BaseFlags | (inst.flags & Rendering::kInstanceFlagMirrored);
                            batch.Writes[i].InstanceIndex = slot;
                            batch.Writes[i].Instance = inst;
                        }
                        scene->UpdateInstances(
                            std::span<const Rendering::GPUScene::InstanceWrite>(batch.Writes.data(), count), RunInline);
                    }
                    batch.MaterialReady = true;
                    if (batch.CastShadows)
                        renderServices->NotifyShadowCasterContentChanged(
                            batch.WorldId, {}, Engine::Renderer::ShadowCasterChangeScope::Unbounded);
                }
                Engine::Renderer::WorldSubmissionRecord rec{};
                rec.viewId = view.id;
                rec.meshHandle = batch.MeshHandle;
                rec.material = material;
                rec.renderLayerMask = kDefaultRenderLayers;
                rec.flags = batch.BaseFlags;
                for (uint32_t slot : batch.Slots)
                {
                    rec.instanceIndex = slot;
                    g_Submissions.push_back(rec);
                }
            }
        }
        g_SubmissionsDirty = anyPending;
        g_SubmissionRevision += 2u;
    }

    if (!g_Submissions.empty())
        renderServices->SubmitWorldSubmissions(g_Submissions, g_SubmissionRevision);
}

void EnsureProducerRegistered(Engine::Renderer::RenderServices* renderServices)
{
    if (!renderServices || g_ProducerServices == renderServices)
        return;
    g_ProducerSub = renderServices->RegisterWorldInstanceEmit([]() { EmitInstanceBatches(); });
    g_ProducerServices = renderServices;
}

void MultiplyColMajor4x4(const float parent[16], const float local[16], float out[16])
{
    for (uint32_t col = 0; col < 4; ++col)
    {
        const float b0 = local[col * 4u + 0u];
        const float b1 = local[col * 4u + 1u];
        const float b2 = local[col * 4u + 2u];
        const float b3 = local[col * 4u + 3u];
        for (uint32_t row = 0; row < 4; ++row)
        {
            out[col * 4u + row] = parent[row] * b0 + parent[4u + row] * b1 +
                                  parent[8u + row] * b2 + parent[12u + row] * b3;
        }
    }
}

void MirrorThreeToEngine(const float m[16], float out[16])
{
    // S * M * S with S = diag(-1, 1, 1), matching convert.ts engineTransformOf.
    out[0] = m[0];
    out[1] = -m[1];
    out[2] = -m[2];
    out[3] = 0.0f;
    out[4] = -m[4];
    out[5] = m[5];
    out[6] = m[6];
    out[7] = 0.0f;
    out[8] = -m[8];
    out[9] = m[9];
    out[10] = m[10];
    out[11] = 0.0f;
    out[12] = -m[12];
    out[13] = m[13];
    out[14] = m[14];
    out[15] = 1.0f;
}

InstanceBatch* FindBatch(uint32_t batchId, std::string_view call)
{
    auto it = g_Batches.find(batchId);
    if (it == g_Batches.end())
    {
        SetLastError("{}: {} is not a live instance batch handle.", call, batchId);
        return nullptr;
    }
    return &it->second;
}

} // namespace

void DropPageInstances()
{
    if (Engine::Renderer::RenderServices* renderServices = RunningRenderServices())
    {
        if (Rendering::GPUScene* scene = renderServices->GetGPUScene())
        {
            for (const auto& [_, batch] : g_Batches)
                scene->RemoveInstances(batch.Slots);
        }
    }
    g_Batches.clear();
    g_Submissions.clear();
    g_LastViewIds.clear();
    g_SubmissionsDirty = true;
    g_ProducerSub = {};
    g_ProducerServices = nullptr;
}

} // namespace GameEngine::WebLibrary

using namespace GameEngine;
using namespace GameEngine::WebLibrary;

extern "C"
{

EMSCRIPTEN_KEEPALIVE uint32_t ge_instance_batch_create(uint32_t mesh, uint32_t materialHandle,
                                                       uint32_t count, uint32_t castShadow,
                                                       uint32_t receiveShadow)
{
    constexpr std::string_view kCall = "ge_instance_batch_create";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return 0;
    if (count == 0)
    {
        SetLastError("{}: count must be at least 1.", kCall);
        return 0;
    }
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    Rendering::GPUScene* scene = renderServices ? renderServices->GetGPUScene() : nullptr;
    ECS::World* world = WorldForCall(kCall);
    if (!renderServices || !scene || !world)
    {
        SetLastError("{} needs the running renderer and world.", kCall);
        return 0;
    }

    const GUID meshGuid = PageMeshGuid(mesh, kCall);
    const GUID materialGuid = meshGuid.IsNull() ? GUID::Null() : PageMaterialGuid(materialHandle, kCall);
    if (materialGuid.IsNull())
        return 0;

    const Rendering::MeshGPUKey key{meshGuid, 0};
    const Rendering::MeshGPURegistry& meshes = renderServices->GetMeshGPURegistry();
    const Rendering::MeshGPUEntry* meshEntry = meshes.FindByKey(key);
    const Rendering::MeshGPUHandle meshHandle = meshes.FindHandle(key);
    if (!meshEntry || meshEntry->gpuMeshIndex == 0xFFFFFFFFu || !meshHandle.IsValid())
    {
        SetLastError("{}: mesh {} is not resident on the GPU.", kCall, mesh);
        return 0;
    }

    const Engine::Renderer::Material* material = renderServices->Materials().Registry().Find(materialGuid);
    if (!material)
    {
        SetLastError("{}: material {} is not registered.", kCall, materialHandle);
        return 0;
    }
    const uint32_t materialIndex = material->GetGpuSceneMaterialIndex();
    const bool materialReady = material->GetGraphicsPipelineId().IsValid() && materialIndex != 0xFFFFFFFFu;

    InstanceBatch batch{};
    batch.Id = g_NextBatchId++;
    batch.MeshHandle = meshHandle;
    batch.MeshGuid = meshGuid;
    batch.MaterialGuid = materialGuid;
    batch.GpuMeshIndex = meshEntry->gpuMeshIndex;
    batch.MaterialIndex = materialReady ? materialIndex : 0u;
    batch.LocalBounds = meshEntry->bounds;
    batch.WorldId = world->GetWorldId();
    batch.WorldKey16 = Rendering::PackWorldKey16(batch.WorldId);
    batch.CastShadows = castShadow != 0;
    batch.ReceiveShadows = receiveShadow != 0;
    batch.MaterialReady = materialReady;
    batch.BaseFlags = materialReady
                          ? ComputeBaseFlags(*renderServices, *material, materialIndex, batch.WorldKey16,
                                             batch.CastShadows, batch.ReceiveShadows)
                          : ((batch.CastShadows ? Rendering::kInstanceFlagCastsShadows : 0u) |
                             (batch.ReceiveShadows ? Rendering::kInstanceFlagReceivesShadows : 0u) |
                             (batch.WorldKey16 << 16u));

    Rendering::GPUInstance base{};
    Rendering::PackSector(0, 0, 0, base.sectorPacked[0], base.sectorPacked[1]);
    base.renderLayerMask = kDefaultRenderLayers.Bits;
    base.meshIndex = batch.GpuMeshIndex;
    base.materialIndex = batch.MaterialIndex;
    base.flags = batch.BaseFlags;
    base.custom0 = Rendering::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
    base.normalMatrixCol0 = Rendering::Vector3(1.0f, 0.0f, 0.0f);
    base.normalMatrixCol1 = Rendering::Vector4(0.0f, 1.0f, 0.0f, 0.0f);
    base.normalMatrixCol2 = Rendering::Vector4(0.0f, 0.0f, 1.0f, 0.0f);
    base.transform = Mathematics::Matrix4x4::Identity();
    base.prevTransform = base.transform;
    base.boundingCenter = batch.LocalBounds.center;
    base.boundingRadius = std::max(0.05f, batch.LocalBounds.Radius());

    batch.Slots.reserve(count);
    batch.Writes.resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t slot = scene->AddInstance(base);
        if (slot == Rendering::GPUScene::kInvalidInstanceIndex)
        {
            scene->RemoveInstances(batch.Slots);
            SetLastError("{}: GPUScene ran out of instance slots at {} of {}.", kCall, i, count);
            return 0;
        }
        batch.Slots.push_back(slot);
    }

    EnsureProducerRegistered(renderServices);
    const uint32_t id = batch.Id;
    g_Batches.emplace(id, std::move(batch));
    MarkSubmissionsDirty();
    return id;
}

EMSCRIPTEN_KEEPALIVE int32_t ge_instance_batch_set_transforms(uint32_t batchId, const float* matrices16,
                                                                uint32_t count, const float* parentMatrix16)
{
    constexpr std::string_view kCall = "ge_instance_batch_set_transforms";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    InstanceBatch* batch = FindBatch(batchId, kCall);
    if (!batch)
        return kFailed;
    if (!matrices16)
    {
        SetLastError("{} needs the matrix array.", kCall);
        return kFailed;
    }
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    Rendering::GPUScene* scene = renderServices ? renderServices->GetGPUScene() : nullptr;
    if (!scene)
    {
        SetLastError("{} needs the running GPUScene.", kCall);
        return kFailed;
    }

    const uint32_t updateCount = std::min(count, static_cast<uint32_t>(batch->Slots.size()));
    std::span<Rendering::GPUInstance> instances = scene->BeginDirectInstanceWrite();
    const bool mirroredWinding = Rendering::MirroredWindingEnabled();
    const float localBoundsRadius = std::max(0.05f, batch->LocalBounds.Radius());
    const Rendering::Vector3 localCenter = batch->LocalBounds.center;
    const bool hasParent = parentMatrix16 != nullptr;
    const bool hadTransforms = batch->HasTransforms;

    for (uint32_t i = 0; i < updateCount; ++i)
    {
        const uint32_t slot = batch->Slots[i];
        const float* src = matrices16 + static_cast<size_t>(i) * 16u;
        Rendering::GPUInstance& inst = instances[slot];
        if (hadTransforms)
            inst.prevTransform = inst.transform;

        if (!hasParent &&
            src[0] == 1.0f && src[1] == 0.0f && src[2] == 0.0f &&
            src[4] == 0.0f && src[5] == 1.0f && src[6] == 0.0f &&
            src[8] == 0.0f && src[9] == 0.0f && src[10] == 1.0f)
        {
            float* dst = inst.transform.Data();
            dst[0] = 1.0f;  dst[1] = 0.0f;  dst[2] = 0.0f;  dst[3] = 0.0f;
            dst[4] = 0.0f;  dst[5] = 1.0f;  dst[6] = 0.0f;  dst[7] = 0.0f;
            dst[8] = 0.0f;  dst[9] = 0.0f;  dst[10] = 1.0f; dst[11] = 0.0f;
            dst[12] = -src[12];
            dst[13] = src[13];
            dst[14] = src[14];
            dst[15] = 1.0f;
            if (!hadTransforms)
            {
                inst.prevTransform = inst.transform;
                Rendering::PackSector(0, 0, 0, inst.sectorPacked[0], inst.sectorPacked[1]);
                inst.normalMatrixCol0 = Rendering::Vector3(1.0f, 0.0f, 0.0f);
                inst.normalMatrixCol1 = Rendering::Vector4(0.0f, 1.0f, 0.0f, 0.0f);
                inst.normalMatrixCol2 = Rendering::Vector4(0.0f, 0.0f, 1.0f, 0.0f);
                inst.flags = batch->BaseFlags;
            }
            inst.boundingCenter = Rendering::Vector3(localCenter.x - src[12],
                                                     localCenter.y + src[13],
                                                     localCenter.z + src[14]);
            inst.boundingRadius = localBoundsRadius;
        }
        else
        {
            float combined[16];
            if (hasParent)
                MultiplyColMajor4x4(parentMatrix16, src, combined);
            else
                std::memcpy(combined, src, sizeof(combined));

            float engineElems[16];
            MirrorThreeToEngine(combined, engineElems);

            std::memcpy(inst.transform.Data(), engineElems, sizeof(engineElems));
            if (!hadTransforms)
                inst.prevTransform = inst.transform;

            Rendering::PackSector(0, 0, 0, inst.sectorPacked[0], inst.sectorPacked[1]);

            bool mirrored = false;
            Rendering::Vector4 normalCol0;
            Rendering::MatrixUtils::ComputeNormalMatrixColumns(
                engineElems, normalCol0, inst.normalMatrixCol1, inst.normalMatrixCol2, &mirrored);
            inst.normalMatrixCol0 = Rendering::Vector3(normalCol0.x, normalCol0.y, normalCol0.z);

            inst.flags = batch->BaseFlags;
            if (mirrored && mirroredWinding)
                inst.flags |= Rendering::kInstanceFlagMirrored;

            inst.boundingCenter = inst.transform.TransformPoint(localCenter);
            const float sx = std::sqrt(engineElems[0] * engineElems[0] + engineElems[1] * engineElems[1] +
                                       engineElems[2] * engineElems[2]);
            const float sy = std::sqrt(engineElems[4] * engineElems[4] + engineElems[5] * engineElems[5] +
                                       engineElems[6] * engineElems[6]);
            const float sz = std::sqrt(engineElems[8] * engineElems[8] + engineElems[9] * engineElems[9] +
                                       engineElems[10] * engineElems[10]);
            inst.boundingRadius = std::max(0.05f, localBoundsRadius * std::max({sx, sy, sz}));
        }
    }

    batch->HasTransforms = true;
    scene->CommitDirectInstanceWrites(std::span<const uint32_t>(batch->Slots.data(), updateCount));
    if (batch->CastShadows)
        renderServices->NotifyShadowCasterContentChanged(
            batch->WorldId, {}, Engine::Renderer::ShadowCasterChangeScope::Unbounded);
    return kOk;
}

EMSCRIPTEN_KEEPALIVE int32_t ge_instance_batch_set_colors(uint32_t batchId, const float* rgb3, uint32_t count)
{
    constexpr std::string_view kCall = "ge_instance_batch_set_colors";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    InstanceBatch* batch = FindBatch(batchId, kCall);
    if (!batch)
        return kFailed;
    if (!rgb3)
    {
        SetLastError("{} needs the color array.", kCall);
        return kFailed;
    }
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    Rendering::GPUScene* scene = renderServices ? renderServices->GetGPUScene() : nullptr;
    if (!scene)
    {
        SetLastError("{} needs the running GPUScene.", kCall);
        return kFailed;
    }

    const uint32_t updateCount = std::min(count, static_cast<uint32_t>(batch->Slots.size()));
    const std::vector<Rendering::GPUInstance>& existing = scene->GetInstances();
    for (uint32_t i = 0; i < updateCount; ++i)
    {
        const uint32_t slot = batch->Slots[i];
        const float* c = rgb3 + static_cast<size_t>(i) * 3u;
        Rendering::GPUInstance inst = existing[slot];
        inst.custom0 = Rendering::Vector4(c[0], c[1], c[2], 1.0f);
        batch->Writes[i].InstanceIndex = slot;
        batch->Writes[i].Instance = inst;
    }

    scene->UpdateInstances(std::span<const Rendering::GPUScene::InstanceWrite>(batch->Writes.data(), updateCount),
                           RunInline);
    return kOk;
}

EMSCRIPTEN_KEEPALIVE int32_t ge_instance_batch_set_shadows(uint32_t batchId, uint32_t castShadow,
                                                             uint32_t receiveShadow)
{
    constexpr std::string_view kCall = "ge_instance_batch_set_shadows";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    InstanceBatch* batch = FindBatch(batchId, kCall);
    if (!batch)
        return kFailed;
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    Rendering::GPUScene* scene = renderServices ? renderServices->GetGPUScene() : nullptr;
    if (!renderServices || !scene)
    {
        SetLastError("{} needs the running GPUScene.", kCall);
        return kFailed;
    }

    const Engine::Renderer::Material* material =
        renderServices->Materials().Registry().Find(batch->MaterialGuid);
    if (!material)
        return kFailed;
    const bool prevCastShadows = batch->CastShadows;
    batch->CastShadows = castShadow != 0;
    batch->ReceiveShadows = receiveShadow != 0;
    batch->BaseFlags = batch->MaterialReady
                           ? ComputeBaseFlags(*renderServices, *material, batch->MaterialIndex, batch->WorldKey16,
                                              batch->CastShadows, batch->ReceiveShadows)
                           : ((batch->CastShadows ? Rendering::kInstanceFlagCastsShadows : 0u) |
                              (batch->ReceiveShadows ? Rendering::kInstanceFlagReceivesShadows : 0u) |
                              (batch->WorldKey16 << 16u));

    const std::vector<Rendering::GPUInstance>& existing = scene->GetInstances();
    const uint32_t count = static_cast<uint32_t>(batch->Slots.size());
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t slot = batch->Slots[i];
        Rendering::GPUInstance inst = existing[slot];
        inst.flags = batch->BaseFlags | (inst.flags & Rendering::kInstanceFlagMirrored);
        batch->Writes[i].InstanceIndex = slot;
        batch->Writes[i].Instance = inst;
    }
    scene->UpdateInstances(std::span<const Rendering::GPUScene::InstanceWrite>(batch->Writes.data(), count),
                           RunInline);
    if (prevCastShadows || batch->CastShadows)
        renderServices->NotifyShadowCasterContentChanged(
            batch->WorldId, {}, Engine::Renderer::ShadowCasterChangeScope::Unbounded);
    MarkSubmissionsDirty();
    return kOk;
}

EMSCRIPTEN_KEEPALIVE int32_t ge_instance_batch_destroy(uint32_t batchId)
{
    constexpr std::string_view kCall = "ge_instance_batch_destroy";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    auto it = g_Batches.find(batchId);
    if (it == g_Batches.end())
    {
        SetLastError("{}: {} is not a live instance batch handle.", kCall, batchId);
        return kFailed;
    }
    if (Engine::Renderer::RenderServices* renderServices = RunningRenderServices())
    {
        if (Rendering::GPUScene* scene = renderServices->GetGPUScene())
            scene->RemoveInstances(it->second.Slots);
        if (it->second.CastShadows)
            renderServices->NotifyShadowCasterContentChanged(
                it->second.WorldId, {}, Engine::Renderer::ShadowCasterChangeScope::Unbounded);
    }
    g_Batches.erase(it);
    MarkSubmissionsDirty();
    return kOk;
}

} // extern "C"
