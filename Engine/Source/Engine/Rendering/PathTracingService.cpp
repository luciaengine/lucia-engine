#include "Engine/Rendering/PathTracingService.h"
#include "Engine/Rendering/PathTracingRtPipeline.h"
#include "PathTracingSpecialization.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Core/Engine.h"
#include "Core/Time.h"
#include "Engine/Rendering/DDGISkinnedGeometry.h"
#include "Engine/Rendering/HeightFogParamsUBO.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialDeformationClassify.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TemporalSuperResolutionFeature.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialWorldPass.h"
#include "Logger/Logger.h"
#include "Platform/Environment.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/BackgroundPipelineRequest.h"
#include "Rendering/Core/Pipeline/PipelineCache.h"
#include "Rendering/Core/TemporalDenoisedUpscaler.h"
#include "Rendering/Core/TemporalUpscaler.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/StringId.h"

namespace GameEngine::Engine::Renderer
{

namespace
{

// The camera segment applies height fog at composition. Reflections still
// integrate it along the path. Keep the standalone emitter sampler unchanged
// because it also uses the mesh-only specialization to schedule paired rays.
// Color and shadow bits for all views, followed by the Scene View pair.
constexpr uint32_t TraceVisibility(uint32_t flags)
{
    return (Rendering::InstanceInColorPass(flags, false) ? 1u : 0u) |
           (Rendering::InstanceInShadowPass(flags, false) ? 2u : 0u) |
           (Rendering::InstanceInColorPass(flags, true) ? 4u : 0u) |
           (Rendering::InstanceInShadowPass(flags, true) ? 8u : 0u);
}

static_assert(TraceVisibility(0) == 5u);
static_assert(TraceVisibility(Rendering::kInstanceFlagCastsShadows) == 15u);
static_assert(TraceVisibility(Rendering::kInstanceFlagCastsShadows | Rendering::kInstanceFlagEditorHidden) == 3u);
static_assert(TraceVisibility(Rendering::kInstanceFlagCastsShadows | Rendering::kInstanceFlagShadowsOnly) == 10u);

struct MeshOnlyStages
{
    bool Primary;
    bool Bounce;
};

MeshOnlyStages MeshOnlyForView(const PathTracingOutdoorDesc& outdoor, bool hasHeightFog, bool accumulate)
{
    const bool meshes = !outdoor.HasTerrain && !outdoor.HasWater;
    return {meshes && (!hasHeightFog || accumulate), meshes && !hasHeightFog};
}

// Coarse wavelets on Radeon Vulkan benefit from keeping neighboring taps
// in cache. Keep ordinary scheduling on devices without a measured profile.
constexpr bool UseDenoiseStrips(Rendering::GraphicsAPI api, Rendering::GpuVendor vendor)
{
    return api == Rendering::GraphicsAPI::Vulkan && vendor == Rendering::GpuVendor::Amd;
}

static_assert(UseDenoiseStrips(Rendering::GraphicsAPI::Vulkan, Rendering::GpuVendor::Amd));
static_assert(!UseDenoiseStrips(Rendering::GraphicsAPI::Vulkan, Rendering::GpuVendor::Nvidia));
static_assert(!UseDenoiseStrips(Rendering::GraphicsAPI::Vulkan, Rendering::GpuVendor::Intel));
static_assert(!UseDenoiseStrips(Rendering::GraphicsAPI::Vulkan, Rendering::GpuVendor::Unknown));
static_assert(!UseDenoiseStrips(Rendering::GraphicsAPI::Metal, Rendering::GpuVendor::Unknown));

constexpr float kMaxSaneWorldUnits = 1.0e6f;

// Slots 0..2 are the three wavelet scales. Two passes share the first
// scale and finish at stride two with adaptive convergence enabled.
constexpr uint32_t kAdaptiveMotionSlot = 3u;

constexpr uint32_t MotionDenoiseSlot(uint32_t pass, uint32_t count)
{
    return count == 2u && pass == 1u ? kAdaptiveMotionSlot : pass;
}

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
    float CameraPos[3]{};
    uint32_t CacheIndex{};
    float PrevViewProj[16]{};
    float PrevCameraPos[3]{};
    uint32_t DefaultWhite{};
    float ScalarParams[4]{};      // x = skyIntensity, y = radianceClamp, z = hasSkyCube, w = totalEmissiveWeight
    uint32_t Dims[4]{};           // x = width, y = height, z = tlasInstanceCount, w = lightCount
    uint32_t TraceCfg[4]{};       // x = maxBounces, y = spp, z = frameIndex, w = emissiveTriCount
    uint32_t Flags[4]{};          // x = hardReset, y = accumulate, z = denoise(bit0)|hasEnvCdf(bit1)|..., w = motionFlags
    uint32_t ExtraCounts[4]{};    // x = skinnedRowMapCount, y = flat normal index + 1 (0 disables bindless), z = matFlagCount, w = skyMaxMip
    uint32_t PrevDims[4]{};       // x = prevTraceW, y = prevTraceH, z = fullW, w = fullH
    Mathematics::Vector4 CameraPosRel{};       // xyz = eye relative to render origin, w = hasHeightFog (>0.5)
    Mathematics::Vector4 TerrainBoundsXZ{};    // xy = cornerXZ, zw = authoredSizeXZ
    Mathematics::Vector4 TerrainHeightRange{}; // x = worldOriginY, y = heightScale, z = worldMinY, w = worldMaxY
    std::array<uint32_t, 4> TerrainTextures{}; // x = heightIdx, y = normalIdx, z = colorIdx, w = flags
    Mathematics::Vector4 WaterPlane{};         // x = waterY, y = roughness, z = ior, w = waterEnabled (>0.5)
    Mathematics::Vector4 WaterScatter{};       // rgb = scatterTint, w = absorptionScale
    Mathematics::Vector4 WaterWaveParams{};    // x = timeSec, y = waveAmp, z = waveFreq, w = foamStrength
    Mathematics::Vector3 Ambient{};
    uint32_t NonAmbientCount{};
    Mathematics::Vector4 TransmissionBounds{};
    PathTracingWaveParams Waves{};
    Mathematics::Vector4 OceanExtinction{};
    Mathematics::Vector4 OceanBody{};
    Mathematics::Vector4 OceanShallow{};
    Mathematics::Vector4 OceanInscatter{};
};
static_assert(offsetof(TraceParamsUBO, OceanExtinction) == 1120);
static_assert(offsetof(TraceParamsUBO, OceanBody) == 1136);
static_assert(offsetof(TraceParamsUBO, OceanShallow) == 1152);
static_assert(offsetof(TraceParamsUBO, OceanInscatter) == 1168);
static_assert(sizeof(TraceParamsUBO) == 1184, "Must match PathTraceParams in path_trace_core.glsl");

struct alignas(16) DenoiseParamsUBO
{
    uint32_t Dims[4]{};      // x = traceW, y = traceH, z = stepSize, w = wide diffuse filter
    uint32_t Flags[4]{};     // x = isFirstPass, y = isFinalPass, z = passIndex, w = anyMoved
    float Params[4]{};       // x = denoiseStrength, y = neural weights, z = reflection guides, w = compact scratch (1), also compact history (2)
    uint32_t OutDims[4]{};   // x = fullW, y = fullH, z = traceW, w = traceH
    Mathematics::Matrix4x4 InvProj{};     // clip -> view (reverse-Z, LH)
    Mathematics::Matrix4x4 InvView{};     // view -> world
    Mathematics::Vector4 CameraPosRel{}; // xyz = camera pos relative to render origin, w = hasHeightFog (>0.5)
};
static_assert(sizeof(DenoiseParamsUBO) == 208, "Must match PtDenoiseParams in path_trace_denoise.comp");

struct WfPushConstants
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

struct alignas(16) DeformParamsUBO
{
    uint32_t Params[4]{};      // x = vertexCount, y = coreStrideFloats, z = mode (1=wind, 2=height), w = vertexOffset
    uint32_t AttrOffsets[4]{}; // x = normalOffsetFloats, y = uv0OffsetFloats, z = 0, w = 0
    Mathematics::Vector4 Deform0{};
    Mathematics::Vector4 Deform1{};
    Mathematics::Vector4 Deform2{};
};
static_assert(sizeof(DeformParamsUBO) == 80, "Must match PTDeformParams in pt_deform_positions.comp");

struct alignas(16) PtGuidePackParamsUBO
{
    uint32_t Dims[4]{}; // x = traceW, y = traceH, z = hasMotionTex, w = auto exposure
    Mathematics::Matrix4x4 InvProj{};
    Mathematics::Matrix4x4 InvView{};
    Mathematics::Matrix4x4 ViewProj{};
    Mathematics::Matrix4x4 PrevViewProj{};
    Mathematics::Vector4 CameraPos{};
};
static_assert(sizeof(PtGuidePackParamsUBO) == 288, "Must match PtGuidePackParams in pt_guide_pack.comp");

constexpr uint32_t kDeformVertexStrideBytes = 32u;
constexpr uint32_t kDeformUv0OffsetBytes = 24u;
constexpr uint32_t kMaxDeformEntries = 1024u;
constexpr uint64_t kDeformRetireTicks = 600u;

uint32_t CoreNormalOffsetFloats(Rendering::VertexAttributeFlags flags)
{
    using Rendering::VertexAttributeFlags;
    if ((flags & VertexAttributeFlags::HasNormal) == VertexAttributeFlags::None)
        return 0xFFFFFFFFu;
    return 3u;
}

uint32_t CoreUv0OffsetFloats(Rendering::VertexAttributeFlags flags)
{
    using Rendering::VertexAttributeFlags;
    if ((flags & VertexAttributeFlags::HasUV0) == VertexAttributeFlags::None)
        return 0xFFFFFFFFu;
    uint32_t offset = 3u;
    if ((flags & VertexAttributeFlags::HasNormal) != VertexAttributeFlags::None)
        offset += 3u;
    return offset;
}

ResolvedWind ResolveWeatherWindFromGpu(const Mathematics::Vector3& worldPos, const WeatherWindGPU* gpuWind)
{
    ResolvedWind wind{};
    if (!gpuWind)
        return wind;
    const int count = std::clamp(static_cast<int>(gpuWind->Count[0]), 0, static_cast<int>(kMaxWeatherWindVolumes));
    for (int i = 0; i < count; ++i)
    {
        const WeatherWindVolumeGPU& v = gpuWind->Volumes[i];
        float spatial = 1.0f;
        if (v.Gust[3] < 0.5f)
        {
            const float dx = worldPos.x - v.CenterBlend[0];
            const float dy = worldPos.y - v.CenterBlend[1];
            const float dz = worldPos.z - v.CenterBlend[2];
            const float px = dx * v.AxisXExtent[0] + dy * v.AxisXExtent[1] + dz * v.AxisXExtent[2];
            const float py = dx * v.AxisYExtent[0] + dy * v.AxisYExtent[1] + dz * v.AxisYExtent[2];
            const float pz = dx * v.AxisZExtent[0] + dy * v.AxisZExtent[1] + dz * v.AxisZExtent[2];
            const float ex = std::max(v.AxisXExtent[3], 0.001f);
            const float ey = std::max(v.AxisYExtent[3], 0.001f);
            const float ez = std::max(v.AxisZExtent[3], 0.001f);
            float distOut = 0.0f;
            if (v.Mode[0] < 0.5f)
            {
                const float qx = std::max(std::fabs(px) - ex, 0.0f);
                const float qy = std::max(std::fabs(py) - ey, 0.0f);
                const float qz = std::max(std::fabs(pz) - ez, 0.0f);
                distOut = std::sqrt(qx * qx + qy * qy + qz * qz);
            }
            else if (v.Mode[0] < 1.5f)
            {
                const float nx = px / ex, ny = py / ey, nz = pz / ez;
                const float k1 = std::sqrt(nx * nx + ny * ny + nz * nz);
                const float ix = px / (ex * ex), iy = py / (ey * ey), iz = pz / (ez * ez);
                const float k2 = std::sqrt(ix * ix + iy * iy + iz * iz);
                distOut = (k2 > 0.0f) ? std::max(0.0f, k1 * (k1 - 1.0f) / k2) : 0.0f;
            }
            else
            {
                const float radius = std::max(ex, ez);
                const float core = std::max(0.0f, ey - (v.Mode[0] < 2.5f ? radius : 0.0f));
                const float y = std::max(std::fabs(py) - core, 0.0f);
                const float rxz = std::sqrt(px * px + pz * pz);
                if (v.Mode[0] < 2.5f)
                    distOut = std::max(0.0f, std::sqrt(rxz * rxz + y * y) - radius);
                else
                {
                    const float d = std::max(rxz - radius, 0.0f);
                    distOut = std::sqrt(d * d + y * y);
                }
            }
            if (distOut > 0.0f)
                spatial = 1.0f - Math::SmoothStep(0.0f, 1.0f, distOut / std::max(v.CenterBlend[3], 1e-5f));
        }
        const float influence = v.VelocityWeight[3] * spatial;
        if (influence <= 0.0f)
            continue;
        if (v.Mode[1] > 0.5f)
        {
            wind.VelocityX += (v.VelocityWeight[0] - wind.VelocityX) * influence;
            wind.VelocityY += (v.VelocityWeight[1] - wind.VelocityY) * influence;
            wind.VelocityZ += (v.VelocityWeight[2] - wind.VelocityZ) * influence;
        }
        else if (v.VelocityWeight[0] == 0.0f && v.VelocityWeight[1] == 0.0f && v.VelocityWeight[2] == 0.0f)
        {
            wind.VelocityX *= (1.0f - influence);
            wind.VelocityY *= (1.0f - influence);
            wind.VelocityZ *= (1.0f - influence);
        }
        else
        {
            wind.VelocityX += v.VelocityWeight[0] * influence;
            wind.VelocityY += v.VelocityWeight[1] * influence;
            wind.VelocityZ += v.VelocityWeight[2] * influence;
        }
        wind.GustFrequency += (v.Gust[1] - wind.GustFrequency) * influence;
        wind.GustScale += (v.Gust[2] - wind.GustScale) * influence;
    }
    wind.GustFrequency = std::max(wind.GustFrequency, 0.0f);
    wind.GustScale = std::max(wind.GustScale, 0.001f);
    return wind;
}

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
    Rendering::BufferHandle SkinnedPrevAddrBuf{};
    uint64_t SkinnedPrevAddrOffset = 0;
    uint64_t SkinnedPrevAddrBytes = 0;
    Rendering::DescriptorSetHandle BindlessSet{};
    Pipeline::PipelineBufferBindingRG Exposure{};
    Rendering::BufferHandle GpuInstanceBuf{};
    uint64_t GpuInstanceBytes = 0;
    Rendering::BufferHandle MeshGeomBuf{};
    uint64_t MeshGeomBytes = 0;
    Rendering::BufferHandle MatParamsBuf{};
    uint64_t MatParamsOffset = 0;
    uint64_t MatParamsSize = 0;
    Rendering::RenderGraph::RGTexture Displacement{}, Combined{};
    Rendering::SamplerHandle DisplacementSampler{}, CombinedSampler{};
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
    uint64_t VmFallbackTableOffset = 0;
    Rendering::TextureHandle VmFallbackArray{};
    Rendering::SamplerHandle VmFallbackSampler{};
};

bool BindPtCommonResources(Rendering::IDevice* dev,
                           Rendering::DescriptorSetHandle ds,
                           const Rendering::ShaderMeta& meta,
                           const PtDispatchArgs& a,
                           Rendering::RenderGraph::RGContext& ctx,
                           bool bindOutputImage,
                           const Rendering::RenderGraph::RGTexture* primaryAlbedo = nullptr)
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
    wd.AddStorageBuffer("PTPrevSkinnedVertexAddrBuffer", a.SkinnedPrevAddrBuf, a.SkinnedPrevAddrOffset,
                        a.SkinnedPrevAddrBytes);
    wd.AddStorageBuffer("PTEmissiveTriBuffer", a.EmissiveBuf, a.EmissiveOffset, a.EmissiveBytes);
    wd.AddStorageBuffer("PTMaterialFlagsBuffer", a.MatFlagBuf, a.MatFlagOffset, a.MatFlagBytes);
    wd.AddCombinedImageSampler("uSourceHdr", srcTex, a.PointSampler);
    wd.AddStorageBuffer("uExposure", a.Exposure.Buffer, a.Exposure.Offset, a.Exposure.Size);
    wd.AddCombinedImageSampler("uPtDisplacement", a.Displacement.IsValid() ? ctx.GetTexture(a.Displacement) : a.VmFallbackArray,
                               a.DisplacementSampler.IsValid() ? a.DisplacementSampler : a.PointSampler);
    wd.AddCombinedImageSampler("uPtCombined", a.Combined.IsValid() ? ctx.GetTexture(a.Combined) : a.VmFallbackArray,
                               a.CombinedSampler.IsValid() ? a.CombinedSampler : a.PointSampler);
    wd.AddCombinedImageSampler("uSkyIrradiance", a.SkyCube, a.SkySampler);
    wd.AddStorageBuffer("PTEnvCdfBuffer", a.EnvCdfBuf, 0, a.EnvCdfBytes);
    wd.AddCombinedImageSampler("uSceneDepth", depthTex, a.PointSampler);
    wd.AddCombinedImageSampler("uMotionVectors", mvTex, a.PointSampler);
    wd.AddCombinedImageSampler("uNormalRoughness", nrTex, a.PointSampler);
    if (primaryAlbedo)
    {
        const auto color = primaryAlbedo->IsValid() ? ctx.GetTexture(*primaryAlbedo) : a.FallbackBlack;
        ok &= wd.TryAddCombinedImageSampler("uPrimaryAlbedo", color, a.PointSampler);
    }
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
                wd.TryAddStorageBuffer("VirtualMaterialPageTableBuffer", a.VmFallbackTable,
                                       a.VmFallbackTableOffset, 16u);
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

void PathTracingService::RetireDeformEntry(DeformEntry& entry)
{
    if (m_Backend && entry.Blas.IsValid())
        m_Backend->DestroyBlas(entry.Blas);
    for (uint32_t s = 0; s < 2u; ++s)
    {
        if (entry.DeformedPositions[s].IsValid())
            m_RetiredInstanceBuffers.push_back(RetiredInstanceBuffer{entry.DeformedPositions[s], m_FrameClock});
        entry.DeformedPositions[s] = {};
        entry.DeformedPositionsAddress[s] = 0;
    }
    entry.Blas = {};
    entry.BlasAddress = 0;
    entry.Ready = false;
}

PathTracingService::~PathTracingService()
{
    for (auto& [k, entry] : m_DeformEntries)
        RetireDeformEntry(entry);
    m_DeformEntries.Clear();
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
        if (m_LinearSampler.IsValid())
            m_Device->DestroySampler(m_LinearSampler);
        if (m_PointSampler.IsValid())
            m_Device->DestroySampler(m_PointSampler);
        if (m_NetworkWeights.IsValid())
            DestroyOwnedBuffer(m_NetworkWeights);
        if (m_NetworkLayoutProbeReadback.IsValid())
            DestroyOwnedBuffer(m_NetworkLayoutProbeReadback);
        if (m_EnvCdfBuf.IsValid())
            DestroyOwnedBuffer(m_EnvCdfBuf);
        if (m_RadianceCacheBuf.IsValid())
            DestroyOwnedBuffer(m_RadianceCacheBuf);
        if (m_ActiveInstanceBuffer.IsValid() && (!m_GpuScene || m_ActiveInstanceBuffer.id != m_GpuScene->GetInstanceBuffer().id))
            DestroyOwnedBuffer(m_ActiveInstanceBuffer);
    }
    if (m_RtPipeline)
    {
        m_RtPipeline->Shutdown(m_Device);
        m_RtPipeline.reset();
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
            vb.MetalFXDenoised.reset();
            vb.DeviceUpscaler.reset();
            vb.ParkedMetalFXDenoised.reset();
            vb.ParkedDeviceUpscaler.reset();
            vb.ParkedUpscalerInW = vb.ParkedUpscalerInH = 0;
            vb.ParkedUpscalerOutW = vb.ParkedUpscalerOutH = 0;
            vb.ParkedUpscalerValid = false;
            vb.UpscalerProbed = false;
            vb.UpscalerHasHistory.reset();
        }
    }
    m_ViewBuffers.Clear();
}

