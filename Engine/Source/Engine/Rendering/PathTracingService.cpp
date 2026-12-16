#include "Engine/Rendering/PathTracingService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Core/Engine.h"
#include "Engine/Rendering/DDGISkinnedGeometry.h"
#include "Engine/Rendering/HeightFogParamsUBO.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TemporalSuperResolutionFeature.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialWorldPass.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

namespace GameEngine::Engine::Renderer
{

namespace
{

constexpr float kMaxSaneWorldUnits = 1.0e6f;

uint64_t FnvMix(uint64_t h, const void* ptr, size_t len)
{
    const auto* p = static_cast<const uint8_t*>(ptr);
    for (size_t i = 0; i < len; ++i)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

struct alignas(16) TraceParamsUBO
{
    float InvProj[16]{};
    float InvView[16]{};
    float CameraPos[4]{};
    float PrevViewProj[16]{};
    float PrevCameraPos[4]{};
    float ScalarParams[4]{};      // x = skyIntensity, y = radianceClamp, z = hasSkyCube, w = totalEmissiveWeight
    uint32_t Dims[4]{};           // x = width, y = height, z = tlasInstanceCount, w = lightCount
    uint32_t TraceCfg[4]{};       // x = maxBounces, y = spp, z = frameIndex, w = emissiveTriCount
    uint32_t Flags[4]{};          // x = hardReset, y = accumulate, z = denoise(bit0)|hasEnvCdf(bit1)|..., w = motionFlags
    uint32_t ExtraCounts[4]{};    // x = skinnedRowMapCount, y = hasBindlessTextures, z = matFlagCount, w = skyMaxMip
    uint32_t PrevDims[4]{};       // x = prevTraceW, y = prevTraceH, z = fullW, w = fullH
    Mathematics::Vector4 CameraPosRel{};       // xyz = eye relative to render origin, w = hasHeightFog (>0.5)
    Mathematics::Vector4 TerrainBoundsXZ{};    // xy = cornerXZ, zw = authoredSizeXZ
    Mathematics::Vector4 TerrainHeightRange{}; // x = worldOriginY, y = heightScale, z = worldMinY, w = worldMaxY
    std::array<uint32_t, 4> TerrainTextures{}; // x = heightIdx, y = normalIdx, z = colorIdx, w = flags
    Mathematics::Vector4 WaterPlane{};         // x = waterY, y = roughness, z = ior, w = waterEnabled (>0.5)
    Mathematics::Vector4 WaterScatter{};       // rgb = scatterTint, w = absorptionScale
    Mathematics::Vector4 WaterWaveParams{};    // x = timeSec, y = waveAmp, z = waveFreq, w = foamStrength
};
static_assert(sizeof(TraceParamsUBO) == 432, "Must match PathTraceParams in path_trace_core.glsl");

struct alignas(16) DenoiseParamsUBO
{
    uint32_t Dims[4]{};      // x = traceW, y = traceH, z = stepSize, w = 0
    uint32_t Flags[4]{};     // x = isFirstPass, y = isFinalPass, z = passIndex, w = anyMoved
    float Params[4]{};       // x = denoiseStrength, yzw = 0
    uint32_t OutDims[4]{};   // x = fullW, y = fullH, z = traceW, w = traceH
    Mathematics::Matrix4x4 InvProj{};     // clip -> view (reverse-Z, LH)
    Mathematics::Matrix4x4 InvView{};     // view -> world
    Mathematics::Vector4 CameraPosRel{}; // xyz = camera pos relative to render origin, w = hasHeightFog (>0.5)
};
static_assert(sizeof(DenoiseParamsUBO) == 208, "Must match PtDenoiseParams in path_trace_denoise.comp");

struct alignas(16) WfPushConstants
{
    uint32_t SampleIndex = 0u;
    uint32_t BounceIndex = 0u;
    uint32_t ReadBank = 0u;
    uint32_t WriteBank = 0u;
};
static_assert(sizeof(WfPushConstants) == 16, "Must match PTWfPush in path_trace_wf_*.comp");

struct alignas(16) CacheDecayParamsUBO
{
    uint32_t Params[4]{}; // x = entryCount, y = frameIndex, z = hardReset, w = fastDecay
};
static_assert(sizeof(CacheDecayParamsUBO) == 16, "Must match PtCacheDecayParams in path_trace_cache_decay.comp");

struct alignas(16) PathTraceLightGPU
{
    float PosAndRange[4]{};
    float DirAndType[4]{};
    float ColorAndFalloff[4]{};
    float SpotAndShadow[4]{};
    float RightAndWidth[4]{};
    float UpAndHeight[4]{};
};
static_assert(sizeof(PathTraceLightGPU) == 96, "Must match GE_PTLight in path_trace.comp");

struct DummySkinnedGeomRowGPU
{
    uint64_t Addresses[2]{};
    uint32_t Fields[6]{};
};
static_assert(sizeof(DummySkinnedGeomRowGPU) == 40, "Must match GE_MeshGeometryDesc in path_trace.comp");

constexpr uint32_t kMaxEmissiveTris = 2048u;

bool EnsureOwnedBuffer(Rendering::IDevice* dev,
                       Rendering::BufferHandle& buf,
                       size_t& cap,
                       size_t needed,
                       uint32_t usageFlags,
                       Rendering::BufferMemoryUsage memUsage,
                       Rendering::BufferCreateFlags createFlags,
                       const char* dbgName,
                       bool* outChanged = nullptr)
{
    if (buf.IsValid() && cap >= needed)
        return true;
    if (buf.IsValid())
        dev->DestroyBuffer(buf);
    Rendering::BufferDesc bd{};
    bd.size = std::max<size_t>(needed, 64u);
    bd.usage = usageFlags;
    bd.memoryUsage = memUsage;
    bd.flags = createFlags;
    bd.debugName = dbgName;
    buf = dev->CreateBuffer(bd);
    cap = buf.IsValid() ? bd.size : 0u;
    if (outChanged)
        *outChanged = true;
    return buf.IsValid();
}

struct PtDispatchArgs
{
    Rendering::BufferHandle TraceUbBuf{};
    uint64_t TraceUbOffset = 0;
    Rendering::BufferHandle LightBuf{};
    uint64_t LightOffset = 0;
    uint64_t LightBytes = 0;
    Rendering::BufferHandle EmissiveBuf{};
    uint64_t EmissiveOffset = 0;
    uint64_t EmissiveBytes = 0;
    Rendering::BufferHandle MatFlagBuf{};
    uint64_t MatFlagOffset = 0;
    uint64_t MatFlagBytes = 0;
    Rendering::BufferHandle SkinnedRowMapBuf{};
    uint64_t SkinnedRowMapOffset = 0;
    uint64_t SkinnedRowMapBytes = 0;
    Rendering::BufferHandle SkinnedGeomRowsBuf{};
    uint64_t SkinnedGeomRowsOffset = 0;
    uint64_t SkinnedGeomRowsBytes = 0;
    Rendering::DescriptorSetHandle BindlessSet{};
    Pipeline::PipelineBufferBindingRG Exposure{};
    Rendering::BufferHandle GpuInstanceBuf{};
    uint64_t GpuInstanceBytes = 0;
    Rendering::BufferHandle MeshGeomBuf{};
    uint64_t MeshGeomBytes = 0;
    Rendering::BufferHandle MatParamsBuf{};
    uint64_t MatParamsOffset = 0;
    uint64_t MatParamsSize = 0;
    Rendering::TextureHandle SkyCube{};
    Rendering::SamplerHandle SkySampler{};
    Rendering::TextureHandle FallbackBlack{};
    bool HasSceneDepth = false;
    bool HasMotionVectors = false;
    bool HasNormalRoughness = false;
    Rendering::RenderGraph::RGTexture SceneDepth{};
    Rendering::RenderGraph::RGTexture MotionVectors{};
    Rendering::RenderGraph::RGTexture NormalRoughness{};
    Rendering::RenderGraph::RGTexture SourceHdr{};
    Rendering::RenderGraph::RGTexture TraceWriteTex{};
    Rendering::BufferHandle PrevAccumBuf{};
    size_t PrevAccumBytes = 0;
    Rendering::BufferHandle PrevGuideBuf{};
    size_t PrevGuideBytes = 0;
    Rendering::BufferHandle PrevMomBuf{};
    size_t PrevMomBytes = 0;
    Rendering::BufferHandle PrevResBuf{};
    size_t PrevResBytes = 0;
    Rendering::BufferHandle PrevGiResBuf{};
    size_t PrevGiResBytes = 0;
    Rendering::BufferHandle AccumBuf{};
    size_t AccumBytes = 0;
    Rendering::BufferHandle GuideBuf{};
    size_t GuideBytes = 0;
    Rendering::BufferHandle MomBuf{};
    size_t MomBytes = 0;
    Rendering::BufferHandle ResBuf{};
    size_t ResBytes = 0;
    Rendering::BufferHandle CurGiResBuf{};
    size_t CurGiResBytes = 0;
    Rendering::BufferHandle EnvCdfBuf{};
    size_t EnvCdfBytes = 0;
    Rendering::BufferHandle RadianceCacheBuf{};
    size_t RadianceCacheBytes = 0;
    Rendering::BufferHandle FogBuf{};
    size_t FogOffset = 0;
    size_t FogBytes = 0;
    bool HasSkyBackdrop = false;
    Rendering::RenderGraph::RGTexture SkyBackdrop{};
    Rendering::BufferHandle WfCountersBuf{};
    size_t WfCountersBytes = 0;
    Rendering::BufferHandle WfStateBuf{};
    size_t WfStateBytes = 0;
    Rendering::BufferHandle WfRayPoolBuf{};
    size_t WfRayPoolBytes = 0;
    Rendering::BufferHandle WfQueuesBuf{};
    size_t WfQueuesBytes = 0;
    Rendering::SamplerHandle PointSampler{};
    Rendering::TlasSlotHandle TlasSlot{};
    VirtualMaterialViewInputs VirtualMaterials{};
    Rendering::BufferHandle VmFallbackTable{};
    Rendering::TextureHandle VmFallbackArray{};
    Rendering::SamplerHandle VmFallbackSampler{};
};

bool BindPtCommonResources(Rendering::IDevice* dev,
                           Rendering::DescriptorSetHandle ds,
                           const Rendering::ShaderMeta& meta,
                           const PtDispatchArgs& a,
                           Rendering::RenderGraph::RGContext& ctx,
                           bool bindOutputImage)
{
    const auto srcTex = ctx.GetTexture(a.SourceHdr);
    const auto depthTex = a.HasSceneDepth ? ctx.GetTexture(a.SceneDepth) : a.FallbackBlack;
    const auto mvTex = a.HasMotionVectors ? ctx.GetTexture(a.MotionVectors) : a.FallbackBlack;
    const auto nrTex = a.HasNormalRoughness ? ctx.GetTexture(a.NormalRoughness) : a.FallbackBlack;
    const auto backdropTex = a.HasSkyBackdrop ? ctx.GetTexture(a.SkyBackdrop) : a.FallbackBlack;
    if (!srcTex.IsValid() || !depthTex.IsValid() || !mvTex.IsValid() || !nrTex.IsValid() || !backdropTex.IsValid())
        return false;

    if (bindOutputImage)
    {
        const auto outTex = ctx.GetTexture(a.TraceWriteTex);
        if (!outTex.IsValid())
            return false;
        Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, meta, "uOutputHdr", outTex);
    }

    Rendering::NamedDescriptorWriter wd(dev, ds, meta, 0);
    bool ok = true;
    ok &= wd.TryAddAccelerationStructure("uTlas", a.TlasSlot);
    ok &= wd.TryAddUniformBuffer("PathTraceParams", a.TraceUbBuf, a.TraceUbOffset, sizeof(TraceParamsUBO));
    wd.AddStorageBuffer("PTInstanceBuffer", a.GpuInstanceBuf, 0, a.GpuInstanceBytes);
    wd.AddStorageBuffer("PTMaterialBuffer", a.MatParamsBuf, a.MatParamsOffset, a.MatParamsSize);
    wd.AddStorageBuffer("PTMeshGeometryBuffer", a.MeshGeomBuf, 0, a.MeshGeomBytes);
    wd.AddStorageBuffer("PTLightBuffer", a.LightBuf, a.LightOffset, a.LightBytes);
    wd.AddStorageBuffer("PTAccumBuffer", a.AccumBuf, 0, a.AccumBytes);
    wd.AddStorageBuffer("PTGuideBuffer", a.GuideBuf, 0, a.GuideBytes);
    wd.AddStorageBuffer("PTPrevAccumBuffer", a.PrevAccumBuf, 0, a.PrevAccumBytes);
    wd.AddStorageBuffer("PTPrevGuideBuffer", a.PrevGuideBuf, 0, a.PrevGuideBytes);
    wd.AddStorageBuffer("PTPrevMomentsBuffer", a.PrevMomBuf, 0, a.PrevMomBytes);
    wd.AddStorageBuffer("PTMomentsBuffer", a.MomBuf, 0, a.MomBytes);
    wd.AddStorageBuffer("PTPrevReservoirBuffer", a.PrevResBuf, 0, a.PrevResBytes);
    wd.AddStorageBuffer("PTReservoirBuffer", a.ResBuf, 0, a.ResBytes);
    wd.AddStorageBuffer("PTPrevGiReservoirBuffer", a.PrevGiResBuf, 0, a.PrevGiResBytes);
    wd.AddStorageBuffer("PTGiReservoirBuffer", a.CurGiResBuf, 0, a.CurGiResBytes);
    wd.AddStorageBuffer("PTRadianceCacheBuffer", a.RadianceCacheBuf, 0, a.RadianceCacheBytes);
    wd.AddStorageBuffer("PTSkinnedRowMapBuffer", a.SkinnedRowMapBuf, a.SkinnedRowMapOffset, a.SkinnedRowMapBytes);
    wd.AddStorageBuffer("PTSkinnedGeomRowsBuffer", a.SkinnedGeomRowsBuf, a.SkinnedGeomRowsOffset, a.SkinnedGeomRowsBytes);
    wd.AddStorageBuffer("PTEmissiveTriBuffer", a.EmissiveBuf, a.EmissiveOffset, a.EmissiveBytes);
    wd.AddStorageBuffer("PTMaterialFlagsBuffer", a.MatFlagBuf, a.MatFlagOffset, a.MatFlagBytes);
    wd.AddCombinedImageSampler("uSourceHdr", srcTex, a.PointSampler);
    wd.AddStorageBuffer("uExposure", a.Exposure.Buffer, a.Exposure.Offset, a.Exposure.Size);
    wd.AddCombinedImageSampler("uSkyIrradiance", a.SkyCube, a.SkySampler);
    wd.AddStorageBuffer("PTEnvCdfBuffer", a.EnvCdfBuf, 0, a.EnvCdfBytes);
    wd.AddCombinedImageSampler("uSceneDepth", depthTex, a.PointSampler);
    wd.AddCombinedImageSampler("uMotionVectors", mvTex, a.PointSampler);
    wd.AddCombinedImageSampler("uNormalRoughness", nrTex, a.PointSampler);
    wd.AddUniformBuffer("HeightFogParams", a.FogBuf, a.FogOffset, a.FogBytes);
    wd.AddCombinedImageSampler("ge_ptSkyBackdrop", backdropTex, a.PointSampler);
    if (a.WfCountersBuf.IsValid())
    {
        wd.AddStorageBuffer("PTWfCountersBuffer", a.WfCountersBuf, 0, a.WfCountersBytes);
        wd.AddStorageBuffer("PTWfStateBuffer", a.WfStateBuf, 0, a.WfStateBytes);
        wd.AddStorageBuffer("PTWfRayPoolBuffer", a.WfRayPoolBuf, 0, a.WfRayPoolBytes);
        wd.AddStorageBuffer("PTWfIndexQueuesBuffer", a.WfQueuesBuf, 0, a.WfQueuesBytes);
    }
    {
        const Rendering::BufferHandle liveTable =
            a.VirtualMaterials.IsValid() ? ctx.GetBuffer(a.VirtualMaterials.PageTable) : Rendering::BufferHandle{};
        const Rendering::TextureHandle liveColor =
            a.VirtualMaterials.IsValid() ? ctx.GetTexture(a.VirtualMaterials.ColorPool) : Rendering::TextureHandle{};
        const Rendering::TextureHandle liveNormal =
            a.VirtualMaterials.IsValid() ? ctx.GetTexture(a.VirtualMaterials.NormalPool) : Rendering::TextureHandle{};
        const Rendering::TextureHandle liveOrm =
            a.VirtualMaterials.IsValid() ? ctx.GetTexture(a.VirtualMaterials.OrmPool) : Rendering::TextureHandle{};
        const bool liveVmReady = liveTable.IsValid() && liveColor.IsValid() && liveNormal.IsValid() &&
                                 liveOrm.IsValid() && a.VirtualMaterials.PoolSampler.IsValid();
        if (liveVmReady)
        {
            wd.TryAddStorageBuffer("VirtualMaterialPageTableBuffer", liveTable,
                                   a.VirtualMaterials.PageTableOffset, a.VirtualMaterials.PageTableBytes);
            wd.TryAddTexture("ge_virtualMaterialColorPoolTex", liveColor);
            wd.TryAddTexture("ge_virtualMaterialNormalPoolTex", liveNormal);
            wd.TryAddTexture("ge_virtualMaterialOrmPoolTex", liveOrm);
            wd.TryAddSampler("ge_virtualMaterialSampler", a.VirtualMaterials.PoolSampler);
        }
        else
        {
            if (a.VmFallbackTable.IsValid())
                wd.TryAddStorageBuffer("VirtualMaterialPageTableBuffer", a.VmFallbackTable, 0, 16u);
            if (a.VmFallbackArray.IsValid())
            {
                wd.TryAddTexture("ge_virtualMaterialColorPoolTex", a.VmFallbackArray);
                wd.TryAddTexture("ge_virtualMaterialNormalPoolTex", a.VmFallbackArray);
                wd.TryAddTexture("ge_virtualMaterialOrmPoolTex", a.VmFallbackArray);
            }
            if (a.VmFallbackSampler.IsValid())
                wd.TryAddSampler("ge_virtualMaterialSampler", a.VmFallbackSampler);
        }
    }
    if (!ok)
        return false;
    wd.Flush();
    return true;
}

uint32_t ResolveTlasInstanceFlags(const MaterialSystem* materials, uint32_t materialIndex)
{
    uint32_t flags = Rendering::kTlasInstanceFlagTriangleFacingCullDisable | Rendering::kTlasInstanceFlagForceOpaque;
    if (materials)
    {
        if (const Material* mat = materials->FindMaterialByGpuIndex(materialIndex))
        {
            if (mat->GetAlphaMode() == MaterialAlphaMode::Mask)
            {
                flags = Rendering::kTlasInstanceFlagTriangleFacingCullDisable |
                        Rendering::kTlasInstanceFlagForceNonOpaque;
            }
        }
    }
    return flags;
}

} // namespace

PathTracingService::PathTracingService(SceneAccelerationStructureService* sceneAS,
                                       Rendering::GPUScene* gpuScene,
                                       Rendering::MeshGPURegistry* meshRegistry)
    : m_SceneAS(sceneAS)
    , m_GpuScene(gpuScene)
    , m_MeshRegistry(meshRegistry)
{
    m_Backend = m_SceneAS ? m_SceneAS->GetBackend() : nullptr;
    m_Device = m_SceneAS ? m_SceneAS->GetDevice() : nullptr;
}

PathTracingService::~PathTracingService()
{
    m_SkinnedGeometry.reset();
    if (m_SceneAS && m_TlasSlot.IsValid())
        m_SceneAS->ReleaseTlasChannel(m_TlasSlot);
    if (m_Device)
    {
        for (const RetiredInstanceBuffer& r : m_RetiredInstanceBuffers)
        {
            if (r.Buffer.IsValid())
                m_Device->DestroyBuffer(r.Buffer);
        }
        if (m_PointSampler.IsValid())
            m_Device->DestroySampler(m_PointSampler);
        if (m_EnvCdfBuf.IsValid())
            m_Device->DestroyBuffer(m_EnvCdfBuf);
        if (m_RadianceCacheBuf.IsValid())
            m_Device->DestroyBuffer(m_RadianceCacheBuf);
        if (m_VmFallbackTableBuffer.IsValid())
            m_Device->DestroyBuffer(m_VmFallbackTableBuffer);
        if (m_ActiveInstanceBuffer.IsValid() && (!m_GpuScene || m_ActiveInstanceBuffer.id != m_GpuScene->GetInstanceBuffer().id))
            m_Device->DestroyBuffer(m_ActiveInstanceBuffer);
    }
    ReleaseViewBuffers();
}

Mathematics::Matrix4x4 PathTracingService::WorldFromView(const Rendering::CameraData& camera)
{
    Mathematics::Matrix4x4 worldFromView = Mathematics::Inverse(camera.view);
    const Mathematics::Vector3 eye = CameraEye(camera) - Mathematics::WorldPosition{};
    worldFromView[3][0] = eye.x;
    worldFromView[3][1] = eye.y;
    worldFromView[3][2] = eye.z;
    return worldFromView;
}

void PathTracingService::ReleaseViewBuffers()
{
    if (m_Device)
    {
        for (auto& [id, vb] : m_ViewBuffers)
        {
            (void)id;
            Rendering::BufferHandle* allBufs[] = {
                &vb.AccumBuf[0], &vb.AccumBuf[1],
                &vb.GuideBuf[0], &vb.GuideBuf[1],
                &vb.MomentsBuf[0], &vb.MomentsBuf[1],
                &vb.ReservoirBuf[0], &vb.ReservoirBuf[1],
                &vb.GiReservoirBuf[0], &vb.GiReservoirBuf[1],
                &vb.DenoisePingBuf, &vb.DenoisePongBuf,
                &vb.WfCountersBuf, &vb.WfStateBuf, &vb.WfRayPoolBuf, &vb.WfQueuesBuf,
            };
            for (Rendering::BufferHandle* b : allBufs)
            {
                if (b->IsValid())
                {
                    m_Device->DestroyBuffer(*b);
                    *b = {};
                }
            }
            vb.ReservoirBytes[0] = vb.ReservoirBytes[1] = 0;
            vb.GiReservoirBytes[0] = vb.GiReservoirBytes[1] = 0;
        }
    }
    m_ViewBuffers.Clear();
}

void PathTracingService::TickDeferredReclaim()
{
    ++m_FrameClock;
    constexpr uint64_t kRetireMargin = Rendering::IDevice::kMaxSupportedFramesInFlight + 1;
    std::erase_if(m_RetiredInstanceBuffers, [&](const RetiredInstanceBuffer& r) {
        if (m_FrameClock - r.FrameStamp <= kRetireMargin)
            return false;
        if (m_Device && r.Buffer.IsValid())
            m_Device->DestroyBuffer(r.Buffer);
        return true;
    });
}

void PathTracingService::ResetAccumulation()
{
    m_ResetGeneration.fetch_add(1u, std::memory_order_relaxed);
}

Rendering::BufferHandle PathTracingService::EnsureVmFallbackTableBuffer()
{
    constexpr uint64_t kVmFallbackTableBytes = 16u;
    if (!m_VmFallbackTableBuffer.IsValid() && m_Device)
    {
        Rendering::BufferDesc desc{};
        desc.size = kVmFallbackTableBytes;
        desc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        desc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        desc.flags = Rendering::BufferCreateFlags::PersistentlyMapped;
        desc.debugName = "PathTracing.VirtualMaterialPageTable.Fallback";
        m_VmFallbackTableBuffer = m_Device->CreateBuffer(desc);
        if (void* mapped = m_VmFallbackTableBuffer.IsValid()
                               ? m_Device->MapBuffer(m_VmFallbackTableBuffer)
                               : nullptr)
        {
            std::memset(mapped, 0, static_cast<size_t>(kVmFallbackTableBytes));
        }
    }
    return m_VmFallbackTableBuffer;
}

void PathTracingService::OnDeviceRebuilt()
{
    if (m_SkinnedGeometry)
    {
        m_SkinnedGeometry->AbandonDeviceObjects(m_Device);
        m_SkinnedGeometry.reset();
    }
    m_TickSkinnedRowMapBuffer = {};
    m_TickSkinnedRowMapOffset = 0;
    m_TickSkinnedRowMapBytes = 0;
    m_TickSkinnedGeomRowsBuffer = {};
    m_TickSkinnedGeomRowsOffset = 0;
    m_TickSkinnedGeomRowsBytes = 0;
    m_MeshSources.Clear();
    m_CachedRegistry = nullptr;
    m_CachedRegistryRevision = 0;
    m_EmissiveTris.clear();
    m_EmissiveTotalWeight = 0.0f;
    m_EmissiveHash = 0;
    m_MaterialFlags.clear();
    m_MaterialFlagsStamp = {};
    m_HasTransmissiveMaterials = false;
    m_RetiredInstanceBuffers.clear();
    m_ViewBuffers.Clear(); // Old device already freed device resources
    m_VmFallbackTableBuffer = {};
    m_TracePipeline = {};
    m_DenoisePipeline = {};
    m_EnvCdfPipeline = {};
    m_CacheDecayPipeline = {};
    m_WfRayGenPipeline = {};
    m_WfPrepPipeline = {};
    m_WfDiffusePipeline = {};
    m_WfGlossyPipeline = {};
    m_WfDeltaPipeline = {};
    m_WfResolvePipeline = {};
    m_TraceMeta.reset();
    m_DenoiseMeta.reset();
    m_EnvCdfMeta.reset();
    m_CacheDecayMeta.reset();
    m_WfRayGenMeta.reset();
    m_WfPrepMeta.reset();
    m_WfDiffuseMeta.reset();
    m_WfGlossyMeta.reset();
    m_WfDeltaMeta.reset();
    m_WfResolveMeta.reset();
    m_CacheDecaySet0Layout = {};
    m_WfRayGenSet0Layout = {};
    m_WfPrepSet0Layout = {};
    m_WfDiffuseSet0Layout = {};
    m_WfGlossySet0Layout = {};
    m_WfDeltaSet0Layout = {};
    m_WfResolveSet0Layout = {};
    m_ActiveInstanceBuffer = {};
    m_ActiveInstanceBytes = 0;
    m_EnvCdfBuf = {};
    m_EnvCdfBytes = 0;
    m_RadianceCacheBuf = {};
    m_RadianceCacheBytes = 0;
    m_RadianceCacheInitialized = false;
    m_LastEnvCdfBakeCount = ~0ull;
    m_LastEnvCdfDigest = 0;
    m_LastEnvCdfCubeKey = 0;
    m_EnvCdfValid = false;
    m_PointSampler = {};
    m_LoadAttempted = false;
    m_WarnedBindingMismatch = false;
    m_TlasContentValid = false;
    m_BuiltInstanceHash = 0;
    m_PendingTlasHash = 0;
    m_LastInstanceCount = 0;
    m_HaveSceneEpoch = false;
    m_LastSceneEpoch = 0;
    m_TlasBuildExecuted.reset();
}

void PathTracingService::TickInactive()
{
    TickDeferredReclaim();
    if (m_SkinnedGeometry)
        m_SkinnedGeometry->RetireAll();
    m_TickSkinnedRowMapBuffer = {};
    m_TickSkinnedRowMapOffset = 0;
    m_TickSkinnedRowMapBytes = 0;
    m_TickSkinnedGeomRowsBuffer = {};
    m_TickSkinnedGeomRowsOffset = 0;
    m_TickSkinnedGeomRowsBytes = 0;
    m_EmissiveTris.clear();
    m_EmissiveTotalWeight = 0.0f;
    m_EmissiveHash = 0;
    m_MaterialFlags.clear();
    m_MaterialFlagsStamp = {};
    m_HasTransmissiveMaterials = false;
    if (!m_TlasSlot.IsValid())
        return;

    if (m_SceneAS)
        m_SceneAS->ReleaseTlasChannel(m_TlasSlot);
    m_TlasSlot = {};
    m_TlasContentValid = false;
    m_BuiltInstanceHash = 0;
    m_PendingTlasHash = 0;
    m_LastInstanceCount = 0;
    m_TlasBuildExecuted.reset();
    m_HaveSceneEpoch = false;
    m_LastSceneEpoch = 0;
    m_InstanceScratch.clear();
    m_InstanceScratch.shrink_to_fit();
    ReleaseViewBuffers();
}

void PathTracingService::RebuildEmissiveTriangles(const std::vector<Rendering::GPUInstance>& instances,
                                                  const MaterialSystem* materials)
{
    m_EmissiveTris.clear();
    m_EmissiveTotalWeight = 0.0f;
    m_EmissiveHash = 0;
    m_MaterialFlags.clear();
    m_MaterialFlagsStamp = {};
    m_HasTransmissiveMaterials = false;

    Rendering::MeshGPURegistry* registry = m_MeshRegistry;
    if (!materials || !registry)
        return;

    m_EmitterMaterials.Refresh(*materials);
    {
        Rendering::MeshGPURegistry::TableScope scope(*registry);
        const uint64_t revision = registry->GetContentRevision();
        if (m_CachedRegistry != registry || m_CachedRegistryRevision != revision)
        {
            m_MeshSources.Clear();
            registry->ForEachKeyedEntry([&](const Rendering::MeshGPUKey& key,
                                            const Rendering::MeshGPUEntry& entry) {
                if (entry.gpuMeshIndex != ~0u)
                {
                    m_MeshSources.InsertOrAssign(
                        entry.gpuMeshIndex,
                        CachedMeshSource{key.assetGuid, key.submeshIndex, entry.cpuMesh});
                }
            });
            m_CachedRegistry = registry;
            m_CachedRegistryRevision = revision;
        }
    }

    std::vector<float> weights;
    float totalWeight = 0.0f;

    for (const Rendering::GPUInstance& inst : instances)
    {
        if (m_EmissiveTris.size() >= kMaxEmissiveTris)
            break;
        if ((inst.flags & Rendering::kInstanceFlagShadowsOnly) != 0u || inst.skinPaletteOffset != 0u)
            continue;
        if (!m_SceneAS->IsBlasReady(inst.meshIndex))
            continue;
        const DDGIEmitterMaterials::Emitter* emitter = m_EmitterMaterials.Find(inst.materialIndex);
        if (!emitter)
            continue;

        const float er = emitter->Emissive.Color.r;
        const float eg = emitter->Emissive.Color.g;
        const float eb = emitter->Emissive.Color.b;
        const float lum = 0.2126f * er + 0.7152f * eg + 0.0722f * eb;
        if (lum <= 1e-5f)
            continue;

        CachedMeshSource* found = m_MeshSources.Find(inst.meshIndex);
        if (!found)
            continue;
        CachedMeshSource& src = *found;
        std::shared_ptr<const Mesh> geometry = src.Geometry.lock();
        if (!geometry && !src.AssetGuid.IsNull() && EngineCore::GetInstance().IsInitialized())
        {
            auto owner = EngineCore::GetInstance().GetAssetManager().GetAsset(src.AssetGuid);
            const auto* model = dynamic_cast<const ModelAsset*>(owner.get());
            if (model && model->IsLoaded() && src.SubmeshIndex < model->GetMeshCount())
            {
                geometry = std::shared_ptr<const Mesh>(owner, &model->GetMesh(src.SubmeshIndex));
                src.Geometry = geometry;
            }
        }
        if (!geometry || geometry->PrimitiveTopology != MeshPrimitiveTopology::Triangles ||
            geometry->Vertices.size() < 3)
        {
            continue;
        }

        const Mathematics::Matrix4x4 worldMatrix =
            ComposeWorldModelMatrix(inst.transform, inst.sectorPacked[0], inst.sectorPacked[1]);
        const float* m = worldMatrix.Data();
        const auto xformPoint = [m](const Vertex& v) {
            return Mathematics::Vector3(m[0] * v.Position[0] + m[4] * v.Position[1] + m[8] * v.Position[2] + m[12],
                                        m[1] * v.Position[0] + m[5] * v.Position[1] + m[9] * v.Position[2] + m[13],
                                        m[2] * v.Position[0] + m[6] * v.Position[1] + m[10] * v.Position[2] + m[14]);
        };

        const bool indexed = !geometry->Indices.empty();
        const size_t count = indexed ? geometry->Indices.size() : geometry->Vertices.size();
        for (size_t i = 0; i + 2 < count && m_EmissiveTris.size() < kMaxEmissiveTris; i += 3)
        {
            const size_t i0 = indexed ? geometry->Indices[i] : i;
            const size_t i1 = indexed ? geometry->Indices[i + 1] : i + 1;
            const size_t i2 = indexed ? geometry->Indices[i + 2] : i + 2;
            if (i0 >= geometry->Vertices.size() || i1 >= geometry->Vertices.size() || i2 >= geometry->Vertices.size())
                continue;

            const Mathematics::Vector3 p0 = xformPoint(geometry->Vertices[i0]);
            const Mathematics::Vector3 p1 = xformPoint(geometry->Vertices[i1]);
            const Mathematics::Vector3 p2 = xformPoint(geometry->Vertices[i2]);
            const Mathematics::Vector3 e1 = p1 - p0;
            const Mathematics::Vector3 e2 = p2 - p0;
            const Mathematics::Vector3 c(e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z,
                                         e1.x * e2.y - e1.y * e2.x);
            const float area = 0.5f * std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z);
            if (!std::isfinite(area) || area <= 1e-8f)
                continue;

            EmissiveTriGPU tri{};
            tri.V0AndArea[0] = p0.x;
            tri.V0AndArea[1] = p0.y;
            tri.V0AndArea[2] = p0.z;
            tri.V0AndArea[3] = area;
            tri.E1AndPad[0] = e1.x;
            tri.E1AndPad[1] = e1.y;
            tri.E1AndPad[2] = e1.z;
            tri.E2AndPad[0] = e2.x;
            tri.E2AndPad[1] = e2.y;
            tri.E2AndPad[2] = e2.z;
            tri.EmissiveAndCdf[0] = er;
            tri.EmissiveAndCdf[1] = eg;
            tri.EmissiveAndCdf[2] = eb;

            const float w = area * lum;
            m_EmissiveTris.push_back(tri);
            weights.push_back(w);
            totalWeight += w;
        }
    }

