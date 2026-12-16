#include "Engine/Rendering/PathTracingService.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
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
constexpr size_t kViewNameCapacity = 64u;

void FormatViewName(char (&out)[kViewNameCapacity], const char* prefix, uint32_t viewId, const char* suffix)
{
    std::snprintf(out, kViewNameCapacity, "%s%u%s", prefix, viewId, suffix);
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
    float CameraPos[4]{};
    float PrevViewProj[16]{};
    float PrevCameraPos[4]{};
    float ScalarParams[4]{}; // x = skyIntensity, y = radianceClamp, z = hasSkyCube, w = 0
    uint32_t Dims[4]{};      // x = width, y = height, z = tlasInstanceCount, w = lightCount
    uint32_t TraceCfg[4]{};  // x = maxBounces, y = spp, z = frameIndex, w = 0
    uint32_t Flags[4]{};     // x = hardReset, y = accumulate, z = denoiseEnabled, w = cameraMoved
};
static_assert(sizeof(TraceParamsUBO) == 288, "Must match PathTraceParams in path_trace.comp");

struct alignas(16) DenoiseParamsUBO
{
    uint32_t Dims[4]{};  // x = width, y = height, z = stepSize, w = 0
    uint32_t Flags[4]{}; // x = isFirstPass, y = isFinalPass, z = passIndex, w = cameraMoved
    float Params[4]{};   // x = denoiseStrength, yzw = 0
};
static_assert(sizeof(DenoiseParamsUBO) == 48, "Must match PtDenoiseParams in path_trace_denoise.comp");

struct alignas(16) PathTraceLightGPU
{
    float PosAndRange[4]{};
    float DirAndType[4]{};
    float ColorAndFalloff[4]{};
    float SpotAndShadow[4]{};
};
static_assert(sizeof(PathTraceLightGPU) == 64, "Must match GE_PTLight in path_trace.comp");

} // namespace

PathTracingService::PathTracingService(SceneAccelerationStructureService* sceneAS, Rendering::GPUScene* gpuScene)
    : m_SceneAS(sceneAS)
    , m_GpuScene(gpuScene)
{
    m_Backend = m_SceneAS ? m_SceneAS->GetBackend() : nullptr;
    m_Device = m_SceneAS ? m_SceneAS->GetDevice() : nullptr;
}

PathTracingService::~PathTracingService()
{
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
            for (int slot = 0; slot < 2; ++slot)
            {
                if (vb.AccumBuf[slot].IsValid()) m_Device->DestroyBuffer(vb.AccumBuf[slot]);
                if (vb.GuideBuf[slot].IsValid()) m_Device->DestroyBuffer(vb.GuideBuf[slot]);
                if (vb.MomentsBuf[slot].IsValid()) m_Device->DestroyBuffer(vb.MomentsBuf[slot]);
            }
            if (vb.DenoisePingBuf.IsValid()) m_Device->DestroyBuffer(vb.DenoisePingBuf);
            if (vb.DenoisePongBuf.IsValid()) m_Device->DestroyBuffer(vb.DenoisePongBuf);
        }
    }
    m_ViewBuffers.clear();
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
    m_RetiredInstanceBuffers.clear();
    m_ViewBuffers.clear(); // Old device already freed device resources
    m_TracePipeline = {};
    m_DenoisePipeline = {};
    m_TraceMeta.reset();
    m_DenoiseMeta.reset();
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
                outLayout = dsl;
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

    if (!m_PointSampler.IsValid())
        m_PointSampler = m_Device->CreateSampler(Rendering::SamplerDesc::PointClamp("PathTracing.PointClamp"));
}