void PathTracingService::DestroyOwnedBuffer(Rendering::BufferHandle& handle)
{
    if (m_Device && handle.IsValid())
        m_Device->DestroyBuffer(handle);
    handle = {};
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
    m_SingleBoxEmitter = false;
    m_EmissiveTotalWeight = 0.0f;
    m_EmissiveHash = 0;
    m_MaterialFlags.clear();
    m_MaterialFlagsStamp = {};
    m_HasTransmissiveMaterials = false;
    m_HasSubsurfaceMaterials = false;
    m_RetiredInstanceBuffers.clear();
    m_ViewBuffers.Clear(); // Old device already freed device resources
    m_TracePipeline = {};
    if (m_RtPipeline)
    {
        m_RtPipeline->Shutdown(nullptr);
        m_RtPipeline.reset();
    }
    m_RtPipelineAttempted = false;
    m_NetworkPipeline = {};
    m_NetworkMeta.reset();
    m_NetworkWeights = {};
    m_NetworkMode = RayDenoiserMode::ScalarFp32;
    m_NetworkRegLayout = RayDenoiserRegisterLayout::Spill;
    m_NetworkLayoutProbeDone = false;
    m_NetworkLayoutProbeSubmitted = false;
    m_NetworkLayoutProbeFrame = 0;
    m_NetworkLayoutProbeReadback = {};
    m_DenoisePipeline = {};
    m_MotionDenoisePipelines = {};
    m_EnvCdfPipeline = {};
    m_CacheDecayPipeline = {};
    m_WfRayGenPipeline = {};
    m_StandardPipelines.Clear();
    m_WfDirectPipeline = {};
    m_WfDirectOpaquePipeline = {};
    m_WfOpaquePipeline = {};
    m_WfAnalyticPipeline = {};
    m_WfPrepPipeline = {};
    m_WfDiffusePipeline = {};
    m_WfOpaqueDiffusePipeline = {};
    m_WfGlossyPipeline = {};
    m_WfOpaqueGlossyPipeline = {};
    m_WfDeltaPipeline = {};
    m_WfResolvePipeline = {};
    m_MotionResolvePipeline = {};
    m_OpaqueMotionResolvePipeline = {};
    m_CompactDenoisePipeline = {};
    m_TraceMeta.reset();
    m_DenoiseMeta.reset();
    m_EnvCdfMeta.reset();
    m_CacheDecayMeta.reset();
    m_WfRayGenMeta.reset();
    m_WfDirectMeta.reset();
    m_WfDirectOpaqueMeta.reset();
    m_WfOpaqueMeta.reset();
    m_WfAnalyticMeta.reset();
    m_WfPrepMeta.reset();
    m_WfDiffuseMeta.reset();
    m_WfOpaqueDiffuseMeta.reset();
    m_WfGlossyMeta.reset();
    m_WfOpaqueGlossyMeta.reset();
    m_WfDeltaMeta.reset();
    m_WfResolveMeta.reset();
    m_CacheDecaySet0Layout = {};
    m_WfRayGenSet0Layout = {};
    m_WfDirectSet0Layout = {};
    m_WfDirectOpaqueSet0Layout = {};
    m_WfOpaqueSet0Layout = {};
    m_WfAnalyticSet0Layout = {};
    m_WfPrepSet0Layout = {};
    m_WfDiffuseSet0Layout = {};
    m_WfOpaqueDiffuseSet0Layout = {};
    m_WfGlossySet0Layout = {};
    m_WfOpaqueGlossySet0Layout = {};
    m_WfDeltaSet0Layout = {};
    m_WfResolveSet0Layout = {};
    m_DeformPipeline = {};
    m_DeformMeta.reset();
    m_DeformSet0Layout = {};
    m_PredictPipeline = {};
    m_PredictMeta.reset();
    m_PredictSet0Layout = {};
    m_GuidePackPipeline = {};
    m_GuidePackMeta.reset();
    m_GuidePackSet0Layout = {};
    m_DeformEntries.Clear();
    m_DynamicDeformEpoch = 0;
    m_WarnedDeformCap = false;
    m_TickSkinnedPrevAddrBuffer = {};
    m_TickSkinnedPrevAddrOffset = 0;
    m_TickSkinnedPrevAddrBytes = 0;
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
    m_RestorePipeline = {};
    m_RestoreMeta.reset();
    m_RestoreSet0Layout = {};
    m_LinearSampler = {};
    m_PointSampler = {};
    m_ShaderLoadState = ShaderLoadState::Cold;
    m_WarmedEditorPipelines = {};
    m_PendingEditorPipelines = {};
    m_WarnedBindingMismatch = false;
    m_TlasContentValid = false;
    m_BuiltInstanceHash = 0;
    m_PendingTlasHash = 0;
    m_BuiltTlasOpaque = false;
    m_PendingTlasOpaque = false;
    m_LastInstanceCount = 0;
    m_HaveSceneEpoch = false;
    m_LastSceneEpoch = 0;
    m_TlasBuildExecuted.reset();
}

void PathTracingService::TickInactive()
{
    TickDeferredReclaim();
    for (auto& [k, entry] : m_DeformEntries)
        RetireDeformEntry(entry);
    m_DeformEntries.Clear();
    if (m_SkinnedGeometry)
        m_SkinnedGeometry->RetireAll();
    m_TickSkinnedRowMapBuffer = {};
    m_TickSkinnedRowMapOffset = 0;
    m_TickSkinnedRowMapBytes = 0;
    m_TickSkinnedGeomRowsBuffer = {};
    m_TickSkinnedGeomRowsOffset = 0;
    m_TickSkinnedGeomRowsBytes = 0;
    m_TickSkinnedPrevAddrBuffer = {};
    m_TickSkinnedPrevAddrOffset = 0;
    m_TickSkinnedPrevAddrBytes = 0;
    m_DynamicDeformEpoch = 0;
    m_EmissiveTris.clear();
    m_SingleBoxEmitter = false;
    m_EmissiveTotalWeight = 0.0f;
    m_EmissiveHash = 0;
    m_MaterialFlags.clear();
    m_MaterialFlagsStamp = {};
    m_HasTransmissiveMaterials = false;
    m_HasSubsurfaceMaterials = false;
    if (!m_TlasSlot.IsValid())
        return;

    if (m_SceneAS)
        m_SceneAS->ReleaseTlasChannel(m_TlasSlot);
    m_TlasSlot = {};
    m_TlasContentValid = false;
    m_BuiltInstanceHash = 0;
    m_PendingTlasHash = 0;
    m_BuiltTlasOpaque = false;
    m_PendingTlasOpaque = false;
    m_LastInstanceCount = 0;
    m_TlasBuildExecuted.reset();
    m_HaveSceneEpoch = false;
    m_LastSceneEpoch = 0;
    m_LastMaterialStamp = {};
    m_InstanceScratch.clear();
    m_InstanceScratch.shrink_to_fit();
    if (m_RtPipeline)
    {
        m_RtPipeline->Shutdown(m_Device);
        m_RtPipeline.reset();
    }
    ReleaseViewBuffers();
}

void PathTracingService::RebuildEmissiveTriangles(const std::vector<Rendering::GPUInstance>& instances,
                                                  const MaterialSystem* materials)
{
    m_EmissiveTris.clear();
    m_SingleBoxEmitter = false;
    m_EmissiveTotalWeight = 0.0f;
    m_EmissiveHash = 0;
    m_MaterialFlags.clear();
    m_MaterialFlagsStamp = {};
    m_HasTransmissiveMaterials = false;
    m_HasSubsurfaceMaterials = false;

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

        const size_t firstTriangle = m_EmissiveTris.size();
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
            tri.E1AndPad[3] = Rendering::InstanceInColorPass(inst.flags, true) ? 0.0f : 1.0f;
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

        // Only the built-in box guarantees opposing face pairs in this order.
        // Mirrored transforms reverse the winding used by the visibility test.
        if (firstTriangle == 0 && m_EmissiveTris.size() == 12 && count == 36 &&
            src.AssetGuid == PrimitiveGenerator::CubeGuid() && src.SubmeshIndex == 0)
        {
            using Mathematics::Vector3;
            const Vector3 x{m[0], m[1], m[2]};
            const Vector3 y{m[4], m[5], m[6]};
            const Vector3 z{m[8], m[9], m[10]};
            const Material* mat = materials->FindMaterialByGpuIndex(inst.materialIndex);
            m_SingleBoxEmitter = mat && mat->GetAlphaMode() == MaterialAlphaMode::Opaque &&
                                 !MaterialDeformsVertices(*mat) && Vector3::Dot(Vector3::Cross(x, y), z) > 0.0f;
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
        m_HasSubsurfaceMaterials = false;
        return;
    }
    const MaterialRegistryStamp stamp = materials->GetRegistryStamp();
    if (stamp == m_MaterialFlagsStamp && !m_MaterialFlags.empty())
        return;
    m_MaterialFlagsStamp = stamp;
    m_MaterialFlags.clear();
    m_HasTransmissiveMaterials = false;
    m_HasSubsurfaceMaterials = false;
    materials->Registry().ForEach([this](const GUID&, const Material& mat) {
        const uint32_t slot = mat.GetGpuSceneMaterialIndex();
        if (slot == Material::kInvalidSSBOIndex)
            return;
        uint32_t flags = 0u;
        const auto kw = mat.GetVariantKey().materialKeywords;
        if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::Transmission) ||
            Rendering::HasKeyword(kw, Rendering::MaterialKeyword::TransmissionThick))
        {
            flags |= kTransmissionFlag;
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
        {
            flags |= (1u << 6);
            m_HasSubsurfaceMaterials = true;
        }
        const auto& surface = mat.GetCompileSpec().surfaceShaderPath;
        if (surface == "Surfaces/standard_pbr_gltf.glsl")
        {
            flags |= (1u << 7);
            if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::Anisotropy))
                flags |= (1u << 8);
            if (Rendering::HasKeyword(kw, Rendering::MaterialKeyword::TransmissionThick))
                flags |= (1u << 9);

            const auto& transforms = mat.GetTextureTransforms();
            bool needsUv1 = false;
            for (size_t textureSlot = 5; textureSlot < 12; ++textureSlot)
                needsUv1 |= transforms[textureSlot * 8 + 3] == 1.0f;
            if (needsUv1)
                flags |= (1u << 10);
        }
        if (slot >= m_MaterialFlags.size())
            m_MaterialFlags.resize(slot + 1u, 0u);
        m_MaterialFlags[slot] = flags;
    });
    // Test the exact table that the GPU reads, including materials behind the camera.
    m_NeedsExtendedMaterials = std::ranges::any_of(
        m_MaterialFlags, [](uint32_t flags) { return (flags & ~kTransmissionFlag) != 0u; });
}