    if (totalWeight > 1e-8f && !m_EmissiveTris.empty())
    {
        float running = 0.0f;
        for (size_t i = 0; i < m_EmissiveTris.size(); ++i)
        {
            running += weights[i];
            m_EmissiveTris[i].EmissiveAndCdf[3] = running / totalWeight;
        }
        m_EmissiveTris.back().EmissiveAndCdf[3] = 1.0f;
        m_EmissiveTotalWeight = totalWeight;
        uint64_t h = 14695981039346656037ull ^ m_EmissiveTris.size();
        h = FnvMix(h, m_EmissiveTris.data(), m_EmissiveTris.size() * sizeof(EmissiveTriGPU));
        m_EmissiveHash = h;
    }
    else
    {
        m_EmissiveTris.clear();
        m_EmissiveTotalWeight = 0.0f;
        m_EmissiveHash = 0;
    }
}

void PathTracingService::RebuildMaterialFlags(const MaterialSystem* materials)
{
    if (!materials)
    {
        m_MaterialFlags.clear();
        m_MaterialFlagsStamp = {};
        m_HasTransmissiveMaterials = false;
        return;
    }
    const MaterialRegistryStamp stamp = materials->GetRegistryStamp();
    if (stamp == m_MaterialFlagsStamp && !m_MaterialFlags.empty())
        return;
    m_MaterialFlagsStamp = stamp;
    m_MaterialFlags.clear();
    m_HasTransmissiveMaterials = false;
    materials->Registry().ForEach([this](const GUID&, const Material& mat) {
        const uint32_t slot = mat.GetGpuSceneMaterialIndex();
        if (slot == Material::kInvalidSSBOIndex)
            return;
        uint32_t flags = 0u;
        const auto kw = mat.GetVariantKey().materialKeywords;
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::Transmission) ||
            Rendering::HasKeyword(kw, Rendering::MaterialKeyword::TransmissionThick))
        {
            flags |= (1u << 0);
            m_HasTransmissiveMaterials = true;
        }
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::ClearCoat))
            flags |= (1u << 1);
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::CoatNormal))
            flags |= (1u << 2);
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::Sheen))
            flags |= (1u << 3);
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::Fuzz))
            flags |= (1u << 4);
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::Iridescence))
            flags |= (1u << 5);
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::Subsurface))
            flags |= (1u << 6);
        if (slot >= m_MaterialFlags.size())
            m_MaterialFlags.resize(slot + 1u, 0u);
        m_MaterialFlags[slot] = flags;
    });
}