void PathTracingService::Schedule(Rendering::RenderGraph::RGFrame& frame, uint64_t sceneEpoch)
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

    const bool anyBecameReady = m_SceneAS->BlasBecameReadyThisFrame();
    std::shared_ptr<SceneAccelerationStructureService::BuildConfirmToken> blasConfirmToken;
    std::vector<SceneAccelerationStructureService::PendingBlasBuild> builds =
        m_SceneAS->CollectPendingBuilds(blasConfirmToken);

    const bool epochChanged = !m_HaveSceneEpoch || sceneEpoch != m_LastSceneEpoch;
    m_HaveSceneEpoch = true;
    m_LastSceneEpoch = sceneEpoch;
    const bool needRefresh = epochChanged || anyBecameReady || !m_TlasContentValid;
    if (!needRefresh && builds.empty())
        return;

    bool doTlasBuild = false;
    uint32_t count = 0;
    uint64_t refreshHash = 0;
    if (needRefresh)
    {
        const std::vector<Rendering::GPUInstance>& instances = m_GpuScene->GetInstances();
        m_InstanceScratch.clear();
        m_InstanceScratch.reserve(instances.size());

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

            const Mathematics::Matrix4x4 worldMatrix =
                ComposeWorldModelMatrix(inst.transform, inst.sectorPacked[0], inst.sectorPacked[1]);
            const float* elements = worldMatrix.Data();
            bool sane = std::isfinite(inst.boundingRadius) && inst.boundingRadius < kMaxSaneWorldUnits;
            for (int f = 0; f < 16 && sane; ++f)
                sane = std::isfinite(elements[f]) && std::fabs(elements[f]) < kMaxSaneWorldUnits;
            if (!sane)
                continue;

            Rendering::TlasInstanceData dst{};
            for (uint32_t r = 0; r < 3; ++r)
                for (uint32_t c = 0; c < 4; ++c)
                    dst.Transform[r * 4 + c] = elements[c * 4 + r];
            dst.CustomIndexAndMask = (i & 0x00FFFFFFu) | (0xFFu << 24);
            dst.SbtOffsetAndFlags = Rendering::kTlasInstanceFlagTriangleFacingCullDisable << 24;
            dst.BlasAddress = blasAddress;
            m_InstanceScratch.push_back(dst);
        }

        count = static_cast<uint32_t>(m_InstanceScratch.size());
        m_LastInstanceCount = count;

        refreshHash = 1469598103934665603ull ^ count;
        refreshHash = FnvMix(refreshHash, m_InstanceScratch.data(), count * sizeof(Rendering::TlasInstanceData));
        doTlasBuild = !m_TlasContentValid || refreshHash != m_BuiltInstanceHash;
    }

    if (!doTlasBuild && builds.empty())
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

    const Rendering::RenderGraph::RGAccelerationStructure tlasRG =
        recordTlas ? frame.ImportAccelerationStructure("PathTracing.TLAS", tlasSlot)
                   : Rendering::RenderGraph::RGAccelerationStructure{};
    frame.AddPass(
        "PathTracing.ASBuild", Rendering::PassPhase::kEarlySetup,
        [tlasRG](Rendering::RenderGraph::RGPassBuilder& p) {
            p.PreventCulling();
            if (tlasRG.IsValid())
                p.Write(tlasRG);
        },
        [backend, blasBuilds, blasConfirmToken, tlasSlot, instanceBuffer, instanceCount, recordTlas,
         tlasExecuted](Rendering::RenderGraph::RGContext& ctx) {
            if (!ctx.Cmd)
                return;
            backend->RecordPreBuildBarrier(*ctx.Cmd);
            for (const auto& b : *blasBuilds)
                backend->RecordBlasBuild(*ctx.Cmd, b.Handle, b.Geometry);
            if (recordTlas)
            {
                backend->RecordTlasBuild(*ctx.Cmd, tlasSlot, instanceBuffer, 0, instanceCount);
                if (tlasExecuted)
                    tlasExecuted->store(true, std::memory_order_release);
            }
            if (blasConfirmToken)
                blasConfirmToken->MarkExecuted();
        });
}

bool PathTracingService::CanDeclarePass() const
{
    return m_Device && m_Backend && m_SceneAS && m_GpuScene && m_TlasSlot.IsValid() && m_TlasContentValid &&
           m_Backend->IsTlasBuilt(m_TlasSlot) && m_Backend->GetTlasDeviceAddress(m_TlasSlot) != 0 &&
           m_LastInstanceCount > 0 && m_TracePipeline.IsValid() && m_TraceMeta != nullptr &&
           m_PointSampler.IsValid();
}