void PathTracingService::LoadShaders(bool editorWarmup)
{
    if (!m_Device || m_ShaderLoadState == ShaderLoadState::Attempted ||
        (editorWarmup && m_ShaderLoadState == ShaderLoadState::MissingOnWarmup))
        return;
    m_ShaderLoadState = ShaderLoadState::Attempted;

    auto loadCompute = [this](const char* pkgPath, const char* debugName, Rendering::ComputePipelineId& outPipe,
                              std::unique_ptr<Rendering::ShaderMeta>& outMeta,
                              Rendering::DescriptorSetLayoutDesc& outLayout, bool denoiseStrips = false) {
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
        if (denoiseStrips)
            cd.Specialization.emplace().AddConstant(1u, 1u);
        outPipe = m_Device->InternComputePipeline(std::move(cd));
    };

    loadCompute("Shaders/path_trace.shaderpkg", "PathTracing.Trace", m_TracePipeline, m_TraceMeta, m_TraceSet0Layout);
    // Both render paths require this package. If the editor got here before
    // it was available, save the one live load attempt for actual use.
    if (editorWarmup && !m_TracePipeline.IsValid())
    {
        m_ShaderLoadState = ShaderLoadState::MissingOnWarmup;
        return;
    }
    if (!m_RtPipelineAttempted && m_TraceMeta && !m_TraceSet0Layout.bindings.empty())
    {
        m_RtPipelineAttempted = true;
        const PathTracingRtPipelineMode rtMode = ResolvePathTracingRtPipelinePolicy(
            m_Device->GetRayTracingPipelineCapabilities(), std::getenv("GE_PT_USE_RT_PIPELINE"));
        if (rtMode != PathTracingRtPipelineMode::Disabled)
        {
            Rendering::DescriptorSetLayoutDesc bindlessLayout{};
            const Rendering::DescriptorSetLayoutDesc* bindlessPtr = nullptr;
            if (m_Device->GetCapabilities().supportsBindlessResources)
            {
                bindlessLayout = TextureService::GetBindlessTextureSetLayout(
                    std::max<uint32_t>(1u, m_Device->GetCapabilities().maxBindlessTextures));
                bindlessPtr = &bindlessLayout;
            }
            auto rtPipeline = std::make_unique<PathTracingRtPipeline>();
            std::string rtErr;
            if (rtPipeline->Initialize(*m_Device, m_TraceSet0Layout, bindlessPtr, rtMode, &rtErr))
            {
                Logger::Log::Info("PathTracingService: enabled hardware ray-tracing pipeline ({})",
                                  rtPipeline->UsesSer() ? "SER" : "traceRayEXT");
                m_RtPipeline = std::move(rtPipeline);
            }
            else
            {
                Logger::Log::Warning("PathTracingService: RT pipeline unavailable, falling back to ray query: {}",
                                     rtErr);
            }
        }
    }
    const auto vendor = m_Device->GetCapabilities().vendor;
    const bool denoiseStrips = UseDenoiseStrips(m_Device->GetAPI(), vendor);
    loadCompute("Shaders/path_trace_denoise.shaderpkg", "PathTracing.Denoise", m_DenoisePipeline, m_DenoiseMeta,
                m_DenoiseSet0Layout, denoiseStrips);
    // The shader uses one-based IDs so zero can select the general path.
    if (m_DenoisePipeline.IsValid())
    {
        const auto hardware = m_Device->GetHardwareDescription();
        Logger::Log::Info("PathTracing: wavelet denoiser on {} uses {}",
                          hardware.empty() ? Rendering::GpuVendorName(vendor) : hardware.c_str(),
                          denoiseStrips ? "16-column strips" : "native workgroup order");
        for (uint32_t passIndex = 0; passIndex < m_MotionDenoisePipelines.size(); ++passIndex)
        {
            const auto* desc = m_Device->LookupComputePipeline(m_DenoisePipeline);
            if (!desc)
                break;
            auto motion = *desc;
            // Preserve the device schedule when specializing the motion scale.
            if (!motion.Specialization)
                motion.Specialization.emplace();
            motion.Specialization->AddConstant(0u, passIndex + 1u);
            motion.DebugName += passIndex == kAdaptiveMotionSlot ? ".MotionAdaptive" : ".Motion";
            m_MotionDenoisePipelines[passIndex] = m_Device->InternComputePipeline(motion);
            if (passIndex == 0u)
            {
                motion.Specialization->AddConstant(2u, 1u);
                motion.DebugName += ".Compact";
                m_CompactDenoisePipeline = m_Device->InternComputePipeline(motion);
            }
        }
    }
    if (const char* neural = std::getenv("GE_PT_NEURAL_DENOISE"); neural && std::strcmp(neural, "1") == 0)
    {
        const char* wmmaEnv = std::getenv("GE_PT_NEURAL_WMMA");
        const char* int8Env = std::getenv("GE_PT_NEURAL_INT8");
        const bool allowWmma = !(wmmaEnv && std::strcmp(wmmaEnv, "0") == 0);
        const bool allowInt8 = !(int8Env && std::strcmp(int8Env, "0") == 0);
        const auto& caps = m_Device->GetCapabilities();
        m_NetworkMode = RayDenoiserMode::ScalarFp32;
        if (allowWmma && allowInt8 && caps.supportsCooperativeMatrix16x16x32INT8)
        {
            loadCompute("Shaders/path_trace_rdnn_coopmat_i8_k32.shaderpkg",
                        "PathTracing.RayDenoiser.WMMA.INT8.K32",
                        m_NetworkPipeline, m_NetworkMeta, m_NetworkSet0Layout);
            if (m_NetworkPipeline.IsValid())
                m_NetworkMode = RayDenoiserMode::CoopMatInt8K32;
        }
        if (!m_NetworkPipeline.IsValid() && allowWmma && allowInt8 && caps.supportsCooperativeMatrix16x16x16INT8)
        {
            loadCompute("Shaders/path_trace_rdnn_coopmat_i8_k16.shaderpkg",
                        "PathTracing.RayDenoiser.WMMA.INT8.K16",
                        m_NetworkPipeline, m_NetworkMeta, m_NetworkSet0Layout);
            if (m_NetworkPipeline.IsValid())
                m_NetworkMode = RayDenoiserMode::CoopMatInt8K16;
        }
        if (!m_NetworkPipeline.IsValid() && allowWmma && caps.supportsCooperativeMatrix16x16FP16)
        {
            loadCompute("Shaders/path_trace_rdnn_coopmat.shaderpkg", "PathTracing.RayDenoiser.WMMA",
                        m_NetworkPipeline, m_NetworkMeta, m_NetworkSet0Layout);
            if (m_NetworkPipeline.IsValid())
                m_NetworkMode = RayDenoiserMode::CoopMatFp16;
        }
        if (!m_NetworkPipeline.IsValid())
        {
            loadCompute("Shaders/path_trace_rdnn.shaderpkg", "PathTracing.RayDenoiser", m_NetworkPipeline,
                        m_NetworkMeta, m_NetworkSet0Layout);
            m_NetworkMode = RayDenoiserMode::ScalarFp32;
        }
    }
    loadCompute("Shaders/path_trace_env_cdf.shaderpkg", "PathTracing.EnvCdf", m_EnvCdfPipeline, m_EnvCdfMeta,
                m_EnvCdfSet0Layout);
    loadCompute("Shaders/path_trace_cache_decay.shaderpkg", "PathTracing.CacheDecay", m_CacheDecayPipeline,
                m_CacheDecayMeta, m_CacheDecaySet0Layout);
    loadCompute("Shaders/path_trace_wf_raygen.shaderpkg", "PathTracing.WF.RayGen", m_WfRayGenPipeline, m_WfRayGenMeta,
                m_WfRayGenSet0Layout);
    loadCompute("Shaders/path_trace_wf_raygen_direct.shaderpkg", "PathTracing.WF.RayGen.Direct",
                m_WfDirectPipeline, m_WfDirectMeta, m_WfDirectSet0Layout);
    loadCompute("Shaders/path_trace_wf_raygen_direct_opaque.shaderpkg", "PathTracing.WF.RayGen.Direct.Opaque",
                m_WfDirectOpaquePipeline, m_WfDirectOpaqueMeta, m_WfDirectOpaqueSet0Layout);
    loadCompute("Shaders/path_trace_wf_raygen_opaque.shaderpkg", "PathTracing.WF.RayGen.Opaque",
                m_WfOpaquePipeline, m_WfOpaqueMeta, m_WfOpaqueSet0Layout);
    loadCompute("Shaders/path_trace_wf_raygen_analytic.shaderpkg", "PathTracing.WF.RayGen.Analytic",
                m_WfAnalyticPipeline, m_WfAnalyticMeta, m_WfAnalyticSet0Layout);
    loadCompute("Shaders/path_trace_wf_prep.shaderpkg", "PathTracing.WF.Prep", m_WfPrepPipeline, m_WfPrepMeta,
                m_WfPrepSet0Layout);
    loadCompute("Shaders/path_trace_wf_diffuse.shaderpkg", "PathTracing.WF.Diffuse", m_WfDiffusePipeline,
                m_WfDiffuseMeta, m_WfDiffuseSet0Layout);
    loadCompute("Shaders/path_trace_wf_diffuse_opaque.shaderpkg", "PathTracing.WF.Diffuse.Opaque",
                m_WfOpaqueDiffusePipeline, m_WfOpaqueDiffuseMeta, m_WfOpaqueDiffuseSet0Layout);
    loadCompute("Shaders/path_trace_wf_glossy.shaderpkg", "PathTracing.WF.Glossy", m_WfGlossyPipeline, m_WfGlossyMeta,
                m_WfGlossySet0Layout);
    loadCompute("Shaders/path_trace_wf_glossy_opaque.shaderpkg", "PathTracing.WF.Glossy.Opaque",
                m_WfOpaqueGlossyPipeline, m_WfOpaqueGlossyMeta, m_WfOpaqueGlossySet0Layout);
    loadCompute("Shaders/path_trace_wf_delta.shaderpkg", "PathTracing.WF.Delta", m_WfDeltaPipeline, m_WfDeltaMeta,
                m_WfDeltaSet0Layout);
    // Keep the full pipeline available for material edits. The specialization
    // shares its shader and layouts, including every texture binding.
    for (const auto full : {m_WfRayGenPipeline, m_WfDirectPipeline, m_WfDirectOpaquePipeline, m_WfOpaquePipeline,
                            m_WfAnalyticPipeline,
                            m_WfDiffusePipeline, m_WfGlossyPipeline, m_WfOpaqueDiffusePipeline,
                            m_WfOpaqueGlossyPipeline, m_WfDeltaPipeline})
    {
        if (!full.IsValid())
            continue;
        const auto* desc = m_Device->LookupComputePipeline(full);
        if (!desc)
            continue;
        auto standard = *desc;
        standard.Specialization.emplace().AddConstant(kPathTracingMaterialMaskId, kTransmissionFlag);
        standard.DebugName += ".Standard";
        StandardPipelines variants{};
        variants.General = m_Device->InternComputePipeline(standard);
        standard.Specialization->AddConstant(kPathTracingMeshOnlyId, 1u);
        standard.DebugName += ".MeshOnly";
        variants.MeshOnly = m_Device->InternComputePipeline(standard);
        m_StandardPipelines.InsertOrAssign(full.Value, variants);
    }
    loadCompute("Shaders/path_trace_wf_resolve.shaderpkg", "PathTracing.WF.Resolve", m_WfResolvePipeline,
                m_WfResolveMeta, m_WfResolveSet0Layout);
    if (m_WfResolvePipeline.IsValid())
    {
        if (const auto* desc = m_Device->LookupComputePipeline(m_WfResolvePipeline))
        {
            auto motion = *desc;
            motion.Specialization.emplace().AddConstant(1u, 1u);
            motion.DebugName += ".Motion";
            m_MotionResolvePipeline = m_Device->InternComputePipeline(motion);
            motion.Specialization->AddConstant(3u, 1u);
            motion.DebugName += ".Opaque";
            m_OpaqueMotionResolvePipeline = m_Device->InternComputePipeline(motion);
        }
    }
    loadCompute("Shaders/pt_deform_positions.shaderpkg", "PathTracing.DeformPositions", m_DeformPipeline,
                m_DeformMeta, m_DeformSet0Layout);
    loadCompute("Shaders/pt_predict.shaderpkg", "PathTracing.Predict", m_PredictPipeline,
                m_PredictMeta, m_PredictSet0Layout);
    loadCompute("Shaders/pt_guide_pack.shaderpkg", "PathTracing.GuidePack", m_GuidePackPipeline,
                m_GuidePackMeta, m_GuidePackSet0Layout);

    loadCompute("Shaders/temporal_upscale_restore.shaderpkg", "PathTracing.SpatialFallback", m_RestorePipeline,
                m_RestoreMeta, m_RestoreSet0Layout);
    if (!m_LinearSampler.IsValid())
        m_LinearSampler = m_Device->CreateSampler(Rendering::SamplerDesc::MaterialLinearClamp("PathTracing.LinearClamp"));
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
                                  uint64_t skinPaletteBytes,
                                  const PathTracingDeformInputs* deformInputs)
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
            m_BuiltTlasOpaque = m_PendingTlasOpaque;
        }
        m_TlasBuildExecuted.reset();
    }

    for (auto& [k, entry] : m_DeformEntries)
    {
        if (entry.PendingConfirm && entry.PendingConfirm->load(std::memory_order_acquire))
        {
            entry.Ready = true;
            entry.PendingConfirm.reset();
        }
    }

    const std::vector<Rendering::GPUInstance>& instances = m_GpuScene->GetInstances();

    DDGISkinnedGeometry::TickResult skinned;
    bool hasSkinnedInstances = false;
    for (const Rendering::GPUInstance& inst : instances)
    {
        if (inst.skinPaletteOffset != 0u)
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

    // Vertex-modifier deformation baking (foliage wind sway, height displacement).
    struct DeformDispatch
    {
        Rendering::RenderGraph::RGFrame::TypedUpload<DeformParamsUBO> Ub;
        Rendering::BufferHandle CoreVB{};
        uint64_t CoreBytes = 0;
        Rendering::BufferHandle Out{};
        uint64_t OutBytes = 0;
        uint32_t Groups = 0;
    };
    struct PendingDeformBuild
    {
        Rendering::AccelerationStructureHandle Handle{};
        Rendering::BlasTriangleGeometry Geometry{};
        Rendering::RenderGraph::RGBuffer DeformRG{};
        bool PreferUpdate = false;
    };
    struct DeformTlasRow
    {
        uint32_t InstanceIndex = 0;
        uint64_t BlasAddress = 0;
        DDGISkinnedGeometry::SkinnedGeomRowGPU GeomRow{};
        uint64_t PrevVertexAddress = 0;
    };

    auto deformDispatches = std::make_shared<std::vector<DeformDispatch>>();
    auto deformBuilds = std::make_shared<std::vector<PendingDeformBuild>>();
    std::vector<DeformTlasRow> deformTlasRows;
    std::vector<uint8_t> deformInstanceOverride(instances.size(), 0u);
    std::shared_ptr<std::atomic<bool>> deformConfirmToken;
    std::vector<Rendering::RenderGraph::RGBuffer> deformOutHandles;
    bool hasTimeVaryingDeform = false;

    if (m_DeformPipeline.IsValid() && m_DeformMeta != nullptr && m_MeshRegistry != nullptr && materials != nullptr)
    {
        const float deformTime = deformInputs ? deformInputs->DeformationTimeSeconds : 0.0f;
        const WeatherWindGPU* weatherWind = deformInputs ? deformInputs->WeatherWind : nullptr;
        const StringId kFoliageWindHeightId = HashStringId("foliageWindHeight");
        const StringId kFoliageWindMotionId = HashStringId("foliageWindMotion");
        const StringId kHeightDispParamsId = HashStringId("heightDisplacementParams");
        const StringId kHeightFreqId = HashStringId("heightFrequency");

        std::vector<uint64_t> touchedDeformKeys;
        for (uint32_t i = 0; i < instances.size(); ++i)
        {
            const Rendering::GPUInstance& inst = instances[i];
            if (inst.skinPaletteOffset != 0u)
                continue;
            const Material* mat = materials->FindMaterialByGpuIndex(inst.materialIndex);
            if (!mat || !MaterialDeformsVertices(*mat))
                continue;

            const std::string& vmPath = mat->GetCompileSpec().vertexModifierPath;
            uint32_t deformMode = 0u;
            if (vmPath.find("foliage_wind") != std::string::npos)
                deformMode = 1u;
            else if (vmPath.find("height_displacement") != std::string::npos)
                deformMode = 2u;
            if (deformMode == 0u)
                continue;

            const Rendering::MeshGPUEntry* meshEntry = nullptr;
            {
                Rendering::MeshGPURegistry::TableScope scope(*m_MeshRegistry);
                m_MeshRegistry->ForEachEntry([&](const Rendering::MeshGPUEntry& cand) {
                    if (!meshEntry && cand.gpuMeshIndex == inst.meshIndex)
                    {
                        meshEntry = &cand;
                    }
                });
            }
            if (!meshEntry || meshEntry->indexCount < 3u ||
                meshEntry->topology != Rendering::PrimitiveTopology::TriangleList)
                continue;
            const uint32_t coreStride = m_MeshRegistry->GetEntryCoreStrideBytes(*meshEntry);
            Rendering::MeshGPUEntryBindings bindings{};
            if (coreStride < 12u || (coreStride % 4u) != 0u ||
                !m_MeshRegistry->TryGetDrawableBindings(*meshEntry, bindings))
                continue;
            const uint32_t vertexCount = static_cast<uint32_t>(meshEntry->coreSubAlloc.Size / coreStride);
            if (vertexCount == 0u)
                continue;
            const uint64_t indexAddr = m_Device->GetBufferDeviceAddress(bindings.indexBuffer);
            if (indexAddr == 0u)
                continue;

            DeformParamsUBO dub{};
            dub.Params[0] = vertexCount;
            dub.Params[1] = coreStride / 4u;
            dub.Params[2] = deformMode;
            dub.Params[3] = meshEntry->vertexOffset;
            dub.AttrOffsets[0] = CoreNormalOffsetFloats(meshEntry->vertexFlags);
            dub.AttrOffsets[1] = CoreUv0OffsetFloats(meshEntry->vertexFlags);

            if (deformMode == 1u)
            {
                Mathematics::Vector2 windHeight(0.0f, 1.0f);
                Mathematics::Vector2 windMotion(0.0f, 0.0f);
                (void)mat->GetVector(kFoliageWindHeightId, &windHeight.x, 2u);
                (void)mat->GetVector(kFoliageWindMotionId, &windMotion.x, 2u);
                const float swayMeters = windMotion.x;
                if (swayMeters <= 0.0f || !weatherWind || weatherWind->Count[0] < 1.0f)
                    continue;
                const Mathematics::Matrix4x4 worldMatrix =
                    ComposeWorldModelMatrix(inst.transform, inst.sectorPacked[0], inst.sectorPacked[1]);
                const float* m = worldMatrix.Data();
                const Mathematics::Vector3 root(m[12], m[13], m[14]);
                const ResolvedWind resolved = ResolveWeatherWindFromGpu(root, weatherWind);
                const float speed = std::sqrt(resolved.VelocityX * resolved.VelocityX +
                                              resolved.VelocityZ * resolved.VelocityZ);
                if (speed < 1e-4f)
                    continue;
                auto normLen = [](float x, float y, float z) {
                    const float l = std::sqrt(x * x + y * y + z * z);
                    return l > 1e-6f ? l : 1.0f;
                };
                const float l0 = normLen(m[0], m[1], m[2]);
                const float l2 = normLen(m[8], m[9], m[10]);
                float dirX = (resolved.VelocityX * m[0] + resolved.VelocityZ * m[2]) / l0;
                float dirY = (resolved.VelocityX * m[8] + resolved.VelocityZ * m[10]) / l2;
                const float dirLen = std::max(std::sqrt(dirX * dirX + dirY * dirY), 1e-4f);
                dirX /= dirLen;
                dirY /= dirLen;
                const float strength = std::min(speed * 0.1f, 1.0f);
                const float phase = (root.x * 0.6f + root.z * 0.8f) / resolved.GustScale;
                dub.Deform0 = Mathematics::Vector4(dirX, dirY, strength, phase);
                dub.Deform1 = Mathematics::Vector4(resolved.GustFrequency, deformTime, windHeight.x, windHeight.y);
                dub.Deform2 = Mathematics::Vector4(swayMeters, 0.0f, 0.0f, 0.0f);
                hasTimeVaryingDeform = true;
            }
            else
            {
                Mathematics::Vector2 dispParams(0.15f, 0.0f);
                (void)mat->GetVector(kHeightDispParamsId, &dispParams.x, 2u);
                const float freq = mat->GetFloat(kHeightFreqId, 2.0f);
                dub.Deform0 = Mathematics::Vector4(dispParams.x, dispParams.y, freq, 0.0f);
            }

            const uint64_t key = (static_cast<uint64_t>(i) << 32) | inst.meshIndex;
            DeformEntry* entry = m_DeformEntries.Find(key);
            if (entry &&
                (entry->VertexCount != vertexCount || entry->CoreStrideBytes != coreStride ||
                 entry->IndexAddress != indexAddr || entry->FirstIndex != meshEntry->firstIndex ||
                 entry->IndexCount != meshEntry->indexCount || entry->IndexKind != meshEntry->indexType))
            {
                RetireDeformEntry(*entry);
                m_DeformEntries.Erase(key);
                entry = nullptr;
            }
            if (!entry)
            {
                if (m_DeformEntries.Size() >= kMaxDeformEntries)
                {
                    if (!m_WarnedDeformCap)
                    {
                        m_WarnedDeformCap = true;
                        Logger::Log::Warning("PathTracingService: over {} deformed instances", kMaxDeformEntries);
                    }
                    continue;
                }
                DeformEntry fresh{};
                fresh.VertexCount = vertexCount;
                fresh.CoreStrideBytes = coreStride;
                fresh.IndexAddress = indexAddr;
                fresh.FirstIndex = meshEntry->firstIndex;
                fresh.IndexCount = meshEntry->indexCount;
                fresh.IndexKind = meshEntry->indexType;
                fresh.HasNormal = dub.AttrOffsets[0] != 0xFFFFFFFFu;
                fresh.HasUv0 = dub.AttrOffsets[1] != 0xFFFFFFFFu;

                const uint64_t deformBytes = static_cast<uint64_t>(vertexCount) * kDeformVertexStrideBytes;
                const uint32_t deformUsage =
                    static_cast<uint32_t>(Rendering::BufferUsage::Storage |
                                          Rendering::BufferUsage::AccelerationStructureBuildInput |
                                          Rendering::BufferUsage::ShaderDeviceAddress);
                bool okAlloc = true;
                for (uint32_t s = 0; s < 2u; ++s)
                {
                    size_t slotCap = 0u;
                    if (!EnsureOwnedBuffer(m_Device, fresh.DeformedPositions[s], slotCap, deformBytes, deformUsage,
                                           Rendering::BufferMemoryUsage::DeviceLocal,
                                           Rendering::BufferCreateFlags::None, "PathTracing.DeformedPositions") ||
                        !fresh.DeformedPositions[s].IsValid())
                    {
                        okAlloc = false;
                        break;
                    }
                    fresh.DeformedPositionsAddress[s] =
                        m_Device->GetBufferDeviceAddress(fresh.DeformedPositions[s]);
                    if (fresh.DeformedPositionsAddress[s] == 0u)
                    {
                        okAlloc = false;
                        break;
                    }
                }
                if (!okAlloc)
                {
                    for (Rendering::BufferHandle b : fresh.DeformedPositions)
                        if (b.IsValid())
                            m_RetiredInstanceBuffers.push_back(RetiredInstanceBuffer{b, m_FrameClock});
                    continue;
                }
                fresh.Geometry.VertexAddress = fresh.DeformedPositionsAddress[0];
                fresh.Geometry.VertexStrideBytes = kDeformVertexStrideBytes;
                fresh.Geometry.FirstVertex = 0u;
                fresh.Geometry.MaxVertex = vertexCount - 1u;
                fresh.Geometry.IndexAddress = indexAddr;
                fresh.Geometry.FirstIndex = meshEntry->firstIndex;
                fresh.Geometry.IndexCount = meshEntry->indexCount;
                fresh.Geometry.IndexKind = static_cast<Rendering::IndexType>(meshEntry->indexType);
                fresh.Geometry.AllowUpdate = true;
                fresh.Geometry.AllowCompaction = false;
                fresh.Blas = m_Backend->CreateBlas(fresh.Geometry);
                if (!fresh.Blas.IsValid())
                {
                    for (Rendering::BufferHandle b : fresh.DeformedPositions)
                        if (b.IsValid())
                            m_RetiredInstanceBuffers.push_back(RetiredInstanceBuffer{b, m_FrameClock});
                    continue;
                }
                fresh.BlasAddress = m_Backend->GetBlasDeviceAddress(fresh.Blas);
                entry = &m_DeformEntries.GetOrInsert(key);
                *entry = std::move(fresh);
            }

            entry->LastSeenTick = m_FrameClock;
            if (entry->Ready)
            {
                const uint32_t prevSlot = entry->ActiveSlot & 1u;
                entry->ActiveSlot ^= 1u;
                entry->HasPrevPose = true;
                const uint32_t curSlot = entry->ActiveSlot & 1u;
                entry->Geometry.VertexAddress = entry->DeformedPositionsAddress[curSlot];

                DeformTlasRow drow{};
                drow.InstanceIndex = i;
                drow.BlasAddress = entry->BlasAddress;
                drow.GeomRow.VertexAddress = entry->DeformedPositionsAddress[curSlot];
                drow.GeomRow.IndexAddress = entry->Geometry.IndexAddress;
                drow.GeomRow.VertexStrideBytes = kDeformVertexStrideBytes;
                drow.GeomRow.FirstVertex = 0u;
                drow.GeomRow.FirstIndex = entry->FirstIndex;
                drow.GeomRow.IndexKind = entry->IndexKind;
                drow.GeomRow.UV0OffsetBytes = entry->HasUv0 ? kDeformUv0OffsetBytes : 0xFFFFFFFFu;
                drow.GeomRow.NormalOffsetBytes = entry->HasNormal ? 12u : 0xFFFFFFFFu;
                drow.GeomRow.UV1Address = m_MeshRegistry->GetEntryUV1Address(*meshEntry, bindings);
                drow.PrevVertexAddress =
                    entry->HasPrevPose ? entry->DeformedPositionsAddress[prevSlot] : entry->DeformedPositionsAddress[curSlot];
                deformTlasRows.push_back(drow);
                deformInstanceOverride[i] = 1u;
            }
            if (!m_Backend->ReserveBlasScratch(entry->Blas))
                continue;

            const uint32_t curSlot = entry->ActiveSlot & 1u;
            const uint64_t vertEnd = static_cast<uint64_t>(meshEntry->vertexOffset) + vertexCount;
            DeformDispatch d{};
            d.Ub = frame.AllocUpload<DeformParamsUBO>();
            if (!d.Ub.Valid())
                continue;
            *d.Ub.Ptr = dub;
            d.CoreVB = bindings.coreVB;
            d.CoreBytes = vertEnd * coreStride;
            d.Out = entry->DeformedPositions[curSlot];
            d.OutBytes = static_cast<uint64_t>(vertexCount) * kDeformVertexStrideBytes;
            d.Groups = (vertexCount + 63u) / 64u;
            deformDispatches->push_back(d);

            const auto outRg = frame.ImportExternalBuffer("PathTracing.DeformedPositions", d.Out, d.OutBytes);
            deformOutHandles.push_back(outRg);
            deformBuilds->push_back(PendingDeformBuild{entry->Blas, entry->Geometry, outRg, entry->Ready});
            touchedDeformKeys.push_back(key);
        }

        if (!deformDispatches->empty())
        {
            deformConfirmToken = std::make_shared<std::atomic<bool>>(false);
            for (uint64_t k : touchedDeformKeys)
            {
                if (DeformEntry* e = m_DeformEntries.Find(k))
                    e->PendingConfirm = deformConfirmToken;
            }

            const Rendering::ComputePipelineId deformPipe = m_DeformPipeline;
            const Rendering::DescriptorSetLayoutDesc deformLayout = m_DeformSet0Layout;
            const Rendering::ShaderMeta* deformMeta = m_DeformMeta.get();
            frame.AddComputePass(
                "PathTracing.DeformPositions", Rendering::PassPhase::kEarlySetup,
                [deformOutHandles, &deformPipe](Rendering::RenderGraph::RGPassBuilder& p) {
                    p.UsePipeline(deformPipe);
                    p.PreventCulling();
                    for (const auto& b : deformOutHandles)
                        p.Write(b, Rendering::RenderGraph::RGBufferWrite::Storage);
                },
                [deformDispatches, deformPipe, deformLayout, deformMeta](Rendering::RenderGraph::RGContext& ctx) {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl || !deformMeta)
                        return;
                    const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(deformPipe);
                    if (!pipe.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    for (const DeformDispatch& d : *deformDispatches)
                    {
                        Rendering::DescriptorSetDesc dsDesc{};
                        dsDesc.layout = deformLayout;
                        dsDesc.transient = true;
                        dsDesc.debugName = "PathTracing.DeformPositions.Set0";
                        auto ds = dev->CreateDescriptorSet(dsDesc);
                        if (!ds.IsValid())
                            continue;
                        Rendering::NamedDescriptorWriter wd(dev, ds, *deformMeta, 0);
                        wd.AddUniformBuffer("DeformParams", d.Ub.Buffer, d.Ub.Offset, sizeof(DeformParamsUBO));
                        wd.AddStorageBuffer("CoreVertices", d.CoreVB, 0, d.CoreBytes);
                        wd.AddStorageBuffer("DeformedPositions", d.Out, 0, d.OutBytes);
                        wd.Flush();
                        cl->BindDescriptorSet(0, ds, pipe);
                        cl->Dispatch(d.Groups, 1u, 1u);
                    }
                });
        }
    }

    // Retire stale deform entries
    {
        std::vector<uint64_t> staleKeys;
        m_DeformEntries.ForEach([&](uint64_t key, const DeformEntry& e) {
            if ((m_FrameClock - e.LastSeenTick) > kDeformRetireTicks)
                staleKeys.push_back(key);
        });
        for (uint64_t key : staleKeys)
        {
            if (DeformEntry* e = m_DeformEntries.Find(key))
            {
                RetireDeformEntry(*e);
                m_DeformEntries.Erase(key);
            }
        }
    }

    if (deformTlasRows.empty())
    {
        m_TickSkinnedRowMapBuffer = skinned.RowMapBuffer;
        m_TickSkinnedRowMapOffset = skinned.RowMapOffset;
        m_TickSkinnedRowMapBytes = skinned.RowMapBytes;
        m_TickSkinnedGeomRowsBuffer = skinned.GeomRowsBuffer;
        m_TickSkinnedGeomRowsOffset = skinned.GeomRowsOffset;
        m_TickSkinnedGeomRowsBytes = skinned.GeomRowsBytes;
        m_TickSkinnedPrevAddrBuffer = skinned.PrevVertexAddrBuffer;
        m_TickSkinnedPrevAddrOffset = skinned.PrevVertexAddrOffset;
        m_TickSkinnedPrevAddrBytes = skinned.PrevVertexAddrBytes;
    }
    else
    {
        const size_t totalRows = skinned.TlasRows.size() + deformTlasRows.size();
        const uint64_t mapBytes = static_cast<uint64_t>(std::max<size_t>(instances.size(), 1u)) * sizeof(uint32_t);
        const uint64_t rowsBytes =
            static_cast<uint64_t>(totalRows) * sizeof(DDGISkinnedGeometry::SkinnedGeomRowGPU);
        const uint64_t prevBytes = static_cast<uint64_t>(totalRows) * sizeof(uint64_t);
        auto mapAlloc = frame.AllocUpload(mapBytes, 4u);
        auto rowsAlloc = frame.AllocUpload(rowsBytes, 16u);
        auto prevAlloc = frame.AllocUpload(prevBytes, 8u);
        if (mapAlloc.Valid() && rowsAlloc.Valid() && prevAlloc.Valid())
        {
            auto* map = static_cast<uint32_t*>(mapAlloc.Ptr);
            std::fill(map, map + std::max<size_t>(instances.size(), 1u), 0xFFFFFFFFu);
            auto* rows = static_cast<DDGISkinnedGeometry::SkinnedGeomRowGPU*>(rowsAlloc.Ptr);
            auto* prevs = static_cast<uint64_t*>(prevAlloc.Ptr);
            size_t dstRow = 0u;
            for (const DDGISkinnedGeometry::SkinnedTlasRow& sr : skinned.TlasRows)
            {
                if (sr.InstanceIndex < instances.size())
                    map[sr.InstanceIndex] = static_cast<uint32_t>(dstRow);
                rows[dstRow] = sr.GeomRow;
                prevs[dstRow] = sr.PrevVertexAddress;
                ++dstRow;
            }
            for (const DeformTlasRow& dr : deformTlasRows)
            {
                if (dr.InstanceIndex < instances.size())
                    map[dr.InstanceIndex] = static_cast<uint32_t>(dstRow);
                rows[dstRow] = dr.GeomRow;
                prevs[dstRow] = dr.PrevVertexAddress;
                ++dstRow;
            }
            m_TickSkinnedRowMapBuffer = mapAlloc.Buffer;
            m_TickSkinnedRowMapOffset = mapAlloc.Offset;
            m_TickSkinnedRowMapBytes = mapBytes;
            m_TickSkinnedGeomRowsBuffer = rowsAlloc.Buffer;
            m_TickSkinnedGeomRowsOffset = rowsAlloc.Offset;
            m_TickSkinnedGeomRowsBytes = rowsBytes;
            m_TickSkinnedPrevAddrBuffer = prevAlloc.Buffer;
            m_TickSkinnedPrevAddrOffset = prevAlloc.Offset;
            m_TickSkinnedPrevAddrBytes = prevBytes;
        }
    }

    const bool skinnedActive = !skinned.Builds.empty() || !skinned.TlasRows.empty();
    const bool deformActive = !deformBuilds->empty() || !deformTlasRows.empty();
    const bool anyBecameReady = m_SceneAS->BlasBecameReadyThisFrame();
    const bool anyBlasUpdatedInPlace = m_SceneAS->AnyBlasUpdatedInPlaceThisFrame();
    const bool dynamicGeometryActive =
        anyBlasUpdatedInPlace || hasSkinnedInstances || hasTimeVaryingDeform || !deformBuilds->empty();
    std::shared_ptr<SceneAccelerationStructureService::BuildConfirmToken> blasConfirmToken;
    std::vector<SceneAccelerationStructureService::PendingBlasBuild> builds =
        m_SceneAS->CollectPendingBuilds(blasConfirmToken);

    const MaterialRegistryStamp materialStamp =
        materials ? materials->GetRegistryStamp() : MaterialRegistryStamp{};
    const bool materialChanged = !(materialStamp == m_LastMaterialStamp);
    const bool epochChanged = !m_HaveSceneEpoch || sceneEpoch != m_LastSceneEpoch || materialChanged;
    m_HaveSceneEpoch = true;
    m_LastSceneEpoch = sceneEpoch;
    m_LastMaterialStamp = materialStamp;
    const bool hadExtra =
        m_ActiveInstanceBuffer.IsValid() && m_ActiveInstanceBuffer.id != m_GpuScene->GetInstanceBuffer().id;
    const bool needRefresh = epochChanged || anyBecameReady || !m_TlasContentValid || skinnedActive ||
                             deformActive || dynamicGeometryActive || !m_ExtraInstances.empty() || hadExtra;
    if (!needRefresh && builds.empty())
        return;

    bool doTlasBuild = false;
    uint32_t count = 0;
    bool allOpaque = true;
    uint64_t refreshHash = 0;
    if (needRefresh)
    {
        m_InstanceScratch.clear();
        m_InstanceScratch.reserve(instances.size() + m_ExtraInstances.size());
        RebuildEmissiveTriangles(instances, materials);
        RebuildMaterialFlags(materials);
        Mathematics::Vector3 transmissionCenter{};
        float transmissionRadius = 0.0f;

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
            dst.CustomIndexAndMask = (instanceIdx & 0x00FFFFFFu) | (TraceVisibility(inst.flags) << 24);
            const uint32_t flags = ResolveTlasInstanceFlags(materials, inst.materialIndex);
            allOpaque &= (flags & Rendering::kTlasInstanceFlagForceOpaque) != 0u;
            dst.SbtOffsetAndFlags = (flags & 0xFFu) << 24;
            dst.BlasAddress = blasAddress;
            m_InstanceScratch.push_back(dst);

            // The opaque depth buffer can see through glass. Bound all transmissive
            // instances once per TLAS refresh, including those outside the current view.
            if (transmissionRadius < 0.0f || inst.materialIndex >= m_MaterialFlags.size() ||
                (m_MaterialFlags[inst.materialIndex] & kTransmissionFlag) == 0u)
                return;
            const auto center = Rendering::SectorLocalPointRelativeTo(
                inst.boundingCenter, inst.sectorPacked[0], inst.sectorPacked[1], Mathematics::Vector3Int{});
            if (inst.boundingRadius <= 0.0f || !std::isfinite(center.Length()) || dynamicGeometryActive ||
                skinnedActive || deformActive)
            {
                transmissionRadius = -1.0f;
                return;
            }
            if (transmissionRadius == 0.0f)
                transmissionCenter = center;
            transmissionRadius = std::max(transmissionRadius, (center - transmissionCenter).Length() + inst.boundingRadius);
        };

        for (uint32_t i = 0; i < instances.size(); ++i)
        {
            const Rendering::GPUInstance& inst = instances[i];
            if (inst.skinPaletteOffset != 0u || deformInstanceOverride[i] != 0u)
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
            pushInstance(row.InstanceIndex, inst, row.BlasAddress);
        }

        for (const DeformTlasRow& row : deformTlasRows)
        {
            if (row.InstanceIndex >= instances.size() || row.BlasAddress == 0)
                continue;
            const Rendering::GPUInstance& inst = instances[row.InstanceIndex];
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

        m_TransmissionBounds = Mathematics::Vector4(transmissionCenter, transmissionRadius);

        count = static_cast<uint32_t>(m_InstanceScratch.size());
        m_LastInstanceCount = count;

        refreshHash = 1469598103934665603ull ^ count;
        refreshHash = FnvMix(refreshHash, m_InstanceScratch.data(), count * sizeof(Rendering::TlasInstanceData));
        if (!m_ExtraInstances.empty())
            refreshHash = FnvMix(refreshHash, m_ExtraInstances.data(), m_ExtraInstances.size() * sizeof(Rendering::GPUInstance));
        if (dynamicGeometryActive)
        {
            ++m_DynamicDeformEpoch;
            refreshHash = FnvMix(refreshHash, &m_DynamicDeformEpoch, sizeof(m_DynamicDeformEpoch));
        }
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

    if (!doTlasBuild && builds.empty() && skinned.Builds.empty() && deformBuilds->empty())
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
        m_PendingTlasOpaque = allOpaque && count > 0u;
        if (!m_Backend->IsTlasBuilt(m_TlasSlot))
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
        [skinnedBuilds, deformBuilds, tlasRG](Rendering::RenderGraph::RGPassBuilder& p) {
            p.PreventCulling();
            if (tlasRG.IsValid())
                p.Write(tlasRG);
            for (const auto& b : *skinnedBuilds)
                if (b.SkinnedRG.IsValid())
                    p.Read(b.SkinnedRG, Rendering::RenderGraph::RGBufferRead::Storage);
            for (const auto& b : *deformBuilds)
                if (b.DeformRG.IsValid())
                    p.Read(b.DeformRG, Rendering::RenderGraph::RGBufferRead::Storage);
        },
        [backend, blasBuilds, skinnedBuilds, deformBuilds, skinnedConfirm, deformConfirmToken, blasConfirmToken,
         tlasSlot, instanceBuffer, instanceCount, recordTlas, tlasExecuted](Rendering::RenderGraph::RGContext& ctx) {
            if (!ctx.Cmd)
                return;
            backend->RecordPreBuildBarrier(*ctx.Cmd);
            if (!blasBuilds->empty())
            {
                std::vector<Rendering::BlasBuildRequest> requests;
                requests.reserve(blasBuilds->size());
                for (const auto& b : *blasBuilds)
                    requests.push_back({b.Handle, b.Geometry, b.PreferUpdate});
                backend->RecordBlasBuildBatch(*ctx.Cmd, requests);
            }
            if (!skinnedBuilds->empty() || !deformBuilds->empty())
            {
                std::vector<Rendering::BlasBuildRequest> requests;
                requests.reserve(skinnedBuilds->size() + deformBuilds->size());
                for (const auto& b : *skinnedBuilds)
                    requests.push_back({b.Handle, b.Geometry, b.PreferUpdate});
                for (const auto& b : *deformBuilds)
                    requests.push_back({b.Handle, b.Geometry, b.PreferUpdate});
                backend->RecordBlasBuildBatch(*ctx.Cmd, requests);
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
            if (deformConfirmToken)
                deformConfirmToken->store(true, std::memory_order_release);
        });
}

bool PathTracingService::ReplacesOpaqueColor(const Rendering::RenderGraph::RGFrame& frame, uint32_t viewId) const
{
    const auto* view = m_ViewBuffers.Find(viewId);
    return view && view->OpaqueColorReplacement.IsFor(frame);
}

bool PathTracingService::CanDeclarePass(const PathTracingOutdoorDesc& outdoor) const
{
    const auto& scene = m_HasOutdoorOverride ? m_OutdoorOverride : outdoor;
    return m_Device && m_Backend && m_SceneAS && m_GpuScene && m_TlasSlot.IsValid() && m_TlasContentValid &&
           m_Backend->IsTlasBuilt(m_TlasSlot) && m_Backend->GetTlasDeviceAddress(m_TlasSlot) != 0 &&
           (m_LastInstanceCount > 0 || scene.HasTerrain || scene.HasWater) &&
           m_TracePipeline.IsValid() && m_TraceMeta != nullptr && m_PointSampler.IsValid();
}

Rendering::ComputePipelineId PathTracingService::MaterialPipeline(Rendering::ComputePipelineId full, bool meshOnly) const
{
    if (!m_NeedsExtendedMaterials)
    {
        if (const auto* standard = m_StandardPipelines.Find(full.Value))
        {
            if (meshOnly && standard->MeshOnly.IsValid())
                return standard->MeshOnly;
            if (standard->General.IsValid())
                return standard->General;
        }
    }
    return full;
}

bool PathTracingService::CanUseWavefront(const ResolvedPathTracingSettings& settings) const
{
    return settings.WavefrontSorting && settings.SamplesPerPixel <= 4 &&
           m_WfRayGenPipeline.IsValid() && m_WfRayGenMeta && m_WfPrepPipeline.IsValid() && m_WfPrepMeta &&
           m_WfDiffusePipeline.IsValid() && m_WfDiffuseMeta && m_WfGlossyPipeline.IsValid() && m_WfGlossyMeta &&
           m_WfDeltaPipeline.IsValid() && m_WfDeltaMeta && m_WfResolvePipeline.IsValid() && m_WfResolveMeta;
}

bool PathTracingService::EnsureWavefrontBuffers(ViewBuffers& vb, uint32_t width, uint32_t height, bool needsExtendedState)
{
    const size_t totalPx = std::max<size_t>(1u, static_cast<size_t>(width) * static_cast<size_t>(height));
    const uint32_t storageUsage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
    const uint32_t counterUsage =
        storageUsage | static_cast<uint32_t>(Rendering::BufferUsage::Indirect);
    auto alloc = [&](Rendering::BufferHandle& buf, size_t& cap, size_t needed, uint32_t usage, const char* name) {
        return EnsureOwnedBuffer(m_Device, buf, cap, std::max<size_t>(needed, 128u), usage,
                                 Rendering::BufferMemoryUsage::DeviceLocal, Rendering::BufferCreateFlags::None, name);
    };
    // WfIndex places slots 9 and 10 (radiance cache training and mirror PSR) after the first-bounce guides.
    const size_t stateVectors = needsExtendedState ? 11u : 9u;
    return alloc(vb.WfCountersBuf, vb.WfCountersBytes, 8u * 16u, counterUsage, "PathTracing.WF.Counters") &&
           alloc(vb.WfStateBuf, vb.WfStateBytes, totalPx * stateVectors * 16u,
                 storageUsage | static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc), "PathTracing.WF.State") &&
           alloc(vb.WfRayPoolBuf, vb.WfRayPoolBytes, totalPx * 4u * 16u, storageUsage, "PathTracing.WF.RayPool") &&
           alloc(vb.WfQueuesBuf, vb.WfQueuesBytes, totalPx * 6u * sizeof(uint32_t), storageUsage,
                 "PathTracing.WF.Queues");
}