void PathTracingService::LoadShaders()
{
    if (m_LoadAttempted || !m_Device)
        return;
    m_LoadAttempted = true;

    auto loadCompute = [this](const char* pkgPath, const char* debugName, Rendering::ComputePipelineId& outPipe,
                              std::unique_ptr<Rendering::ShaderMeta>& outMeta,
                              Rendering::DescriptorSetLayoutDesc& outLayout) {
        Rendering::ShaderPackage pkg{};
        std::string err;
        if (!Rendering::LoadShaderPkg(pkgPath, m_Device->PreferredShaderSource(), pkg, &err))
        {
            Logger::Log::Warning("PathTracingService: failed to load {}: {}", pkgPath, err);
            return;
        }
        auto itCs = pkg.stageBytes.find("cs");
        if (itCs == pkg.stageBytes.end() || itCs->second.empty())
        {
            Logger::Log::Warning("PathTracingService: {} missing cs stage", pkgPath);
            return;
        }
        outMeta = std::make_unique<Rendering::ShaderMeta>(std::move(pkg.meta));
        Rendering::ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(itCs->second));
        cd.DebugName = debugName;
        outLayout = Rendering::DescriptorSetLayoutDesc{};
        auto patch = [&](uint32_t setIdx, Rendering::DescriptorSetLayoutDesc& dsl) {
            if (setIdx == 0)
            {
                outLayout = dsl;
            }
            else if (setIdx == 1 && m_Device->GetCapabilities().supportsBindlessResources)
            {
                dsl = TextureService::GetBindlessTextureSetLayout(
                    std::max<uint32_t>(1u, m_Device->GetCapabilities().maxBindlessTextures));
            }
        };
        if (!Rendering::MaterialHelper::ApplyShaderMetaToComputeDesc(
                *m_Device, *outMeta, cd, Rendering::MaterialBuilder::MergeMode::Auto, {true, 128}, patch, &err))
        {
            Logger::Log::Warning("PathTracingService: layout reflection failed for {}: {}", pkgPath, err);
            outMeta.reset();
            return;
        }
        outPipe = m_Device->InternComputePipeline(std::move(cd));
    };

    loadCompute("Shaders/path_trace.shaderpkg", "PathTracing.Trace", m_TracePipeline, m_TraceMeta, m_TraceSet0Layout);
    loadCompute("Shaders/path_trace_denoise.shaderpkg", "PathTracing.Denoise", m_DenoisePipeline, m_DenoiseMeta,
                m_DenoiseSet0Layout);
    loadCompute("Shaders/path_trace_env_cdf.shaderpkg", "PathTracing.EnvCdf", m_EnvCdfPipeline, m_EnvCdfMeta,
                m_EnvCdfSet0Layout);
    loadCompute("Shaders/path_trace_cache_decay.shaderpkg", "PathTracing.CacheDecay", m_CacheDecayPipeline,
                m_CacheDecayMeta, m_CacheDecaySet0Layout);
    loadCompute("Shaders/path_trace_wf_raygen.shaderpkg", "PathTracing.WF.RayGen", m_WfRayGenPipeline, m_WfRayGenMeta,
                m_WfRayGenSet0Layout);
    loadCompute("Shaders/path_trace_wf_prep.shaderpkg", "PathTracing.WF.Prep", m_WfPrepPipeline, m_WfPrepMeta,
                m_WfPrepSet0Layout);
    loadCompute("Shaders/path_trace_wf_diffuse.shaderpkg", "PathTracing.WF.Diffuse", m_WfDiffusePipeline,
                m_WfDiffuseMeta, m_WfDiffuseSet0Layout);
    loadCompute("Shaders/path_trace_wf_glossy.shaderpkg", "PathTracing.WF.Glossy", m_WfGlossyPipeline, m_WfGlossyMeta,
                m_WfGlossySet0Layout);
    loadCompute("Shaders/path_trace_wf_delta.shaderpkg", "PathTracing.WF.Delta", m_WfDeltaPipeline, m_WfDeltaMeta,
                m_WfDeltaSet0Layout);
    loadCompute("Shaders/path_trace_wf_resolve.shaderpkg", "PathTracing.WF.Resolve", m_WfResolvePipeline,
                m_WfResolveMeta, m_WfResolveSet0Layout);

    if (!m_PointSampler.IsValid())
        m_PointSampler = m_Device->CreateSampler(Rendering::SamplerDesc::PointClamp("PathTracing.PointClamp"));
}

void PathTracingService::SetExtraInstances(std::vector<Rendering::GPUInstance> extraInstances)
{
    m_ExtraInstances = std::move(extraInstances);
}

void PathTracingService::SetOutdoorOverride(const PathTracingOutdoorDesc* outdoorDesc)
{
    if (outdoorDesc)
    {
        m_HasOutdoorOverride = true;
        m_OutdoorOverride = *outdoorDesc;
        m_OutdoorActive = outdoorDesc->HasTerrain || outdoorDesc->HasWater;
    }
    else
    {
        m_HasOutdoorOverride = false;
        m_OutdoorOverride = {};
    }
}

void PathTracingService::Schedule(Rendering::RenderGraph::RGFrame& frame,
                                  uint64_t sceneEpoch,
                                  const MaterialSystem* materials,
                                  Rendering::BufferHandle skinPaletteBuffer,
                                  uint64_t skinPaletteBytes)
{
    if (!m_Backend || !m_SceneAS || !m_GpuScene)
        return;
    if (!m_TlasSlot.IsValid())
        m_TlasSlot = m_SceneAS->AcquireTlasChannel("PathTracer");
    if (!m_TlasSlot.IsValid())
        return;

    TickDeferredReclaim();
    LoadShaders();

    if (m_TlasBuildExecuted)
    {
        if (m_TlasBuildExecuted->load(std::memory_order_acquire))
        {
            m_TlasContentValid = true;
            m_BuiltInstanceHash = m_PendingTlasHash;
        }
        m_TlasBuildExecuted.reset();
    }

    const std::vector<Rendering::GPUInstance>& instances = m_GpuScene->GetInstances();

    DDGISkinnedGeometry::TickResult skinned;
    bool hasSkinnedInstances = false;
    for (const Rendering::GPUInstance& inst : instances)
    {
        if ((inst.flags & Rendering::kInstanceFlagShadowsOnly) == 0u && inst.skinPaletteOffset != 0u)
        {
            hasSkinnedInstances = true;
            break;
        }
    }
    if (hasSkinnedInstances && skinPaletteBuffer.IsValid() && skinPaletteBytes > 0u && m_MeshRegistry != nullptr)
    {
        if (!m_SkinnedGeometry)
        {
            m_SkinnedGeometry = std::make_unique<DDGISkinnedGeometry>(m_Device, m_MeshRegistry, m_SceneAS);
        }
        skinned = m_SkinnedGeometry->Tick(frame, instances, skinPaletteBuffer, skinPaletteBytes,
                                          /*hardwareLane=*/true);
    }
    else if (m_SkinnedGeometry)
    {
        m_SkinnedGeometry->RetireAll();
    }
    const bool skinnedActive = !skinned.Builds.empty() || !skinned.TlasRows.empty();
    m_TickSkinnedRowMapBuffer = skinned.RowMapBuffer;
    m_TickSkinnedRowMapOffset = skinned.RowMapOffset;
    m_TickSkinnedRowMapBytes = skinned.RowMapBytes;
    m_TickSkinnedGeomRowsBuffer = skinned.GeomRowsBuffer;
    m_TickSkinnedGeomRowsOffset = skinned.GeomRowsOffset;
    m_TickSkinnedGeomRowsBytes = skinned.GeomRowsBytes;

    const bool anyBecameReady = m_SceneAS->BlasBecameReadyThisFrame();
    std::shared_ptr<SceneAccelerationStructureService::BuildConfirmToken> blasConfirmToken;
    std::vector<SceneAccelerationStructureService::PendingBlasBuild> builds =
        m_SceneAS->CollectPendingBuilds(blasConfirmToken);

    const bool epochChanged = !m_HaveSceneEpoch || sceneEpoch != m_LastSceneEpoch;
    m_HaveSceneEpoch = true;
    m_LastSceneEpoch = sceneEpoch;
    const bool hadExtra =
        m_ActiveInstanceBuffer.IsValid() && m_ActiveInstanceBuffer.id != m_GpuScene->GetInstanceBuffer().id;
    const bool needRefresh = epochChanged || anyBecameReady || !m_TlasContentValid || skinnedActive ||
                             !m_ExtraInstances.empty() || hadExtra;
    if (!needRefresh && builds.empty())
        return;

    bool doTlasBuild = false;
    uint32_t count = 0;
    uint64_t refreshHash = 0;
    if (needRefresh)
    {
        m_InstanceScratch.clear();
        m_InstanceScratch.reserve(instances.size() + m_ExtraInstances.size());

        auto pushInstance = [&](uint32_t instanceIdx, const Rendering::GPUInstance& inst, uint64_t blasAddress) {
            const Mathematics::Matrix4x4 worldMatrix =
                ComposeWorldModelMatrix(inst.transform, inst.sectorPacked[0], inst.sectorPacked[1]);
            const float* elements = worldMatrix.Data();
            bool sane = std::isfinite(inst.boundingRadius) && inst.boundingRadius < kMaxSaneWorldUnits;
            for (int f = 0; f < 16 && sane; ++f)
                sane = std::isfinite(elements[f]) && std::fabs(elements[f]) < kMaxSaneWorldUnits;
            if (!sane)
                return;

            Rendering::TlasInstanceData dst{};
            for (uint32_t r = 0; r < 3; ++r)
                for (uint32_t c = 0; c < 4; ++c)
                    dst.Transform[r * 4 + c] = elements[c * 4 + r];
            dst.CustomIndexAndMask = (instanceIdx & 0x00FFFFFFu) | (0xFFu << 24);
            dst.SbtOffsetAndFlags = (ResolveTlasInstanceFlags(materials, inst.materialIndex) & 0xFFu) << 24;
            dst.BlasAddress = blasAddress;
            m_InstanceScratch.push_back(dst);
        };

        for (uint32_t i = 0; i < instances.size(); ++i)
        {
            const Rendering::GPUInstance& inst = instances[i];
            if ((inst.flags & Rendering::kInstanceFlagShadowsOnly) != 0u)
                continue;
            if (inst.skinPaletteOffset != 0u)
                continue;
            const uint64_t blasAddress = m_SceneAS->GetBlasAddress(inst.meshIndex);
            if (blasAddress == 0)
                continue;
            pushInstance(i, inst, blasAddress);
        }

        for (const DDGISkinnedGeometry::SkinnedTlasRow& row : skinned.TlasRows)
        {
            if (row.InstanceIndex >= instances.size() || row.BlasAddress == 0)
                continue;
            const Rendering::GPUInstance& inst = instances[row.InstanceIndex];
            if ((inst.flags & Rendering::kInstanceFlagShadowsOnly) != 0u)
                continue;
            pushInstance(row.InstanceIndex, inst, row.BlasAddress);
        }

        const uint32_t extraBase = static_cast<uint32_t>(instances.size());
        for (uint32_t ei = 0; ei < m_ExtraInstances.size(); ++ei)
        {
            const Rendering::GPUInstance& inst = m_ExtraInstances[ei];
            const uint64_t blasAddress = m_SceneAS->GetBlasAddress(inst.meshIndex);
            if (blasAddress == 0)
                continue;
            pushInstance(extraBase + ei, inst, blasAddress);
        }

        RebuildEmissiveTriangles(instances, materials);
        RebuildMaterialFlags(materials);

        count = static_cast<uint32_t>(m_InstanceScratch.size());
        m_LastInstanceCount = count;

        refreshHash = 1469598103934665603ull ^ count;
        refreshHash = FnvMix(refreshHash, m_InstanceScratch.data(), count * sizeof(Rendering::TlasInstanceData));
        if (!m_ExtraInstances.empty())
            refreshHash = FnvMix(refreshHash, m_ExtraInstances.data(), m_ExtraInstances.size() * sizeof(Rendering::GPUInstance));
        doTlasBuild = !m_TlasContentValid || refreshHash != m_BuiltInstanceHash;

        if (m_ExtraInstances.empty())
        {
            if (m_ActiveInstanceBuffer.IsValid() && m_ActiveInstanceBuffer.id != m_GpuScene->GetInstanceBuffer().id)
                m_RetiredInstanceBuffers.push_back(RetiredInstanceBuffer{m_ActiveInstanceBuffer, m_FrameClock});
            m_ActiveInstanceBuffer = {};
            m_ActiveInstanceBytes = 0u;
        }
        else if (doTlasBuild || !m_ActiveInstanceBuffer.IsValid() ||
                 m_ActiveInstanceBuffer.id == m_GpuScene->GetInstanceBuffer().id)
        {
            const size_t totalCount = instances.size() + m_ExtraInstances.size();
            const size_t totalBytes = std::max<size_t>(totalCount * sizeof(Rendering::GPUInstance),
                                                       sizeof(Rendering::GPUInstance));
            Rendering::BufferHandle newComb{};
            size_t newCombCap = 0u;
            if (EnsureOwnedBuffer(m_Device, newComb, newCombCap, totalBytes,
                                  static_cast<uint32_t>(Rendering::BufferUsage::Storage),
                                  Rendering::BufferMemoryUsage::Upload,
                                  Rendering::BufferCreateFlags::PersistentlyMapped,
                                  "PathTracing.CombinedInstances"))
            {
                if (void* mapped = m_Device->MapBuffer(newComb))
                {
                    if (!instances.empty())
                        std::memcpy(mapped, instances.data(), instances.size() * sizeof(Rendering::GPUInstance));
                    std::memcpy(static_cast<uint8_t*>(mapped) + instances.size() * sizeof(Rendering::GPUInstance),
                                m_ExtraInstances.data(), m_ExtraInstances.size() * sizeof(Rendering::GPUInstance));
                    if (m_ActiveInstanceBuffer.IsValid() &&
                        m_ActiveInstanceBuffer.id != m_GpuScene->GetInstanceBuffer().id)
                    {
                        m_RetiredInstanceBuffers.push_back(
                            RetiredInstanceBuffer{m_ActiveInstanceBuffer, m_FrameClock});
                    }
                    m_ActiveInstanceBuffer = newComb;
                    m_ActiveInstanceBytes = newCombCap;
                }
                else
                {
                    m_Device->DestroyBuffer(newComb);
                }
            }
        }
    }

    if (!doTlasBuild && builds.empty() && skinned.Builds.empty())
        return;

    Rendering::BufferHandle instanceBufferHandle{};
    if (doTlasBuild)
    {
        Rendering::BufferDesc instDesc{};
        instDesc.size = std::max<uint64_t>(count, 1u) * sizeof(Rendering::TlasInstanceData);
        instDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                               Rendering::BufferUsage::ShaderDeviceAddress);
        instDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        instDesc.flags = Rendering::BufferCreateFlags::PersistentlyMapped;
        instDesc.debugName = "PathTracing.TlasInstances";
        instanceBufferHandle = m_Device->CreateBuffer(instDesc);
        void* instanceMapped = instanceBufferHandle.IsValid() ? m_Device->MapBuffer(instanceBufferHandle) : nullptr;
        if (!instanceMapped)
        {
            if (instanceBufferHandle.IsValid())
                m_Device->DestroyBuffer(instanceBufferHandle);
            return;
        }
        m_RetiredInstanceBuffers.push_back(RetiredInstanceBuffer{instanceBufferHandle, m_FrameClock});
        if (count > 0)
            std::memcpy(instanceMapped, m_InstanceScratch.data(), count * sizeof(Rendering::TlasInstanceData));

        if (!m_Backend->PrepareTlas(m_TlasSlot, count))
            return;
        m_PendingTlasHash = refreshHash;
        m_TlasContentValid = false;
        m_TlasBuildExecuted = std::make_shared<std::atomic<bool>>(false);
    }

    Rendering::IAccelerationStructureBackend* backend = m_Backend;
    const Rendering::TlasSlotHandle tlasSlot = m_TlasSlot;
    const Rendering::BufferHandle instanceBuffer = instanceBufferHandle;
    const uint32_t instanceCount = count;
    const bool recordTlas = doTlasBuild;
    auto tlasExecuted = m_TlasBuildExecuted;
    auto blasBuilds =
        std::make_shared<std::vector<SceneAccelerationStructureService::PendingBlasBuild>>(std::move(builds));
    auto skinnedBuilds =
        std::make_shared<std::vector<DDGISkinnedGeometry::PendingSkinnedBuild>>(std::move(skinned.Builds));
    auto skinnedConfirm = skinned.ConfirmToken;

    const Rendering::RenderGraph::RGAccelerationStructure tlasRG =
        recordTlas ? frame.ImportAccelerationStructure("PathTracing.TLAS", tlasSlot)
                   : Rendering::RenderGraph::RGAccelerationStructure{};
    frame.AddPass(
        "PathTracing.ASBuild", Rendering::PassPhase::kEarlySetup,
        [skinnedBuilds, tlasRG](Rendering::RenderGraph::RGPassBuilder& p) {
            p.PreventCulling();
            if (tlasRG.IsValid())
                p.Write(tlasRG);
            for (const auto& b : *skinnedBuilds)
                if (b.SkinnedRG.IsValid())
                    p.Read(b.SkinnedRG, Rendering::RenderGraph::RGBufferRead::Storage);
        },
        [backend, blasBuilds, skinnedBuilds, skinnedConfirm, blasConfirmToken, tlasSlot, instanceBuffer,
         instanceCount, recordTlas, tlasExecuted](Rendering::RenderGraph::RGContext& ctx) {
            if (!ctx.Cmd)
                return;
            backend->RecordPreBuildBarrier(*ctx.Cmd);
            for (const auto& b : *blasBuilds)
                backend->RecordBlasBuild(*ctx.Cmd, b.Handle, b.Geometry);
            if (skinnedBuilds->size() > 1)
            {
                std::vector<Rendering::BlasBuildRequest> requests;
                requests.reserve(skinnedBuilds->size());
                for (const auto& b : *skinnedBuilds)
                    requests.push_back({b.Handle, b.Geometry, b.PreferUpdate});
                backend->RecordBlasBuildBatch(*ctx.Cmd, requests);
            }
            else
            {
                for (const auto& b : *skinnedBuilds)
                {
                    const Rendering::BlasBuildRequest req{b.Handle, b.Geometry, b.PreferUpdate};
                    backend->RecordBlasBuildBatch(*ctx.Cmd, std::span(&req, 1));
                }
            }
            if (recordTlas)
            {
                backend->RecordTlasBuild(*ctx.Cmd, tlasSlot, instanceBuffer, 0, instanceCount);
                if (tlasExecuted)
                    tlasExecuted->store(true, std::memory_order_release);
            }
            if (blasConfirmToken)
                blasConfirmToken->MarkExecuted();
            if (skinnedConfirm)
                skinnedConfirm->store(true, std::memory_order_release);
        });
}