PathTracingService::ViewBuffers* PathTracingService::EnsureViewBuffers(uint32_t viewId, uint32_t width,
                                                                       uint32_t height, bool& outResized)
{
    outResized = false;
    ViewBuffers& vb = m_ViewBuffers[viewId];
    const size_t pixelBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u * sizeof(float);
    const size_t guideBytes = pixelBytes * 2u;

    auto ensureStorage = [this](Rendering::BufferHandle& buf, size_t& cap, size_t needed, const char* dbgName,
                                bool& changed) {
        if (buf.IsValid() && cap >= needed)
            return true;
        if (buf.IsValid())
            m_Device->DestroyBuffer(buf);
        Rendering::BufferDesc bd{};
        bd.size = std::max<size_t>(needed, 64u);
        bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        bd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        bd.debugName = dbgName;
        buf = m_Device->CreateBuffer(bd);
        cap = buf.IsValid() ? bd.size : 0u;
        changed = true;
        return buf.IsValid();
    };

    bool resized = (vb.Width != width || vb.Height != height);
    const char* accumNames[2] = {"PathTracing.Accum0", "PathTracing.Accum1"};
    const char* guideNames[2] = {"PathTracing.Guide0", "PathTracing.Guide1"};
    const char* momentsNames[2] = {"PathTracing.Moments0", "PathTracing.Moments1"};
    for (int slot = 0; slot < 2; ++slot)
    {
        if (!ensureStorage(vb.AccumBuf[slot], vb.AccumBytes[slot], pixelBytes, accumNames[slot], resized) ||
            !ensureStorage(vb.GuideBuf[slot], vb.GuideBytes[slot], guideBytes, guideNames[slot], resized) ||
            !ensureStorage(vb.MomentsBuf[slot], vb.MomentsBytes[slot], pixelBytes, momentsNames[slot], resized))
        {
            return nullptr;
        }
    }
    if (!ensureStorage(vb.DenoisePingBuf, vb.DenoisePingBytes, pixelBytes, "PathTracing.DenoisePing", resized) ||
        !ensureStorage(vb.DenoisePongBuf, vb.DenoisePongBytes, pixelBytes, "PathTracing.DenoisePong", resized))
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
    const ResolvedPathTracingSettings& settings)
{
    namespace RG = Rendering::RenderGraph;

    if (!CanDeclarePass() || !sourceHdr.IsValid() || !outputHdr.IsValid() || !exposure.IsValid())
        return sourceHdr;

    const auto& srcDesc = frame.Graph().ResourceDesc(sourceHdr.Id);
    const uint32_t width = srcDesc.Width;
    const uint32_t height = srcDesc.Height;
    if (width == 0 || height == 0)
        return sourceHdr;

    const Rendering::BufferHandle gpuInstanceBuffer = m_GpuScene->GetInstanceBuffer();
    const uint64_t gpuInstanceBytes =
        static_cast<uint64_t>(m_GpuScene->GetInstanceCapacity()) * sizeof(Rendering::GPUInstance);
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
    std::memset(packedLights, 0, static_cast<size_t>(uploadLightSlots) * sizeof(PathTraceLightGPU));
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
    }

    auto* ibl = services.GetFeature<ImageBasedLightingFeature>();
    const Rendering::TextureHandle iblCube = ibl ? ibl->GetIrradianceCube() : Rendering::TextureHandle{};
    const Rendering::SamplerHandle iblSampler = ibl ? ibl->GetCubeSampler() : Rendering::SamplerHandle{};
    const bool hasSkyCube = iblCube.IsValid() && iblSampler.IsValid();
    const Rendering::TextureHandle skyCube = hasSkyCube ? iblCube : services.Textures().GetDefaultBlackCubeTexture();
    const Rendering::SamplerHandle skySampler = hasSkyCube ? iblSampler : m_PointSampler;
    if (!skyCube.IsValid() || !skySampler.IsValid())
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

    uint64_t sceneHash = 14695981039346656037ull;
    sceneHash = FnvMix(sceneHash, &width, sizeof(width));
    sceneHash = FnvMix(sceneHash, &height, sizeof(height));
    sceneHash = FnvMix(sceneHash, &m_BuiltInstanceHash, sizeof(m_BuiltInstanceHash));
    sceneHash = FnvMix(sceneHash, packedLights, static_cast<size_t>(lightCount) * sizeof(PathTraceLightGPU));
    sceneHash = FnvMix(sceneHash, &maxBounces, sizeof(maxBounces));
    sceneHash = FnvMix(sceneHash, &skyIntensity, sizeof(skyIntensity));
    sceneHash = FnvMix(sceneHash, &radianceClamp, sizeof(radianceClamp));
    sceneHash = FnvMix(sceneHash, &resetGen, sizeof(resetGen));

    uint64_t cameraHash = 14695981039346656037ull;
    cameraHash = FnvMix(cameraHash, invViewM.Data(), sizeof(float) * 16u);
    cameraHash = FnvMix(cameraHash, cam.proj.Data(), sizeof(float) * 16u);

    const bool hardReset = !settings.Accumulate || buffersResized || !vb->HasPrevCamera ||
                           vb->AccumulatedSamples == 0u || sceneHash != vb->LastSceneHash ||
                           (!runDenoise && cameraHash != vb->LastCameraHash);
    const bool cameraMoved = !hardReset && (cameraHash != vb->LastCameraHash);
    if (hardReset)
        vb->AccumulatedSamples = 0u;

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
    ubo.Dims[0] = width;
    ubo.Dims[1] = height;
    ubo.Dims[2] = m_LastInstanceCount;
    ubo.Dims[3] = lightCount;
    ubo.TraceCfg[0] = maxBounces;
    ubo.TraceCfg[1] = spp;
    ubo.TraceCfg[2] = ++vb->FrameIndex;
    ubo.Flags[0] = hardReset ? 1u : 0u;
    ubo.Flags[1] = settings.Accumulate ? 1u : 0u;
    ubo.Flags[2] = runDenoise ? 1u : 0u;
    ubo.Flags[3] = cameraMoved ? 1u : 0u;
    *traceUb.Ptr = ubo;

    char prevAccumName[kViewNameCapacity], prevGuideName[kViewNameCapacity], prevMomName[kViewNameCapacity];
    char curAccumName[kViewNameCapacity], curGuideName[kViewNameCapacity], curMomName[kViewNameCapacity];
    char pingName[kViewNameCapacity], pongName[kViewNameCapacity];
    char passName[kViewNameCapacity], dummyName[kViewNameCapacity];
    FormatViewName(prevAccumName, prevSlot == 0u ? "PathTracing.Accum0.View" : "PathTracing.Accum1.View", viewId, "");
    FormatViewName(prevGuideName, prevSlot == 0u ? "PathTracing.Guide0.View" : "PathTracing.Guide1.View", viewId, "");
    FormatViewName(prevMomName, prevSlot == 0u ? "PathTracing.Mom0.View" : "PathTracing.Mom1.View", viewId, "");
    FormatViewName(curAccumName, curSlot == 0u ? "PathTracing.Accum0.View" : "PathTracing.Accum1.View", viewId, "");
    FormatViewName(curGuideName, curSlot == 0u ? "PathTracing.Guide0.View" : "PathTracing.Guide1.View", viewId, "");
    FormatViewName(curMomName, curSlot == 0u ? "PathTracing.Mom0.View" : "PathTracing.Mom1.View", viewId, "");
    FormatViewName(pingName, "PathTracing.DenoisePing.View", viewId, "");
    FormatViewName(pongName, "PathTracing.DenoisePong.View", viewId, "");

    const RG::RGBuffer prevAccumRG =
        frame.ImportExternalBuffer(prevAccumName, vb->AccumBuf[prevSlot], vb->AccumBytes[prevSlot]);
    const RG::RGBuffer prevGuideRG =
        frame.ImportExternalBuffer(prevGuideName, vb->GuideBuf[prevSlot], vb->GuideBytes[prevSlot]);
    const RG::RGBuffer prevMomRG =
        frame.ImportExternalBuffer(prevMomName, vb->MomentsBuf[prevSlot], vb->MomentsBytes[prevSlot]);
    const RG::RGBuffer accumRG =
        frame.ImportExternalBuffer(curAccumName, vb->AccumBuf[curSlot], vb->AccumBytes[curSlot]);
    const RG::RGBuffer guideRG =
        frame.ImportExternalBuffer(curGuideName, vb->GuideBuf[curSlot], vb->GuideBytes[curSlot]);
    const RG::RGBuffer momRG =
        frame.ImportExternalBuffer(curMomName, vb->MomentsBuf[curSlot], vb->MomentsBytes[curSlot]);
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
    const RG::RGTexture skyIrradianceRG =
        hasSkyCube ? frame.ImportExternalTexture("IBL_Irradiance", skyCube, Rendering::ResourceState::ShaderResource,
                                                 Rendering::TextureFormat::R16G16B16A16_FLOAT, 1,
                                                 ImageBasedLightingFeature::kNumCaptureFaces)
                   : RG::RGTexture{};

    const uint32_t gx = (width + 7u) / 8u;
    const uint32_t gy = (height + 7u) / 8u;
    const uint64_t lightBytes = static_cast<uint64_t>(uploadLightSlots) * sizeof(PathTraceLightGPU);

    FormatViewName(passName, "PathTracing.Trace.View", viewId, "");
    frame.AddComputePass(
        passName, Rendering::PassPhase::kPostProcess,
        [&](RG::RGPassBuilder& p) {
            p.UsePipeline(m_TracePipeline);
            p.Read(tlasRG);
            p.Read(sourceHdr, RG::RGTextureRead::Sampled);
            if (exposure.Graph.IsValid())
                p.Read(exposure.Graph, RG::RGBufferRead::Storage);
            if (skyIrradianceRG.IsValid())
                p.Read(skyIrradianceRG, RG::RGTextureRead::Sampled);
            p.Read(prevAccumRG, RG::RGBufferRead::Storage);
            p.Read(prevGuideRG, RG::RGBufferRead::Storage);
            p.Read(prevMomRG, RG::RGBufferRead::Storage);
            p.Write(accumRG, RG::RGBufferWrite::Storage);
            p.Write(guideRG, RG::RGBufferWrite::Storage);
            p.Write(momRG, RG::RGBufferWrite::Storage);
            p.Write(traceWriteTex, RG::RGTextureWrite::Storage);
        },
        [this, traceUb, lightAlloc, lightBytes, exposure, gpuInstanceBuffer, gpuInstanceBytes, meshGeomBuffer,
         meshGeomBytes, matParams, skyCube, skySampler, sourceHdr, traceWriteTex,
         prevAccumBuf = vb->AccumBuf[prevSlot], prevAccumBytes = vb->AccumBytes[prevSlot],
         prevGuideBuf = vb->GuideBuf[prevSlot], prevGuideBytes = vb->GuideBytes[prevSlot],
         prevMomBuf = vb->MomentsBuf[prevSlot], prevMomBytes = vb->MomentsBytes[prevSlot],
         accumBuf = vb->AccumBuf[curSlot], accumBytes = vb->AccumBytes[curSlot],
         guideBuf = vb->GuideBuf[curSlot], guideBytes = vb->GuideBytes[curSlot],
         momBuf = vb->MomentsBuf[curSlot], momBytes = vb->MomentsBytes[curSlot], gx, gy,
         tlasSlot = m_TlasSlot](RG::RGContext& ctx) {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl || !m_TraceMeta)
                return;
            const auto srcTex = ctx.GetTexture(sourceHdr);
            const auto outTex = ctx.GetTexture(traceWriteTex);
            if (!srcTex.IsValid() || !outTex.IsValid())
                return;

            Rendering::DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_TraceSet0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "PathTracing.Trace.Set0";
            auto ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_TraceMeta, "uOutputHdr", outTex);
            Rendering::NamedDescriptorWriter wd(dev, ds, *m_TraceMeta, 0);
            bool ok = true;
            ok &= wd.TryAddAccelerationStructure("uTlas", tlasSlot);
            ok &= wd.TryAddUniformBuffer("PathTraceParams", traceUb.Buffer, traceUb.Offset, sizeof(TraceParamsUBO));
            ok &= wd.TryAddStorageBuffer("PTInstanceBuffer", gpuInstanceBuffer, 0, gpuInstanceBytes);
            ok &= wd.TryAddStorageBuffer("PTMaterialBuffer", matParams.Buffer, matParams.Offset, matParams.Size);
            ok &= wd.TryAddStorageBuffer("PTMeshGeometryBuffer", meshGeomBuffer, 0, meshGeomBytes);
            ok &= wd.TryAddStorageBuffer("PTLightBuffer", lightAlloc.Buffer, lightAlloc.Offset, lightBytes);
            ok &= wd.TryAddStorageBuffer("PTAccumBuffer", accumBuf, 0, accumBytes);
            ok &= wd.TryAddStorageBuffer("PTGuideBuffer", guideBuf, 0, guideBytes);
            ok &= wd.TryAddStorageBuffer("PTPrevAccumBuffer", prevAccumBuf, 0, prevAccumBytes);
            ok &= wd.TryAddStorageBuffer("PTPrevGuideBuffer", prevGuideBuf, 0, prevGuideBytes);
            ok &= wd.TryAddStorageBuffer("PTPrevMomentsBuffer", prevMomBuf, 0, prevMomBytes);
            ok &= wd.TryAddStorageBuffer("PTMomentsBuffer", momBuf, 0, momBytes);
            ok &= wd.TryAddCombinedImageSampler("uSourceHdr", srcTex, m_PointSampler);
            ok &= wd.TryAddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            ok &= wd.TryAddCombinedImageSampler("uSkyIrradiance", skyCube, skySampler);
            if (!ok)
            {
                if (!m_WarnedBindingMismatch)
                {
                    m_WarnedBindingMismatch = true;
                    Logger::Log::Error("PathTracingService: descriptor name mismatch vs path_trace reflection");
                }
                return;
            }
            wd.Flush();

            const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_TracePipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0, ds, pipe);
            cl->Dispatch(gx, gy, 1u);
        });

    if (runDenoise)
    {
        const uint32_t passCount = static_cast<uint32_t>(
            std::clamp(settings.DenoiseIterations, Components::PathTracingEffect::kDenoiseIterationsMin,
                       static_cast<int32>(kMaxDenoisePasses)));
        const float denoiseStrength =
            std::clamp(settings.DenoiseStrength, 0.0f, Components::PathTracingEffect::kDenoiseStrengthMax);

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
            const RG::RGTexture passOutTexRG = isFinal ? outputHdr : dummyOutRG;

            auto dpUb = frame.AllocUpload<DenoiseParamsUBO>();
            if (!dpUb.Valid())
                return outputHdr;
            DenoiseParamsUBO dp{};
            dp.Dims[0] = width;
            dp.Dims[1] = height;
            dp.Dims[2] = 1u << passIdx;
            dp.Flags[0] = isFirst ? 1u : 0u;
            dp.Flags[1] = isFinal ? 1u : 0u;
            dp.Flags[2] = passIdx;
            dp.Flags[3] = cameraMoved ? 1u : 0u;
            dp.Params[0] = denoiseStrength;
            *dpUb.Ptr = dp;

            char dnPassName[kViewNameCapacity];
            std::snprintf(dnPassName, kViewNameCapacity, "PathTracing.Denoise%u.View%u", passIdx, viewId);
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
                    p.Write(passOutTexRG, RG::RGTextureWrite::Storage);
                },
                [this, dpUb, inBuf, inBytes, guideBuf = vb->GuideBuf[curSlot], guideBytes = vb->GuideBytes[curSlot],
                 momBuf = vb->MomentsBuf[curSlot], momBytes = vb->MomentsBytes[curSlot], outBuf, outBytes,
                 sourceHdr, exposure, passOutTexRG, gx, gy](RG::RGContext& ctx) {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl || !m_DenoiseMeta)
                        return;
                    const auto srcTex = ctx.GetTexture(sourceHdr);
                    const auto outTex = ctx.GetTexture(passOutTexRG);
                    if (!srcTex.IsValid() || !outTex.IsValid())
                        return;

                    Rendering::DescriptorSetDesc dsDesc{};
                    dsDesc.layout = m_DenoiseSet0Layout;
                    dsDesc.transient = true;
                    dsDesc.debugName = "PathTracing.Denoise.Set0";
                    auto ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid())
                        return;

                    Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_DenoiseMeta, "uOutputHdr", outTex);
                    Rendering::NamedDescriptorWriter wd(dev, ds, *m_DenoiseMeta, 0);
                    bool ok = true;
                    ok &= wd.TryAddUniformBuffer("PtDenoiseParams", dpUb.Buffer, dpUb.Offset, sizeof(DenoiseParamsUBO));
                    ok &= wd.TryAddStorageBuffer("PtDenoiseIn", inBuf, 0, inBytes);
                    ok &= wd.TryAddStorageBuffer("PtGuide", guideBuf, 0, guideBytes);
                    ok &= wd.TryAddStorageBuffer("PtMoments", momBuf, 0, momBytes);
                    ok &= wd.TryAddStorageBuffer("PtDenoiseOut", outBuf, 0, outBytes);
                    ok &= wd.TryAddCombinedImageSampler("uSourceHdr", srcTex, m_PointSampler);
                    ok &= wd.TryAddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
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
                    cl->Dispatch(gx, gy, 1u);
                });
        }
    }

    vb->HistoryIndex = curSlot;
    vb->PrevViewProj = curViewProjM;
    vb->PrevCameraPos = eye;
    vb->HasPrevCamera = true;
    vb->LastSceneHash = sceneHash;
    vb->LastCameraHash = cameraHash;
    if (!settings.Accumulate)
        vb->AccumulatedSamples = spp;
    else if (cameraMoved)
        vb->AccumulatedSamples = 1u;
    else
        vb->AccumulatedSamples += spp;
    return outputHdr;
}

} // namespace GameEngine::Engine::Renderer