void PathTracingService::WarmEditorPipelines(const RenderServices& services, uint64_t worldId,
                                             const PathTracingOutdoorDesc& outdoor, bool hasHeightFog)
{
    // Disabled effects have no extracted settings. Use a local copy of the
    // defaults without acquiring a TLAS channel or creating view histories.
    ResolvedPathTracingSettings settings{};
    settings.Enabled = true;
    if (const auto* budget = services.GetDeviceRenderBudget())
        budget->ApplyTo(settings);
    if (!settings.Enabled || !m_Device || !m_Device->BuildsPipelineRequestsOffCallingThread())
        return;

    const auto mesh = MeshOnlyForView(outdoor, hasHeightFog, settings.Accumulate);
    uint32_t lights = 0;
    for (const auto& light : services.GetWorldLights(worldId))
        if (light.type != Components::LightType::Ambient && ++lights == 3u)
            break;
    // An empty TLAS never qualifies for the opaque shortcut. Otherwise
    // predict opaque geometry until extraction can classify actual triangles.
    const bool opaque = m_GpuScene && m_GpuScene->GetLiveInstanceCount() != 0u;
    const EditorWarmKey key{m_Device->GetPipelineCache().GetInvalidationEpoch(), mesh.Primary, mesh.Bounce,
                            lights < 3u, opaque, m_NeedsExtendedMaterials, settings.DenoiseIterations};
    if (m_WarmedEditorPipelines == key)
        return;
    LoadShaders(/*editorWarmup=*/true);
    if (!m_TracePipeline.IsValid())
        return;
    // Let the primary, diffuse and glossy kernels compile together. Keep at most
    // one batch outstanding across panes. Poll through the device build table
    // so dropped jobs rearm. Real draws request all their keys at once.
    const Rendering::BackgroundPipelineRequest background;
    const auto pending = [this](Rendering::ComputePipelineId pipeline) {
        return pipeline.IsValid() &&
               m_Device->RequestComputePipeline(pipeline) == Rendering::PipelineBuildState::Pending;
    };
    bool waiting = false;
    for (const auto pipeline : m_PendingEditorPipelines)
        waiting |= pending(pipeline);
    if (waiting)
        return;
    m_PendingEditorPipelines = {};
    size_t count = 0;
    const auto request = [&](Rendering::ComputePipelineId pipeline) {
        if (count < m_PendingEditorPipelines.size() && pending(pipeline))
            m_PendingEditorPipelines[count++] = pipeline;
    };
    if (CanUseWavefront(settings))
    {
        const auto primary = key.Direct ? (opaque ? m_WfDirectOpaquePipeline : m_WfDirectPipeline)
                                        : (opaque ? m_WfOpaquePipeline : m_WfRayGenPipeline);
        const auto diffuse = opaque ? m_WfOpaqueDiffusePipeline : m_WfDiffusePipeline;
        const auto glossy = opaque ? m_WfOpaqueGlossyPipeline : m_WfGlossyPipeline;
        // With height fog the bounce kernels already cover outdoor geometry.
        // Warm the outdoor primary too so adding an ocean only changes the key.
        request(MaterialPipeline(primary, mesh.Bounce));
        request(MaterialPipeline(diffuse, mesh.Bounce));
        request(MaterialPipeline(glossy, mesh.Bounce));
        request(MaterialPipeline(m_WfDeltaPipeline, mesh.Bounce));
        if (mesh.Primary != mesh.Bounce)
            request(MaterialPipeline(primary, mesh.Primary));
        request(m_WfPrepPipeline);
        request(m_WfResolvePipeline);
    }
    request(m_CacheDecayPipeline);
    request(m_EnvCdfPipeline);
    if (settings.DenoiseIterations > 0)
        request(m_DenoisePipeline);
    request(m_GuidePackPipeline);
    request(m_RestorePipeline);
    // Leave the large single-kernel pipeline to its first explicit request.
    // Shutdown must drain even speculative builds that have entered the driver.
    if (count == 0)
        m_WarmedEditorPipelines = key;
}