bool PathTracingService::CanDeclarePass() const
{
    return m_Device && m_Backend && m_SceneAS && m_GpuScene && m_TlasSlot.IsValid() && m_TlasContentValid &&
           m_Backend->IsTlasBuilt(m_TlasSlot) && m_Backend->GetTlasDeviceAddress(m_TlasSlot) != 0 &&
           (m_LastInstanceCount > 0 || m_OutdoorActive) && m_TracePipeline.IsValid() && m_TraceMeta != nullptr &&
           m_PointSampler.IsValid();
}

bool PathTracingService::AllWavefrontPipelinesReady() const
{
    return m_WfRayGenPipeline.IsValid() && m_WfRayGenMeta && m_WfPrepPipeline.IsValid() && m_WfPrepMeta &&
           m_WfDiffusePipeline.IsValid() && m_WfDiffuseMeta && m_WfGlossyPipeline.IsValid() && m_WfGlossyMeta &&
           m_WfDeltaPipeline.IsValid() && m_WfDeltaMeta && m_WfResolvePipeline.IsValid() && m_WfResolveMeta;
}

bool PathTracingService::EnsureWavefrontBuffers(ViewBuffers& vb, uint32_t width, uint32_t height)
{
    const size_t totalPx = std::max<size_t>(1u, static_cast<size_t>(width) * static_cast<size_t>(height));
    const uint32_t storageUsage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
    const uint32_t counterUsage =
        storageUsage | static_cast<uint32_t>(Rendering::BufferUsage::Indirect);
    auto alloc = [&](Rendering::BufferHandle& buf, size_t& cap, size_t needed, uint32_t usage, const char* name) {
        return EnsureOwnedBuffer(m_Device, buf, cap, std::max<size_t>(needed, 128u), usage,
                                 Rendering::BufferMemoryUsage::DeviceLocal, Rendering::BufferCreateFlags::None, name);
    };
    return alloc(vb.WfCountersBuf, vb.WfCountersBytes, 8u * 16u, counterUsage, "PathTracing.WF.Counters") &&
           alloc(vb.WfStateBuf, vb.WfStateBytes, totalPx * 13u * 16u, storageUsage, "PathTracing.WF.State") &&
           alloc(vb.WfRayPoolBuf, vb.WfRayPoolBytes, totalPx * 4u * 16u, storageUsage, "PathTracing.WF.RayPool") &&
           alloc(vb.WfQueuesBuf, vb.WfQueuesBytes, totalPx * 6u * sizeof(uint32_t), storageUsage,
                 "PathTracing.WF.Queues");
}

void PathTracingService::RequestPipelinesAhead(const ResolvedPathTracingSettings& settings)
{
    if (!m_Device || !settings.Enabled)
        return;
    LoadShaders();
    if (m_TracePipeline.IsValid())
        m_Device->RequestComputePipeline(m_TracePipeline);
    if (settings.Denoise && settings.DenoiseStrength > 1e-4f && m_DenoisePipeline.IsValid())
        m_Device->RequestComputePipeline(m_DenoisePipeline);
    if (m_EnvCdfPipeline.IsValid())
        m_Device->RequestComputePipeline(m_EnvCdfPipeline);
    if (settings.RadianceCache && m_CacheDecayPipeline.IsValid())
        m_Device->RequestComputePipeline(m_CacheDecayPipeline);
    if (settings.WavefrontSorting)
    {
        for (Rendering::ComputePipelineId pid :
             {m_WfRayGenPipeline, m_WfPrepPipeline, m_WfDiffusePipeline, m_WfGlossyPipeline, m_WfDeltaPipeline,
              m_WfResolvePipeline})
        {
            if (pid.IsValid())
                m_Device->RequestComputePipeline(pid);
        }
    }
    if (!m_SkinnedGeometry && m_MeshRegistry != nullptr)
        m_SkinnedGeometry = std::make_unique<DDGISkinnedGeometry>(m_Device, m_MeshRegistry, m_SceneAS);
    if (m_SkinnedGeometry)
        m_SkinnedGeometry->RequestPipelineAhead();
}

PathTracingService::ViewBuffers* PathTracingService::EnsureViewBuffers(uint32_t viewId, uint32_t width,
                                                                       uint32_t height, bool& outResized)
{
    outResized = false;
    ViewBuffers& vb = m_ViewBuffers.GetOrInsert(viewId);
    const size_t pixelBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u * sizeof(float);
    const size_t splitBytes = pixelBytes * 2u;    // diffuse + specular vec4 pairs per pixel
    const size_t guideBytes = pixelBytes * 3u;    // (N,depth), (diffAlbedo,roughness), (specAlbedo,specRough)
    const size_t reservoirBytes = pixelBytes * 2u; // 2 vec4s (32 bytes) per pixel
    const size_t giReservoirBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 48u; // GE_PTGiReservoir (3 vec4s)

    auto ensureStorage = [this](Rendering::BufferHandle& buf, size_t& cap, size_t needed, const char* dbgName,
                                bool& changed) {
        return EnsureOwnedBuffer(m_Device, buf, cap, needed,
                                 static_cast<uint32_t>(Rendering::BufferUsage::Storage),
                                 Rendering::BufferMemoryUsage::DeviceLocal, Rendering::BufferCreateFlags::None,
                                 dbgName, &changed);
    };

    bool resized = (vb.Width != width || vb.Height != height);
    const char* accumNames[2] = {"PathTracing.Accum0", "PathTracing.Accum1"};
    const char* guideNames[2] = {"PathTracing.Guide0", "PathTracing.Guide1"};
    const char* momentsNames[2] = {"PathTracing.Moments0", "PathTracing.Moments1"};
    const char* reservoirNames[2] = {"PathTracing.Reservoir0", "PathTracing.Reservoir1"};
    const char* giReservoirNames[2] = {"PathTracing.GiReservoir0", "PathTracing.GiReservoir1"};
    for (int slot = 0; slot < 2; ++slot)
    {
        if (!ensureStorage(vb.AccumBuf[slot], vb.AccumBytes[slot], splitBytes, accumNames[slot], resized) ||
            !ensureStorage(vb.GuideBuf[slot], vb.GuideBytes[slot], guideBytes, guideNames[slot], resized) ||
            !ensureStorage(vb.MomentsBuf[slot], vb.MomentsBytes[slot], splitBytes, momentsNames[slot], resized) ||
            !ensureStorage(vb.ReservoirBuf[slot], vb.ReservoirBytes[slot], reservoirBytes, reservoirNames[slot],
                           resized) ||
            !ensureStorage(vb.GiReservoirBuf[slot], vb.GiReservoirBytes[slot], giReservoirBytes,
                           giReservoirNames[slot], resized))
        {
            return nullptr;
        }
    }
    if (!ensureStorage(vb.DenoisePingBuf, vb.DenoisePingBytes, splitBytes, "PathTracing.DenoisePing", resized) ||
        !ensureStorage(vb.DenoisePongBuf, vb.DenoisePongBytes, splitBytes, "PathTracing.DenoisePong", resized))
    {
        return nullptr;
    }

    vb.Width = width;
    vb.Height = height;
    outResized = resized;
    if (resized)
    {
        vb.AccumulatedSamples = 0u;
        vb.HasPrevCamera = false;
    }
    return &vb;
}

