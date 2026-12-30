#include "Engine/Rendering/Pipeline/Nodes/ClusterLODSoftwareRasterNode.h"

#include "Engine/Rendering/ClusterLOD/ClusterLODFeature.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShade.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <nlohmann/json.hpp>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool ClusterLODSoftwareRasterNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_HzbRef = Names::View::HZB;
    m_DepthOutRef = "ClusterLODDepth";
    m_NormalUvOutRef = "ClusterLODNormalUv";
    m_ErrorThresholdPx = 1.5f;
    m_SwMaxDiameterPx = kClusterLODSoftwareMaxDiameterPx;

    if (!nodeJson.empty())
    {
        try
        {
            const auto j = nlohmann::json::parse(nodeJson);
            if (!j.is_object())
            {
                if (outError)
                    *outError = "ClusterLODSoftwareRaster node JSON must be an object";
                return false;
            }
            if (j.contains("hzb") && j["hzb"].is_string())
                m_HzbRef = j["hzb"].get<std::string>();
            if (j.contains("depthOut") && j["depthOut"].is_string())
                m_DepthOutRef = j["depthOut"].get<std::string>();
            if (j.contains("normalUvOut") && j["normalUvOut"].is_string())
                m_NormalUvOutRef = j["normalUvOut"].get<std::string>();
            if (j.contains("viewOut") && j["viewOut"].is_string())
                m_ViewOutRef = j["viewOut"].get<std::string>();
            if (j.contains("instancesOut") && j["instancesOut"].is_string())
                m_InstancesOutRef = j["instancesOut"].get<std::string>();
            if (j.contains("clustersOut") && j["clustersOut"].is_string())
                m_ClustersOutRef = j["clustersOut"].get<std::string>();
            if (j.contains("candidatesOut") && j["candidatesOut"].is_string())
                m_CandidatesOutRef = j["candidatesOut"].get<std::string>();
            if (j.contains("verticesOut") && j["verticesOut"].is_string())
                m_VerticesOutRef = j["verticesOut"].get<std::string>();
            if (j.contains("indicesOut") && j["indicesOut"].is_string())
                m_IndicesOutRef = j["indicesOut"].get<std::string>();
            if (j.contains("compressedDescOut") && j["compressedDescOut"].is_string())
                m_CompressedDescOutRef = j["compressedDescOut"].get<std::string>();
            if (j.contains("compressedWordsOut") && j["compressedWordsOut"].is_string())
                m_CompressedWordsOutRef = j["compressedWordsOut"].get<std::string>();
            if (j.contains("materialsOut") && j["materialsOut"].is_string())
                m_MaterialsOutRef = j["materialsOut"].get<std::string>();
            if (j.contains("cullStateOut") && j["cullStateOut"].is_string())
                m_CullStateOutRef = j["cullStateOut"].get<std::string>();
            if (j.contains("dagStateOut") && j["dagStateOut"].is_string())
                m_DagStateOutRef = j["dagStateOut"].get<std::string>();
            if (j.contains("visibleOut") && j["visibleOut"].is_string())
                m_VisibleOutRef = j["visibleOut"].get<std::string>();
            if (j.contains("indirectArgsOut") && j["indirectArgsOut"].is_string())
                m_IndirectArgsOutRef = j["indirectArgsOut"].get<std::string>();
            if (j.contains("errorThresholdPx") && j["errorThresholdPx"].is_number())
                m_ErrorThresholdPx = std::max(j["errorThresholdPx"].get<float>(), 0.1f);
            if (j.contains("swMaxDiameterPx") && j["swMaxDiameterPx"].is_number())
                m_SwMaxDiameterPx = std::max(j["swMaxDiameterPx"].get<float>(), 1.0f);
        }
        catch (const std::exception& ex)
        {
            if (outError)
                *outError = std::string("ClusterLODSoftwareRaster node JSON parse failed: ") + ex.what();
            return false;
        }
    }
    return true;
}

bool ClusterLODSoftwareRasterNode::EnsureRasterizer(IDevice& device)
{
    if (m_Device != &device)
    {
        m_Device = &device;
        m_WorldPoolStates.Clear();
        m_Rasterizer.Shutdown();
        m_Attempted = false;
        m_Ready = false;
    }
    if (m_Attempted)
        return m_Ready;
    m_Attempted = true;
    m_Ready = m_Rasterizer.Initialize(device);
    return m_Ready;
}

void ClusterLODSoftwareRasterNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused)
        return;
    const auto* feat = ahead.Services.GetFeature<ClusterLODFeature>();
    const bool swRasterActive = feat && feat->IsGpuSoftwareRasterEnabled();
    const bool visPipeActive = Passes::GetClusterLodMode() != Passes::ClusterLodMode::Off;
    if (!swRasterActive && !visPipeActive)
        return;
    if (!EnsureRasterizer(*device))
        return;
    m_Rasterizer.RequestPipelinesAhead();
}