void PathTracingService::RequestPipelinesAhead(const ResolvedPathTracingSettings& settings,
                                               const PathTracingOutdoorDesc& outdoor, bool hasHeightFog)
{
    if (!m_Device || !settings.Enabled)
        return;
    LoadShaders();
    // A wavefront view needs the monolithic shader only if its queue allocation fails.
    const bool wavefront = CanUseWavefront(settings);
    if (!wavefront && m_TracePipeline.IsValid())
        m_Device->RequestComputePipeline(m_TracePipeline);
    if (settings.Denoise && settings.DenoiseStrength > 1e-4f && m_DenoisePipeline.IsValid())
    {
        m_Device->RequestComputePipeline(m_DenoisePipeline);
        if (settings.DenoiseIterations == 2 || settings.DenoiseIterations == 3)
        {
            const auto count = static_cast<uint32_t>(settings.DenoiseIterations);
            if (count == 2u && settings.SamplesPerPixel == 1)
            {
                if (m_CompactDenoisePipeline.IsValid())
                    m_Device->RequestComputePipeline(m_CompactDenoisePipeline);
                if (wavefront && m_MotionResolvePipeline.IsValid())
                    m_Device->RequestComputePipeline(m_MotionResolvePipeline);
                if (wavefront && m_OpaqueMotionResolvePipeline.IsValid())
                    m_Device->RequestComputePipeline(m_OpaqueMotionResolvePipeline);
            }
            for (uint32_t pass = 0; pass < count; ++pass)
            {
                const auto pipeline = m_MotionDenoisePipelines[MotionDenoiseSlot(pass, count)];
                if (pipeline.IsValid())
                    m_Device->RequestComputePipeline(pipeline);
            }
        }
    }
    if (m_EnvCdfPipeline.IsValid())
        m_Device->RequestComputePipeline(m_EnvCdfPipeline);
    if (settings.TemporalUpscale && m_PredictPipeline.IsValid())
        m_Device->RequestComputePipeline(m_PredictPipeline);
    if (settings.TemporalUpscale && m_GuidePackPipeline.IsValid())
        m_Device->RequestComputePipeline(m_GuidePackPipeline);
    if (settings.TemporalUpscale && m_RestorePipeline.IsValid())
        m_Device->RequestComputePipeline(m_RestorePipeline);
    if (settings.RadianceCache && m_CacheDecayPipeline.IsValid())
        m_Device->RequestComputePipeline(m_CacheDecayPipeline);
    if (wavefront)
    {
        const auto& effectiveOutdoor = m_HasOutdoorOverride ? m_OutdoorOverride : outdoor;
        const auto meshOnly = MeshOnlyForView(effectiveOutdoor, hasHeightFog, settings.Accumulate);
        for (Rendering::ComputePipelineId pid :
             {m_WfRayGenPipeline, m_WfDirectPipeline, m_WfDirectOpaquePipeline, m_WfOpaquePipeline,
              m_WfAnalyticPipeline})
        {
            if (pid.IsValid())
                m_Device->RequestComputePipeline(MaterialPipeline(pid, meshOnly.Primary));
        }
        for (Rendering::ComputePipelineId pid :
             {m_WfPrepPipeline, m_WfDiffusePipeline, m_WfGlossyPipeline, m_WfOpaqueDiffusePipeline,
              m_WfOpaqueGlossyPipeline, m_WfDeltaPipeline, m_WfResolvePipeline})
        {
            if (pid.IsValid())
                m_Device->RequestComputePipeline(MaterialPipeline(pid, meshOnly.Bounce));
        }
    }
    if (!m_SkinnedGeometry && m_MeshRegistry != nullptr)
        m_SkinnedGeometry = std::make_unique<DDGISkinnedGeometry>(m_Device, m_MeshRegistry, m_SceneAS);
    if (m_SkinnedGeometry)
        m_SkinnedGeometry->RequestPipelineAhead();
}