Rendering::RenderGraph::RGTexture PathTracingService::DeclareViewPass(
    RenderServices& services,
    Rendering::RenderGraph::RGFrame& frame,
    uint32_t viewId,
    uint64_t worldId,
    Rendering::RenderGraph::RGTexture sourceHdr,
    Rendering::RenderGraph::RGTexture outputHdr,
    const Pipeline::PipelineBufferBindingRG& exposure,
    const Rendering::CameraData& cam,
    const ResolvedPathTracingSettings& settings,
    Rendering::RenderGraph::RGTexture sceneDepth,
    Rendering::RenderGraph::RGTexture motionVectors,
    Rendering::RenderGraph::RGTexture normalRoughness,
    Rendering::RenderGraph::RGTexture* outReactiveMask,
    Pipeline::PipelineBufferBindingRG heightFogParams,
    Rendering::RenderGraph::RGTexture skyBackdrop,
    const PathTracingOutdoorDesc* outdoorDesc)
{
    namespace RG = Rendering::RenderGraph;

    if (outReactiveMask)
        *outReactiveMask = {};

    const PathTracingOutdoorDesc effectiveOutdoor =
        m_HasOutdoorOverride ? m_OutdoorOverride : (outdoorDesc ? *outdoorDesc : PathTracingOutdoorDesc{});
    m_OutdoorActive = effectiveOutdoor.HasTerrain || effectiveOutdoor.HasWater;

    if (!CanDeclarePass() || !sourceHdr.IsValid() || !outputHdr.IsValid() || !exposure.IsValid())
        return sourceHdr;

    const auto& srcDesc = frame.Graph().ResourceDesc(sourceHdr.Id);
    const uint32_t width = srcDesc.Width;
    const uint32_t height = srcDesc.Height;
    if (width == 0 || height == 0)
        return sourceHdr;

    const bool useCombinedInst =
        m_ActiveInstanceBuffer.IsValid() && m_ActiveInstanceBuffer.id != m_GpuScene->GetInstanceBuffer().id &&
        m_ActiveInstanceBytes > 0u;
    const Rendering::BufferHandle gpuInstanceBuffer =
        useCombinedInst ? m_ActiveInstanceBuffer : m_GpuScene->GetInstanceBuffer();
    const uint64_t gpuInstanceBytes =
        useCombinedInst ? m_ActiveInstanceBytes
                        : static_cast<uint64_t>(m_GpuScene->GetInstanceCapacity()) * sizeof(Rendering::GPUInstance);
    const Rendering::BufferHandle meshGeomBuffer = m_SceneAS->PublishMeshGeometry();
    const uint64_t meshGeomBytes = m_SceneAS->GetMeshGeometryCapacityBytes();
    const auto matParams = services.Materials().PackedMaterialParams();
    if (!gpuInstanceBuffer.IsValid() || gpuInstanceBytes == 0 || !meshGeomBuffer.IsValid() || meshGeomBytes == 0 ||
        !matParams.Buffer.IsValid() || matParams.Size == 0)
    {
        return sourceHdr;
    }

    bool buffersResized = false;
    ViewBuffers* vb = EnsureViewBuffers(viewId, width, height, buffersResized);
    if (!vb)
        return sourceHdr;

    // Pack world lights for NEE
    const auto worldLights = services.GetWorldLights(worldId);
    const uint32_t lightCount = static_cast<uint32_t>(worldLights.size());
    const uint32_t uploadLightSlots = std::max<uint32_t>(lightCount, 1u);
    auto lightAlloc = frame.AllocUpload(static_cast<uint64_t>(uploadLightSlots) * sizeof(PathTraceLightGPU), 256u);
    if (!lightAlloc.Valid())
        return sourceHdr;
    auto* packedLights = reinterpret_cast<PathTraceLightGPU*>(lightAlloc.Ptr);
    std::memset(lightAlloc.Ptr, 0, static_cast<size_t>(uploadLightSlots) * sizeof(PathTraceLightGPU));
    for (uint32_t i = 0; i < lightCount; ++i)
    {
        const ExtractedLight& in = worldLights[i];
        PathTraceLightGPU& dst = packedLights[i];
        const Mathematics::Vector3 posWS = in.positionWS - Mathematics::WorldPosition{};
        dst.PosAndRange[0] = posWS.x;
        dst.PosAndRange[1] = posWS.y;
        dst.PosAndRange[2] = posWS.z;
        dst.PosAndRange[3] = std::max(in.range, 0.001f);

        const float dx = in.directionWS[0];
        const float dy = in.directionWS[1];
        const float dz = in.directionWS[2];
        const float dLen = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dLen > 1e-6f)
        {
            dst.DirAndType[0] = dx / dLen;
            dst.DirAndType[1] = dy / dLen;
            dst.DirAndType[2] = dz / dLen;
        }
        else
        {
            dst.DirAndType[1] = -1.0f;
        }
        dst.DirAndType[3] = static_cast<float>(static_cast<uint32_t>(in.type));

        const float intensity = (in.castsLight != 0u) ? std::max(0.0f, in.intensity) : 0.0f;
        dst.ColorAndFalloff[0] = in.color[0] * intensity;
        dst.ColorAndFalloff[1] = in.color[1] * intensity;
        dst.ColorAndFalloff[2] = in.color[2] * intensity;
        dst.ColorAndFalloff[3] = static_cast<float>(static_cast<uint32_t>(in.falloff));

        const float inner = std::clamp(in.innerAngle, 0.0f, 3.1415926f);
        const float outer = std::clamp(in.outerAngle, 0.0f, 3.1415926f);
        dst.SpotAndShadow[0] = std::cos(std::min(inner, outer));
        dst.SpotAndShadow[1] = std::cos(std::max(inner, outer));
        dst.SpotAndShadow[2] = std::max(in.decay, 0.0f);
        dst.SpotAndShadow[3] = (in.castsShadows != 0u) ? 1.0f : 0.0f;

        if (in.type == Components::LightType::Area)
        {
            const float rx = in.rightWS[0];
            const float ry = in.rightWS[1];
            const float rz = in.rightWS[2];
            const float rLen = std::sqrt(rx * rx + ry * ry + rz * rz);
            if (rLen > 1e-6f)
            {
                dst.RightAndWidth[0] = rx / rLen;
                dst.RightAndWidth[1] = ry / rLen;
                dst.RightAndWidth[2] = rz / rLen;
            }
            else
            {
                dst.RightAndWidth[0] = 1.0f;
            }
            const float ux = in.upWS[0];
            const float uy = in.upWS[1];
            const float uz = in.upWS[2];
            const float uLen = std::sqrt(ux * ux + uy * uy + uz * uz);
            if (uLen > 1e-6f)
            {
                dst.UpAndHeight[0] = ux / uLen;
                dst.UpAndHeight[1] = uy / uLen;
                dst.UpAndHeight[2] = uz / uLen;
            }
            else
            {
                dst.UpAndHeight[1] = 1.0f;
            }
            if (in.areaShape == Components::AreaLightShape::Disc)
            {
                const float r = std::max(0.01f, in.areaRadius);
                dst.RightAndWidth[3] = r;
                dst.UpAndHeight[3] = -r;
            }
            else
            {
                dst.RightAndWidth[3] = std::max(0.01f, in.areaWidth);
                dst.UpAndHeight[3] = std::max(0.01f, in.areaHeight);
            }
        }
    }

    const uint32_t emissiveTriCount = static_cast<uint32_t>(m_EmissiveTris.size());
    const uint32_t uploadEmissiveSlots = std::max<uint32_t>(emissiveTriCount, 1u);
    const uint64_t emissiveBytes = static_cast<uint64_t>(uploadEmissiveSlots) * sizeof(EmissiveTriGPU);
    auto emissiveAlloc = frame.AllocUpload(emissiveBytes, 256u);
    if (!emissiveAlloc.Valid())
        return sourceHdr;
    std::memset(emissiveAlloc.Ptr, 0, emissiveBytes);
    if (emissiveTriCount > 0u)
        std::memcpy(emissiveAlloc.Ptr, m_EmissiveTris.data(), emissiveTriCount * sizeof(EmissiveTriGPU));

    Rendering::BufferHandle skinnedRowMapBuf = m_TickSkinnedRowMapBuffer;
    uint64_t skinnedRowMapOffset = m_TickSkinnedRowMapOffset;
    uint64_t skinnedRowMapBytes = m_TickSkinnedRowMapBytes;
    uint32_t skinnedRowMapCount = 0u;
    if (skinnedRowMapBuf.IsValid() && skinnedRowMapBytes >= sizeof(uint32_t))
    {
        skinnedRowMapCount = static_cast<uint32_t>(skinnedRowMapBytes / sizeof(uint32_t));
    }
    else
    {
        auto rowMapFallback = frame.AllocUpload<uint32_t>();
        if (!rowMapFallback.Valid())
            return sourceHdr;
        *rowMapFallback.Ptr = 0xFFFFFFFFu;
        skinnedRowMapBuf = rowMapFallback.Buffer;
        skinnedRowMapOffset = rowMapFallback.Offset;
        skinnedRowMapBytes = sizeof(uint32_t);
    }

    Rendering::BufferHandle skinnedGeomRowsBuf = m_TickSkinnedGeomRowsBuffer;
    uint64_t skinnedGeomRowsOffset = m_TickSkinnedGeomRowsOffset;
    uint64_t skinnedGeomRowsBytes = m_TickSkinnedGeomRowsBytes;
    if (!skinnedGeomRowsBuf.IsValid() || skinnedGeomRowsBytes < sizeof(DummySkinnedGeomRowGPU))
    {
        auto geomRowFallback = frame.AllocUpload<DummySkinnedGeomRowGPU>();
        if (!geomRowFallback.Valid())
            return sourceHdr;
        *geomRowFallback.Ptr = DummySkinnedGeomRowGPU{};
        skinnedGeomRowsBuf = geomRowFallback.Buffer;
        skinnedGeomRowsOffset = geomRowFallback.Offset;
        skinnedGeomRowsBytes = sizeof(DummySkinnedGeomRowGPU);
    }

    const uint32_t matFlagCount = static_cast<uint32_t>(m_MaterialFlags.size());
    const uint32_t uploadMatFlagSlots = std::max<uint32_t>(matFlagCount, 1u);
    const uint64_t matFlagBytes = static_cast<uint64_t>(uploadMatFlagSlots) * sizeof(uint32_t);
    auto matFlagAlloc = frame.AllocUpload(matFlagBytes, 256u);
    if (!matFlagAlloc.Valid())
        return sourceHdr;
    std::memset(matFlagAlloc.Ptr, 0, matFlagBytes);
    if (matFlagCount > 0u)
        std::memcpy(matFlagAlloc.Ptr, m_MaterialFlags.data(), matFlagCount * sizeof(uint32_t));

    const Rendering::DescriptorSetHandle bindlessSet = services.Textures().BindlessTextureSet();
    const bool hasBindless = services.Textures().IsBindlessEnabled() && bindlessSet.IsValid();

    auto* ibl = services.GetFeature<ImageBasedLightingFeature>();
    const Rendering::TextureHandle prefilterCube = ibl ? ibl->GetPrefilterCube() : Rendering::TextureHandle{};
    const Rendering::TextureHandle irrCube = ibl ? ibl->GetIrradianceCube() : Rendering::TextureHandle{};
    const bool usePrefilter = prefilterCube.IsValid() && ibl->GetPrefilterMipCount() > 0u;
    const Rendering::TextureHandle iblCube = usePrefilter ? prefilterCube : irrCube;
    const char* iblImportName = usePrefilter ? "IBL_Prefilter" : "IBL_Irradiance";
    const uint32_t iblMips = usePrefilter ? ibl->GetPrefilterMipCount() : 1u;
    const uint32_t iblMaxMip = usePrefilter ? ibl->GetPrefilterMaxMip() : 0u;
    const Rendering::SamplerHandle iblSampler = ibl ? ibl->GetCubeSampler() : Rendering::SamplerHandle{};
    const bool hasSkyCube = iblCube.IsValid() && iblSampler.IsValid();
    const Rendering::TextureHandle skyCube = hasSkyCube ? iblCube : services.Textures().GetDefaultBlackCubeTexture();
    const Rendering::SamplerHandle skySampler = hasSkyCube ? iblSampler : m_PointSampler;
    const Rendering::TextureHandle fallbackBlack = services.Textures().GetDefaultBlackTexture();
    if (!skyCube.IsValid() || !skySampler.IsValid() || !fallbackBlack.IsValid())
        return sourceHdr;

    const Mathematics::Matrix4x4 invProjM = Mathematics::Inverse(cam.proj);
    const Mathematics::Matrix4x4 invViewM = WorldFromView(cam);
    const Mathematics::Vector3 eye = CameraEye(cam) - Mathematics::WorldPosition{};
    const Mathematics::Matrix4x4 curViewProjM = cam.proj * Mathematics::Inverse(invViewM);

    const uint32_t maxBounces =
        static_cast<uint32_t>(std::clamp(settings.MaxBounces, Components::PathTracingEffect::kMaxBouncesMin,
                                         Components::PathTracingEffect::kMaxBouncesMax));
    const uint32_t spp =
        static_cast<uint32_t>(std::clamp(settings.SamplesPerPixel, Components::PathTracingEffect::kSamplesPerPixelMin,
                                         Components::PathTracingEffect::kSamplesPerPixelMax));
    const float skyIntensity = std::clamp(settings.SkyIntensity, 0.05f, Components::PathTracingEffect::kSkyIntensityMax);
    const float radianceClamp =
        std::clamp(settings.RadianceClamp, 1.0f, Components::PathTracingEffect::kRadianceClampMax);
    const uint64_t resetGen = m_ResetGeneration.load(std::memory_order_relaxed);
    const bool runDenoise = settings.Denoise && settings.DenoiseStrength > 1e-4f && m_DenoisePipeline.IsValid() &&
                            m_DenoiseMeta != nullptr;

    const uint32_t ptFeatureBits = (settings.RadianceCache ? 1u : 0u) |
                                   (settings.RestirGi ? 2u : 0u) |
                                   (settings.CheckerboardTracing ? 4u : 0u) |
                                   (settings.HybridGBufferPrimary ? 8u : 0u) |
                                   (settings.TemporalUpscale ? 16u : 0u) |
                                   (settings.WavefrontSorting ? 32u : 0u);

    uint64_t sceneHash = 14695981039346656037ull;
    sceneHash = FnvMix(sceneHash, &width, sizeof(width));
    sceneHash = FnvMix(sceneHash, &height, sizeof(height));
    sceneHash = FnvMix(sceneHash, &m_LastInstanceCount, sizeof(m_LastInstanceCount));
    sceneHash = FnvMix(sceneHash, packedLights, static_cast<size_t>(lightCount) * sizeof(PathTraceLightGPU));
    sceneHash = FnvMix(sceneHash, &maxBounces, sizeof(maxBounces));
    sceneHash = FnvMix(sceneHash, &skyIntensity, sizeof(skyIntensity));
    sceneHash = FnvMix(sceneHash, &radianceClamp, sizeof(radianceClamp));
    sceneHash = FnvMix(sceneHash, &m_EmissiveHash, sizeof(m_EmissiveHash));
    sceneHash = FnvMix(sceneHash, &resetGen, sizeof(resetGen));
    sceneHash = FnvMix(sceneHash, &ptFeatureBits, sizeof(ptFeatureBits));
    sceneHash = FnvMix(sceneHash, &effectiveOutdoor.HasTerrain, sizeof(effectiveOutdoor.HasTerrain));
    sceneHash = FnvMix(sceneHash, &effectiveOutdoor.HasWater, sizeof(effectiveOutdoor.HasWater));
    sceneHash = FnvMix(sceneHash, &effectiveOutdoor.WaterY, sizeof(effectiveOutdoor.WaterY));

    uint64_t cameraHash = 14695981039346656037ull;
    cameraHash = FnvMix(cameraHash, invViewM.Data(), sizeof(float) * 16u);
    cameraHash = FnvMix(cameraHash, cam.proj.Data(), sizeof(float) * 16u);

    const bool instancesChanged = (m_BuiltInstanceHash != vb->LastInstanceHash);
    const bool hardReset = !settings.Accumulate || buffersResized || !vb->HasPrevCamera ||
                           vb->AccumulatedSamples == 0u || sceneHash != vb->LastSceneHash ||
                           (!runDenoise && (cameraHash != vb->LastCameraHash || instancesChanged));
    const bool cameraMoved = !hardReset && (cameraHash != vb->LastCameraHash);
    const bool objectsMoved = !hardReset && instancesChanged;
    const bool anyMoved = cameraMoved || objectsMoved;
    if (hardReset)
        vb->AccumulatedSamples = 0u;

    const float baseInternalScale = std::clamp(
        settings.InternalResolutionScale,
        Components::PathTracingEffect::kInternalScaleMin,
        Components::PathTracingEffect::kInternalScaleMax);
    const float adaptiveScale =
        (anyMoved && runDenoise && settings.AdaptiveResolution)
            ? std::clamp(settings.InteractiveResolutionScale,
                         Components::PathTracingEffect::kInteractiveScaleMin,
                         Components::PathTracingEffect::kInteractiveScaleMax)
            : 1.0f;
    const float effectiveScale = std::min(baseInternalScale, adaptiveScale);
    const bool useSubRes = runDenoise && effectiveScale < 0.99f && width >= 64u && height >= 64u;
    const uint32_t traceW =
        useSubRes ? std::max(32u, static_cast<uint32_t>(std::lround(static_cast<float>(width) * effectiveScale)))
                  : width;
    const uint32_t traceH =
        useSubRes ? std::max(32u, static_cast<uint32_t>(std::lround(static_cast<float>(height) * effectiveScale)))
                  : height;
    const uint32_t prevTraceW = (!buffersResized && vb->PrevTraceWidth > 0u) ? vb->PrevTraceWidth : traceW;
    const uint32_t prevTraceH = (!buffersResized && vb->PrevTraceHeight > 0u) ? vb->PrevTraceHeight : traceH;

    constexpr size_t kEnvCdfFloats = 2084u;
    constexpr size_t kEnvCdfByteSize = kEnvCdfFloats * sizeof(float);
    if (!m_EnvCdfBuf.IsValid())
    {
        Rendering::BufferDesc cbd{};
        cbd.size = kEnvCdfByteSize;
        cbd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        cbd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        cbd.debugName = "PathTracing.EnvCdf";
        m_EnvCdfBuf = m_Device->CreateBuffer(cbd);
        m_EnvCdfBytes = m_EnvCdfBuf.IsValid() ? cbd.size : 0u;
    }
    if (!m_EnvCdfBuf.IsValid())
        return sourceHdr;

    constexpr size_t kRadCacheByteSize = static_cast<size_t>(kRadianceCacheEntries) * kRadianceCacheEntryBytes;
    if (!m_RadianceCacheBuf.IsValid())
    {
        Rendering::BufferDesc rcd{};
        rcd.size = kRadCacheByteSize;
        rcd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        rcd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        rcd.debugName = "PathTracing.RadianceCache";
        m_RadianceCacheBuf = m_Device->CreateBuffer(rcd);
        m_RadianceCacheBytes = m_RadianceCacheBuf.IsValid() ? rcd.size : 0u;
        m_RadianceCacheInitialized = false;
    }
    if (!m_RadianceCacheBuf.IsValid())
        return sourceHdr;

    const RG::RGTexture skyIrradianceRG =
        hasSkyCube ? frame.ImportExternalTexture(iblImportName, skyCube, Rendering::ResourceState::ShaderResource,
                                                 Rendering::TextureFormat::R16G16B16A16_FLOAT, iblMips,
                                                 ImageBasedLightingFeature::kNumCaptureFaces)
                   : RG::RGTexture{};
    const RG::RGBuffer envCdfRG = frame.ImportExternalBuffer("PathTracing.EnvCdf", m_EnvCdfBuf, m_EnvCdfBytes);
    const RG::RGBuffer radCacheRG =
        frame.ImportExternalBuffer("PathTracing.RadianceCache", m_RadianceCacheBuf, m_RadianceCacheBytes);

    const uint64_t iblBakeCount = ibl ? ibl->GetBakeCount() : 0ull;
    const uint64_t iblDigest = ibl ? ibl->GetLastBakedDigest() : 0ull;
    const uint64_t cubeKey = skyCube.id;
    const bool buildEnvCdf = hasSkyCube && m_EnvCdfPipeline.IsValid() && m_EnvCdfMeta != nullptr &&
                             (!m_EnvCdfValid || iblBakeCount != m_LastEnvCdfBakeCount ||
                              iblDigest != m_LastEnvCdfDigest || cubeKey != m_LastEnvCdfCubeKey);
    if (buildEnvCdf)
    {
        m_LastEnvCdfBakeCount = iblBakeCount;
        m_LastEnvCdfDigest = iblDigest;
        m_LastEnvCdfCubeKey = cubeKey;
        m_EnvCdfValid = true;
        frame.AddComputePass(
            "PathTracing.EnvCdf", Rendering::PassPhase::kEarlySetup,
            [&](RG::RGPassBuilder& p) {
                p.UsePipeline(m_EnvCdfPipeline);
                p.Read(skyIrradianceRG, RG::RGTextureRead::Sampled);
                p.Write(envCdfRG, RG::RGBufferWrite::Storage);
            },
            [this, skyCube, skySampler](RG::RGContext& ctx) {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl || !m_EnvCdfMeta || !m_EnvCdfBuf.IsValid())
                    return;
                Rendering::DescriptorSetDesc dsDesc{};
                dsDesc.layout = m_EnvCdfSet0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "PathTracing.EnvCdf.Set0";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;
                Rendering::NamedDescriptorWriter wd(dev, ds, *m_EnvCdfMeta, 0);
                bool ok = true;
                ok &= wd.TryAddCombinedImageSampler("uSkyCube", skyCube, skySampler);
                ok &= wd.TryAddStorageBuffer("PTEnvCdfOut", m_EnvCdfBuf, 0, m_EnvCdfBytes);
                if (!ok)
                    return;
                wd.Flush();
                const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_EnvCdfPipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0, ds, pipe);
                cl->Dispatch(1u, 1u, 1u);
            });
    }
    const bool useEnvCdf = hasSkyCube && m_EnvCdfValid;
    const bool useRadianceCache =
        settings.RadianceCache && m_RadianceCacheBuf.IsValid() && m_CacheDecayPipeline.IsValid() &&
        m_CacheDecayMeta != nullptr;
    const bool useRestirGi = settings.RestirGi && vb->GiReservoirBuf[0].IsValid() && vb->GiReservoirBuf[1].IsValid();
    const bool useCheckerboard = settings.CheckerboardTracing;
    const bool hasSceneDepth = settings.HybridGBufferPrimary && sceneDepth.IsValid();
    const bool hasMotionVectors = settings.HybridGBufferPrimary && motionVectors.IsValid();
    const bool hasNormalRoughness = settings.HybridGBufferPrimary && normalRoughness.IsValid();
    auto& tsrFeature = services.EnsureFeature<TemporalSuperResolutionFeature>();
    const bool useTsrUpscale = runDenoise && useSubRes && settings.TemporalUpscale &&
                               sceneDepth.IsValid() && tsrFeature.EnsureReady(*m_Device);

    const bool hasHeightFog = heightFogParams.IsValid();
    const bool hasSkyBackdrop = hasHeightFog && skyBackdrop.IsValid();
    Rendering::BufferHandle fogBuf = hasHeightFog ? heightFogParams.Buffer : Rendering::BufferHandle{};
    size_t fogOffset = hasHeightFog ? heightFogParams.Offset : 0u;
    size_t fogBytes = hasHeightFog ? heightFogParams.Size : sizeof(HeightFogParamsUBO);
    if (!hasHeightFog)
    {
        auto dummyFog = frame.AllocUpload<HeightFogParamsUBO>();
        if (!dummyFog.Valid())
            return sourceHdr;
        *dummyFog.Ptr = HeightFogParamsUBO{};
        fogBuf = dummyFog.Buffer;
        fogOffset = dummyFog.Offset;
    }
    const Mathematics::Matrix4x4 invViewRelM = Mathematics::Inverse(cam.viewRel);

    const uint32_t prevSlot = vb->HistoryIndex & 1u;
    const uint32_t curSlot = prevSlot ^ 1u;

    auto traceUb = frame.AllocUpload<TraceParamsUBO>();
    if (!traceUb.Valid())
        return sourceHdr;
    TraceParamsUBO ubo{};
    std::memcpy(ubo.InvProj, invProjM.Data(), sizeof(ubo.InvProj));
    std::memcpy(ubo.InvView, invViewM.Data(), sizeof(ubo.InvView));
    ubo.CameraPos[0] = eye.x;
    ubo.CameraPos[1] = eye.y;
    ubo.CameraPos[2] = eye.z;
    ubo.CameraPos[3] = 1.0f;
    const Mathematics::Matrix4x4& prevVp = vb->HasPrevCamera ? vb->PrevViewProj : curViewProjM;
    const Mathematics::Vector3& prevEye = vb->HasPrevCamera ? vb->PrevCameraPos : eye;
    std::memcpy(ubo.PrevViewProj, prevVp.Data(), sizeof(ubo.PrevViewProj));
    ubo.PrevCameraPos[0] = prevEye.x;
    ubo.PrevCameraPos[1] = prevEye.y;
    ubo.PrevCameraPos[2] = prevEye.z;
    ubo.PrevCameraPos[3] = 1.0f;
    ubo.ScalarParams[0] = skyIntensity;
    ubo.ScalarParams[1] = radianceClamp;
    ubo.ScalarParams[2] = hasSkyCube ? 1.0f : 0.0f;
    ubo.ScalarParams[3] = m_EmissiveTotalWeight;
    ubo.Dims[0] = traceW;
    ubo.Dims[1] = traceH;
    ubo.Dims[2] = m_LastInstanceCount;
    ubo.Dims[3] = lightCount;
    ubo.TraceCfg[0] = maxBounces;
    ubo.TraceCfg[1] = spp;
    ubo.TraceCfg[2] = ++vb->FrameIndex;
    ubo.TraceCfg[3] = emissiveTriCount;
    ubo.Flags[0] = hardReset ? 1u : 0u;
    ubo.Flags[1] = settings.Accumulate ? 1u : 0u;
    ubo.Flags[2] = (runDenoise ? 1u : 0u) | (useEnvCdf ? 2u : 0u) | (useRadianceCache ? 4u : 0u) |
                   (useRestirGi ? 8u : 0u) | (useCheckerboard ? 16u : 0u) | (hasSceneDepth ? 32u : 0u) |
                   (hasMotionVectors ? 64u : 0u) |
                   ((m_HasTransmissiveMaterials || effectiveOutdoor.HasWater) ? 128u : 0u) |
                   (hasNormalRoughness ? 256u : 0u);
    ubo.Flags[3] = (cameraMoved ? 1u : 0u) | (objectsMoved ? 2u : 0u);
    ubo.ExtraCounts[0] = skinnedRowMapCount;
    ubo.ExtraCounts[1] = hasBindless ? 1u : 0u;
    ubo.ExtraCounts[2] = matFlagCount;
    ubo.ExtraCounts[3] = iblMaxMip;
    ubo.PrevDims[0] = prevTraceW;
    ubo.PrevDims[1] = prevTraceH;
    ubo.PrevDims[2] = width;
    ubo.PrevDims[3] = height;
    ubo.CameraPosRel = Mathematics::Vector4(invViewRelM[3][0], invViewRelM[3][1], invViewRelM[3][2],
                                            hasHeightFog ? 1.0f : 0.0f);
    ubo.TerrainBoundsXZ = Mathematics::Vector4(effectiveOutdoor.TerrainCornerX, effectiveOutdoor.TerrainCornerZ,
                                               effectiveOutdoor.TerrainSizeX, effectiveOutdoor.TerrainSizeZ);
    ubo.TerrainHeightRange =
        Mathematics::Vector4(effectiveOutdoor.TerrainOriginY, effectiveOutdoor.TerrainHeightScale,
                             effectiveOutdoor.TerrainMinY, effectiveOutdoor.TerrainMaxY);
    ubo.TerrainTextures = {
        effectiveOutdoor.TerrainHeightBindless,
        effectiveOutdoor.TerrainNormalBindless,
        effectiveOutdoor.TerrainColorBindless,
        (effectiveOutdoor.HasTerrain ? 1u : 0u) | (effectiveOutdoor.TerrainHeightNormalized ? 2u : 0u) |
            (effectiveOutdoor.TerrainNormalBindless != 0u ? 4u : 0u) |
            (effectiveOutdoor.TerrainColorBindless != 0u ? 8u : 0u)};
    ubo.WaterPlane = Mathematics::Vector4(effectiveOutdoor.WaterY, effectiveOutdoor.WaterRoughness,
                                          effectiveOutdoor.WaterIor, effectiveOutdoor.HasWater ? 1.0f : 0.0f);
    ubo.WaterScatter = Mathematics::Vector4(effectiveOutdoor.WaterScatter.x, effectiveOutdoor.WaterScatter.y,
                                            effectiveOutdoor.WaterScatter.z, effectiveOutdoor.WaterAbsorption);
    ubo.WaterWaveParams = Mathematics::Vector4(effectiveOutdoor.WaterTime, effectiveOutdoor.WaterWaveAmplitude,
                                               effectiveOutdoor.WaterWaveFreq, effectiveOutdoor.WaterFoamStrength);
    *traceUb.Ptr = ubo;

    if (m_CacheDecayPipeline.IsValid() && m_CacheDecayMeta != nullptr && m_RadianceCacheBuf.IsValid() &&
        (useRadianceCache || !m_RadianceCacheInitialized))
    {
        auto decayUb = frame.AllocUpload<CacheDecayParamsUBO>();
        if (!decayUb.Valid())
            return sourceHdr;
        const bool cacheHardReset = hardReset || !m_RadianceCacheInitialized;
        m_RadianceCacheInitialized = true;
        CacheDecayParamsUBO decay{};
        decay.Params[0] = kRadianceCacheEntries;
        decay.Params[1] = ubo.TraceCfg[2];
        decay.Params[2] = cacheHardReset ? 1u : 0u;
        decay.Params[3] = anyMoved ? 1u : 0u;
        *decayUb.Ptr = decay;

        frame.AddComputePass(
            "PathTracing.CacheDecay", Rendering::PassPhase::kEarlySetup,
            [&](RG::RGPassBuilder& p) {
                p.UsePipeline(m_CacheDecayPipeline);
                p.Write(radCacheRG, RG::RGBufferWrite::Storage);
            },
            [this, decayUb](RG::RGContext& ctx) {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl || !m_CacheDecayMeta || !m_RadianceCacheBuf.IsValid())
                    return;
                Rendering::DescriptorSetDesc dsDesc{};
                dsDesc.layout = m_CacheDecaySet0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "PathTracing.CacheDecay.Set0";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;
                Rendering::NamedDescriptorWriter wd(dev, ds, *m_CacheDecayMeta, 0);
                bool ok = true;
                ok &= wd.TryAddUniformBuffer("PtCacheDecayParams", decayUb.Buffer, decayUb.Offset,
                                             sizeof(CacheDecayParamsUBO));
                ok &= wd.TryAddStorageBuffer("PTRadianceCacheBuffer", m_RadianceCacheBuf, 0, m_RadianceCacheBytes);
                if (!ok)
                {
                    if (!m_WarnedBindingMismatch)
                    {
                        m_WarnedBindingMismatch = true;
                        Logger::Log::Error(
                            "PathTracingService: descriptor name mismatch vs path_trace_cache_decay reflection");
                    }
                    return;
                }
                wd.Flush();
                const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_CacheDecayPipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0, ds, pipe);
                cl->Dispatch((kRadianceCacheEntries + 63u) / 64u, 1u, 1u);
            });
    }

    char prevAccumName[kRenderViewNameCapacity], prevGuideName[kRenderViewNameCapacity], prevMomName[kRenderViewNameCapacity];
    char curAccumName[kRenderViewNameCapacity], curGuideName[kRenderViewNameCapacity], curMomName[kRenderViewNameCapacity];
    char prevResName[kRenderViewNameCapacity], curResName[kRenderViewNameCapacity];
    char prevGiResName[kRenderViewNameCapacity], curGiResName[kRenderViewNameCapacity];
    char pingName[kRenderViewNameCapacity], pongName[kRenderViewNameCapacity];
    char passName[kRenderViewNameCapacity], dummyName[kRenderViewNameCapacity];
    FormatViewName(prevAccumName, prevSlot == 0u ? "PathTracing.Accum0.View" : "PathTracing.Accum1.View", viewId, "");
    FormatViewName(prevGuideName, prevSlot == 0u ? "PathTracing.Guide0.View" : "PathTracing.Guide1.View", viewId, "");
    FormatViewName(prevMomName, prevSlot == 0u ? "PathTracing.Mom0.View" : "PathTracing.Mom1.View", viewId, "");
    FormatViewName(prevResName, prevSlot == 0u ? "PathTracing.Res0.View" : "PathTracing.Res1.View", viewId, "");
    FormatViewName(prevGiResName, prevSlot == 0u ? "PathTracing.GiRes0.View" : "PathTracing.GiRes1.View", viewId, "");
    FormatViewName(curAccumName, curSlot == 0u ? "PathTracing.Accum0.View" : "PathTracing.Accum1.View", viewId, "");
    FormatViewName(curGuideName, curSlot == 0u ? "PathTracing.Guide0.View" : "PathTracing.Guide1.View", viewId, "");
    FormatViewName(curMomName, curSlot == 0u ? "PathTracing.Mom0.View" : "PathTracing.Mom1.View", viewId, "");
    FormatViewName(curResName, curSlot == 0u ? "PathTracing.Res0.View" : "PathTracing.Res1.View", viewId, "");
    FormatViewName(curGiResName, curSlot == 0u ? "PathTracing.GiRes0.View" : "PathTracing.GiRes1.View", viewId, "");
    FormatViewName(pingName, "PathTracing.DenoisePing.View", viewId, "");
    FormatViewName(pongName, "PathTracing.DenoisePong.View", viewId, "");

    const RG::RGBuffer prevAccumRG =
        frame.ImportExternalBuffer(prevAccumName, vb->AccumBuf[prevSlot], vb->AccumBytes[prevSlot]);
    const RG::RGBuffer prevGuideRG =
        frame.ImportExternalBuffer(prevGuideName, vb->GuideBuf[prevSlot], vb->GuideBytes[prevSlot]);
    const RG::RGBuffer prevMomRG =
        frame.ImportExternalBuffer(prevMomName, vb->MomentsBuf[prevSlot], vb->MomentsBytes[prevSlot]);
    const RG::RGBuffer prevResRG =
        frame.ImportExternalBuffer(prevResName, vb->ReservoirBuf[prevSlot], vb->ReservoirBytes[prevSlot]);
    const RG::RGBuffer prevGiResRG =
        frame.ImportExternalBuffer(prevGiResName, vb->GiReservoirBuf[prevSlot], vb->GiReservoirBytes[prevSlot]);
    const RG::RGBuffer accumRG =
        frame.ImportExternalBuffer(curAccumName, vb->AccumBuf[curSlot], vb->AccumBytes[curSlot]);
    const RG::RGBuffer guideRG =
        frame.ImportExternalBuffer(curGuideName, vb->GuideBuf[curSlot], vb->GuideBytes[curSlot]);
    const RG::RGBuffer momRG =
        frame.ImportExternalBuffer(curMomName, vb->MomentsBuf[curSlot], vb->MomentsBytes[curSlot]);
    const RG::RGBuffer resRG =
        frame.ImportExternalBuffer(curResName, vb->ReservoirBuf[curSlot], vb->ReservoirBytes[curSlot]);
    const RG::RGBuffer curGiResRG =
        frame.ImportExternalBuffer(curGiResName, vb->GiReservoirBuf[curSlot], vb->GiReservoirBytes[curSlot]);
    const RG::RGBuffer pingRG = frame.ImportExternalBuffer(pingName, vb->DenoisePingBuf, vb->DenoisePingBytes);
    const RG::RGBuffer pongRG = frame.ImportExternalBuffer(pongName, vb->DenoisePongBuf, vb->DenoisePongBytes);
    const RG::RGAccelerationStructure tlasRG = frame.ImportAccelerationStructure("PathTracing.TLAS", m_TlasSlot);

    RG::RGTexture dummyOutRG{};
    if (runDenoise)
    {
        FormatViewName(dummyName, "PathTracing.DummyOut.View", viewId, "");
        Rendering::TextureDesc dd{};
        dd.width = 1u;
        dd.height = 1u;
        dd.depth = 1u;
        dd.mipLevels = 1u;
        dd.arrayLayers = 1u;
        dd.sampleCount = 1u;
        dd.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
        dd.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                         Rendering::TextureUsage::ShaderResource);
        dd.debugName = dummyName;
        dummyOutRG = frame.ImportPersistentTexture(dummyName, dd);
        if (!dummyOutRG.IsValid())
            return sourceHdr;
    }

    const RG::RGTexture traceWriteTex = runDenoise ? dummyOutRG : outputHdr;

    const uint32_t gxTrace = (traceW + 7u) / 8u;
    const uint32_t gyTrace = (traceH + 3u) / 4u;
    const uint32_t gxFull = (width + 7u) / 8u;
    const uint32_t gyFull = (height + 3u) / 4u;
    const uint64_t lightBytes = static_cast<uint64_t>(uploadLightSlots) * sizeof(PathTraceLightGPU);

    const bool useWavefront =
        settings.WavefrontSorting && AllWavefrontPipelinesReady() && spp <= 4u &&
        EnsureWavefrontBuffers(*vb, traceW, traceH);

    PtDispatchArgs commonArgs{};
    commonArgs.TraceUbBuf = traceUb.Buffer;
    commonArgs.TraceUbOffset = traceUb.Offset;
    commonArgs.LightBuf = lightAlloc.Buffer;
    commonArgs.LightOffset = lightAlloc.Offset;
    commonArgs.LightBytes = lightBytes;
    commonArgs.EmissiveBuf = emissiveAlloc.Buffer;
    commonArgs.EmissiveOffset = emissiveAlloc.Offset;
    commonArgs.EmissiveBytes = emissiveBytes;
    commonArgs.MatFlagBuf = matFlagAlloc.Buffer;
    commonArgs.MatFlagOffset = matFlagAlloc.Offset;
    commonArgs.MatFlagBytes = matFlagBytes;
    commonArgs.SkinnedRowMapBuf = skinnedRowMapBuf;
    commonArgs.SkinnedRowMapOffset = skinnedRowMapOffset;
    commonArgs.SkinnedRowMapBytes = skinnedRowMapBytes;
    commonArgs.SkinnedGeomRowsBuf = skinnedGeomRowsBuf;
    commonArgs.SkinnedGeomRowsOffset = skinnedGeomRowsOffset;
    commonArgs.SkinnedGeomRowsBytes = skinnedGeomRowsBytes;
    commonArgs.BindlessSet = bindlessSet;
    commonArgs.Exposure = exposure;
    commonArgs.GpuInstanceBuf = gpuInstanceBuffer;
    commonArgs.GpuInstanceBytes = gpuInstanceBytes;
    commonArgs.MeshGeomBuf = meshGeomBuffer;
    commonArgs.MeshGeomBytes = meshGeomBytes;
    commonArgs.MatParamsBuf = matParams.Buffer;
    commonArgs.MatParamsOffset = matParams.Offset;
    commonArgs.MatParamsSize = matParams.Size;
    commonArgs.SkyCube = skyCube;
    commonArgs.SkySampler = skySampler;
    commonArgs.FallbackBlack = fallbackBlack;
    commonArgs.HasSceneDepth = hasSceneDepth;
    commonArgs.HasMotionVectors = hasMotionVectors;
    commonArgs.HasNormalRoughness = hasNormalRoughness;
    commonArgs.SceneDepth = sceneDepth;
    commonArgs.MotionVectors = motionVectors;
    commonArgs.NormalRoughness = normalRoughness;
    commonArgs.SourceHdr = sourceHdr;
    commonArgs.TraceWriteTex = traceWriteTex;
    commonArgs.PrevAccumBuf = vb->AccumBuf[prevSlot];
    commonArgs.PrevAccumBytes = vb->AccumBytes[prevSlot];
    commonArgs.PrevGuideBuf = vb->GuideBuf[prevSlot];
    commonArgs.PrevGuideBytes = vb->GuideBytes[prevSlot];
    commonArgs.PrevMomBuf = vb->MomentsBuf[prevSlot];
    commonArgs.PrevMomBytes = vb->MomentsBytes[prevSlot];
    commonArgs.PrevResBuf = vb->ReservoirBuf[prevSlot];
    commonArgs.PrevResBytes = vb->ReservoirBytes[prevSlot];
    commonArgs.PrevGiResBuf = vb->GiReservoirBuf[prevSlot];
    commonArgs.PrevGiResBytes = vb->GiReservoirBytes[prevSlot];
    commonArgs.AccumBuf = vb->AccumBuf[curSlot];
    commonArgs.AccumBytes = vb->AccumBytes[curSlot];
    commonArgs.GuideBuf = vb->GuideBuf[curSlot];
    commonArgs.GuideBytes = vb->GuideBytes[curSlot];
    commonArgs.MomBuf = vb->MomentsBuf[curSlot];
    commonArgs.MomBytes = vb->MomentsBytes[curSlot];
    commonArgs.ResBuf = vb->ReservoirBuf[curSlot];
    commonArgs.ResBytes = vb->ReservoirBytes[curSlot];
    commonArgs.CurGiResBuf = vb->GiReservoirBuf[curSlot];
    commonArgs.CurGiResBytes = vb->GiReservoirBytes[curSlot];
    commonArgs.EnvCdfBuf = m_EnvCdfBuf;
    commonArgs.EnvCdfBytes = m_EnvCdfBytes;
    commonArgs.RadianceCacheBuf = m_RadianceCacheBuf;
    commonArgs.RadianceCacheBytes = m_RadianceCacheBytes;
    commonArgs.FogBuf = fogBuf;
    commonArgs.FogOffset = fogOffset;
    commonArgs.FogBytes = fogBytes;
    commonArgs.HasSkyBackdrop = hasSkyBackdrop;
    commonArgs.SkyBackdrop = skyBackdrop;
    commonArgs.WfCountersBuf = useWavefront ? vb->WfCountersBuf : Rendering::BufferHandle{};
    commonArgs.WfCountersBytes = vb->WfCountersBytes;
    commonArgs.WfStateBuf = useWavefront ? vb->WfStateBuf : Rendering::BufferHandle{};
    commonArgs.WfStateBytes = vb->WfStateBytes;
    commonArgs.WfRayPoolBuf = useWavefront ? vb->WfRayPoolBuf : Rendering::BufferHandle{};
    commonArgs.WfRayPoolBytes = vb->WfRayPoolBytes;
    commonArgs.WfQueuesBuf = useWavefront ? vb->WfQueuesBuf : Rendering::BufferHandle{};
    commonArgs.WfQueuesBytes = vb->WfQueuesBytes;
    commonArgs.PointSampler = m_PointSampler;
    commonArgs.TlasSlot = m_TlasSlot;
    if (const auto* vm = services.GetFeature<VirtualMaterialRenderFeature>())
    {
        commonArgs.VirtualMaterials = vm->FindPublishedInputs(frame, worldId);
        if (!commonArgs.VirtualMaterials.IsValid() && worldId != 0u)
            commonArgs.VirtualMaterials = vm->FindPublishedInputs(frame, 0u);
    }
    commonArgs.VmFallbackTable = EnsureVmFallbackTableBuffer();
    commonArgs.VmFallbackArray = services.Textures().GetDefaultWhiteArrayTexture();
    commonArgs.VmFallbackSampler = services.Textures().GetSampler(Rendering::SamplerPreset::LinearClamp);

    auto declareCommonReads = [&](RG::RGPassBuilder& p, bool readTlas, bool writePrimaryOutputs) {
        if (readTlas)
            p.Read(tlasRG);
        if (commonArgs.VirtualMaterials.IsValid())
        {
            ReadVirtualMaterialInputs(
                p, commonArgs.VirtualMaterials, Rendering::MaterialKeyword::VirtualMaterialTextures);
        }
        p.Read(sourceHdr, RG::RGTextureRead::Sampled);
        if (hasSceneDepth)
            p.Read(sceneDepth, RG::RGTextureRead::Sampled);
        if (hasMotionVectors)
            p.Read(motionVectors, RG::RGTextureRead::Sampled);
        if (hasNormalRoughness)
            p.Read(normalRoughness, RG::RGTextureRead::Sampled);
        if (hasHeightFog && heightFogParams.Graph.IsValid())
            p.Read(heightFogParams.Graph, RG::RGBufferRead::Uniform);
        if (hasSkyBackdrop)
            p.Read(skyBackdrop, RG::RGTextureRead::Sampled);
        if (exposure.Graph.IsValid())
            p.Read(exposure.Graph, RG::RGBufferRead::Storage);
        if (skyIrradianceRG.IsValid())
            p.Read(skyIrradianceRG, RG::RGTextureRead::Sampled);
        p.Read(envCdfRG, RG::RGBufferRead::Storage);
        p.Read(prevAccumRG, RG::RGBufferRead::Storage);
        p.Read(prevGuideRG, RG::RGBufferRead::Storage);
        p.Read(prevMomRG, RG::RGBufferRead::Storage);
        p.Read(prevResRG, RG::RGBufferRead::Storage);
        p.Read(prevGiResRG, RG::RGBufferRead::Storage);
        p.Write(radCacheRG, RG::RGBufferWrite::Storage);
        if (writePrimaryOutputs)
        {
            p.Write(accumRG, RG::RGBufferWrite::Storage);
            p.Write(guideRG, RG::RGBufferWrite::Storage);
            p.Write(momRG, RG::RGBufferWrite::Storage);
            p.Write(resRG, RG::RGBufferWrite::Storage);
            p.Write(curGiResRG, RG::RGBufferWrite::Storage);
            p.Write(traceWriteTex, RG::RGTextureWrite::Storage);
        }
    };

    if (useWavefront)
    {
        char wfCountersName[kRenderViewNameCapacity], wfStateName[kRenderViewNameCapacity];
        char wfRayPoolName[kRenderViewNameCapacity], wfQueuesName[kRenderViewNameCapacity];
        FormatViewName(wfCountersName, "PathTracing.WF.Counters.View", viewId, "");
        FormatViewName(wfStateName, "PathTracing.WF.State.View", viewId, "");
        FormatViewName(wfRayPoolName, "PathTracing.WF.RayPool.View", viewId, "");
        FormatViewName(wfQueuesName, "PathTracing.WF.Queues.View", viewId, "");
        const RG::RGBuffer wfCountersRG =
            frame.ImportExternalBuffer(wfCountersName, vb->WfCountersBuf, vb->WfCountersBytes);
        const RG::RGBuffer wfStateRG = frame.ImportExternalBuffer(wfStateName, vb->WfStateBuf, vb->WfStateBytes);
        const RG::RGBuffer wfRayPoolRG =
            frame.ImportExternalBuffer(wfRayPoolName, vb->WfRayPoolBuf, vb->WfRayPoolBytes);
        const RG::RGBuffer wfQueuesRG = frame.ImportExternalBuffer(wfQueuesName, vb->WfQueuesBuf, vb->WfQueuesBytes);

        const uint32_t effectiveMaxBounces = (useRadianceCache && maxBounces == 2u) ? 3u : maxBounces;
        const uint32_t wfBounceCap = (m_HasTransmissiveMaterials || effectiveOutdoor.HasWater)
                                         ? std::max(effectiveMaxBounces, 4u)
                                         : effectiveMaxBounces;

        auto addPrepPass = [&](const char* name, WfPushConstants push) {
            frame.AddComputePass(
                name, Rendering::PassPhase::kPostProcess,
                [&](RG::RGPassBuilder& p) {
                    p.UsePipeline(m_WfPrepPipeline);
                    p.Write(wfCountersRG, RG::RGBufferWrite::Storage);
                },
                [this, push, wfCountersBuf = vb->WfCountersBuf, wfCountersBytes = vb->WfCountersBytes](
                    RG::RGContext& ctx) {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl || !m_WfPrepMeta)
                        return;
                    Rendering::DescriptorSetDesc dsDesc{};
                    dsDesc.layout = m_WfPrepSet0Layout;
                    dsDesc.transient = true;
                    dsDesc.debugName = "PathTracing.WF.Prep.Set0";
                    auto ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid())
                        return;
                    Rendering::NamedDescriptorWriter wd(dev, ds, *m_WfPrepMeta, 0);
                    if (!wd.TryAddStorageBuffer("PTWfCountersBuffer", wfCountersBuf, 0, wfCountersBytes))
                        return;
                    wd.Flush();
                    const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_WfPrepPipeline);
                    if (!pipe.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0, ds, pipe);
                    cl->SetPushConstants(push);
                    cl->Dispatch(1u, 1u, 1u);
                });
        };

        char prepInitName[kRenderViewNameCapacity];
        FormatViewName(prepInitName, "PathTracing.WF.PrepInit.View", viewId, "");
        addPrepPass(prepInitName, WfPushConstants{0u, 0u, 0u, 0u});

        for (uint32_t s = 0u; s < spp; ++s)
        {
            char rgPassName[kRenderViewNameCapacity];
            FormatIndexedViewName(rgPassName, "PathTracing.WF.RayGen.S", s, ".View", viewId);
            const WfPushConstants rgPush{s, 0u, 0u, 0u};
            frame.AddComputePass(
                rgPassName, Rendering::PassPhase::kPostProcess,
                [&](RG::RGPassBuilder& p) {
                    p.UsePipeline(m_WfRayGenPipeline);
                    declareCommonReads(p, true, false);
                    p.Write(guideRG, RG::RGBufferWrite::Storage);
                    p.Write(resRG, RG::RGBufferWrite::Storage);
                    p.Write(wfCountersRG, RG::RGBufferWrite::Storage);
                    p.Write(wfStateRG, RG::RGBufferWrite::Storage);
                    p.Write(wfRayPoolRG, RG::RGBufferWrite::Storage);
                    p.Write(wfQueuesRG, RG::RGBufferWrite::Storage);
                },
                [this, commonArgs, rgPush, gxTrace, gyTrace](RG::RGContext& ctx) {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl || !m_WfRayGenMeta)
                        return;
                    Rendering::DescriptorSetDesc dsDesc{};
                    dsDesc.layout = m_WfRayGenSet0Layout;
                    dsDesc.transient = true;
                    dsDesc.debugName = "PathTracing.WF.RayGen.Set0";
                    auto ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid() || !BindPtCommonResources(dev, ds, *m_WfRayGenMeta, commonArgs, ctx, false))
                        return;
                    const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_WfRayGenPipeline);
                    if (!pipe.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0, ds, pipe);
                    if (commonArgs.BindlessSet.IsValid())
                        cl->BindDescriptorSet(1, commonArgs.BindlessSet, pipe);
                    cl->SetPushConstants(rgPush);
                    cl->Dispatch(gxTrace, gyTrace, 1u);
                });

            for (uint32_t b = 1u; b < wfBounceCap; ++b)
            {
                const uint32_t readBank = (b - 1u) & 1u;
                const uint32_t writeBank = b & 1u;
                const uint32_t sbKey = s * 32u + b;
                char prepName[kRenderViewNameCapacity];
                FormatIndexedViewName(prepName, "PathTracing.WF.Prep", sbKey, ".View", viewId);
                addPrepPass(prepName, WfPushConstants{s, b, readBank, writeBank});

                struct BounceStageDesc
                {
                    const char* Label;
                    Rendering::ComputePipelineId PipeId;
                    const Rendering::ShaderMeta* Meta;
                    const Rendering::DescriptorSetLayoutDesc* Layout;
                    uint32_t QueueId;
                };
                const BounceStageDesc stages[3] = {
                    {"PathTracing.WF.Diff", m_WfDiffusePipeline, m_WfDiffuseMeta.get(), &m_WfDiffuseSet0Layout, 0u},
                    {"PathTracing.WF.Gloss", m_WfGlossyPipeline, m_WfGlossyMeta.get(), &m_WfGlossySet0Layout, 1u},
                    {"PathTracing.WF.Delta", m_WfDeltaPipeline, m_WfDeltaMeta.get(), &m_WfDeltaSet0Layout, 2u},
                };
                const WfPushConstants bPush{s, b, readBank, writeBank};
                for (const BounceStageDesc& st : stages)
                {
                    char bPassName[kRenderViewNameCapacity];
                    FormatIndexedViewName(bPassName, st.Label, sbKey, ".View", viewId);
                    const uint64_t indirectOffset =
                        static_cast<uint64_t>(readBank * 4u + st.QueueId) * 16u;
                    frame.AddComputePass(
                        bPassName, Rendering::PassPhase::kPostProcess,
                        [&](RG::RGPassBuilder& p) {
                            p.UsePipeline(st.PipeId);
                            declareCommonReads(p, true, false);
                            p.Read(wfCountersRG, RG::RGBufferRead::Indirect);
                            p.Write(wfCountersRG, RG::RGBufferWrite::Storage);
                            p.Write(wfStateRG, RG::RGBufferWrite::Storage);
                            p.Write(wfRayPoolRG, RG::RGBufferWrite::Storage);
                            p.Write(wfQueuesRG, RG::RGBufferWrite::Storage);
                        },
                        [pipeId = st.PipeId, meta = st.Meta, layout = *st.Layout, commonArgs, bPush,
                         indirectOffset](RG::RGContext& ctx) {
                            auto* dev = ctx.GetDevice();
                            auto* cl = ctx.Cmd;
                            if (!dev || !cl || !meta)
                                return;
                            Rendering::DescriptorSetDesc dsDesc{};
                            dsDesc.layout = layout;
                            dsDesc.transient = true;
                            dsDesc.debugName = "PathTracing.WF.Bounce.Set0";
                            auto ds = dev->CreateDescriptorSet(dsDesc);
                            if (!ds.IsValid() || !BindPtCommonResources(dev, ds, *meta, commonArgs, ctx, false))
                                return;
                            const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                            if (!pipe.IsValid())
                                return;
                            cl->SetPipeline(pipe);
                            cl->BindDescriptorSet(0, ds, pipe);
                            if (commonArgs.BindlessSet.IsValid())
                                cl->BindDescriptorSet(1, commonArgs.BindlessSet, pipe);
                            cl->SetPushConstants(bPush);
                            cl->DispatchIndirect(commonArgs.WfCountersBuf, indirectOffset);
                        });
                }
            }
        }

        FormatViewName(passName, "PathTracing.WF.Resolve.View", viewId, "");
        frame.AddComputePass(
            passName, Rendering::PassPhase::kPostProcess,
            [&](RG::RGPassBuilder& p) {
                p.UsePipeline(m_WfResolvePipeline);
                declareCommonReads(p, true, true);
                p.Read(wfStateRG, RG::RGBufferRead::Storage);
            },
            [this, commonArgs, gxTrace, gyTrace](RG::RGContext& ctx) {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl || !m_WfResolveMeta)
                    return;
                Rendering::DescriptorSetDesc dsDesc{};
                dsDesc.layout = m_WfResolveSet0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "PathTracing.WF.Resolve.Set0";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid() || !BindPtCommonResources(dev, ds, *m_WfResolveMeta, commonArgs, ctx, true))
                    return;
                const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_WfResolvePipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0, ds, pipe);
                if (commonArgs.BindlessSet.IsValid())
                    cl->BindDescriptorSet(1, commonArgs.BindlessSet, pipe);
                cl->Dispatch(gxTrace, gyTrace, 1u);
            });
    }
    else
    {
        FormatViewName(passName, "PathTracing.Trace.View", viewId, "");
        frame.AddComputePass(
            passName, Rendering::PassPhase::kPostProcess,
            [&](RG::RGPassBuilder& p) {
                p.UsePipeline(m_TracePipeline);
                declareCommonReads(p, true, true);
            },
            [this, commonArgs, gxTrace, gyTrace](RG::RGContext& ctx) {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl || !m_TraceMeta)
                    return;
                Rendering::DescriptorSetDesc dsDesc{};
                dsDesc.layout = m_TraceSet0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "PathTracing.Trace.Set0";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;
                if (!BindPtCommonResources(dev, ds, *m_TraceMeta, commonArgs, ctx, true))
                {
                    if (!m_WarnedBindingMismatch)
                    {
                        m_WarnedBindingMismatch = true;
                        Logger::Log::Error("PathTracingService: descriptor name mismatch vs path_trace reflection");
                    }
                    return;
                }
                const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_TracePipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0, ds, pipe);
                if (commonArgs.BindlessSet.IsValid())
                    cl->BindDescriptorSet(1, commonArgs.BindlessSet, pipe);
                cl->Dispatch(gxTrace, gyTrace, 1u);
            });
    }

    if (runDenoise)
    {
        const uint32_t passCount = static_cast<uint32_t>(
            std::clamp(settings.DenoiseIterations, Components::PathTracingEffect::kDenoiseIterationsMin,
                       static_cast<int32>(kMaxDenoisePasses)));
        const float denoiseStrength =
            std::clamp(settings.DenoiseStrength, 0.0f, Components::PathTracingEffect::kDenoiseStrengthMax);

        const uint32_t finalOutW = useTsrUpscale ? traceW : width;
        const uint32_t finalOutH = useTsrUpscale ? traceH : height;

        RG::RGTexture tsrColorInputRG{};
        if (useTsrUpscale)
        {
            char traceHdrName[kRenderViewNameCapacity];
            FormatViewName(traceHdrName, "PathTracing.TraceHdr.View", viewId, "");
            Rendering::TextureDesc thd{};
            thd.width = traceW;
            thd.height = traceH;
            thd.depth = 1u;
            thd.mipLevels = 1u;
            thd.arrayLayers = 1u;
            thd.sampleCount = 1u;
            thd.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
            thd.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                              Rendering::TextureUsage::ShaderResource);
            thd.debugName = traceHdrName;
            tsrColorInputRG = frame.CreateTexture(traceHdrName, thd);
            if (!tsrColorInputRG.IsValid())
                return outputHdr;
        }

        char reactDummyName[kRenderViewNameCapacity], reactOutName[kRenderViewNameCapacity];
        FormatViewName(reactDummyName, "PathTracing.ReactiveDummy.View", viewId, "");
        FormatViewName(reactOutName, "PathTracing.ReactiveMask.View", viewId, "");
        Rendering::TextureDesc rdDummy{};
        rdDummy.width = 1u;
        rdDummy.height = 1u;
        rdDummy.depth = 1u;
        rdDummy.mipLevels = 1u;
        rdDummy.arrayLayers = 1u;
        rdDummy.sampleCount = 1u;
        rdDummy.format = static_cast<uint32_t>(Rendering::TextureFormat::R8_UNORM);
        rdDummy.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                              Rendering::TextureUsage::ShaderResource);
        rdDummy.debugName = reactDummyName;
        const RG::RGTexture dummyReactiveRG = frame.ImportPersistentTexture(reactDummyName, rdDummy);
        Rendering::TextureDesc rdOut = rdDummy;
        rdOut.width = finalOutW;
        rdOut.height = finalOutH;
        rdOut.debugName = reactOutName;
        const RG::RGTexture reactiveOutRG = frame.CreateTexture(reactOutName, rdOut);
        if (!dummyReactiveRG.IsValid() || !reactiveOutRG.IsValid())
            return outputHdr;

        for (uint32_t passIdx = 0; passIdx < passCount; ++passIdx)
        {
            const bool isFirst = (passIdx == 0u);
            const bool isFinal = (passIdx + 1u == passCount);
            const bool evenPass = (passIdx % 2u == 0u);

            const RG::RGBuffer inRG = isFirst ? accumRG : (evenPass ? pongRG : pingRG);
            const RG::RGBuffer outRG = evenPass ? pingRG : pongRG;
            const Rendering::BufferHandle inBuf =
                isFirst ? vb->AccumBuf[curSlot] : (evenPass ? vb->DenoisePongBuf : vb->DenoisePingBuf);
            const size_t inBytes =
                isFirst ? vb->AccumBytes[curSlot] : (evenPass ? vb->DenoisePongBytes : vb->DenoisePingBytes);
            const Rendering::BufferHandle outBuf = evenPass ? vb->DenoisePingBuf : vb->DenoisePongBuf;
            const size_t outBytes = evenPass ? vb->DenoisePingBytes : vb->DenoisePongBytes;
            const RG::RGTexture passOutTexRG = isFinal ? (useTsrUpscale ? tsrColorInputRG : outputHdr) : dummyOutRG;
            const RG::RGTexture passReactRG = isFinal ? reactiveOutRG : dummyReactiveRG;
            const uint32_t dnGx = (isFinal && !useTsrUpscale) ? gxFull : gxTrace;
            const uint32_t dnGy = (isFinal && !useTsrUpscale) ? gyFull : gyTrace;

            auto dpUb = frame.AllocUpload<DenoiseParamsUBO>();
            if (!dpUb.Valid())
                return outputHdr;
            DenoiseParamsUBO dp{};
            dp.Dims[0] = traceW;
            dp.Dims[1] = traceH;
            dp.Dims[2] = 1u << passIdx;
            dp.Flags[0] = isFirst ? 1u : 0u;
            dp.Flags[1] = isFinal ? 1u : 0u;
            dp.Flags[2] = passIdx;
            dp.Flags[3] = anyMoved ? 1u : 0u;
            dp.Params[0] = denoiseStrength;
            dp.OutDims[0] = finalOutW;
            dp.OutDims[1] = finalOutH;
            dp.OutDims[2] = traceW;
            dp.OutDims[3] = traceH;
            dp.InvProj = invProjM;
            dp.InvView = invViewM;
            dp.CameraPosRel = Mathematics::Vector4(invViewRelM[3][0], invViewRelM[3][1], invViewRelM[3][2],
                                                   hasHeightFog ? 1.0f : 0.0f);
            *dpUb.Ptr = dp;

            char dnPassName[kRenderViewNameCapacity];
            FormatIndexedViewName(dnPassName, "PathTracing.Denoise", passIdx, ".View", viewId);
            frame.AddComputePass(
                dnPassName, Rendering::PassPhase::kPostProcess,
                [&](RG::RGPassBuilder& p) {
                    p.UsePipeline(m_DenoisePipeline);
                    p.Read(inRG, RG::RGBufferRead::Storage);
                    p.Read(guideRG, RG::RGBufferRead::Storage);
                    p.Read(momRG, RG::RGBufferRead::Storage);
                    p.Write(outRG, RG::RGBufferWrite::Storage);
                    p.Read(sourceHdr, RG::RGTextureRead::Sampled);
                    if (exposure.Graph.IsValid())
                        p.Read(exposure.Graph, RG::RGBufferRead::Storage);
                    if (hasHeightFog && heightFogParams.Graph.IsValid())
                        p.Read(heightFogParams.Graph, RG::RGBufferRead::Uniform);
                    if (hasSkyBackdrop)
                        p.Read(skyBackdrop, RG::RGTextureRead::Sampled);
                    p.Write(passOutTexRG, RG::RGTextureWrite::Storage);
                    p.Write(passReactRG, RG::RGTextureWrite::Storage);
                },
                [this, dpUb, inBuf, inBytes, guideBuf = vb->GuideBuf[curSlot], guideBytes = vb->GuideBytes[curSlot],
                 momBuf = vb->MomentsBuf[curSlot], momBytes = vb->MomentsBytes[curSlot], outBuf, outBytes,
                 sourceHdr, exposure, passOutTexRG, passReactRG, dnGx, dnGy, fogBuf, fogOffset, fogBytes,
                 hasSkyBackdrop, skyBackdrop, fallbackBlack](RG::RGContext& ctx) {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl || !m_DenoiseMeta)
                        return;
                    const auto srcTex = ctx.GetTexture(sourceHdr);
                    const auto outTex = ctx.GetTexture(passOutTexRG);
                    const auto reactTex = ctx.GetTexture(passReactRG);
                    const auto backdropTex = hasSkyBackdrop ? ctx.GetTexture(skyBackdrop) : fallbackBlack;
                    if (!srcTex.IsValid() || !outTex.IsValid() || !reactTex.IsValid() || !backdropTex.IsValid())
                        return;

                    Rendering::DescriptorSetDesc dsDesc{};
                    dsDesc.layout = m_DenoiseSet0Layout;
                    dsDesc.transient = true;
                    dsDesc.debugName = "PathTracing.Denoise.Set0";
                    auto ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid())
                        return;

                    Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_DenoiseMeta, "uOutputHdr", outTex);
                    Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_DenoiseMeta, "uReactiveMask", reactTex);
                    Rendering::NamedDescriptorWriter wd(dev, ds, *m_DenoiseMeta, 0);
                    bool ok = true;
                    ok &= wd.TryAddUniformBuffer("PtDenoiseParams", dpUb.Buffer, dpUb.Offset, sizeof(DenoiseParamsUBO));
                    ok &= wd.TryAddStorageBuffer("PtDenoiseIn", inBuf, 0, inBytes);
                    ok &= wd.TryAddStorageBuffer("PtGuide", guideBuf, 0, guideBytes);
                    ok &= wd.TryAddStorageBuffer("PtMoments", momBuf, 0, momBytes);
                    ok &= wd.TryAddStorageBuffer("PtDenoiseOut", outBuf, 0, outBytes);
                    ok &= wd.TryAddCombinedImageSampler("uSourceHdr", srcTex, m_PointSampler);
                    ok &= wd.TryAddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
                    wd.AddUniformBuffer("HeightFogParams", fogBuf, fogOffset, fogBytes);
                    wd.AddCombinedImageSampler("ge_ptSkyBackdrop", backdropTex, m_PointSampler);
                    if (!ok)
                    {
                        if (!m_WarnedBindingMismatch)
                        {
                            m_WarnedBindingMismatch = true;
                            Logger::Log::Error(
                                "PathTracingService: descriptor name mismatch vs path_trace_denoise reflection");
                        }
                        return;
                    }
                    wd.Flush();

                    const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DenoisePipeline);
                    if (!pipe.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0, ds, pipe);
                    cl->Dispatch(dnGx, dnGy, 1u);
                });
        }

        if (useTsrUpscale)
        {
            char tsrWName[kRenderViewNameCapacity], tsrRName[kRenderViewNameCapacity];
            const uint32_t parity = vb->TsrHistoryParity & 1u;
            FormatViewName(tsrWName, parity == 0u ? "PathTracing.TSRHist0.View" : "PathTracing.TSRHist1.View", viewId,
                           "");
            FormatViewName(tsrRName, parity == 0u ? "PathTracing.TSRHist1.View" : "PathTracing.TSRHist0.View", viewId,
                           "");
            Rendering::TextureDesc histDesc{};
            histDesc.width = width;
            histDesc.height = height;
            histDesc.depth = 1u;
            histDesc.mipLevels = 1u;
            histDesc.arrayLayers = 1u;
            histDesc.sampleCount = 1u;
            histDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
            histDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                                   Rendering::TextureUsage::ShaderResource |
                                                   Rendering::TextureUsage::TransferSrc);
            histDesc.persistent = true;
            histDesc.debugName = "PathTracing.TSRHistory";

            const RG::RGTexture tsrHistWrite = frame.ImportPersistentTexture(tsrWName, histDesc);
            bool tsrHistFresh = false;
            const RG::RGTexture tsrHistRead = frame.ImportPersistentTexture(tsrRName, histDesc, &tsrHistFresh);
            if (tsrHistWrite.IsValid() && tsrHistRead.IsValid())
            {
                const Mathematics::Matrix4x4 invVp = Mathematics::Inverse(curViewProjM);
                TemporalSuperResolutionInputs tsrInputs{};
                tsrInputs.ColorInput = tsrColorInputRG;
                tsrInputs.DepthInput = sceneDepth;
                tsrInputs.MotionVectors = motionVectors;
                tsrInputs.ReactiveMask = reactiveOutRG;
                tsrInputs.PrevHistory = tsrHistRead;
                tsrInputs.RenderWidth = traceW;
                tsrInputs.RenderHeight = traceH;
                tsrInputs.OutputWidth = width;
                tsrInputs.OutputHeight = height;
                tsrInputs.HasCameraMatrices = true;
                tsrInputs.InvViewProj = invVp.GetGLM();
                tsrInputs.PrevViewProj = prevVp.GetGLM();

                TemporalSuperResolutionSettings tsrSettings{};
                tsrSettings.Enabled = true;
                tsrSettings.BaseHistoryBlend = 0.88f;
                tsrSettings.ReactiveScale = 1.0f;
                tsrSettings.VarianceClipGamma = 1.25f;
                tsrSettings.EnableRcas = true;
                tsrSettings.Sharpness = 0.30f;
                tsrSettings.ResetHistory = hardReset || tsrHistFresh || !vb->HasTsrHistory ||
                                           vb->TsrOutWidth != width || vb->TsrOutHeight != height;

                const TemporalSuperResolutionOutputs tsrOut = tsrFeature.DeclarePasses(
                    frame, *m_Device, tsrInputs, tsrSettings, outputHdr, tsrHistWrite, Rendering::PassPhase::kPostProcess);
                if (tsrOut.UpscaledColor.IsValid())
                {
                    frame.MarkPersistentTextureInitialized(tsrHistWrite);
                    vb->TsrHistoryParity ^= 1u;
                    vb->HasTsrHistory = true;
                    vb->TsrOutWidth = width;
                    vb->TsrOutHeight = height;
                }
            }
        }
        else if (outReactiveMask)
        {
            *outReactiveMask = reactiveOutRG;
        }
    }

    vb->HistoryIndex = curSlot;
    vb->PrevViewProj = curViewProjM;
    vb->PrevCameraPos = eye;
    vb->HasPrevCamera = true;
    vb->LastSceneHash = sceneHash;
    vb->LastCameraHash = cameraHash;
    vb->LastInstanceHash = m_BuiltInstanceHash;
    vb->LastInstanceCount = m_LastInstanceCount;
    vb->PrevTraceWidth = traceW;
    vb->PrevTraceHeight = traceH;
    if (!settings.Accumulate)
        vb->AccumulatedSamples = spp;
    else if (anyMoved)
        vb->AccumulatedSamples = 1u;
    else
        vb->AccumulatedSamples += spp;
    return outputHdr;
}

} // namespace GameEngine::Engine::Renderer