void ClusterLODSoftwareRasterNode::DeclareForView(ViewDeclare& d)
{
    auto& rs = d.Services;
    IDevice* device = rs.GetDevice();
    auto* feat = rs.GetFeature<ClusterLODFeature>();
    const bool swRasterActive = feat && feat->IsGpuSoftwareRasterEnabled();
    const bool visPipeActive = Passes::GetClusterLodMode() != Passes::ClusterLodMode::Off;
    if (!device || !feat || (!swRasterActive && !visPipeActive))
        return;

    feat->PollGpuPageRequestReadbacks();
    feat->PollGpuTelemetryReadbacks();

    const std::shared_ptr<const ClusterLODFeature::GpuSceneSnapshot> snap =
        feat->GetCachedGpuSceneSnapshot(d.View.worldId);
    const CameraData* camera = rs.Views().FindCameraData(d.View.cameraId);
    if (!snap || !snap->Valid() || !camera || d.RenderWidth == 0u || d.RenderHeight == 0u ||
        !EnsureRasterizer(*device))
        return;

    const uint32 width = d.RenderWidth;
    const uint32 height = d.RenderHeight;
    const bool hasCompressed =
        snap->Compressed.Descriptors.size() == snap->Clusters.size() && !snap->Compressed.WordStream.empty();

    auto makePersistentTex = [&](const char* suffix, TextureFormat fmt)
    {
        TextureDesc td{};
        td.width = width;
        td.height = height;
        td.depth = 1u;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32>(fmt);
        td.usage = static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        td.debugName = suffix;
        return d.Frame.ImportPersistentTexture(d.PassName(suffix).c_str(), td);
    };

    const RenderGraph::RGTexture outDepth =
        swRasterActive ? makePersistentTex("ClusterLODDepth", TextureFormat::R32_FLOAT) : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture outNormalUv =
        swRasterActive ? makePersistentTex("ClusterLODNormalUv", TextureFormat::R16G16B16A16_FLOAT)
                       : RenderGraph::RGTexture{};
    if (swRasterActive)
    {
        if (!outDepth.IsValid() || !outNormalUv.IsValid())
            return;
        d.Frame.MarkOutput(outDepth, RenderGraph::RGImageLayout::ShaderReadOnly);
        d.Frame.MarkOutput(outNormalUv, RenderGraph::RGImageLayout::ShaderReadOnly);
    }

    const RenderGraph::RGTexture hzbTex = d.ResolveTexture(m_HzbRef);
    const bool hasHzb = hzbTex.IsValid();

    const auto originSector = CameraRenderOriginSector(*camera);
    const double originX = static_cast<double>(originSector.X) * Mathematics::kWorldSectorSize;
    const double originY = static_cast<double>(originSector.Y) * Mathematics::kWorldSectorSize;
    const double originZ = static_cast<double>(originSector.Z) * Mathematics::kWorldSectorSize;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, camera->viewProjRel.Data(), sizeof(viewGpu.viewProj));
    ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(camera->viewProjRel, viewGpu.frustumPlanes);
    const auto eye = CameraEye(*camera);
    const Mathematics::Vector3 camForward{camera->view[0][2], camera->view[1][2], camera->view[2][2]};
    const ClusterLODCameraCutResult cut =
        AdvanceClusterLODCameraCut(m_ViewCutStates.GetOrInsert(static_cast<uint64>(d.View.id)), eye, camForward);
    const bool useHzb = hasHzb && !cut.DisablePhase1Hzb;
    viewGpu.cameraPosAndNear[0] = static_cast<float>(eye.X - originX);
    viewGpu.cameraPosAndNear[1] = static_cast<float>(eye.Y - originY);
    viewGpu.cameraPosAndNear[2] = static_cast<float>(eye.Z - originZ);
    viewGpu.cameraPosAndNear[3] = std::clamp(std::abs(camera->proj[3][2]), 0.01f, 1.0f);
    viewGpu.viewportAndError[0] = static_cast<float>(width);
    viewGpu.viewportAndError[1] = static_cast<float>(height);
    viewGpu.viewportAndError[2] = m_ErrorThresholdPx * cut.RenderErrorScale;
    viewGpu.viewportAndError[3] = std::max(std::abs(camera->proj[1][1]) * 0.5f * static_cast<float>(height), 1.0f);
    viewGpu.candidateAndHzb[0] = 0u;
    viewGpu.candidateAndHzb[1] = 0u;
    viewGpu.candidateAndHzb[2] = useHzb ? 1u : 0u;
    viewGpu.candidateAndHzb[3] = 1u;
    viewGpu.extraParams[0] = m_SwMaxDiameterPx;
    std::memcpy(&viewGpu.extraParams[1], &snap->MaxGroupsPerInstance, sizeof(uint32));
    const uint32 viewFlags = hasCompressed ? kClusterLODViewFlagCompressed : 0u;
    std::memcpy(&viewGpu.extraParams[2], &viewFlags, sizeof(uint32));
    viewGpu.extraParams[3] = m_ErrorThresholdPx;

    auto makeStorageBuf = [&](const char* suffix, uint64 bytes, bool indirect = false)
    {
        BufferDesc bd{};
        bd.size = std::max<uint64>(bytes, 16ull);
        bd.stride = sizeof(uint32);
        bd.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc |
                                       (indirect ? BufferUsage::Indirect : BufferUsage::None));
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = suffix;
        return d.Frame.CreateBuffer(d.PassName(suffix).c_str(), bd);
    };

    std::unique_ptr<WorldPoolState>& wsPtr = m_WorldPoolStates.GetOrInsert(d.View.worldId);
    const bool wsInserted = !wsPtr;
    if (wsInserted)
        wsPtr = std::make_unique<WorldPoolState>();
    WorldPoolState& ws = *wsPtr;
    if (wsInserted)
    {
        const std::string worldSuffix = "." + std::to_string(d.View.worldId);
        ws.StaticBufferNames = {
            "CLOD.Static.Nodes" + worldSuffix,
            "CLOD.Static.Clusters" + worldSuffix,
            "CLOD.Static.Vertices" + worldSuffix,
            "CLOD.Static.Indices" + worldSuffix,
            "CLOD.Static.CompDesc" + worldSuffix,
            "CLOD.Static.CompWords" + worldSuffix,
            "CLOD.Static.Materials" + worldSuffix,
            "CLOD.Static.VertexSkins" + worldSuffix,
            "CLOD.Static.MorphHeaders" + worldSuffix,
            "CLOD.Static.MorphDeltas" + worldSuffix,
            "CLOD.Deformed.Nodes" + worldSuffix,
            "CLOD.Deformed.Clusters" + worldSuffix,
            "CLOD.Deformed.Vertices" + worldSuffix,
        };
    }
    auto makePersistentStaticBuf = [&](size_t nameIdx, uint64 bytes, bool& outNeedsUpload, bool& outNeedsZero,
                                       uint64 contentKey)
    {
        const uint64 allocBytes = std::max<uint64>(bytes, 64ull);
        BufferDesc bd{};
        bd.size = allocBytes;
        bd.stride = sizeof(uint32);
        bd.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc);
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = ws.StaticBufferNames[nameIdx].c_str();
        bool needsZero = false;
        const auto buf = d.Frame.ImportPersistentBuffer(ws.StaticBufferNames[nameIdx].c_str(), bd, &needsZero);
        const uint64 curKey = d.Frame.PersistentBufferContentKey(buf);
        outNeedsZero = (curKey == 0u);
        outNeedsUpload = (curKey != contentKey);
        return buf;
    };

    const uint32 instCount = static_cast<uint32>(snap->Instances.size());
    const uint32 maxQueueCap = std::max<uint32>(instCount * std::max(snap->MaxGroupsPerInstance, 1u) * 2u, 4096u);
    const uint32 maxCandCap = std::max<uint32>(instCount * static_cast<uint32>(snap->Clusters.size()), 4096u);
    const uint32 visCap = std::min<uint32>(maxCandCap, 262144u);
    const uint32 pageSlots = std::max<uint32>(snap->PageCount, 1u);
    const uint32 visitedSlots = std::max<uint32>(instCount * std::max(snap->MaxGroupsPerInstance, 1u), 1u);
    const uint64 visPixelWords = static_cast<uint64>(width) * height * 2ull;

    BufferDesc uboDesc{};
    uboDesc.size = sizeof(ClusterLODCullViewGPU);
    uboDesc.usage = static_cast<uint32>(BufferUsage::Uniform | BufferUsage::TransferDst);
    uboDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    uboDesc.debugName = "CLOD.ViewUniform";
    const auto viewUniformBuf = d.Frame.CreateBuffer(d.PassName("CLOD.ViewUniform").c_str(), uboDesc);

    const uint64 instBytes = static_cast<uint64>(snap->Instances.size()) * sizeof(ClusterLODInstanceGPU);
    const uint64 nodeBytes = static_cast<uint64>(snap->Nodes.size()) * sizeof(ClusterLODNodeGPU);
    const uint64 clusterBytes = static_cast<uint64>(snap->Clusters.size()) * sizeof(ClusterLODClusterGPU);
    const uint64 vertBytes = static_cast<uint64>(snap->Vertices.size()) * sizeof(ClusterLODVertexGPU);
    const uint64 idxBytes = static_cast<uint64>(snap->Indices.size()) * sizeof(uint32);
    const bool hasVertexSkins = !snap->VertexSkins.empty();
    const bool hasMorphHeaders = !snap->MorphHeaders.empty();
    const bool hasMorphDeltas = !snap->MorphDeltas.empty();
    const uint64 skinVertBytes = hasVertexSkins
        ? static_cast<uint64>(snap->VertexSkins.size()) * sizeof(ClusterLODVertexSkinGPU) : 64ull;
    const uint64 morphHeaderBytes = hasMorphHeaders
        ? static_cast<uint64>(snap->MorphHeaders.size()) * sizeof(ClusterLODMorphHeaderGPU) : 64ull;
    const uint64 morphDeltaBytes = hasMorphDeltas
        ? static_cast<uint64>(snap->MorphDeltas.size()) * sizeof(ClusterLODMorphDeltaGPU) : 64ull;
    const uint64 compDescBytes = hasCompressed
        ? static_cast<uint64>(snap->Compressed.Descriptors.size()) * sizeof(CompressedMeshletDescriptor)
        : 64ull;
    const uint64 compWordsBytes = hasCompressed
        ? static_cast<uint64>(snap->Compressed.WordStream.size()) * sizeof(uint32)
        : 16ull;
    const uint32 matCount = std::max<uint32>(1u, static_cast<uint32>(snap->Materials.size()));
    const uint64 matBytes = static_cast<uint64>(matCount) * sizeof(ClusterLODVisMaterialGPU);
    const uint64 queueBytes = static_cast<uint64>(maxQueueCap) * sizeof(ClusterLODDagQueueItemGPU);
    const uint64 rootSeedBytes = static_cast<uint64>(instCount) * sizeof(ClusterLODDagQueueItemGPU);
    const uint64 candBytes = static_cast<uint64>(maxCandCap) * sizeof(ClusterLODVisibleClusterGPU);
    const uint64 visEntryBytes = static_cast<uint64>(visCap) * sizeof(ClusterLODVisibleClusterGPU);
    const uint64 hwDrawBytes = static_cast<uint64>(visCap) * sizeof(ClusterLODDrawIndexedIndirectGPU);
    const uint64 pageBytes = static_cast<uint64>(pageSlots) * sizeof(uint32);
    const uint64 visitedBytes = static_cast<uint64>(visitedSlots) * sizeof(uint32);
    const uint64 visBufBytes = std::max<uint64>(visPixelWords * sizeof(uint32), 16ull);

    const uint64 geomKey = snap->GeometryContentKey != 0u ? snap->GeometryContentKey : 1u;
    const uint64 matKey = snap->MaterialContentKey != 0u ? snap->MaterialContentKey : 1u;

    bool uploadNodes = false, uploadClusters = false, uploadVerts = false, uploadIdx = false;
    bool uploadCompDesc = false, uploadCompWords = false, uploadMats = false;
    bool uploadSkins = false, uploadMorphHeaders = false, uploadMorphDeltas = false;
    bool zeroNodes = false, zeroClusters = false, zeroVerts = false, zeroIdx = false;
    bool zeroCompDesc = false, zeroCompWords = false, zeroMats = false;
    bool zeroSkins = false, zeroMorphHeaders = false, zeroMorphDeltas = false;
    const auto nodesBuf = makePersistentStaticBuf(0u, nodeBytes, uploadNodes, zeroNodes, geomKey);
    const auto clustersBuf = makePersistentStaticBuf(1u, clusterBytes, uploadClusters, zeroClusters, geomKey);
    const auto verticesBuf = makePersistentStaticBuf(2u, vertBytes, uploadVerts, zeroVerts, geomKey);
    const auto indicesBuf = makePersistentStaticBuf(3u, idxBytes, uploadIdx, zeroIdx, geomKey);
    const auto compDescBuf = makePersistentStaticBuf(4u, compDescBytes, uploadCompDesc, zeroCompDesc, geomKey);
    const auto compWordsBuf = makePersistentStaticBuf(5u, compWordsBytes, uploadCompWords, zeroCompWords, geomKey);
    const auto materialsBuf = makePersistentStaticBuf(6u, matBytes, uploadMats, zeroMats, matKey);
    const auto staticSkinsBuf = makePersistentStaticBuf(7u, skinVertBytes, uploadSkins, zeroSkins, geomKey);
    const auto staticMorphHeadersBuf = makePersistentStaticBuf(8u, morphHeaderBytes, uploadMorphHeaders, zeroMorphHeaders, geomKey);
    const auto staticMorphDeltasBuf = makePersistentStaticBuf(9u, morphDeltaBytes, uploadMorphDeltas, zeroMorphDeltas, geomKey);

    const std::array<uint64, 9> curGeomSizes = {
        std::max<uint64>(nodeBytes, 64ull),
        std::max<uint64>(clusterBytes, 64ull),
        std::max<uint64>(vertBytes, 64ull),
        std::max<uint64>(idxBytes, 64ull),
        std::max<uint64>(compDescBytes, 64ull),
        std::max<uint64>(compWordsBytes, 64ull),
        std::max<uint64>(skinVertBytes, 64ull),
        std::max<uint64>(morphHeaderBytes, 64ull),
        std::max<uint64>(morphDeltaBytes, 64ull),
    };
    const bool anyGeomZero = zeroNodes || zeroClusters || zeroVerts || zeroIdx ||
        (hasCompressed && (zeroCompDesc || zeroCompWords)) ||
        (hasVertexSkins && zeroSkins) || (hasMorphHeaders && zeroMorphHeaders) || (hasMorphDeltas && zeroMorphDeltas);
    const bool anyGeomUpload = uploadNodes || uploadClusters || uploadVerts || uploadIdx ||
        (hasCompressed && (uploadCompDesc || uploadCompWords)) ||
        (hasVertexSkins && uploadSkins) || (hasMorphHeaders && uploadMorphHeaders) || (hasMorphDeltas && uploadMorphDeltas);
    const bool canIncrementalPatch =
        anyGeomUpload && !anyGeomZero &&
        snap->PoolEpoch != 0u &&
        ws.LastAppliedPoolEpoch == snap->PoolEpoch &&
        snap->PoolRevision > ws.LastAppliedPoolRevision &&
        ws.LastAppliedGeomKey != 0u &&
        d.Frame.PersistentBufferContentKey(nodesBuf) == ws.LastAppliedGeomKey &&
        ws.AllocatedBytes == curGeomSizes &&
        !snap->DirtyPatches.empty();

    const auto instancesBuf = makeStorageBuf("CLOD.Instances", instBytes);
    const auto queueABuf = makeStorageBuf("CLOD.QueueA", queueBytes);
    const auto queueBBuf = makeStorageBuf("CLOD.QueueB", queueBytes);
    const auto candBuf = makeStorageBuf("CLOD.Candidates", candBytes);
    const auto visEntriesBuf = makeStorageBuf("CLOD.Visible", visEntryBytes);
    const auto retryBuf = makeStorageBuf("CLOD.Retry", visEntryBytes);
    const auto pageReqBuf = makeStorageBuf("CLOD.PageRequests", pageBytes);
    const auto visitedBuf = makeStorageBuf("CLOD.VisitedNodes", visitedBytes);
    const auto visBufferBuf = makeStorageBuf("CLOD.VisBuffer", visBufBytes);
    const auto dagStateBuf = makeStorageBuf("CLOD.DagState", sizeof(ClusterLODDagStateGPU));
    const auto cullStateBuf = makeStorageBuf("CLOD.CullState", sizeof(ClusterLODCullStateGPU));
    const auto indirectBuf = makeStorageBuf("CLOD.IndirectArgs", sizeof(ClusterLODIndirectArgsGPU), true);
    const auto hwDrawsBuf = makeStorageBuf("CLOD.HwDraws", hwDrawBytes, true);

    if (canIncrementalPatch || uploadMats)
    {
        struct PreparedPatch
        {
            RenderGraph::RGBuffer DstBuf;
            RenderGraph::RGUploadRing::Alloc Upload;
            uint64 DstByteOffset = 0u;
            uint64 ByteSize = 0u;
        };
        std::vector<PreparedPatch> patches;
        if (canIncrementalPatch)
        {
            patches.reserve(snap->DirtyPatches.size());
            bool allAllocOk = true;
            for (const auto& patch : snap->DirtyPatches)
            {
                if (patch.ByteSize == 0u || patch.Revision <= ws.LastAppliedPoolRevision)
                    continue;
                const void* srcBase = nullptr;
                uint64 srcLimit = 0u;
                RenderGraph::RGBuffer dstBuf;
                switch (patch.Kind)
                {
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::Nodes:
                    srcBase = snap->Nodes.data(); srcLimit = nodeBytes; dstBuf = nodesBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::Clusters:
                    srcBase = snap->Clusters.data(); srcLimit = clusterBytes; dstBuf = clustersBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::Vertices:
                    srcBase = snap->Vertices.data(); srcLimit = vertBytes; dstBuf = verticesBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::Indices:
                    srcBase = snap->Indices.data(); srcLimit = idxBytes; dstBuf = indicesBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::CompressedDesc:
                    if (!hasCompressed) continue;
                    srcBase = snap->Compressed.Descriptors.data(); srcLimit = compDescBytes; dstBuf = compDescBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::CompressedWords:
                    if (!hasCompressed) continue;
                    srcBase = snap->Compressed.WordStream.data(); srcLimit = compWordsBytes; dstBuf = compWordsBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::VertexSkins:
                    if (!hasVertexSkins) continue;
                    srcBase = snap->VertexSkins.data(); srcLimit = skinVertBytes; dstBuf = staticSkinsBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::MorphHeaders:
                    if (!hasMorphHeaders) continue;
                    srcBase = snap->MorphHeaders.data(); srcLimit = morphHeaderBytes; dstBuf = staticMorphHeadersBuf; break;
                case ClusterLODFeature::GpuSceneSnapshot::PoolBufferKind::MorphDeltas:
                    if (!hasMorphDeltas) continue;
                    srcBase = snap->MorphDeltas.data(); srcLimit = morphDeltaBytes; dstBuf = staticMorphDeltasBuf; break;
                }
                if (!srcBase || patch.SrcByteOffset + patch.ByteSize > srcLimit ||
                    patch.DstByteOffset + patch.ByteSize > srcLimit)
                {
                    allAllocOk = false;
                    break;
                }
                const auto up = d.Frame.AllocUpload(patch.ByteSize, 16u);
                if (!up.Ptr)
                {
                    allAllocOk = false;
                    break;
                }
                std::memcpy(up.Ptr, static_cast<const uint8*>(srcBase) + patch.SrcByteOffset, patch.ByteSize);
                patches.push_back(PreparedPatch{dstBuf, up, patch.DstByteOffset, patch.ByteSize});
            }
            if (!allAllocOk)
                patches.clear();
        }
        if (canIncrementalPatch && !patches.empty())
        {
            const auto matUp = uploadMats ? d.Frame.AllocUpload(matBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
            if (matUp.Ptr)
            {
                if (!snap->Materials.empty())
                    std::memcpy(matUp.Ptr, snap->Materials.data(),
                                snap->Materials.size() * sizeof(ClusterLODVisMaterialGPU));
                else
                {
                    ClusterLODVisMaterialGPU defaultMat{};
                    defaultMat.BaseColorAndAlpha = Mathematics::Vector4{0.78f, 0.78f, 0.80f, 1.0f};
                    defaultMat.EmissiveAndRoughness = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.55f};
                    defaultMat.MetallicAoAndFlags = Mathematics::Vector4{0.0f, 1.0f, 0.5f, 0.0f};
                    std::memcpy(matUp.Ptr, &defaultMat, sizeof(defaultMat));
                }
            }
            d.Frame.AddPass(
                d.PassName("CLOD.StaticPatch").c_str(), PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.Write(nodesBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(nodesBuf);
                    p.Write(clustersBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(clustersBuf);
                    p.Write(verticesBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(verticesBuf);
                    p.Write(indicesBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(indicesBuf);
                    if (hasCompressed)
                    {
                        p.Write(compDescBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(compDescBuf);
                        p.Write(compWordsBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(compWordsBuf);
                    }
                    if (hasVertexSkins)
                    {
                        p.Write(staticSkinsBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(staticSkinsBuf);
                    }
                    if (hasMorphHeaders)
                    {
                        p.Write(staticMorphHeadersBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(staticMorphHeadersBuf);
                    }
                    if (hasMorphDeltas)
                    {
                        p.Write(staticMorphDeltasBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(staticMorphDeltasBuf);
                    }
                    if (matUp.Ptr)
                    {
                        p.Write(materialsBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(materialsBuf);
                    }
                },
                [feat, geomKey, matKey, hasCompressed, hasVertexSkins, hasMorphHeaders, hasMorphDeltas,
                 nodesBuf, clustersBuf, verticesBuf, indicesBuf, compDescBuf, compWordsBuf,
                 staticSkinsBuf, staticMorphHeadersBuf, staticMorphDeltasBuf, materialsBuf, matUp, matBytes, patches](RenderGraph::RGContext& ctx)
                {
                    CommandList* cl = ctx.Cmd;
                    if (!cl)
                        return;
                    for (const auto& pp : patches)
                        cl->CopyBuffer(pp.Upload.Buffer, ctx.GetBuffer(pp.DstBuf), pp.ByteSize,
                                       pp.Upload.Offset, pp.DstByteOffset);
                    ctx.CommitContentKey(nodesBuf, geomKey);
                    ctx.CommitContentKey(clustersBuf, geomKey);
                    ctx.CommitContentKey(verticesBuf, geomKey);
                    ctx.CommitContentKey(indicesBuf, geomKey);
                    if (hasCompressed)
                    {
                        ctx.CommitContentKey(compDescBuf, geomKey);
                        ctx.CommitContentKey(compWordsBuf, geomKey);
                    }
                    if (hasVertexSkins)
                        ctx.CommitContentKey(staticSkinsBuf, geomKey);
                    if (hasMorphHeaders)
                        ctx.CommitContentKey(staticMorphHeadersBuf, geomKey);
                    if (hasMorphDeltas)
                        ctx.CommitContentKey(staticMorphDeltasBuf, geomKey);
                    if (matUp.Ptr)
                    {
                        cl->CopyBuffer(matUp.Buffer, ctx.GetBuffer(materialsBuf), matBytes, matUp.Offset, 0u);
                        ctx.CommitContentKey(materialsBuf, matKey);
                    }
                    if (feat)
                        feat->RecordGpuPagePatch();
                });
            ws.LastAppliedPoolEpoch = snap->PoolEpoch;
            ws.LastAppliedPoolRevision = snap->PoolRevision;
            ws.LastAppliedGeomKey = geomKey;
            ws.AllocatedBytes = curGeomSizes;
        }
        else if (!canIncrementalPatch && uploadMats && !anyGeomUpload)
        {
            const auto matUp = d.Frame.AllocUpload(matBytes, 16u);
            if (matUp.Ptr)
            {
                if (!snap->Materials.empty())
                    std::memcpy(matUp.Ptr, snap->Materials.data(),
                                snap->Materials.size() * sizeof(ClusterLODVisMaterialGPU));
                else
                {
                    ClusterLODVisMaterialGPU defaultMat{};
                    defaultMat.BaseColorAndAlpha = Mathematics::Vector4{0.78f, 0.78f, 0.80f, 1.0f};
                    defaultMat.EmissiveAndRoughness = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.55f};
                    defaultMat.MetallicAoAndFlags = Mathematics::Vector4{0.0f, 1.0f, 0.5f, 0.0f};
                    std::memcpy(matUp.Ptr, &defaultMat, sizeof(defaultMat));
                }
                d.Frame.AddPass(
                    d.PassName("CLOD.MaterialUpload").c_str(), PassPhase::kEarlySetup,
                    [&](RenderGraph::RGPassBuilder& p)
                    {
                        p.Write(materialsBuf, RenderGraph::RGBufferWrite::CopyDst);
                        p.CommitsContentKey(materialsBuf);
                    },
                    [matKey, materialsBuf, matUp, matBytes](RenderGraph::RGContext& ctx)
                    {
                        if (!ctx.Cmd)
                            return;
                        ctx.Cmd->CopyBuffer(matUp.Buffer, ctx.GetBuffer(materialsBuf), matBytes, matUp.Offset, 0u);
                        ctx.CommitContentKey(materialsBuf, matKey);
                    });
            }
        }
    }

    const bool needFullGeomUpload = anyGeomUpload && !(
        canIncrementalPatch && ws.LastAppliedPoolEpoch == snap->PoolEpoch && ws.LastAppliedGeomKey == geomKey);

    const auto viewUp = d.Frame.AllocUpload(sizeof(ClusterLODCullViewGPU), 16u);
    const auto instUp = d.Frame.AllocUpload(instBytes, 16u);
    const auto rootUp = d.Frame.AllocUpload(rootSeedBytes, 16u);
    const auto dagStateUp = d.Frame.AllocUpload(sizeof(ClusterLODDagStateGPU), 16u);
    const auto cullStateUp = d.Frame.AllocUpload(sizeof(ClusterLODCullStateGPU), 16u);
    const auto indInitUp = d.Frame.AllocUpload(sizeof(ClusterLODIndirectArgsGPU), 16u);
    if (!viewUp.Ptr || !instUp.Ptr || !rootUp.Ptr || !dagStateUp.Ptr || !cullStateUp.Ptr || !indInitUp.Ptr)
        return;

    std::memcpy(viewUp.Ptr, &viewGpu, sizeof(ClusterLODCullViewGPU));
    {
        auto* outInst = static_cast<ClusterLODInstanceGPU*>(instUp.Ptr);
        auto* outRoots = static_cast<ClusterLODDagQueueItemGPU*>(rootUp.Ptr);
        for (uint32 i = 0u; i < instCount; ++i)
        {
            ClusterLODInstanceGPU rebased = snap->Instances[i];
            if (i < snap->InstanceWorldPositions.size())
            {
                const auto& wp = snap->InstanceWorldPositions[i];
                rebased.modelMatrix[12] = static_cast<float>(wp.X - originX);
                rebased.modelMatrix[13] = static_cast<float>(wp.Y - originY);
                rebased.modelMatrix[14] = static_cast<float>(wp.Z - originZ);
            }
            outInst[i] = rebased;

            uint32 rootIdx = 0u;
            std::memcpy(&rootIdx, &rebased.boundsScaleFlags[2], sizeof(uint32));
            const uint32 matIdx = (i < snap->InstanceMaterialIndices.size()) ? snap->InstanceMaterialIndices[i] : 0u;
            outRoots[i] = ClusterLODDagQueueItemGPU{i, rootIdx, 0u, matIdx};
        }
    }

    ClusterLODDagStateGPU initDag{};
    initDag.inCount = instCount;
    initDag.maxQueueCapacity = maxQueueCap;
    initDag.maxCandidateCapacity = maxCandCap;
    initDag.maxRetryCapacity = visCap;
    std::memcpy(dagStateUp.Ptr, &initDag, sizeof(initDag));

    ClusterLODCullStateGPU initCull{};
    initCull.visibleCapacity = visCap;
    std::memcpy(cullStateUp.Ptr, &initCull, sizeof(initCull));

    ClusterLODIndirectArgsGPU initInd{};
    std::memcpy(indInitUp.Ptr, &initInd, sizeof(initInd));

    if (needFullGeomUpload)
    {
        const auto nodeUp = uploadNodes ? d.Frame.AllocUpload(nodeBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto clusterUp = uploadClusters ? d.Frame.AllocUpload(clusterBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto vertUp = uploadVerts ? d.Frame.AllocUpload(vertBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto idxUp = uploadIdx ? d.Frame.AllocUpload(idxBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto compDescUp = (hasCompressed && uploadCompDesc)
            ? d.Frame.AllocUpload(compDescBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto compWordsUp = (hasCompressed && uploadCompWords)
            ? d.Frame.AllocUpload(compWordsBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto skinsUp = (hasVertexSkins && uploadSkins)
            ? d.Frame.AllocUpload(skinVertBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto morphHeadersUp = (hasMorphHeaders && uploadMorphHeaders)
            ? d.Frame.AllocUpload(morphHeaderBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto morphDeltasUp = (hasMorphDeltas && uploadMorphDeltas)
            ? d.Frame.AllocUpload(morphDeltaBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};
        const auto matUp = uploadMats ? d.Frame.AllocUpload(matBytes, 16u) : RenderGraph::RGUploadRing::Alloc{};

        if (nodeUp.Ptr) std::memcpy(nodeUp.Ptr, snap->Nodes.data(), nodeBytes);
        if (clusterUp.Ptr) std::memcpy(clusterUp.Ptr, snap->Clusters.data(), clusterBytes);
        if (vertUp.Ptr) std::memcpy(vertUp.Ptr, snap->Vertices.data(), vertBytes);
        if (idxUp.Ptr) std::memcpy(idxUp.Ptr, snap->Indices.data(), idxBytes);
        if (compDescUp.Ptr) std::memcpy(compDescUp.Ptr, snap->Compressed.Descriptors.data(), compDescBytes);
        if (compWordsUp.Ptr) std::memcpy(compWordsUp.Ptr, snap->Compressed.WordStream.data(), compWordsBytes);
        if (skinsUp.Ptr) std::memcpy(skinsUp.Ptr, snap->VertexSkins.data(), skinVertBytes);
        if (morphHeadersUp.Ptr) std::memcpy(morphHeadersUp.Ptr, snap->MorphHeaders.data(), morphHeaderBytes);
        if (morphDeltasUp.Ptr) std::memcpy(morphDeltasUp.Ptr, snap->MorphDeltas.data(), morphDeltaBytes);
        if (matUp.Ptr)
        {
            if (!snap->Materials.empty())
            {
                std::memcpy(matUp.Ptr, snap->Materials.data(),
                            snap->Materials.size() * sizeof(ClusterLODVisMaterialGPU));
            }
            else
            {
                ClusterLODVisMaterialGPU defaultMat{};
                defaultMat.BaseColorAndAlpha = Mathematics::Vector4{0.78f, 0.78f, 0.80f, 1.0f};
                defaultMat.EmissiveAndRoughness = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.55f};
                defaultMat.MetallicAoAndFlags = Mathematics::Vector4{0.0f, 1.0f, 0.5f, 0.0f};
                std::memcpy(matUp.Ptr, &defaultMat, sizeof(defaultMat));
            }
        }

        d.Frame.AddPass(
            d.PassName("CLOD.StaticUpload").c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                if (nodeUp.Ptr) { p.Write(nodesBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(nodesBuf); }
                if (clusterUp.Ptr) { p.Write(clustersBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(clustersBuf); }
                if (vertUp.Ptr) { p.Write(verticesBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(verticesBuf); }
                if (idxUp.Ptr) { p.Write(indicesBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(indicesBuf); }
                if (compDescUp.Ptr) { p.Write(compDescBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(compDescBuf); }
                if (compWordsUp.Ptr) { p.Write(compWordsBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(compWordsBuf); }
                if (skinsUp.Ptr) { p.Write(staticSkinsBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(staticSkinsBuf); }
                if (morphHeadersUp.Ptr) { p.Write(staticMorphHeadersBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(staticMorphHeadersBuf); }
                if (morphDeltasUp.Ptr) { p.Write(staticMorphDeltasBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(staticMorphDeltasBuf); }
                if (matUp.Ptr) { p.Write(materialsBuf, RenderGraph::RGBufferWrite::CopyDst); p.CommitsContentKey(materialsBuf); }
            },
            [feat, anyGeomUpload, geomKey, matKey, nodesBuf, clustersBuf, verticesBuf, indicesBuf, compDescBuf,
             compWordsBuf, staticSkinsBuf, staticMorphHeadersBuf, staticMorphDeltasBuf, materialsBuf,
             nodeUp, clusterUp, vertUp, idxUp, compDescUp, compWordsUp, skinsUp, morphHeadersUp, morphDeltasUp, matUp,
             nodeBytes, clusterBytes, vertBytes, idxBytes, compDescBytes, compWordsBytes,
             skinVertBytes, morphHeaderBytes, morphDeltaBytes, matBytes](
                RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                if (!cl)
                    return;
                if (nodeUp.Ptr) { cl->CopyBuffer(nodeUp.Buffer, ctx.GetBuffer(nodesBuf), nodeBytes, nodeUp.Offset, 0u); ctx.CommitContentKey(nodesBuf, geomKey); }
                if (clusterUp.Ptr) { cl->CopyBuffer(clusterUp.Buffer, ctx.GetBuffer(clustersBuf), clusterBytes, clusterUp.Offset, 0u); ctx.CommitContentKey(clustersBuf, geomKey); }
                if (vertUp.Ptr) { cl->CopyBuffer(vertUp.Buffer, ctx.GetBuffer(verticesBuf), vertBytes, vertUp.Offset, 0u); ctx.CommitContentKey(verticesBuf, geomKey); }
                if (idxUp.Ptr) { cl->CopyBuffer(idxUp.Buffer, ctx.GetBuffer(indicesBuf), idxBytes, idxUp.Offset, 0u); ctx.CommitContentKey(indicesBuf, geomKey); }
                if (compDescUp.Ptr) { cl->CopyBuffer(compDescUp.Buffer, ctx.GetBuffer(compDescBuf), compDescBytes, compDescUp.Offset, 0u); ctx.CommitContentKey(compDescBuf, geomKey); }
                if (compWordsUp.Ptr) { cl->CopyBuffer(compWordsUp.Buffer, ctx.GetBuffer(compWordsBuf), compWordsBytes, compWordsUp.Offset, 0u); ctx.CommitContentKey(compWordsBuf, geomKey); }
                if (skinsUp.Ptr) { cl->CopyBuffer(skinsUp.Buffer, ctx.GetBuffer(staticSkinsBuf), skinVertBytes, skinsUp.Offset, 0u); ctx.CommitContentKey(staticSkinsBuf, geomKey); }
                if (morphHeadersUp.Ptr) { cl->CopyBuffer(morphHeadersUp.Buffer, ctx.GetBuffer(staticMorphHeadersBuf), morphHeaderBytes, morphHeadersUp.Offset, 0u); ctx.CommitContentKey(staticMorphHeadersBuf, geomKey); }
                if (morphDeltasUp.Ptr) { cl->CopyBuffer(morphDeltasUp.Buffer, ctx.GetBuffer(staticMorphDeltasBuf), morphDeltaBytes, morphDeltasUp.Offset, 0u); ctx.CommitContentKey(staticMorphDeltasBuf, geomKey); }
                if (matUp.Ptr) { cl->CopyBuffer(matUp.Buffer, ctx.GetBuffer(materialsBuf), matBytes, matUp.Offset, 0u); ctx.CommitContentKey(materialsBuf, matKey); }
                if (anyGeomUpload && feat)
                    feat->RecordGpuGeometryUpload();
            });
        ws.LastAppliedPoolEpoch = snap->PoolEpoch;
        ws.LastAppliedPoolRevision = snap->PoolRevision;
        ws.LastAppliedGeomKey = geomKey;
        ws.AllocatedBytes = curGeomSizes;
    }

    d.Frame.AddPass(
        d.PassName("CLOD.Init").c_str(), PassPhase::kEarlySetup,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Write(viewUniformBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(instancesBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(queueABuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(dagStateBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(cullStateBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(indirectBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(pageReqBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(visitedBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(visBufferBuf, RenderGraph::RGBufferWrite::CopyDst);
        },
        [=](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            if (!cl)
                return;
            cl->CopyBuffer(viewUp.Buffer, ctx.GetBuffer(viewUniformBuf), sizeof(ClusterLODCullViewGPU),
                           viewUp.Offset, 0u);
            cl->CopyBuffer(instUp.Buffer, ctx.GetBuffer(instancesBuf), instBytes, instUp.Offset, 0u);
            cl->CopyBuffer(rootUp.Buffer, ctx.GetBuffer(queueABuf), rootSeedBytes, rootUp.Offset, 0u);
            cl->CopyBuffer(dagStateUp.Buffer, ctx.GetBuffer(dagStateBuf), sizeof(ClusterLODDagStateGPU),
                           dagStateUp.Offset, 0u);
            cl->CopyBuffer(cullStateUp.Buffer, ctx.GetBuffer(cullStateBuf), sizeof(ClusterLODCullStateGPU),
                           cullStateUp.Offset, 0u);
            cl->CopyBuffer(indInitUp.Buffer, ctx.GetBuffer(indirectBuf), sizeof(ClusterLODIndirectArgsGPU),
                           indInitUp.Offset, 0u);
            cl->FillBuffer(ctx.GetBuffer(pageReqBuf), 0u, pageBytes, 0u);
            cl->FillBuffer(ctx.GetBuffer(visitedBuf), 0u, visitedBytes, 0u);
            cl->FillBuffer(ctx.GetBuffer(visBufferBuf), 0u, visBufBytes, 0u);
        });

    const SamplerHandle pointClamp = rs.Textures().GetSampler(SamplerPreset::PointClamp);
    const TextureHandle fallbackBlack = rs.Textures().GetDefaultBlackTexture();
    const uint32 maxLevels = std::min<uint32>(snap->MaxDepth + 1u, 12u);

    RenderGraph::RGBuffer effectiveNodesBuf = nodesBuf;
    RenderGraph::RGBuffer effectiveVerticesBuf = verticesBuf;
    RenderGraph::RGBuffer effectiveClustersBuf = clustersBuf;
    uint64 effectiveNodeBytes = nodeBytes;
    uint64 effectiveVertBytes = vertBytes;
    uint64 effectiveClusterBytes = clusterBytes;

    const bool hasDeformDispatches = !snap->SkinnedDispatches.empty();
    if (hasDeformDispatches)
    {
        const uint32 deformedNodesCount = std::max<uint32>(snap->DeformedNodeCount, static_cast<uint32>(snap->Nodes.size()));
        const uint32 deformedClustersCount = std::max<uint32>(snap->DeformedClusterCount, static_cast<uint32>(snap->Clusters.size()));
        const uint32 deformedVertsCount = std::max<uint32>(snap->DeformedVertexCount, static_cast<uint32>(snap->Vertices.size()));
        const uint64 deformedNodeBytes = static_cast<uint64>(deformedNodesCount) * sizeof(ClusterLODNodeGPU);
        const uint64 deformedClusterBytes = static_cast<uint64>(deformedClustersCount) * sizeof(ClusterLODClusterGPU);
        const uint64 deformedVertBytes = static_cast<uint64>(deformedVertsCount) * sizeof(ClusterLODVertexGPU);
        const uint64 skinDispatchBytes =
            static_cast<uint64>(snap->SkinnedDispatches.size()) * sizeof(ClusterLODSkinDispatchGPU);
        const uint64 morphWeightBytes = std::max<uint64>(
            static_cast<uint64>(snap->MorphWeights.size()) * sizeof(float), 16ull);

        const std::array<uint64, 3> curDeformedSizes = {
            std::max<uint64>(deformedNodeBytes, 64ull),
            std::max<uint64>(deformedClusterBytes, 64ull),
            std::max<uint64>(deformedVertBytes, 64ull),
        };
        auto makeDeformedPoolBuf = [&](size_t nameIdx, uint64 bytes)
        {
            BufferDesc bd{};
            bd.size = std::max<uint64>(bytes, 64ull);
            bd.stride = sizeof(uint32);
            bd.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc);
            bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
            bd.debugName = ws.StaticBufferNames[nameIdx].c_str();
            bool needsZero = false;
            return d.Frame.ImportPersistentBuffer(ws.StaticBufferNames[nameIdx].c_str(), bd, &needsZero);
        };

        const auto deformedNodesBuf = makeDeformedPoolBuf(10u, deformedNodeBytes);
        const auto deformedClusterBuf = makeDeformedPoolBuf(11u, deformedClusterBytes);
        const auto deformedVertBuf = makeDeformedPoolBuf(12u, deformedVertBytes);
        const bool needSyncStaticPrefix =
            ws.DeformedStaticSyncedKey != geomKey || ws.DeformedAllocatedBytes != curDeformedSizes;

        const auto skinDispatchUp = d.Frame.AllocUpload(skinDispatchBytes, 16u);
        const auto morphWeightUp = d.Frame.AllocUpload(morphWeightBytes, 16u);
        if (skinDispatchUp.Ptr && morphWeightUp.Ptr)
        {
            std::memcpy(skinDispatchUp.Ptr, snap->SkinnedDispatches.data(), skinDispatchBytes);
            if (!snap->MorphWeights.empty())
                std::memcpy(morphWeightUp.Ptr, snap->MorphWeights.data(),
                            snap->MorphWeights.size() * sizeof(float));
            else
                std::memset(morphWeightUp.Ptr, 0, morphWeightBytes);

            const auto skinDispatchBuf = makeStorageBuf("CLOD.SkinDispatches", skinDispatchBytes);
            const auto morphWeightBuf = makeStorageBuf("CLOD.MorphWeights", morphWeightBytes);

            RenderGraph::RGBuffer paletteBuf;
            uint64 paletteBytes = 48ull;
            bool needIdentityPalette = false;
            RenderGraph::RGUploadRing::Alloc identityUp{};
            if (rs.FrameRG().For.Frame == &d.Frame && rs.FrameRG().SkinPaletteAtlas.IsValid())
            {
                paletteBuf = rs.FrameRG().SkinPaletteAtlas;
                paletteBytes = std::max<uint64>(rs.GetSkinPaletteAtlas().GetBufferBytes(), 48ull);
            }
            else if (const BufferHandle extPal = rs.GetSkinPaletteAtlas().GetBuffer(); extPal.IsValid())
            {
                paletteBuf = d.Frame.ImportExternalBuffer("CLOD.SkinPaletteAtlas", extPal);
                paletteBytes = std::max<uint64>(rs.GetSkinPaletteAtlas().GetBufferBytes(), 48ull);
            }
            if (!paletteBuf.IsValid())
            {
                paletteBuf = makeStorageBuf("CLOD.IdentityPalette", 48ull);
                identityUp = d.Frame.AllocUpload(48ull, 16u);
                if (identityUp.Ptr)
                {
                    const float identity3x4[12] = {
                        1.0f, 0.0f, 0.0f, 0.0f,
                        0.0f, 1.0f, 0.0f, 0.0f,
                        0.0f, 0.0f, 1.0f, 0.0f,
                    };
                    std::memcpy(identityUp.Ptr, identity3x4, sizeof(identity3x4));
                    needIdentityPalette = true;
                }
            }

            d.Frame.AddPass(
                d.PassName("CLOD.SkinPrep").c_str(), PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    if (needSyncStaticPrefix)
                    {
                        p.Read(nodesBuf, RenderGraph::RGBufferRead::CopySrc);
                        p.Read(verticesBuf, RenderGraph::RGBufferRead::CopySrc);
                        p.Read(clustersBuf, RenderGraph::RGBufferRead::CopySrc);
                        p.Write(deformedNodesBuf, RenderGraph::RGBufferWrite::CopyDst);
                        p.Write(deformedVertBuf, RenderGraph::RGBufferWrite::CopyDst);
                        p.Write(deformedClusterBuf, RenderGraph::RGBufferWrite::CopyDst);
                    }
                    p.Write(skinDispatchBuf, RenderGraph::RGBufferWrite::CopyDst);
                    p.Write(morphWeightBuf, RenderGraph::RGBufferWrite::CopyDst);
                    if (needIdentityPalette)
                        p.Write(paletteBuf, RenderGraph::RGBufferWrite::CopyDst);
                },
                [needSyncStaticPrefix, nodesBuf, verticesBuf, clustersBuf,
                 deformedNodesBuf, deformedVertBuf, deformedClusterBuf,
                 skinDispatchBuf, morphWeightBuf, paletteBuf,
                 skinDispatchUp, morphWeightUp, identityUp,
                 nodeBytes, vertBytes, clusterBytes, skinDispatchBytes, morphWeightBytes,
                 needIdentityPalette](RenderGraph::RGContext& ctx)
                {
                    CommandList* cl = ctx.Cmd;
                    if (!cl)
                        return;
                    if (needSyncStaticPrefix)
                    {
                        cl->CopyBuffer(ctx.GetBuffer(nodesBuf), ctx.GetBuffer(deformedNodesBuf), nodeBytes, 0u, 0u);
                        cl->CopyBuffer(ctx.GetBuffer(verticesBuf), ctx.GetBuffer(deformedVertBuf), vertBytes, 0u, 0u);
                        cl->CopyBuffer(ctx.GetBuffer(clustersBuf), ctx.GetBuffer(deformedClusterBuf), clusterBytes, 0u, 0u);
                    }
                    cl->CopyBuffer(skinDispatchUp.Buffer, ctx.GetBuffer(skinDispatchBuf), skinDispatchBytes,
                                   skinDispatchUp.Offset, 0u);
                    cl->CopyBuffer(morphWeightUp.Buffer, ctx.GetBuffer(morphWeightBuf), morphWeightBytes,
                                   morphWeightUp.Offset, 0u);
                    if (needIdentityPalette && identityUp.Ptr)
                        cl->CopyBuffer(identityUp.Buffer, ctx.GetBuffer(paletteBuf), 48ull, identityUp.Offset, 0u);
                });
            if (needSyncStaticPrefix)
            {
                ws.DeformedStaticSyncedKey = geomKey;
                ws.DeformedAllocatedBytes = curDeformedSizes;
            }

            const ComputePipelineId skinPipe = m_Rasterizer.GetSkinPipelineId();
            const std::vector<ClusterLODSkinDispatchGPU> dispatches = snap->SkinnedDispatches;
            auto makeSkinInputs = [=](RenderGraph::RGContext& ctx)
            {
                ClusterLODSkinInputs sin{};
                sin.RestVerticesBuffer = ctx.GetBuffer(verticesBuf);
                sin.RestVerticesSize = vertBytes;
                sin.VertexSkinsBuffer = ctx.GetBuffer(staticSkinsBuf);
                sin.VertexSkinsSize = skinVertBytes;
                sin.BonePaletteAtlasBuffer = ctx.GetBuffer(paletteBuf);
                sin.BonePaletteAtlasSize = paletteBytes;
                sin.SkinDispatchesBuffer = ctx.GetBuffer(skinDispatchBuf);
                sin.SkinDispatchesSize = skinDispatchBytes;
                sin.DeformedVerticesBuffer = ctx.GetBuffer(deformedVertBuf);
                sin.DeformedVerticesSize = deformedVertBytes;
                sin.ClustersBuffer = ctx.GetBuffer(deformedClusterBuf);
                sin.ClustersSize = deformedClusterBytes;
                sin.MorphHeadersBuffer = ctx.GetBuffer(staticMorphHeadersBuf);
                sin.MorphHeadersSize = morphHeaderBytes;
                sin.MorphDeltasBuffer = ctx.GetBuffer(staticMorphDeltasBuf);
                sin.MorphDeltasSize = morphDeltaBytes;
                sin.MorphWeightsBuffer = ctx.GetBuffer(morphWeightBuf);
                sin.MorphWeightsSize = morphWeightBytes;
                sin.StaticClustersBuffer = ctx.GetBuffer(clustersBuf);
                sin.StaticClustersSize = clusterBytes;
                sin.StaticNodesBuffer = ctx.GetBuffer(nodesBuf);
                sin.StaticNodesSize = nodeBytes;
                sin.DeformedNodesBuffer = ctx.GetBuffer(deformedNodesBuf);
                sin.DeformedNodesSize = deformedNodeBytes;
                return sin;
            };

            d.Frame.AddComputePass(
                d.PassName("CLOD.DeformPrep").c_str(), PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(skinPipe);
                    p.Read(verticesBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticSkinsBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(paletteBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(skinDispatchBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticMorphHeadersBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticMorphDeltasBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(morphWeightBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(clustersBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(nodesBuf, RenderGraph::RGBufferRead::Storage);
                    p.Write(deformedVertBuf, RenderGraph::RGBufferWrite::Storage);
                    p.Write(deformedClusterBuf, RenderGraph::RGBufferWrite::Storage);
                    p.Write(deformedNodesBuf, RenderGraph::RGBufferWrite::Storage);
                },
                [this, makeSkinInputs, dispatches](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const ClusterLODSkinInputs sin = makeSkinInputs(ctx);
                    for (uint32 di = 0u; di < static_cast<uint32>(dispatches.size()); ++di)
                    {
                        const uint32 elemCount = std::max(dispatches[di].clusterCount, dispatches[di].nodeCount);
                        m_Rasterizer.RecordPrepareDeformedSlices(*ctx.Cmd, sin, di, elemCount);
                    }
                });

            d.Frame.AddComputePass(
                d.PassName("CLOD.SkinVertices").c_str(), PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(skinPipe);
                    p.Read(verticesBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticSkinsBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(paletteBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(skinDispatchBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticMorphHeadersBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticMorphDeltasBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(morphWeightBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(clustersBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(nodesBuf, RenderGraph::RGBufferRead::Storage);
                    p.Write(deformedVertBuf, RenderGraph::RGBufferWrite::Storage);
                    p.Write(deformedClusterBuf, RenderGraph::RGBufferWrite::Storage);
                    p.Write(deformedNodesBuf, RenderGraph::RGBufferWrite::Storage);
                },
                [this, makeSkinInputs, dispatches](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const ClusterLODSkinInputs sin = makeSkinInputs(ctx);
                    for (uint32 di = 0u; di < static_cast<uint32>(dispatches.size()); ++di)
                        m_Rasterizer.RecordSkinVertices(*ctx.Cmd, sin, di, dispatches[di].vertexCount);
                });

            d.Frame.AddComputePass(
                d.PassName("CLOD.RefitSkinBounds").c_str(), PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(skinPipe);
                    p.Read(verticesBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticSkinsBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(paletteBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(skinDispatchBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticMorphHeadersBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(staticMorphDeltasBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(morphWeightBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(clustersBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(nodesBuf, RenderGraph::RGBufferRead::Storage);
                    p.Write(deformedVertBuf, RenderGraph::RGBufferWrite::Storage);
                    p.Write(deformedClusterBuf, RenderGraph::RGBufferWrite::Storage);
                    p.Write(deformedNodesBuf, RenderGraph::RGBufferWrite::Storage);
                },
                [this, makeSkinInputs, dispatches](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const ClusterLODSkinInputs sin = makeSkinInputs(ctx);
                    for (uint32 di = 0u; di < static_cast<uint32>(dispatches.size()); ++di)
                        m_Rasterizer.RecordRefitSkinnedClusterBounds(*ctx.Cmd, sin, di, dispatches[di].clusterCount);
                });

            effectiveNodesBuf = deformedNodesBuf;
            effectiveVerticesBuf = deformedVertBuf;
            effectiveClustersBuf = deformedClusterBuf;
            effectiveNodeBytes = deformedNodeBytes;
            effectiveVertBytes = deformedVertBytes;
            effectiveClusterBytes = deformedClusterBytes;
        }
    }

    for (uint32 lvl = 0u; lvl < maxLevels; ++lvl)
    {
        const RenderGraph::RGBuffer qIn = (lvl & 1u) == 0u ? queueABuf : queueBBuf;
        const RenderGraph::RGBuffer qOut = (lvl & 1u) == 0u ? queueBBuf : queueABuf;
        const ComputePipelineId dagPipe = m_Rasterizer.GetDagTraversePipelineId();
        const ComputePipelineId buildPipe = m_Rasterizer.GetBuildIndirectPipelineId();

        d.Frame.AddComputePass(
            d.PassName(("CLOD.DagL" + std::to_string(lvl)).c_str()).c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(dagPipe);
                p.Read(viewUniformBuf, RenderGraph::RGBufferRead::Uniform);
                p.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveNodesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(qIn, RenderGraph::RGBufferRead::Storage);
                if (hasHzb)
                    p.Read(hzbTex, RenderGraph::RGTextureRead::SampledCompute);
                if (lvl > 0u)
                    p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                p.Write(dagStateBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(qOut, RenderGraph::RGBufferWrite::Storage);
                p.Write(candBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(pageReqBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(visitedBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, lvl, instCount, hasHzb, hzbTex, pointClamp, fallbackBlack, viewUniformBuf,
             instancesBuf, effectiveNodesBuf, qIn, dagStateBuf, qOut, candBuf, pageReqBuf, visitedBuf,
             indirectBuf, instBytes, effectiveNodeBytes, queueBytes, candBytes, pageBytes, visitedBytes](
                RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                ClusterLODDagTraverseInputs din{};
                din.ViewBuffer = ctx.GetBuffer(viewUniformBuf);
                din.InstancesBuffer = ctx.GetBuffer(instancesBuf);
                din.InstancesSize = instBytes;
                din.NodesBuffer = ctx.GetBuffer(effectiveNodesBuf);
                din.NodesSize = effectiveNodeBytes;
                din.QueueInBuffer = ctx.GetBuffer(qIn);
                din.QueueInSize = queueBytes;
                din.HzbTexture = hasHzb ? ctx.GetTexture(hzbTex) : fallbackBlack;
                din.HzbSampler = pointClamp;
                din.DagStateBuffer = ctx.GetBuffer(dagStateBuf);
                din.QueueOutBuffer = ctx.GetBuffer(qOut);
                din.QueueOutSize = queueBytes;
                din.CandidatesOutBuffer = ctx.GetBuffer(candBuf);
                din.CandidatesOutSize = candBytes;
                din.PageRequestsBuffer = ctx.GetBuffer(pageReqBuf);
                din.PageRequestsSize = pageBytes;
                din.VisitedNodesBuffer = ctx.GetBuffer(visitedBuf);
                din.VisitedNodesSize = visitedBytes;
                if (lvl == 0u)
                    m_Rasterizer.RecordDagTraverse(*ctx.Cmd, din, (instCount + 63u) / 64u);
                else
                    m_Rasterizer.RecordDagTraverseIndirect(*ctx.Cmd, din, ctx.GetBuffer(indirectBuf),
                                                           offsetof(ClusterLODIndirectArgsGPU, dagDispatch));
            });

        d.Frame.AddComputePass(
            d.PassName(("CLOD.DagAdvance" + std::to_string(lvl)).c_str()).c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(buildPipe);
                p.Read(effectiveClustersBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(visEntriesBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(dagStateBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(cullStateBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(indirectBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(hwDrawsBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, effectiveClustersBuf, visEntriesBuf, dagStateBuf, cullStateBuf, indirectBuf, hwDrawsBuf,
             effectiveClusterBytes, visEntryBytes, hwDrawBytes](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                ClusterLODBuildIndirectInputs bin{};
                bin.DagStateBuffer = ctx.GetBuffer(dagStateBuf);
                bin.CullStateBuffer = ctx.GetBuffer(cullStateBuf);
                bin.ClustersBuffer = ctx.GetBuffer(effectiveClustersBuf);
                bin.ClustersSize = effectiveClusterBytes;
                bin.VisibleBuffer = ctx.GetBuffer(visEntriesBuf);
                bin.VisibleSize = visEntryBytes;
                bin.IndirectArgsBuffer = ctx.GetBuffer(indirectBuf);
                bin.HwDrawsOutBuffer = ctx.GetBuffer(hwDrawsBuf);
                bin.HwDrawsOutSize = hwDrawBytes;
                m_Rasterizer.RecordBuildIndirect(*ctx.Cmd, bin, 0u, 1u);
            });
    }

    auto makeCullInputs = [=](RenderGraph::RGContext& ctx)
    {
        ClusterLODSoftwareRasterInputs rin{};
        rin.ViewBuffer = ctx.GetBuffer(viewUniformBuf);
        rin.InstancesBuffer = ctx.GetBuffer(instancesBuf);
        rin.InstancesSize = instBytes;
        rin.ClustersBuffer = ctx.GetBuffer(effectiveClustersBuf);
        rin.ClustersSize = effectiveClusterBytes;
        rin.CandidatesBuffer = ctx.GetBuffer(candBuf);
        rin.CandidatesSize = candBytes;
        rin.StateBuffer = ctx.GetBuffer(cullStateBuf);
        rin.VisibleBuffer = ctx.GetBuffer(visEntriesBuf);
        rin.VisibleSize = visEntryBytes;
        rin.RetryBuffer = ctx.GetBuffer(retryBuf);
        rin.RetrySize = visEntryBytes;
        rin.PageRequestsBuffer = ctx.GetBuffer(pageReqBuf);
        rin.PageRequestsSize = pageBytes;
        rin.HzbTexture = hasHzb ? ctx.GetTexture(hzbTex) : fallbackBlack;
        rin.HzbSampler = pointClamp;
        rin.Width = width;
        rin.Height = height;
        return rin;
    };

    auto makeRasterPassInputs = [=](RenderGraph::RGContext& ctx)
    {
        ClusterLODSoftwareRasterInputs rin{};
        rin.ViewBuffer = ctx.GetBuffer(viewUniformBuf);
        rin.InstancesBuffer = ctx.GetBuffer(instancesBuf);
        rin.InstancesSize = instBytes;
        rin.ClustersBuffer = ctx.GetBuffer(effectiveClustersBuf);
        rin.ClustersSize = effectiveClusterBytes;
        rin.VerticesBuffer = ctx.GetBuffer(effectiveVerticesBuf);
        rin.VerticesSize = effectiveVertBytes;
        rin.IndicesBuffer = ctx.GetBuffer(indicesBuf);
        rin.IndicesSize = idxBytes;
        rin.CompressedDescBuffer = ctx.GetBuffer(compDescBuf);
        rin.CompressedDescSize = std::max<uint64>(compDescBytes, 64ull);
        rin.CompressedWordsBuffer = ctx.GetBuffer(compWordsBuf);
        rin.CompressedWordsSize = std::max<uint64>(compWordsBytes, 16ull);
        rin.StateBuffer = ctx.GetBuffer(cullStateBuf);
        rin.VisibleBuffer = ctx.GetBuffer(visEntriesBuf);
        rin.VisibleSize = visEntryBytes;
        rin.VisBuffer = ctx.GetBuffer(visBufferBuf);
        rin.VisBufferSize = visBufBytes;
        rin.Width = width;
        rin.Height = height;
        return rin;
    };

    auto makeResolveInputs = [=](RenderGraph::RGContext& ctx)
    {
        ClusterLODSoftwareRasterInputs rin{};
        rin.ViewBuffer = ctx.GetBuffer(viewUniformBuf);
        rin.InstancesBuffer = ctx.GetBuffer(instancesBuf);
        rin.InstancesSize = instBytes;
        rin.ClustersBuffer = ctx.GetBuffer(effectiveClustersBuf);
        rin.ClustersSize = effectiveClusterBytes;
        rin.VerticesBuffer = ctx.GetBuffer(effectiveVerticesBuf);
        rin.VerticesSize = effectiveVertBytes;
        rin.IndicesBuffer = ctx.GetBuffer(indicesBuf);
        rin.IndicesSize = idxBytes;
        rin.CompressedDescBuffer = ctx.GetBuffer(compDescBuf);
        rin.CompressedDescSize = std::max<uint64>(compDescBytes, 64ull);
        rin.CompressedWordsBuffer = ctx.GetBuffer(compWordsBuf);
        rin.CompressedWordsSize = std::max<uint64>(compWordsBytes, 16ull);
        rin.VisibleBuffer = ctx.GetBuffer(visEntriesBuf);
        rin.VisibleSize = visEntryBytes;
        rin.VisBuffer = ctx.GetBuffer(visBufferBuf);
        rin.VisBufferSize = visBufBytes;
        rin.OutDepthTexture = outDepth.IsValid() ? ctx.GetTexture(outDepth) : TextureHandle{};
        rin.OutNormalUvTexture = outNormalUv.IsValid() ? ctx.GetTexture(outNormalUv) : TextureHandle{};
        rin.Width = width;
        rin.Height = height;
        return rin;
    };

    const ComputePipelineId cullPipe = m_Rasterizer.GetCullPipelineId();
    const ComputePipelineId buildPipe = m_Rasterizer.GetBuildIndirectPipelineId();
    const ComputePipelineId rasterPipe = m_Rasterizer.GetRasterPipelineId();
    const ComputePipelineId resolvePipe = m_Rasterizer.GetResolvePipelineId();

    if (swRasterActive)
    {
        d.Frame.AddComputePass(
            d.PassName("CLOD.Cull").c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(cullPipe);
                p.Read(viewUniformBuf, RenderGraph::RGBufferRead::Uniform);
                p.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveClustersBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(candBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                if (hasHzb)
                    p.Read(hzbTex, RenderGraph::RGTextureRead::SampledCompute);
                p.Write(cullStateBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(visEntriesBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(retryBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(pageReqBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, makeCullInputs, indirectBuf](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                m_Rasterizer.RecordCullIndirect(*ctx.Cmd, makeCullInputs(ctx), ctx.GetBuffer(indirectBuf),
                                                offsetof(ClusterLODIndirectArgsGPU, cullDispatch));
            });

        d.Frame.AddComputePass(
            d.PassName("CLOD.BuildArgs").c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(buildPipe);
                p.Read(effectiveClustersBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(visEntriesBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(dagStateBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(cullStateBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(indirectBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(hwDrawsBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, effectiveClustersBuf, visEntriesBuf, dagStateBuf, cullStateBuf, indirectBuf, hwDrawsBuf,
             clusterBytes, visEntryBytes, hwDrawBytes, visCap](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                ClusterLODBuildIndirectInputs bin{};
                bin.DagStateBuffer = ctx.GetBuffer(dagStateBuf);
                bin.CullStateBuffer = ctx.GetBuffer(cullStateBuf);
                bin.ClustersBuffer = ctx.GetBuffer(effectiveClustersBuf);
                bin.ClustersSize = clusterBytes;
                bin.VisibleBuffer = ctx.GetBuffer(visEntriesBuf);
                bin.VisibleSize = visEntryBytes;
                bin.IndirectArgsBuffer = ctx.GetBuffer(indirectBuf);
                bin.HwDrawsOutBuffer = ctx.GetBuffer(hwDrawsBuf);
                bin.HwDrawsOutSize = hwDrawBytes;
                m_Rasterizer.RecordBuildIndirect(*ctx.Cmd, bin, 1u, visCap);
            });

        d.Frame.AddComputePass(
            d.PassName("CLOD.RasterSW.Depth").c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(rasterPipe);
                p.Read(viewUniformBuf, RenderGraph::RGBufferRead::Uniform);
                p.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveClustersBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveVerticesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indicesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(compDescBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(compWordsBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(cullStateBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(visEntriesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                p.Read(visBufferBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(visBufferBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, makeRasterPassInputs, indirectBuf](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                m_Rasterizer.RecordSoftwareRasterPassIndirect(*ctx.Cmd, makeRasterPassInputs(ctx), 0u,
                                                              ctx.GetBuffer(indirectBuf),
                                                              offsetof(ClusterLODIndirectArgsGPU, swDispatch));
            });

        d.Frame.AddComputePass(
            d.PassName("CLOD.RasterSW.VisId").c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(rasterPipe);
                p.Read(viewUniformBuf, RenderGraph::RGBufferRead::Uniform);
                p.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveClustersBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveVerticesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indicesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(compDescBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(compWordsBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(cullStateBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(visEntriesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                p.Read(visBufferBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(visBufferBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, makeRasterPassInputs, indirectBuf](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                m_Rasterizer.RecordSoftwareRasterPassIndirect(*ctx.Cmd, makeRasterPassInputs(ctx), 1u,
                                                              ctx.GetBuffer(indirectBuf),
                                                              offsetof(ClusterLODIndirectArgsGPU, swDispatch));
            });

        d.Frame.AddComputePass(
            d.PassName("CLOD.VisResolve").c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(resolvePipe);
                p.Read(viewUniformBuf, RenderGraph::RGBufferRead::Uniform);
                p.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveClustersBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(effectiveVerticesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indicesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(compDescBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(compWordsBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(visEntriesBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(visBufferBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(outDepth, RenderGraph::RGTextureWrite::Storage);
                p.Write(outNormalUv, RenderGraph::RGTextureWrite::Storage);
                p.PreventCulling();
            },
            [this, makeResolveInputs](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                m_Rasterizer.RecordResolve(*ctx.Cmd, makeResolveInputs(ctx));
            });

        if (!m_DepthOutRef.empty())
            d.PublishTexture(m_DepthOutRef, outDepth);
        if (!m_NormalUvOutRef.empty())
            d.PublishTexture(m_NormalUvOutRef, outNormalUv);
    }

    if (snap->PageCount > 0u)
        feat->DeclareGpuPageRequestReadback(*device, d.Frame, d.View.worldId, pageReqBuf, snap->PageCount);
    if (swRasterActive && !visPipeActive)
        feat->DeclareGpuTelemetryReadback(*device, d.Frame, d.View.worldId, cullStateBuf, dagStateBuf, {});

    auto publishRgBuf = [&d](const std::string& key, RenderGraph::RGBuffer buf, uint64 bytes)
    {
        if (!key.empty() && buf.IsValid())
            d.PublishBuffer(key, PipelineBufferBindingRG{{}, 0u, bytes, buf});
    };
    publishRgBuf(m_ViewOutRef, viewUniformBuf, sizeof(ClusterLODCullViewGPU));
    publishRgBuf(m_InstancesOutRef, instancesBuf, instBytes);
    publishRgBuf(m_ClustersOutRef, effectiveClustersBuf, effectiveClusterBytes);
    publishRgBuf(m_CandidatesOutRef, candBuf, candBytes);
    publishRgBuf(m_VerticesOutRef, effectiveVerticesBuf, effectiveVertBytes);
    publishRgBuf(m_IndicesOutRef, indicesBuf, idxBytes);
    publishRgBuf(m_CompressedDescOutRef, compDescBuf, compDescBytes);
    publishRgBuf(m_CompressedWordsOutRef, compWordsBuf, compWordsBytes);
    publishRgBuf(m_MaterialsOutRef, materialsBuf, matBytes);
    publishRgBuf(m_CullStateOutRef, cullStateBuf, sizeof(ClusterLODCullStateGPU));
    publishRgBuf(m_DagStateOutRef, dagStateBuf, sizeof(ClusterLODDagStateGPU));
    publishRgBuf(m_VisibleOutRef, visEntriesBuf, visEntryBytes);
    publishRgBuf(m_IndirectArgsOutRef, indirectBuf, sizeof(ClusterLODIndirectArgsGPU));
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