PathTracingService::ViewBuffers* PathTracingService::EnsureViewBuffers(uint32_t viewId, uint32_t width,
                                                                      uint32_t height, uint32_t denoisePasses,
                                                                      bool& outResized)
{
    outResized = false;
    ViewBuffers& vb = m_ViewBuffers.GetOrInsert(viewId);
    const size_t pixelBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u * sizeof(float);
    const size_t splitBytes = pixelBytes * 2u;    // diffuse + specular vec4 pairs per pixel
    const size_t guideBytes = static_cast<size_t>(width) * height * kGuideStride;
    const size_t reservoirBytes = static_cast<size_t>(width) * height * 4u * sizeof(uint32_t); // GE_PTReservoir
    const size_t giReservoirBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 32u; // GE_PTStoredGi (vec4 + uvec4)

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
    if (denoisePasses > 0u)
    {
        // The last pass writes the HDR image. Its unused storage binding
        // still needs one valid element. Neural inference writes to pong
        // before the wavelet pass, even with one iteration configured.
        constexpr size_t elementBytes = 4u * sizeof(uint32_t);
        const size_t pingBytes = denoisePasses >= 2u ? splitBytes : elementBytes;
        const size_t pongBytes = denoisePasses >= 3u || m_NetworkPipeline.IsValid() ? splitBytes : elementBytes;
        bool scratchChanged = false;
        if (!ensureStorage(vb.DenoisePingBuf, vb.DenoisePingBytes, pingBytes, "PathTracing.DenoisePing", scratchChanged) ||
            !ensureStorage(vb.DenoisePongBuf, vb.DenoisePongBytes, pongBytes, "PathTracing.DenoisePong", scratchChanged))
        {
            return nullptr;
        }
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
    const PathTracingOutdoorDesc* outdoorDesc,
    Rendering::RenderGraph::RGTexture primaryAlbedo,
    Rendering::RenderGraph::RGTexture* outCloudDepth)
{
    namespace RG = Rendering::RenderGraph;

    if (outCloudDepth)
        *outCloudDepth = {};
    if (outReactiveMask)
        *outReactiveMask = {};

    const PathTracingOutdoorDesc effectiveOutdoor =
        m_HasOutdoorOverride ? m_OutdoorOverride : (outdoorDesc ? *outdoorDesc : PathTracingOutdoorDesc{});
    if (!CanDeclarePass(effectiveOutdoor) || !sourceHdr.IsValid() || !outputHdr.IsValid() || !exposure.IsValid())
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

    const bool runDenoise = settings.Denoise && settings.DenoiseStrength > 1e-4f && m_DenoisePipeline.IsValid() &&
                            m_DenoiseMeta != nullptr;
    const uint32_t denoisePasses = runDenoise ? static_cast<uint32_t>(
        std::clamp(settings.DenoiseIterations, Components::PathTracingEffect::kDenoiseIterationsMin,
                   static_cast<int32>(kMaxDenoisePasses))) : 0u;
    bool buffersResized = false;
    ViewBuffers* vb = EnsureViewBuffers(viewId, width, height, denoisePasses, buffersResized);
    if (!vb)
        return sourceHdr;

    // Pack world lights for NEE
    const auto worldLights = services.GetWorldLights(worldId);
    const uint32_t lightCount = static_cast<uint32_t>(worldLights.size());
    const uint32_t uploadLightSlots = std::max<uint32_t>(lightCount, 1u);
    auto lightAlloc = frame.AllocUpload(static_cast<uint64_t>(uploadLightSlots) * sizeof(PathTraceLightGPU), 256u);
    if (!lightAlloc.Valid())
        return sourceHdr;
    // Ambient irradiance and the analytic light count are identical at every hit.
    // Keep the original light order for ReSTIR keys and random sample sequences.
    Mathematics::Vector3 ambient{};
    uint32_t nonAmbientCount = 0;
    bool canCompactLights = true;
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

        if (in.type == Components::LightType::Ambient)
        {
            for (size_t channel = 0; channel < 3; ++channel)
                ambient[channel] += dst.ColorAndFalloff[channel];
        }
        else
            ++nonAmbientCount;
        // Compaction can advance the sample sequence up front only for
        // lights whose positions do not depend on the sampled UV.
        canCompactLights &= in.type == Components::LightType::Point || in.type == Components::LightType::Spot ||
                            in.type == Components::LightType::Directional || in.type == Components::LightType::Ambient;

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
    if (!skinnedGeomRowsBuf.IsValid() || skinnedGeomRowsBytes < sizeof(DDGISkinnedGeometry::SkinnedGeomRowGPU))
    {
        auto geomRowFallback = frame.AllocUpload<DDGISkinnedGeometry::SkinnedGeomRowGPU>();
        if (!geomRowFallback.Valid())
            return sourceHdr;
        *geomRowFallback.Ptr = DDGISkinnedGeometry::SkinnedGeomRowGPU{};
        skinnedGeomRowsBuf = geomRowFallback.Buffer;
        skinnedGeomRowsOffset = geomRowFallback.Offset;
        skinnedGeomRowsBytes = sizeof(DDGISkinnedGeometry::SkinnedGeomRowGPU);
    }

    Rendering::BufferHandle skinnedPrevAddrBuf = m_TickSkinnedPrevAddrBuffer;
    uint64_t skinnedPrevAddrOffset = m_TickSkinnedPrevAddrOffset;
    uint64_t skinnedPrevAddrBytes = m_TickSkinnedPrevAddrBytes;
    if (!skinnedPrevAddrBuf.IsValid() || skinnedPrevAddrBytes < sizeof(uint64_t))
    {
        auto prevAddrFallback = frame.AllocUpload<uint64_t>();
        if (!prevAddrFallback.Valid())
            return sourceHdr;
        *prevAddrFallback.Ptr = 0ull;
        skinnedPrevAddrBuf = prevAddrFallback.Buffer;
        skinnedPrevAddrOffset = prevAddrFallback.Offset;
        skinnedPrevAddrBytes = sizeof(uint64_t);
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
    if (!hasBindless && !m_ReportedGltfBindlessMissing &&
        std::ranges::any_of(m_MaterialFlags, [](uint32_t flags) { return (flags & (1u << 7)) != 0u; }))
    {
        m_ReportedGltfBindlessMissing = true;
        Logger::Log::Warning("Path tracing uses factors only for glTF extension maps when bindless textures are unavailable.");
    }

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

    Mathematics::Matrix4x4 unjitteredProj = cam.proj;
    unjitteredProj[2][0] = 0.0f;
    unjitteredProj[2][1] = 0.0f;
    const Mathematics::Matrix4x4 invProjM = Mathematics::Inverse(unjitteredProj);
    const Mathematics::Matrix4x4 invViewM = WorldFromView(cam);
    const Mathematics::Vector3 eye = CameraEye(cam) - Mathematics::WorldPosition{};
    const Mathematics::Matrix4x4 curViewProjM = unjitteredProj * Mathematics::Inverse(invViewM);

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
    static const bool neuralDenoise = [] {
        const char* value = std::getenv("GE_PT_NEURAL_DENOISE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    static const bool neuralKeepRestirGi = Platform::EnvironmentSwitchEnabled("GE_PT_NEURAL_RESTIR_GI", false);
    const bool allowRestirGi = settings.RestirGi && (!neuralDenoise || neuralKeepRestirGi);
    const uint32_t ptFeatureBits = (settings.RadianceCache ? 1u : 0u) |
                                   (allowRestirGi ? 2u : 0u) |
                                   (settings.CheckerboardTracing ? 4u : 0u) |
                                   (settings.HybridGBufferPrimary ? 8u : 0u) |
                                   (settings.TemporalUpscale ? 16u : 0u) |
                                   (settings.WavefrontSorting ? 32u : 0u) |
                                   (settings.Accumulate ? 64u : 0u);

    const auto* traceView = services.Views().FindViewDesc(viewId);
    const bool dropHidden = traceView && traceView->DropsEditorHidden();
    uint64_t sceneHash = 14695981039346656037ull;
    sceneHash = FnvMix(sceneHash, &dropHidden, sizeof(dropHidden));
    sceneHash = FnvMix(sceneHash, &worldId, sizeof(worldId));
    sceneHash = FnvMix(sceneHash, &skyCube.id, sizeof(skyCube.id));
    // A sky rebake can replace the content of the same cube.
    const uint64_t iblDigest = ibl ? ibl->GetLastBakedDigest() : 0ull;
    sceneHash = FnvMix(sceneHash, &iblDigest, sizeof(iblDigest));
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

    if (effectiveOutdoor.HasTerrain)
    {
        const auto& t = effectiveOutdoor;
        const Mathematics::Vector4 bounds(t.TerrainCornerX, t.TerrainCornerZ, t.TerrainSizeX, t.TerrainSizeZ);
        const Mathematics::Vector4 terrainHeight(t.TerrainOriginY, t.TerrainHeightScale, t.TerrainMinY, t.TerrainMaxY);
        const std::array maps{t.TerrainHeightBindless, t.TerrainNormalBindless, t.TerrainColorBindless,
                              t.TerrainHeightNormalized ? 1u : 0u};
        sceneHash = FnvMix(sceneHash, &bounds, sizeof(bounds));
        sceneHash = FnvMix(sceneHash, &terrainHeight, sizeof(terrainHeight));
        sceneHash = FnvMix(sceneHash, maps.data(), sizeof(maps));
    }
    if (effectiveOutdoor.HasWater)
    {
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.WaterIor, sizeof(effectiveOutdoor.WaterIor));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.WaterRoughness, sizeof(effectiveOutdoor.WaterRoughness));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.WaterScatter, sizeof(effectiveOutdoor.WaterScatter));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.WaterAbsorption, sizeof(effectiveOutdoor.WaterAbsorption));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.Waves, sizeof(effectiveOutdoor.Waves));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.OceanExtinction, sizeof(effectiveOutdoor.OceanExtinction));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.OceanBody, sizeof(effectiveOutdoor.OceanBody));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.OceanShallow, sizeof(effectiveOutdoor.OceanShallow));
        sceneHash = FnvMix(sceneHash, &effectiveOutdoor.OceanInscatter, sizeof(effectiveOutdoor.OceanInscatter));
    }
    uint64_t cameraHash = 14695981039346656037ull;
    cameraHash = FnvMix(cameraHash, invViewM.Data(), sizeof(float) * 16u);
    cameraHash = FnvMix(cameraHash, unjitteredProj.Data(), sizeof(float) * 16u);

    const uint64_t activeInstanceHash = m_TlasBuildExecuted ? m_PendingTlasHash : m_BuiltInstanceHash;
    // A view starting or resizing loses screen history only. Surface lighting belongs
    // to the world, and even a newly allocated camera must see scene edits.
    const uint64_t materialEpoch = Material::GetGlobalContentEpoch();
    sceneHash = FnvMix(sceneHash, &materialEpoch, sizeof(materialEpoch));
    uint64_t lightingHash = FnvMix(sceneHash, &activeInstanceHash, sizeof(activeInstanceHash));
    sceneHash = FnvMix(sceneHash, &width, sizeof(width));
    sceneHash = FnvMix(sceneHash, &height, sizeof(height));
    const bool instancesChanged = (activeInstanceHash != vb->LastInstanceHash);
    const bool hardReset = !settings.Accumulate || buffersResized || !vb->HasPrevCamera ||
                           vb->AccumulatedSamples == 0u || sceneHash != vb->LastSceneHash ||
                           (!runDenoise && (cameraHash != vb->LastCameraHash || instancesChanged));
    const bool cameraMoved = !hardReset && (cameraHash != vb->LastCameraHash);
    const bool objectsMoved = !hardReset && instancesChanged;
    const bool anyMoved = cameraMoved || objectsMoved;
    const bool resetHistory = hardReset || vb->HistoryInterrupted;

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

    // Separate banks for outgoing bounce radiance and incident diffuse lighting.
    constexpr uint32_t kTotalEntries = 2u * kRadianceCacheEntries;
    constexpr size_t kRadCacheByteSize = static_cast<size_t>(kTotalEntries) * kRadianceCacheEntryBytes;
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
    const uint64_t cubeKey = skyCube.id;
    const bool buildEnvCdf = hasSkyCube && m_EnvCdfPipeline.IsValid() && m_EnvCdfMeta != nullptr &&
                             (!m_EnvCdfValid || iblBakeCount != m_LastEnvCdfBakeCount ||
                              iblDigest != m_LastEnvCdfDigest || cubeKey != m_LastEnvCdfCubeKey);
    const bool useRadianceCache =
        settings.RadianceCache && m_RadianceCacheBuf.IsValid() && m_CacheDecayPipeline.IsValid() &&
        m_CacheDecayMeta != nullptr;
    const bool useRestirGi = allowRestirGi && vb->GiReservoirBuf[0].IsValid() && vb->GiReservoirBuf[1].IsValid();
    const bool useCheckerboard = settings.CheckerboardTracing;
    // Hybrid reconstruction reads the pre-water G-buffer. A checkerboard pixel must
    // not borrow a seabed hit or a sky miss where a procedural surface can intervene.
    const bool hasSceneDepth = settings.HybridGBufferPrimary && !effectiveOutdoor.HasWater &&
                               !effectiveOutdoor.HasTerrain && sceneDepth.IsValid();
    const bool hasMotionVectors = settings.HybridGBufferPrimary && motionVectors.IsValid();
    const bool hasNormalRoughness = settings.HybridGBufferPrimary && normalRoughness.IsValid();
    auto& tsrFeature = services.EnsureFeature<TemporalSuperResolutionFeature>();
    const uint32_t outHdrUsage = frame.Graph().ResourceDesc(outputHdr.Id).Usage;
    const bool outHasRt = (outHdrUsage & static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget)) != 0u;
    const bool outCanCopy = (outHdrUsage & static_cast<uint32_t>(Rendering::TextureUsage::TransferDst)) != 0u;
    // Keep reconstruction warm across brief pauses. Stationary rays start
    // converging immediately, even while the two current-pose filters crossfade.
    constexpr uint32_t kSettleFrames = 20u;
    const bool nativeMotion = !useSubRes && anyMoved && width >= 64u && height >= 64u;
    const bool canPredict = !useSubRes && !hardReset && !objectsMoved && runDenoise && settings.TemporalUpscale &&
                            width >= 64u && height >= 64u && m_PredictPipeline.IsValid() && m_PredictMeta &&
                            (outHdrUsage & static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess)) != 0u;
    const uint32_t blend = !canPredict ? 0u : cameraMoved ? std::min(vb->MotionBlend + 4u, kSettleFrames)
                                                        : (vb->MotionBlend > 0u ? vb->MotionBlend - 1u : 0u);
    const bool hadPrediction = vb->PredictedCameraFrame;
    static const bool fsrNativeAA = Platform::EnvironmentSwitchEnabled("GE_PT_FSR_NATIVE_AA", false);
    const bool nativeAA = fsrNativeAA && !useSubRes && width >= 64u && height >= 64u &&
                          m_Device->GetAPI() == Rendering::GraphicsAPI::Vulkan &&
                          m_Device->GetCapabilities().vendor == Rendering::GpuVendor::Amd;
    const bool canUseDevice = runDenoise && (useSubRes || nativeMotion || blend != 0u || nativeAA) &&
                              settings.TemporalUpscale &&
                              m_GuidePackPipeline.IsValid() && m_GuidePackMeta && (outHasRt || outCanCopy) &&
                              m_RestorePipeline.IsValid() && m_RestoreMeta && m_LinearSampler.IsValid();
    if (canUseDevice)
    {
        if (!vb->UpscalerProbed || vb->UpscalerInW != traceW || vb->UpscalerInH != traceH ||
            vb->UpscalerOutW != width || vb->UpscalerOutH != height)
        {
            if (vb->ParkedUpscalerValid && vb->ParkedUpscalerInW == traceW && vb->ParkedUpscalerInH == traceH &&
                vb->ParkedUpscalerOutW == width && vb->ParkedUpscalerOutH == height)
            {
                std::swap(vb->MetalFXDenoised, vb->ParkedMetalFXDenoised);
                std::swap(vb->DeviceUpscaler, vb->ParkedDeviceUpscaler);
                std::swap(vb->UpscalerInW, vb->ParkedUpscalerInW);
                std::swap(vb->UpscalerInH, vb->ParkedUpscalerInH);
                std::swap(vb->UpscalerOutW, vb->ParkedUpscalerOutW);
                std::swap(vb->UpscalerOutH, vb->ParkedUpscalerOutH);
                vb->UpscalerProbed = true;
                vb->UpscalerHasHistory = std::make_shared<std::atomic_bool>(false);
                ++m_UpscalerCacheHitCount;
            }
            else
            {
                if (vb->UpscalerProbed && (vb->MetalFXDenoised != nullptr || vb->DeviceUpscaler != nullptr))
                {
                    vb->ParkedMetalFXDenoised = std::move(vb->MetalFXDenoised);
                    vb->ParkedDeviceUpscaler = std::move(vb->DeviceUpscaler);
                    vb->ParkedUpscalerInW = vb->UpscalerInW;
                    vb->ParkedUpscalerInH = vb->UpscalerInH;
                    vb->ParkedUpscalerOutW = vb->UpscalerOutW;
                    vb->ParkedUpscalerOutH = vb->UpscalerOutH;
                    vb->ParkedUpscalerValid = true;
                }
                else
                {
                    vb->MetalFXDenoised.reset();
                    vb->DeviceUpscaler.reset();
                }
                vb->UpscalerInW = traceW;
                vb->UpscalerInH = traceH;
                vb->UpscalerOutW = width;
                vb->UpscalerOutH = height;
                vb->UpscalerProbed = true;
                vb->UpscalerHasHistory = std::make_shared<std::atomic_bool>(false);

                Rendering::TemporalDenoisedUpscalerDesc dDesc{};
                dDesc.InputWidth = traceW;
                dDesc.InputHeight = traceH;
                dDesc.OutputWidth = width;
                dDesc.OutputHeight = height;
                dDesc.DepthFormat = Rendering::TextureFormat::R32_FLOAT;
                dDesc.ReactiveMaskFormat = Rendering::TextureFormat::R8_UNORM;
                dDesc.SpecularHitDistanceFormat = Rendering::TextureFormat::R16_FLOAT;
                if (auto denoised = m_Device->CreateTemporalDenoisedUpscaler(dDesc))
                {
                    Logger::Log::Info("PathTracing: device denoised reconstruction available on {} for {}x{}",
                                      m_Device->GetHardwareDescription(), width, height);
                    vb->MetalFXDenoised = std::shared_ptr<Rendering::ITemporalDenoisedUpscaler>(std::move(denoised));
                }
                else if (useSubRes || nativeAA)
                {
                    Rendering::TemporalUpscalerDesc uDesc{};
                    uDesc.InputWidth = traceW;
                    uDesc.InputHeight = traceH;
                    uDesc.OutputWidth = width;
                    uDesc.OutputHeight = height;
                    uDesc.DepthFormat = Rendering::TextureFormat::R32_FLOAT;
                    uDesc.ReactiveMaskFormat = Rendering::TextureFormat::R8_UNORM;
                    if (auto scaler = m_Device->CreateTemporalUpscaler(uDesc))
                        vb->DeviceUpscaler = std::shared_ptr<Rendering::ITemporalUpscaler>(std::move(scaler));
                }
            }
        }
    }
    const bool useMetalFXDenoised = canUseDevice && vb->MetalFXDenoised != nullptr;
    const bool useDeviceTemporal = (useSubRes || nativeAA) && canUseDevice && !useMetalFXDenoised &&
                                   vb->DeviceUpscaler != nullptr;
    const bool packDeviceGuides = useMetalFXDenoised || useDeviceTemporal;
    // A reduced or checkerboard trace does not have a current primary hit for every output pixel.
    bool packCloudDepth = outCloudDepth && effectiveOutdoor.HasWater && runDenoise && !useSubRes &&
                          !useCheckerboard && m_GuidePackPipeline.IsValid() && m_GuidePackMeta;
    const bool useTsrUpscale =
        packDeviceGuides ||
        (runDenoise && useSubRes && settings.TemporalUpscale && sceneDepth.IsValid() && tsrFeature.EnsureReady(*m_Device));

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

    // With one analytic light and a small emitter, standalone frames can spend
    // the reservoir search budget on a second visibility sample instead.
    const bool smallEmitter = spp == 1u && lightCount == 1u && nonAmbientCount == 1u &&
                              emissiveTriCount <= 12u && m_EmissiveTotalWeight > 1e-6f;
    const bool pairEmitter = smallEmitter && !settings.Accumulate && !runDenoise && !useRadianceCache &&
                             !useRestirGi && !useCheckerboard;
    const bool foldBox = pairEmitter && m_SingleBoxEmitter && emissiveTriCount == 12u;
    const bool directLights = nonAmbientCount + emissiveTriCount < 3u || pairEmitter ||
                              (smallEmitter && cameraMoved && !objectsMoved);
    const bool resolveCoverage = nativeMotion && runDenoise && !useMetalFXDenoised && !neuralDenoise &&
                                 settings.DenoiseIterations == 2 && !objectsMoved && !useCheckerboard;
    // Keep stationary, neural, and higher-sample histories at full precision.
    const bool compactColor = resolveCoverage && spp == 1u;

    const bool useRtPipeline = m_RtPipeline && m_RtPipeline->IsValid() && !useCheckerboard;
    // Mirror PSR and radiance cache training both write slots 9 and 10 whenever WfDirectHdr() is false.
    const bool needsExtendedWfState =
        useRadianceCache || settings.Accumulate || runDenoise || useRestirGi || useCheckerboard || spp > 1u;
    const bool useWavefront =
        !useRtPipeline && CanUseWavefront(settings) &&
        EnsureWavefrontBuffers(*vb, traceW, traceH, needsExtendedWfState);

    const uint32_t effectiveMaxBounces = (useRadianceCache && maxBounces == 2u) ? 3u : maxBounces;
    const uint32_t wfBounceCap =
        (m_HasTransmissiveMaterials || m_HasSubsurfaceMaterials || effectiveOutdoor.HasWater)
            ? std::max(effectiveMaxBounces, 4u)
            : effectiveMaxBounces;

    // A separate shader keeps the reservoir loops and their live registers
    // out of simple lighting passes. The full pipeline is always available.
    const bool direct = directLights && m_WfDirectPipeline.IsValid() && m_WfDirectMeta;
    // A scheduled rebuild may be culled. Both the last committed TLAS and
    // any replacement must permit skipping triangle candidate callbacks.
    const bool opaqueGeometry = m_BuiltTlasOpaque && (!m_TlasBuildExecuted || m_PendingTlasOpaque);
    const bool directOpaque = direct && opaqueGeometry && m_WfDirectOpaquePipeline.IsValid() && m_WfDirectOpaqueMeta;
    const bool opaque = !direct && opaqueGeometry && m_WfOpaquePipeline.IsValid() && m_WfOpaqueMeta;
    // A single weighted scan visits every fixed light. Keep it through
    // camera starts and stops so queued stationary frames do not repeat
    // the search with temporal and spatial light reservoirs.
    const bool analytic = opaque && !objectsMoved && runDenoise && settings.Accumulate &&
                          spp == 1u && !useCheckerboard && canCompactLights && emissiveTriCount == 0u &&
                          nonAmbientCount >= 8u && lightCount <= 12u &&
                          m_WfAnalyticPipeline.IsValid() && m_WfAnalyticMeta;
    auto rayGen = m_WfRayGenPipeline;
    const auto* rayGenMeta = m_WfRayGenMeta.get();
    const auto* rayGenLayout = &m_WfRayGenSet0Layout;
    const char* rayGenName = "PathTracing.WF.RayGen.S";
    if (analytic)
    {
        rayGen = m_WfAnalyticPipeline;
        rayGenMeta = m_WfAnalyticMeta.get();
        rayGenLayout = &m_WfAnalyticSet0Layout;
        rayGenName = "PathTracing.WF.RayGen.Analytic.S";
    }
    else if (opaque)
    {
        rayGen = m_WfOpaquePipeline;
        rayGenMeta = m_WfOpaqueMeta.get();
        rayGenLayout = &m_WfOpaqueSet0Layout;
        rayGenName = "PathTracing.WF.RayGen.Opaque.S";
    }
    else if (directOpaque)
    {
        rayGen = m_WfDirectOpaquePipeline;
        rayGenMeta = m_WfDirectOpaqueMeta.get();
        rayGenLayout = &m_WfDirectOpaqueSet0Layout;
        rayGenName = "PathTracing.WF.RayGen.Direct.Opaque.S";
    }
    else if (direct)
    {
        rayGen = m_WfDirectPipeline;
        rayGenMeta = m_WfDirectMeta.get();
        rayGenLayout = &m_WfDirectSet0Layout;
        rayGenName = "PathTracing.WF.RayGen.Direct.S";
    }
    // An outdoor override or a supplied fog buffer requires the full intersection
    // and segment lighting code, even when the previous view had neither.
    const auto meshOnly = MeshOnlyForView(effectiveOutdoor, hasHeightFog, settings.Accumulate);
    rayGen = MaterialPipeline(rayGen, meshOnly.Primary);
    const bool opaqueDiffuse = opaqueGeometry && m_WfOpaqueDiffusePipeline.IsValid() && m_WfOpaqueDiffuseMeta;
    const auto diffuse =
        MaterialPipeline(opaqueDiffuse ? m_WfOpaqueDiffusePipeline : m_WfDiffusePipeline, meshOnly.Bounce);
    const bool opaqueGlossy = opaqueGeometry && m_WfOpaqueGlossyPipeline.IsValid() && m_WfOpaqueGlossyMeta;
    const auto glossy =
        MaterialPipeline(opaqueGlossy ? m_WfOpaqueGlossyPipeline : m_WfGlossyPipeline, meshOnly.Bounce);
    const auto delta = MaterialPipeline(m_WfDeltaPipeline, meshOnly.Bounce);

    // A turn starts from a full-precision history. Only specialize the
    // repeated moving frames where both slots use the compact layout.
    auto resolve = m_WfResolvePipeline;
    if (compactColor && vb->PrevCompactColor)
    {
        if (opaqueGeometry && m_OpaqueMotionResolvePipeline.IsValid())
            resolve = m_OpaqueMotionResolvePipeline;
        else if (m_MotionResolvePipeline.IsValid())
            resolve = m_MotionResolvePipeline;
    }

    // Native motion already has a second, guided reconstruction in MetalFX.
    // Keep the unit-stride pass for reflections and skip the coarse wavelets.
    const uint32_t waveletCount = nativeMotion && useMetalFXDenoised ? 1u : denoisePasses;
    const bool fsrMotion = anyMoved && useSubRes && useDeviceTemporal &&
                           vb->DeviceUpscaler->RequiresPreparedDepth();
    const bool specializeMotion = (nativeMotion && (waveletCount == 2u || waveletCount == 3u)) ||
                                  (fsrMotion && waveletCount == 3u);
    struct WaveletPass
    {
        Rendering::ComputePipelineId Pipeline{};
        bool MotionTile = false;
    };
    std::array<WaveletPass, kMaxDenoisePasses> wavelets{};
    for (uint32_t pass = 0u; pass < waveletCount; ++pass)
    {
        const auto slot = MotionDenoiseSlot(pass, waveletCount);
        WaveletPass& stage = wavelets[pass];
        stage.MotionTile = specializeMotion && m_MotionDenoisePipelines[slot].IsValid();
        stage.Pipeline = stage.MotionTile ? m_MotionDenoisePipelines[slot] : m_DenoisePipeline;
        if (compactColor && pass == 0u && m_CompactDenoisePipeline.IsValid())
            stage.Pipeline = m_CompactDenoisePipeline;
    }
    const bool decayCache = m_CacheDecayPipeline.IsValid() && m_CacheDecayMeta && m_RadianceCacheBuf.IsValid() &&
                            (useRadianceCache || !m_RadianceCacheInitialized);

    // Graph preparation waits for every UsePipeline. Queue this view's actual variants together
    // and keep raster color until all are ready. Recheck each frame so dropped jobs and shader
    // invalidation are handled by the device's build table.
    if (m_Device->BuildsPipelineRequestsOffCallingThread())
    {
        const auto tsrState = useTsrUpscale && !useMetalFXDenoised && !useDeviceTemporal
                                  ? tsrFeature.RequestPipelinesAhead(*m_Device, true)
                                  : Rendering::PipelineBuildState::Warm;
        bool pending = tsrState == Rendering::PipelineBuildState::Pending;
        bool failed = tsrState == Rendering::PipelineBuildState::Failed;
        const auto requestPipeline = [&](Rendering::ComputePipelineId pipeline) {
            const auto state = m_Device->RequestComputePipeline(pipeline);
            pending |= state == Rendering::PipelineBuildState::Pending;
            failed |= state == Rendering::PipelineBuildState::Failed;
        };
        if (useRtPipeline)
        {
            // Dedicated RT pipeline and SBT are compiled when shaders load.
        }
        else if (useWavefront)
        {
            requestPipeline(rayGen);
            if (wfBounceCap > 1u)
            {
                requestPipeline(diffuse);
                requestPipeline(glossy);
                requestPipeline(delta);
            }
            requestPipeline(m_WfPrepPipeline);
            requestPipeline(resolve);
        }
        else
            requestPipeline(m_TracePipeline);
        if (buildEnvCdf)
            requestPipeline(m_EnvCdfPipeline);
        if (decayCache)
            requestPipeline(m_CacheDecayPipeline);
        for (uint32_t pass = 0u; pass < waveletCount; ++pass)
        {
            if (pass == 0u || wavelets[pass].Pipeline != wavelets[pass - 1u].Pipeline)
                requestPipeline(wavelets[pass].Pipeline);
        }
        if (neuralDenoise && runDenoise && wavelets[0].Pipeline != m_DenoisePipeline)
            requestPipeline(m_DenoisePipeline);
        if (packDeviceGuides)
        {
            requestPipeline(m_GuidePackPipeline);
            requestPipeline(m_RestorePipeline);
            if (blend != 0u && useMetalFXDenoised)
                requestPipeline(m_PredictPipeline);
        }
        else if (packCloudDepth)
        {
            // Optional when the device upscaler is off. Keep tracing while clouds use raster depth.
            const auto state = m_Device->RequestComputePipeline(m_GuidePackPipeline);
            packCloudDepth = state == Rendering::PipelineBuildState::Warm;
            if (state == Rendering::PipelineBuildState::Pending)
                services.Views().RequestViewFrame(viewId);
        }
        if (pending && !failed)
            services.Views().RequestViewFrame(viewId);
        if (pending || failed)
        {
            // Motion vectors on the next frame refer to raster output. Preserve the last
            // traced pose for variant selection but restart temporal filtering on resume.
            vb->HistoryInterrupted = true;
            vb->HasTsrHistory = false;
            return sourceHdr;
        }
    }

    if (resetHistory)
        vb->AccumulatedSamples = 0u;

    vb->PredictedCameraFrame = false;
    vb->MotionBlend = 0u;
    if (!useMetalFXDenoised && !useDeviceTemporal && vb->UpscalerHasHistory)
        vb->UpscalerHasHistory->store(false);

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
    ubo.CacheIndex = ++m_CacheIndex;
    const Mathematics::Matrix4x4& prevVp = vb->HasPrevCamera ? vb->PrevViewProj : curViewProjM;
    const Mathematics::Vector3& prevEye = vb->HasPrevCamera ? vb->PrevCameraPos : eye;
    std::memcpy(ubo.PrevViewProj, prevVp.Data(), sizeof(ubo.PrevViewProj));
    ubo.PrevCameraPos[0] = prevEye.x;
    ubo.PrevCameraPos[1] = prevEye.y;
    ubo.PrevCameraPos[2] = prevEye.z;
    ubo.DefaultWhite = hasBindless ? services.Textures().DefaultWhiteBindlessIndex() : 0u;
    ubo.ScalarParams[0] = skyIntensity;
    ubo.ScalarParams[1] = radianceClamp;
    ubo.ScalarParams[2] = hasSkyCube ? 1.0f : 0.0f;
    ubo.ScalarParams[3] = m_EmissiveTotalWeight;
    ubo.Dims[0] = traceW;
    ubo.Dims[1] = traceH;
    ubo.Dims[2] = m_LastInstanceCount;
    ubo.Dims[3] = lightCount;
    ubo.Ambient = ambient;
    ubo.NonAmbientCount = nonAmbientCount;
    ubo.TransmissionBounds = m_TransmissionBounds;
    ubo.TraceCfg[0] = maxBounces;
    ubo.TraceCfg[1] = spp;
    ubo.TraceCfg[2] = ++vb->FrameIndex;
    ubo.TraceCfg[3] = emissiveTriCount;
    static const bool segmentLighting = Platform::EnvironmentSwitchEnabled("GE_PT_SEGMENT_LIGHTING", true);
    ubo.Flags[0] = resetHistory ? 1u : 0u;
    ubo.Flags[1] = settings.Accumulate ? 1u : 0u;
    ubo.Flags[2] = (runDenoise ? 1u : 0u) | (useEnvCdf ? 2u : 0u) | (useRadianceCache ? 4u : 0u) |
                   (useRestirGi ? 8u : 0u) | (useCheckerboard ? 16u : 0u) | (hasSceneDepth ? 32u : 0u) |
                   (hasMotionVectors ? 64u : 0u) |
                   ((m_HasTransmissiveMaterials || effectiveOutdoor.HasWater) ? 128u : 0u) |
                   (hasNormalRoughness ? 256u : 0u) | (segmentLighting ? 512u : 0u) |
                   (canCompactLights && nonAmbientCount >= 8u ? 1024u : 0u) | (directLights ? 2048u : 0u) |
                   (resolveCoverage ? 4096u : 0u) |
                   (compactColor ? 8192u : 0u) | (vb->PrevCompactColor ? 16384u : 0u) |
                   (pairEmitter ? 32768u : 0u) | (foldBox ? 65536u : 0u) |
                   (useTsrUpscale ? 131072u : 0u) | (dropHidden ? 262144u : 0u);
    ubo.Flags[3] = (cameraMoved ? 1u : 0u) | (objectsMoved ? 2u : 0u);
    ubo.ExtraCounts[0] = skinnedRowMapCount;
    ubo.ExtraCounts[1] = hasBindless ? services.Textures().DefaultFlatNormalBindlessIndex() + 1u : 0u;
    ubo.ExtraCounts[2] = matFlagCount;
    ubo.ExtraCounts[3] = iblMaxMip;
    ubo.PrevDims[0] = prevTraceW;
    ubo.PrevDims[1] = prevTraceH;
    ubo.PrevDims[2] = width;
    ubo.PrevDims[3] = height;
    // The primary segment already integrated water extinction and scattering.
    const bool submerged = effectiveOutdoor.Waves.Shape.x > 0.0f
                               ? effectiveOutdoor.CameraSubmerged
                               : eye.y < effectiveOutdoor.WaterY;
    const bool applyAirFog = hasHeightFog && !(effectiveOutdoor.HasWater && submerged);
    ubo.CameraPosRel = Mathematics::Vector4(invViewRelM[3][0], invViewRelM[3][1], invViewRelM[3][2],
                                            applyAirFog ? 1.0f : 0.0f);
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
    ubo.Waves = effectiveOutdoor.Waves;
    ubo.OceanExtinction = effectiveOutdoor.OceanExtinction;
    ubo.OceanBody = effectiveOutdoor.OceanBody;
    ubo.OceanShallow = effectiveOutdoor.OceanShallow;
    ubo.OceanInscatter = effectiveOutdoor.OceanInscatter;
    *traceUb.Ptr = ubo;

    if (decayCache)
    {
        auto decayUb = frame.AllocUpload<CacheDecayParamsUBO>();
        if (!decayUb.Valid())
            return sourceHdr;
        const bool cacheHardReset = !settings.Accumulate || !m_RadianceCacheInitialized ||
                                    lightingHash != m_LightingHash;
        m_LightingHash = lightingHash;
        m_RadianceCacheInitialized = true;
        CacheDecayParamsUBO decay{};
        decay.Params[0] = kTotalEntries;
        decay.Params[1] = ubo.CacheIndex;
        decay.Params[2] = cacheHardReset ? 1u : 0u;
        decay.Params[3] = objectsMoved ? 1u : 0u;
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
                cl->Dispatch((kTotalEntries + 63u) / 64u, 1u, 1u);
            });
    }

    char prevAccumName[kRenderViewNameCapacity], prevGuideName[kRenderViewNameCapacity], prevMomName[kRenderViewNameCapacity];
    char curAccumName[kRenderViewNameCapacity], curGuideName[kRenderViewNameCapacity], curMomName[kRenderViewNameCapacity];
    char prevResName[kRenderViewNameCapacity], curResName[kRenderViewNameCapacity];
    char prevGiResName[kRenderViewNameCapacity], curGiResName[kRenderViewNameCapacity];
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
    const uint64_t lightBytes = static_cast<uint64_t>(uploadLightSlots) * sizeof(PathTraceLightGPU);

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
    commonArgs.SkinnedPrevAddrBuf = skinnedPrevAddrBuf;
    commonArgs.SkinnedPrevAddrOffset = skinnedPrevAddrOffset;
    commonArgs.SkinnedPrevAddrBytes = skinnedPrevAddrBytes;
    commonArgs.BindlessSet = bindlessSet;
    commonArgs.Exposure = exposure;
    commonArgs.GpuInstanceBuf = gpuInstanceBuffer;
    commonArgs.GpuInstanceBytes = gpuInstanceBytes;
    commonArgs.MeshGeomBuf = meshGeomBuffer;
    commonArgs.MeshGeomBytes = meshGeomBytes;
    commonArgs.MatParamsBuf = matParams.Buffer;
    commonArgs.MatParamsOffset = matParams.Offset;
    commonArgs.MatParamsSize = matParams.Size;
    commonArgs.Displacement = effectiveOutdoor.Displacement;
    commonArgs.DisplacementSampler = effectiveOutdoor.DisplacementSampler;
    commonArgs.Combined = effectiveOutdoor.Combined;
    commonArgs.CombinedSampler = effectiveOutdoor.CombinedSampler;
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
    if (!commonArgs.VirtualMaterials.IsValid())
    {
        const RG::RGUploadRing::Alloc vmFallbackAlloc = frame.AllocUpload(16u, 256u);
        if (vmFallbackAlloc.Valid())
        {
            std::memset(vmFallbackAlloc.Ptr, 0, 16u);
            commonArgs.VmFallbackTable = vmFallbackAlloc.Buffer;
            commonArgs.VmFallbackTableOffset = vmFallbackAlloc.Offset;
        }
    }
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
        if (commonArgs.Displacement.IsValid())
            p.Read(commonArgs.Displacement, RG::RGTextureRead::Sampled);
        if (commonArgs.Combined.IsValid())
            p.Read(commonArgs.Combined, RG::RGTextureRead::Sampled);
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

    RG::RGBuffer wfStateRG{};
    if (useRtPipeline)
    {
        FormatViewName(passName, "PathTracing.RtPipeline.View", viewId, "");
        frame.AddComputePass(
            passName, Rendering::PassPhase::kPostProcess,
            [&](RG::RGPassBuilder& p) { declareCommonReads(p, true, true); },
            [this, commonArgs, traceW, traceH](RG::RGContext& ctx) {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl || !m_TraceMeta || !m_RtPipeline || !m_RtPipeline->IsValid())
                    return;
                Rendering::DescriptorSetDesc dsDesc{};
                dsDesc.layout = m_RtPipeline->GetSet0Layout();
                dsDesc.transient = true;
                dsDesc.debugName = "PathTracing.RtPipeline.Set0";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;
                if (!BindPtCommonResources(dev, ds, *m_TraceMeta, commonArgs, ctx, true))
                {
                    if (!m_WarnedBindingMismatch)
                    {
                        m_WarnedBindingMismatch = true;
                        Logger::Log::Error("PathTracingService: descriptor name mismatch vs path_trace_rt reflection");
                    }
                    return;
                }
                m_RtPipeline->RecordTrace(*cl, ds, commonArgs.BindlessSet, traceW, traceH);
            });
    }
    else if (useWavefront)
    {
        char wfCountersName[kRenderViewNameCapacity], wfStateName[kRenderViewNameCapacity];
        char wfRayPoolName[kRenderViewNameCapacity], wfQueuesName[kRenderViewNameCapacity];
        FormatViewName(wfCountersName, "PathTracing.WF.Counters.View", viewId, "");
        FormatViewName(wfStateName, "PathTracing.WF.State.View", viewId, "");
        FormatViewName(wfRayPoolName, "PathTracing.WF.RayPool.View", viewId, "");
        FormatViewName(wfQueuesName, "PathTracing.WF.Queues.View", viewId, "");
        const RG::RGBuffer wfCountersRG =
            frame.ImportExternalBuffer(wfCountersName, vb->WfCountersBuf, vb->WfCountersBytes);
        wfStateRG = frame.ImportExternalBuffer(wfStateName, vb->WfStateBuf, vb->WfStateBytes);
        const RG::RGBuffer wfRayPoolRG =
            frame.ImportExternalBuffer(wfRayPoolName, vb->WfRayPoolBuf, vb->WfRayPoolBytes);
        const RG::RGBuffer wfQueuesRG = frame.ImportExternalBuffer(wfQueuesName, vb->WfQueuesBuf, vb->WfQueuesBytes);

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

        for (uint32_t s = 0u; s < spp; ++s)
        {
            // The final bounce can leave bank zero populated. Start each
            // sample with empty queues before ray generation appends to it.
            char prepInitName[kRenderViewNameCapacity];
            FormatIndexedViewName(prepInitName, "PathTracing.WF.PrepInit.S", s, ".View", viewId);
            addPrepPass(prepInitName, WfPushConstants{s, 0u, 0u, 0u});

            char rgPassName[kRenderViewNameCapacity];
            FormatIndexedViewName(rgPassName, rayGenName, s, ".View", viewId);
            const WfPushConstants rgPush{s, 0u, 0u, 0u};
            frame.AddComputePass(
                rgPassName, Rendering::PassPhase::kPostProcess,
                [&](RG::RGPassBuilder& p) {
                    p.UsePipeline(rayGen);
                    if (primaryAlbedo.IsValid())
                        p.Read(primaryAlbedo, RG::RGTextureRead::Sampled);
                    declareCommonReads(p, true, false);
                    p.Write(guideRG, RG::RGBufferWrite::Storage);
                    p.Write(resRG, RG::RGBufferWrite::Storage);
                    p.Write(wfCountersRG, RG::RGBufferWrite::Storage);
                    p.Write(wfStateRG, RG::RGBufferWrite::Storage);
                    p.Write(wfRayPoolRG, RG::RGBufferWrite::Storage);
                    p.Write(wfQueuesRG, RG::RGBufferWrite::Storage);
                },
                [commonArgs, primaryAlbedo, rgPush, gxTrace, gyTrace, rayGen, rayGenMeta, rayGenLayout](RG::RGContext& ctx) {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl || !rayGenMeta)
                        return;
                    Rendering::DescriptorSetDesc dsDesc{};
                    dsDesc.layout = *rayGenLayout;
                    dsDesc.transient = true;
                    dsDesc.debugName = "PathTracing.WF.RayGen.Set0";
                    auto ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid() || !BindPtCommonResources(dev, ds, *rayGenMeta, commonArgs, ctx, false, &primaryAlbedo))
                        return;
                    const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(rayGen);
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
                    {opaqueDiffuse ? "PathTracing.WF.Diff.Opaque" : "PathTracing.WF.Diff", diffuse,
                     opaqueDiffuse ? m_WfOpaqueDiffuseMeta.get() : m_WfDiffuseMeta.get(),
                     opaqueDiffuse ? &m_WfOpaqueDiffuseSet0Layout : &m_WfDiffuseSet0Layout, 0u},
                    {opaqueGlossy ? "PathTracing.WF.Gloss.Opaque" : "PathTracing.WF.Gloss", glossy,
                     opaqueGlossy ? m_WfOpaqueGlossyMeta.get() : m_WfGlossyMeta.get(),
                     opaqueGlossy ? &m_WfOpaqueGlossySet0Layout : &m_WfGlossySet0Layout, 1u},
                    {"PathTracing.WF.Delta", delta, m_WfDeltaMeta.get(), &m_WfDeltaSet0Layout, 2u},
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
                p.UsePipeline(resolve);
                declareCommonReads(p, true, true);
                p.Read(wfStateRG, RG::RGBufferRead::Storage);
            },
            [this, commonArgs, gxTrace, gyTrace, resolve](RG::RGContext& ctx) {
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
                const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(resolve);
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
        char pingName[kRenderViewNameCapacity], pongName[kRenderViewNameCapacity];
        FormatViewName(pingName, "PathTracing.DenoisePing.View", viewId, "");
        FormatViewName(pongName, "PathTracing.DenoisePong.View", viewId, "");
        const auto pingRG = frame.ImportExternalBuffer(pingName, vb->DenoisePingBuf, vb->DenoisePingBytes);
        const auto pongRG = frame.ImportExternalBuffer(pongName, vb->DenoisePongBuf, vb->DenoisePongBytes);
        const bool fullNetwork = neuralDenoise && DeclareRayDenoiser(frame, viewId, traceW, traceH, accumRG, guideRG, pongRG);
        const uint32_t passCount = fullNetwork ? 1u : waveletCount;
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
            const bool isFirst = !fullNetwork && (passIdx == 0u);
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
            // Complete every wavelet phase block so the motion shader can use
            // shared memory even at the right and bottom edges.
            const bool motionTile = !fullNetwork && wavelets[passIdx].MotionTile;
            const uint32_t stride = motionTile ? (1u << passIdx) : 1u;
            const uint32_t groupsX = (isFinal && !useTsrUpscale) ? gxFull : gxTrace;
            const uint32_t dnGx = (groupsX + stride - 1u) & ~(stride - 1u);
            const uint32_t dnHeight = (isFinal && !useTsrUpscale) ? height : traceH;
            const uint32_t groupsY = (dnHeight + 7u) / 8u;
            const uint32_t dnGy = (groupsY + stride - 1u) & ~(stride - 1u);

            auto dpUb = frame.AllocUpload<DenoiseParamsUBO>();
            if (!dpUb.Valid())
                return outputHdr;
            DenoiseParamsUBO dp{};
            dp.Dims[0] = traceW;
            dp.Dims[1] = traceH;
            dp.Dims[2] = 1u << passIdx;
            // Expand only the last diffuse pass of the three-scale FSR input.
            const bool wideDiffuse = isFinal && passIdx == 2u && fsrMotion;
            dp.Dims[3] = wideDiffuse ? 1u : 0u;
            dp.Flags[0] = isFirst ? 1u : 0u;
            dp.Flags[1] = isFinal ? 1u : 0u;
            dp.Flags[2] = passIdx;
            dp.Flags[3] = anyMoved ? 1u : 0u;
            dp.Params[0] = fullNetwork ? 0.0f : denoiseStrength;
            dp.Params[1] = neuralDenoise ? 1.0f : 0.0f;
            dp.Params[2] = segmentLighting ? 1.0f : 0.0f;
            // Keep the scratch format identical across both passes, including pipeline fallbacks.
            dp.Params[3] = compactColor ? 2.0f : (nativeMotion && passCount == 2u ? 1.0f : 0.0f);
            dp.OutDims[0] = finalOutW;
            dp.OutDims[1] = finalOutH;
            dp.OutDims[2] = traceW;
            dp.OutDims[3] = traceH;
            dp.InvProj = invProjM;
            dp.InvView = invViewM;
            dp.CameraPosRel = Mathematics::Vector4(invViewRelM[3][0], invViewRelM[3][1], invViewRelM[3][2],
                                                   applyAirFog ? 1.0f : 0.0f);
            *dpUb.Ptr = dp;

            const auto denoisePipeline = fullNetwork ? m_DenoisePipeline : wavelets[passIdx].Pipeline;

            char dnPassName[kRenderViewNameCapacity];
            FormatIndexedViewName(dnPassName, "PathTracing.Denoise", passIdx, ".View", viewId);
            frame.AddComputePass(
                dnPassName, Rendering::PassPhase::kPostProcess,
                [&](RG::RGPassBuilder& p) {
                    p.UsePipeline(denoisePipeline);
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
                [this, denoisePipeline, dpUb, inBuf, inBytes, guideBuf = vb->GuideBuf[curSlot], guideBytes = vb->GuideBytes[curSlot],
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

                    const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(denoisePipeline);
                    if (!pipe.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0, ds, pipe);
                    cl->Dispatch(dnGx, dnGy, 1u);
                });
        }

        if (useTsrUpscale || packCloudDepth)
        {
            if (packDeviceGuides || packCloudDepth)
            {
                auto makeGuideTex = [&](const char* label, Rendering::TextureFormat fmt, uint32_t texW,
                                        uint32_t texH, uint32_t extraUsage = 0u) {
                    char texName[kRenderViewNameCapacity];
                    FormatViewName(texName, label, viewId, "");
                    Rendering::TextureDesc td{};
                    td.width = texW;
                    td.height = texH;
                    td.depth = 1u;
                    td.mipLevels = 1u;
                    td.arrayLayers = 1u;
                    td.sampleCount = 1u;
                    td.format = static_cast<uint32_t>(fmt);
                    td.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                                     Rendering::TextureUsage::ShaderResource) |
                               extraUsage;
                    td.debugName = texName;
                    return frame.CreateTexture(texName, td);
                };

                // Depth-only mode keeps the same shader layout. Only depth needs a full-size image.
                const uint32_t auxW = packDeviceGuides ? traceW : 1u;
                const uint32_t auxH = packDeviceGuides ? traceH : 1u;
                const RG::RGTexture ptExposureRG =
                    makeGuideTex("PathTracing.GuideExposure.View", Rendering::TextureFormat::R16_FLOAT, 1u, 1u);
                const RG::RGTexture ptDepthRG =
                    makeGuideTex("PathTracing.GuideDepth.View", Rendering::TextureFormat::R32_FLOAT, traceW, traceH,
                                 packCloudDepth ? static_cast<uint32_t>(Rendering::TextureUsage::TransferSrc) : 0u);
                const RG::RGTexture ptMotionRG =
                    makeGuideTex("PathTracing.GuideMotion.View", Rendering::TextureFormat::R16G16_FLOAT, auxW, auxH);
                const RG::RGTexture ptDiffAlbedoRG =
                    makeGuideTex("PathTracing.GuideDiffAlbedo.View", Rendering::TextureFormat::R16G16B16A16_FLOAT,
                                 auxW, auxH);
                const RG::RGTexture ptSpecAlbedoRG =
                    makeGuideTex("PathTracing.GuideSpecAlbedo.View", Rendering::TextureFormat::R16G16B16A16_FLOAT,
                                 auxW, auxH);
                const RG::RGTexture ptNormalRG =
                    makeGuideTex("PathTracing.GuideNormal.View", Rendering::TextureFormat::R16G16B16A16_FLOAT, auxW,
                                 auxH);
                const RG::RGTexture ptRoughnessRG =
                    makeGuideTex("PathTracing.GuideRough.View", Rendering::TextureFormat::R16_FLOAT, auxW, auxH);
                const RG::RGTexture ptSpecHitDistRG =
                    makeGuideTex("PathTracing.GuideSpecDist.View", Rendering::TextureFormat::R16_FLOAT, auxW, auxH);

                const uint32_t gpGx = (traceW + 7u) / 8u;
                const uint32_t gpGy = (traceH + 7u) / 8u;
                bool* guidesReady = nullptr;
                auto gpUb = frame.AllocUpload<PtGuidePackParamsUBO>();
                if (!gpUb.Valid() && packDeviceGuides)
                    return outputHdr;
                if (gpUb.Valid() && ptExposureRG.IsValid() && ptDepthRG.IsValid() && ptMotionRG.IsValid() &&
                    ptDiffAlbedoRG.IsValid() && ptSpecAlbedoRG.IsValid() && ptNormalRG.IsValid() &&
                    ptRoughnessRG.IsValid() && ptSpecHitDistRG.IsValid())
                {
                    PtGuidePackParamsUBO gp{};
                    gp.Dims[0] = traceW;
                    gp.Dims[1] = traceH;
                    static const bool disableMirrorPsr =
                        Platform::EnvironmentSwitchEnabled("GE_PT_DISABLE_MIRROR_PSR", false);
                    const bool useMirrorPsr = useWavefront && !disableMirrorPsr;
                    gp.Dims[2] = packDeviceGuides ? (hasMotionVectors ? 1u : 0u) | (useMirrorPsr ? 2u : 0u)
                                                  : 4u; // primary depth only
                    const auto& post = services.GetEffectivePostProcessSettings(viewId, worldId);
                    gp.Dims[3] = post.IsAutoExposureActive() ? 1u : 0u;
                    gp.InvProj = invProjM;
                    gp.InvView = invViewM;
                    gp.ViewProj = curViewProjM;
                    gp.PrevViewProj = prevVp;
                    gp.CameraPos = Mathematics::Vector4(eye.x, eye.y, eye.z, post.Exposure);
                    *gpUb.Ptr = gp;

                    char gpPassName[kRenderViewNameCapacity];
                    FormatViewName(gpPassName, "PathTracing.GuidePack.View", viewId, "");
                    guidesReady = frame.AllocatePassData<bool>();
                    *guidesReady = false;
                    frame.AddComputePass(
                        gpPassName, Rendering::PassPhase::kPostProcess,
                        [&](RG::RGPassBuilder& p) {
                            p.UsePipeline(m_GuidePackPipeline);
                            p.Read(guideRG, RG::RGBufferRead::Storage);
                            if (wfStateRG.IsValid())
                                p.Read(wfStateRG, RG::RGBufferRead::Storage);
                            if (hasMotionVectors)
                                p.Read(motionVectors, RG::RGTextureRead::Sampled);
                            if (exposure.Graph.IsValid())
                                p.Read(exposure.Graph, RG::RGBufferRead::Storage);
                            p.Write(ptExposureRG, RG::RGTextureWrite::Storage);
                            p.Write(ptDepthRG, RG::RGTextureWrite::Storage);
                            p.Write(ptMotionRG, RG::RGTextureWrite::Storage);
                            p.Write(ptDiffAlbedoRG, RG::RGTextureWrite::Storage);
                            p.Write(ptSpecAlbedoRG, RG::RGTextureWrite::Storage);
                            p.Write(ptNormalRG, RG::RGTextureWrite::Storage);
                            p.Write(ptRoughnessRG, RG::RGTextureWrite::Storage);
                            p.Write(ptSpecHitDistRG, RG::RGTextureWrite::Storage);
                        },
                        [this, guidesReady, gpUb, exposure, ptExposureRG, guideBuf = vb->GuideBuf[curSlot], guideBytes = vb->GuideBytes[curSlot],
                         wfStateBuf = (useWavefront && vb->WfStateBuf.IsValid()) ? vb->WfStateBuf : vb->GuideBuf[curSlot],
                         wfStateBytes = (useWavefront && vb->WfStateBuf.IsValid()) ? vb->WfStateBytes : vb->GuideBytes[curSlot],
                         hasMotionVectors, motionVectors, fallbackBlack, ptDepthRG, ptMotionRG, ptDiffAlbedoRG,
                         ptSpecAlbedoRG, ptNormalRG, ptRoughnessRG, ptSpecHitDistRG, gpGx, gpGy](RG::RGContext& ctx) {
                            auto* dev = ctx.GetDevice();
                            auto* cl = ctx.Cmd;
                            if (!dev || !cl || !m_GuidePackMeta)
                                return;
                            const auto mvTex = hasMotionVectors ? ctx.GetTexture(motionVectors) : fallbackBlack;
                            const auto exposureTex = ctx.GetTexture(ptExposureRG);
                            const auto depthTex = ctx.GetTexture(ptDepthRG);
                            const auto motTex = ctx.GetTexture(ptMotionRG);
                            const auto diffTex = ctx.GetTexture(ptDiffAlbedoRG);
                            const auto specTex = ctx.GetTexture(ptSpecAlbedoRG);
                            const auto normTex = ctx.GetTexture(ptNormalRG);
                            const auto roughTex = ctx.GetTexture(ptRoughnessRG);
                            const auto distTex = ctx.GetTexture(ptSpecHitDistRG);
                            if (!exposureTex.IsValid() || !mvTex.IsValid() || !depthTex.IsValid() || !motTex.IsValid() || !diffTex.IsValid() ||
                                !specTex.IsValid() || !normTex.IsValid() || !roughTex.IsValid() || !distTex.IsValid())
                            {
                                return;
                            }
                            Rendering::DescriptorSetDesc dsDesc{};
                            dsDesc.layout = m_GuidePackSet0Layout;
                            dsDesc.transient = true;
                            dsDesc.debugName = "PathTracing.GuidePack.Set0";
                            auto ds = dev->CreateDescriptorSet(dsDesc);
                            if (!ds.IsValid())
                                return;
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta, "oDepth",
                                                                            depthTex);
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta, "oMotion",
                                                                            motTex);
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta,
                                                                            "oDiffuseAlbedo", diffTex);
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta,
                                                                            "oSpecularAlbedo", specTex);
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta, "oNormal",
                                                                            normTex);
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta, "oRoughness",
                                                                            roughTex);
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta, "oSpecHitDist",
                                                                            distTex);
                            Rendering::NamedDescriptorWriter wd(dev, ds, *m_GuidePackMeta, 0);
                            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_GuidePackMeta, "oExposure",
                                                                            exposureTex);
                            wd.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
                            wd.AddUniformBuffer("PtGuidePackParams", gpUb.Buffer, gpUb.Offset,
                                                sizeof(PtGuidePackParamsUBO));
                            wd.AddStorageBuffer("PTGuideBuffer", guideBuf, 0, guideBytes);
                            wd.AddStorageBuffer("PTWfStateBuffer", wfStateBuf, 0, wfStateBytes);
                            wd.AddCombinedImageSampler("uMotionVectors", mvTex, m_PointSampler);
                            wd.Flush();
                            const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_GuidePackPipeline);
                            if (!pipe.IsValid())
                                return;
                            cl->SetPipeline(pipe);
                            cl->BindDescriptorSet(0, ds, pipe);
                            cl->Dispatch(gpGx, gpGy, 1u);
                            *guidesReady = true;
                        });
                    if (packCloudDepth)
                        *outCloudDepth = ptDepthRG;
                }

                if (packDeviceGuides && guidesReady)
                {
                    RG::RGTexture previousForecast{};
                    RG::RGTexture nextForecast{};
                    bool freshForecast = false;
                    if (blend != 0u && useMetalFXDenoised)
                    {
                        Rendering::TextureDesc desc{};
                        desc.width = width;
                        desc.height = height;
                        desc.depth = desc.mipLevels = desc.arrayLayers = desc.sampleCount = 1u;
                        desc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
                        desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                                           Rendering::TextureUsage::ShaderResource |
                                                           Rendering::TextureUsage::TransferSrc);
                        desc.persistent = true;
                        desc.debugName = "PathTracing.Forecast";
                        char names[2][kRenderViewNameCapacity];
                        FormatViewName(names[0], "PathTracing.Forecast0.View", viewId, "");
                        FormatViewName(names[1], "PathTracing.Forecast1.View", viewId, "");
                        nextForecast = frame.ImportPersistentTexture(names[curSlot], desc);
                        previousForecast = frame.ImportPersistentTexture(names[prevSlot], desc, &freshForecast);
                    }
                    const bool predict = nextForecast.IsValid() && previousForecast.IsValid();
                    const RG::RGTexture upscaleTargetRG =
                        outHasRt && !predict ? outputHdr
                                 : makeGuideTex("PathTracing.MetalFXOut.View",
                                                Rendering::TextureFormat::R16G16B16A16_FLOAT, width, height,
                                                static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                                                      Rendering::TextureUsage::TransferSrc));
                    if (!upscaleTargetRG.IsValid())
                        return outputHdr;

                    const auto history = vb->UpscalerHasHistory;

                    char fxPassName[kRenderViewNameCapacity];
                    const char* denoisedPassLabel =
                        (m_Device->GetAPI() == Rendering::GraphicsAPI::Metal)
                            ? "PathTracing.MetalFXDenoisedUpscale.View"
                            : "PathTracing.DeviceDenoisedUpscale.View";
                    FormatViewName(fxPassName,
                                   useMetalFXDenoised ? denoisedPassLabel
                                                      : "PathTracing.DeviceTemporalUpscale.View",
                                   viewId, "");
                    const auto denoisedUpscaler = vb->MetalFXDenoised;
                    const auto temporalUpscaler = vb->DeviceUpscaler;
                    const auto ranges = services.Views().ResolveCameraRanges(viewId);
                    const float frameMs = Time::GetDeltaTime() * 1000.0f;
                    const Mathematics::Matrix4x4 viewMat = cam.view;
                    const Mathematics::Matrix4x4 projMat = unjitteredProj;

                    frame.AddComputePass(
                        fxPassName, Rendering::PassPhase::kPostProcess,
                        [&](RG::RGPassBuilder& p) {
                            p.UsePipeline(m_RestorePipeline);
                            if (exposure.Graph.IsValid())
                                p.Read(exposure.Graph, RG::RGBufferRead::Storage);
                            p.Read(tsrColorInputRG, RG::RGTextureRead::Sampled);
                            if (useDeviceTemporal)
                                p.Read(ptExposureRG, RG::RGTextureRead::Sampled);
                            p.Read(ptDepthRG, RG::RGTextureRead::Sampled);
                            p.Read(ptMotionRG, RG::RGTextureRead::Sampled);
                            p.Read(reactiveOutRG, RG::RGTextureRead::Sampled);
                            if (useMetalFXDenoised)
                            {
                                p.Read(ptDiffAlbedoRG, RG::RGTextureRead::Sampled);
                                p.Read(ptSpecAlbedoRG, RG::RGTextureRead::Sampled);
                                p.Read(ptNormalRG, RG::RGTextureRead::Sampled);
                                p.Read(ptRoughnessRG, RG::RGTextureRead::Sampled);
                                p.Read(ptSpecHitDistRG, RG::RGTextureRead::Sampled);
                            }
                            p.Write(upscaleTargetRG, RG::RGTextureWrite::Storage);
                        },
                        [this, history, guidesReady, exposure, width, height, useMetalFXDenoised, denoisedUpscaler, temporalUpscaler, tsrColorInputRG, ptDepthRG, ptMotionRG,
                         reactiveOutRG, ptDiffAlbedoRG, ptSpecAlbedoRG, ptNormalRG, ptRoughnessRG, ptSpecHitDistRG,
                         upscaleTargetRG, viewMat, projMat, resetHistory, ptExposureRG, ranges, frameMs](RG::RGContext& ctx) {
                            const bool hadHistory = history->exchange(false);
                            if (!ctx.Cmd)
                                return;
                            bool encoded = false;
                            if (*guidesReady && useMetalFXDenoised && denoisedUpscaler)
                            {
                                Rendering::TemporalDenoisedUpscalerFrame uf{};
                                uf.Color = ctx.GetTexture(tsrColorInputRG);
                                uf.Depth = ctx.GetTexture(ptDepthRG);
                                uf.Motion = ctx.GetTexture(ptMotionRG);
                                uf.DiffuseAlbedo = ctx.GetTexture(ptDiffAlbedoRG);
                                uf.SpecularAlbedo = ctx.GetTexture(ptSpecAlbedoRG);
                                uf.Normal = ctx.GetTexture(ptNormalRG);
                                uf.Roughness = ctx.GetTexture(ptRoughnessRG);
                                uf.Output = ctx.GetTexture(upscaleTargetRG);
                                uf.ReactiveMask = ctx.GetTexture(reactiveOutRG);
                                uf.SpecularHitDistance = ctx.GetTexture(ptSpecHitDistRG);
                                uf.WorldToView = viewMat;
                                uf.ViewToClip = projMat;
                                uf.MotionScaleX = 1.0f;
                                uf.MotionScaleY = 1.0f;
                                uf.PreExposure = 1.0f;
                                uf.Reset = resetHistory || !hadHistory;
                                uf.DepthReversed = true;
                                encoded = denoisedUpscaler->Encode(*ctx.Cmd, uf);
                            }
                            else if (*guidesReady && temporalUpscaler)
                            {
                                Rendering::TemporalUpscalerFrame uf{};
                                // The path tracer jitters individual rays, not the camera projection.
                                uf.Exposure = ctx.GetTexture(ptExposureRG);
                                uf.FrameTimeMilliseconds = frameMs;
                                uf.CameraNearMeters = ranges.Near;
                                uf.CameraFarMeters = ranges.CullingRange;
                                uf.VerticalFovRadians = 2.0f * std::atan2(1.0f, std::abs(projMat[1][1]));
                                uf.Color = ctx.GetTexture(tsrColorInputRG);
                                uf.Depth = ctx.GetTexture(ptDepthRG);
                                uf.Motion = ctx.GetTexture(ptMotionRG);
                                uf.Output = ctx.GetTexture(upscaleTargetRG);
                                uf.ReactiveMask = ctx.GetTexture(reactiveOutRG);
                                uf.MotionScaleX = 1.0f;
                                uf.MotionScaleY = 1.0f;
                                uf.PreExposure = 1.0f;
                                uf.Reset = resetHistory || !hadHistory;
                                encoded = temporalUpscaler->Encode(*ctx.Cmd, uf);
                            }
                            if (encoded)
                            {
                                history->store(true);
                                return;
                            }

                            if (temporalUpscaler && temporalUpscaler->RequiresPreparedDepth())
                                Logger::Log::Warning("PathTracing: temporal dispatch unavailable, using spatial fallback");
                            // Reuse the temporal restore shader's spatial branch at the display extent.
                            auto* device = ctx.GetDevice();
                            const auto pipeline = ctx.GetOrCreatePipelineVariant(m_RestorePipeline);
                            Rendering::DescriptorSetDesc desc{};
                            desc.layout = m_RestoreSet0Layout;
                            desc.transient = true;
                            desc.debugName = "PathTracing.SpatialFallback.Set0";
                            const auto set = device->CreateDescriptorSet(desc);
                            if (!pipeline.IsValid() || !set.IsValid())
                                return;
                            device->UpdateStorageImageBinding(set, 0, ctx.GetTexture(upscaleTargetRG));
                            Rendering::NamedDescriptorWriter writer(device, set, *m_RestoreMeta, 0);
                            writer.AddCombinedImageSampler("uUpscaled", ctx.GetTexture(tsrColorInputRG), m_LinearSampler);
                            writer.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
                            writer.Flush();
                            struct RestoreConstants
                            {
                                Mathematics::Vector2 Extent;
                                float ReferencePreExposure = 1.0f;
                                uint32_t SpatialFallback = 1;
                            };
                            const RestoreConstants push{{static_cast<float>(width), static_cast<float>(height)}};
                            ctx.Cmd->SetPipeline(pipeline);
                            ctx.Cmd->BindDescriptorSet(0, set, pipeline);
                            ctx.Cmd->SetPushConstants(push);
                            ctx.Cmd->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1u);
                        });

                    if (predict)
                    {
                        vb->MotionBlend = blend;
                        vb->PredictedCameraFrame = cameraMoved;
                        const bool reuse = cameraMoved && hadPrediction && !freshForecast && !resetHistory;
                        char name[kRenderViewNameCapacity];
                        FormatViewName(name, "PathTracing.Predict.View", viewId, "");
                        frame.AddComputePass(
                            name, Rendering::PassPhase::kPostProcess,
                            [&](RG::RGPassBuilder& p) {
                                p.UsePipeline(m_PredictPipeline);
                                p.Read(tsrColorInputRG, RG::RGTextureRead::Sampled);
                                p.Read(upscaleTargetRG, RG::RGTextureRead::Sampled);
                                p.Read(ptMotionRG, RG::RGTextureRead::Sampled);
                                if (reuse)
                                    p.Read(previousForecast, RG::RGTextureRead::Sampled);
                                p.Read(guideRG, RG::RGBufferRead::Storage);
                                p.Read(prevGuideRG, RG::RGBufferRead::Storage);
                                p.Write(nextForecast, RG::RGTextureWrite::Storage);
                                p.Write(outputHdr, RG::RGTextureWrite::Storage);
                            },
                            [this, tsrColorInputRG, upscaleTargetRG, ptMotionRG, previousForecast, nextForecast,
                             outputHdr, guideRG, prevGuideRG, width, height, blend, cameraMoved, reuse, history,
                             gpGx, gpGy](RG::RGContext& ctx) {
                                auto* dev = ctx.GetDevice();
                                const auto pipe = ctx.GetOrCreatePipelineVariant(m_PredictPipeline);
                                if (!dev || !ctx.Cmd || !pipe.IsValid())
                                    return;
                                Rendering::DescriptorSetDesc desc{};
                                desc.layout = m_PredictSet0Layout;
                                desc.transient = true;
                                desc.debugName = "PathTracing.Predict.Set0";
                                const auto set = dev->CreateDescriptorSet(desc);
                                if (!set.IsValid())
                                    return;
                                dev->UpdateStorageImageBinding(set, 0, ctx.GetTexture(outputHdr));
                                dev->UpdateStorageImageBinding(set, 1, ctx.GetTexture(nextForecast));
                                Rendering::NamedDescriptorWriter writer(dev, set, *m_PredictMeta, 0);
                                writer.AddCombinedImageSampler("uNative", ctx.GetTexture(tsrColorInputRG), m_PointSampler);
                                writer.AddCombinedImageSampler("uReconstructed", ctx.GetTexture(upscaleTargetRG), m_LinearSampler);
                                writer.AddCombinedImageSampler("uMotion", ctx.GetTexture(ptMotionRG), m_PointSampler);
                                writer.AddCombinedImageSampler("uForecast", ctx.GetTexture(reuse ? previousForecast : tsrColorInputRG),
                                                               m_PointSampler);
                                const size_t bytes = size_t(width) * height * kGuideStride;
                                writer.AddStorageBuffer("CurrentGuide", ctx.GetBuffer(guideRG), 0, bytes);
                                writer.AddStorageBuffer("PreviousGuide", ctx.GetBuffer(prevGuideRG), 0, bytes);
                                writer.Flush();
                                struct PredictParams
                                {
                                    uint32_t Width, Height;
                                    float Blend;
                                    uint32_t Flags;
                                };
                                const uint32_t flags = cameraMoved && history->load() ? (reuse ? 3u : 1u) : 0u;
                                const PredictParams params{width, height, float(blend) / kSettleFrames, flags};
                                ctx.Cmd->SetPipeline(pipe);
                                ctx.Cmd->BindDescriptorSet(0, set, pipe);
                                ctx.Cmd->SetPushConstants(params);
                                ctx.Cmd->Dispatch(gpGx, gpGy, 1u);
                            });
                        frame.MarkPersistentTextureInitialized(nextForecast);
                    }
                    else if (!outHasRt)
                    {
                        char copyPassName[kRenderViewNameCapacity];
                        FormatViewName(copyPassName, "PathTracing.MetalFXCopy.View", viewId, "");
                        frame.AddPass(
                            copyPassName, Rendering::PassPhase::kPostProcess,
                            [&](RG::RGPassBuilder& p) {
                                p.Read(upscaleTargetRG, RG::RGTextureRead::CopySrc);
                                p.Write(outputHdr, RG::RGTextureWrite::CopyDst);
                            },
                            [upscaleTargetRG, outputHdr](RG::RGContext& ctx) {
                                if (!ctx.Cmd)
                                    return;
                                const auto srcT = ctx.GetTexture(upscaleTargetRG);
                                const auto dstT = ctx.GetTexture(outputHdr);
                                if (srcT.IsValid() && dstT.IsValid())
                                    ctx.Cmd->CopyTexture(srcT, dstT);
                            });
                    }
                }
            }
            else
            {
                char tsrWName[kRenderViewNameCapacity], tsrRName[kRenderViewNameCapacity];
                const uint32_t parity = vb->TsrHistoryParity & 1u;
                FormatViewName(tsrWName, parity == 0u ? "PathTracing.TSRHist0.View" : "PathTracing.TSRHist1.View",
                               viewId, "");
                FormatViewName(tsrRName, parity == 0u ? "PathTracing.TSRHist1.View" : "PathTracing.TSRHist0.View",
                               viewId, "");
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
                    tsrSettings.ResetHistory = resetHistory || tsrHistFresh || !vb->HasTsrHistory ||
                                               vb->TsrOutWidth != width || vb->TsrOutHeight != height;

                    const TemporalSuperResolutionOutputs tsrOut = tsrFeature.DeclarePasses(
                        frame, *m_Device, tsrInputs, tsrSettings, outputHdr, tsrHistWrite,
                        Rendering::PassPhase::kPostProcess);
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
        }
        if (!useTsrUpscale && outReactiveMask)
        {
            *outReactiveMask = reactiveOutRG;
        }
    }

    // Publish only after the native resolve succeeded. During scene rebuilds, missing
    // geometry or fallback frames, the original raster color is still required.
    if (useWavefront && runDenoise && hasSceneDepth &&
        !useCheckerboard && !settings.RasterAlbedoReuse && m_BuiltTlasOpaque && !m_TlasBuildExecuted &&
        m_ExtraInstances.empty() && m_LastInstanceCount != 0u && m_LastInstanceCount == m_GpuScene->GetInstances().size())
        vb->OpaqueColorReplacement.Stamp(frame);

    vb->HistoryInterrupted = false;
    vb->HistoryIndex = curSlot;
    vb->PrevCompactColor = compactColor;
    vb->PrevViewProj = curViewProjM;
    vb->PrevCameraPos = eye;
    vb->HasPrevCamera = true;
    vb->LastSceneHash = sceneHash;
    vb->LastCameraHash = cameraHash;
    vb->LastInstanceHash = activeInstanceHash;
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
