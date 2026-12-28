#include "Engine/Rendering/SurfaceBlendFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{

struct SurfaceBlendParamsGPU
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Vector4 RenderOriginWorldAndPreExposure;
    Mathematics::Vector4 PresetRadii;
    Mathematics::Vector4 PresetSoftness;
    Mathematics::Vector4 BlendParams;
    Mathematics::Vector4 QualityParams;
    uint32_t ExtentAndFlags[4]{};
};
static_assert(sizeof(SurfaceBlendParamsGPU) == 160,
              "SurfaceBlendParamsGPU must match surface_blend_resolve.comp std140 UBO");

struct SurfaceBlendPassUboGPU
{
    uint32_t InstanceCount = 0u;
    uint32_t FallbackPacked = 0u;
    uint32_t DefaultPreset = 0u;
    uint32_t DefaultGroupMask = 0u;
};
static_assert(sizeof(SurfaceBlendPassUboGPU) == 16,
              "SurfaceBlendPassUboGPU must match adapter_vertex.glsl std140 UBO");

SurfaceBlendSettings SettingsFromPostProcess(const PostProcessSettings& pp)
{
    SurfaceBlendSettings s{};
    s.Enabled = pp.SurfaceBlendVolumeActive != 0;
    s.BlendStrength = Math::Clamp01(pp.SurfaceBlendStrength);
    s.BlendAllMeshesByDefault = pp.SurfaceBlendAllMeshes != 0;
    s.AutoBlendPlacedAssetsOnTerrain = pp.SurfaceBlendAutoOnTerrain != 0;
    s.AutoBlendTerrain = pp.SurfaceBlendAutoTerrain != 0;
    s.AutoBlendTreesAndFoliage = pp.SurfaceBlendAutoTreesFoliage != 0;
    s.AutoBlendRocksAndStaticProps = pp.SurfaceBlendAutoRocksProps != 0;
    s.ExcludeCharactersAndDynamicActors = pp.SurfaceBlendExcludeDynamic != 0;
    s.DefaultPreset = static_cast<Components::SurfaceBlendPreset>(std::clamp(pp.SurfaceBlendDefaultPreset, 0, 4));
    s.AutoTerrainPreset =
        static_cast<Components::SurfaceBlendPreset>(std::clamp(pp.SurfaceBlendAutoTerrainPreset, 0, 4));
    s.AutoLargeAssetPreset =
        static_cast<Components::SurfaceBlendPreset>(std::clamp(pp.SurfaceBlendAutoLargeAssetPreset, 0, 4));
    s.AutoSmallPropPreset =
        static_cast<Components::SurfaceBlendPreset>(std::clamp(pp.SurfaceBlendAutoSmallPropPreset, 0, 4));
    s.AutoLargeAssetThresholdMeters = std::clamp(pp.SurfaceBlendAutoLargeThreshold, 0.05f, 10.0f);
    s.PresetRadiusMeters = {0.0f,
                            std::clamp(pp.SurfaceBlendSmallRadius, 0.01f, 4.0f),
                            std::clamp(pp.SurfaceBlendMediumRadius, 0.01f, 4.0f),
                            std::clamp(pp.SurfaceBlendLargeRadius, 0.01f, 4.0f),
                            std::clamp(pp.SurfaceBlendExtraLargeRadius, 0.01f, 4.0f)};
    s.PresetSoftness = {0.0f,
                        Math::Clamp01(pp.SurfaceBlendSmallSoftness),
                        Math::Clamp01(pp.SurfaceBlendMediumSoftness),
                        Math::Clamp01(pp.SurfaceBlendLargeSoftness),
                        Math::Clamp01(pp.SurfaceBlendExtraLargeSoftness)};
    s.NoiseAmplitude = Math::Clamp01(pp.SurfaceBlendNoiseAmplitude);
    s.NoiseScale = std::clamp(pp.SurfaceBlendNoiseScale, 0.1f, 50.0f);
    s.UseWorldSpaceNoise = pp.SurfaceBlendWorldSpaceNoise != 0;
    s.DitheredBlend = pp.SurfaceBlendDithered != 0;
    s.Quality = static_cast<Components::SurfaceBlendQuality>(std::clamp(pp.SurfaceBlendQuality, 0, 3));
    s.DebugMode = static_cast<Components::SurfaceBlendDebugMode>(std::clamp(pp.SurfaceBlendDebugMode, 0, 3));
    s.SplitPosition = Math::Clamp01(pp.SurfaceBlendSplitPosition);
    return s;
}

} // namespace

SurfaceBlendFeature::SurfaceBlendFeature() = default;
SurfaceBlendFeature::~SurfaceBlendFeature()
{
    ResetCachedResources();
}

void SurfaceBlendFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void SurfaceBlendFeature::ResetCachedResources()
{
    for (uint32_t i = 0u; i < kInstanceIdRingSize; ++i)
    {
        if (m_Device && m_InstanceIdBuffers[i].IsValid())
            m_Device->DestroyBuffer(m_InstanceIdBuffers[i]);
        m_InstanceIdBuffers[i] = {};
        m_InstanceIdBufferCapacities[i] = 0u;
    }
    m_UploadedInstanceCount = 0u;

    m_LoadAttempted = false;
    m_ShadersReady = false;
    m_ResolveMeta.reset();
    m_ResolveSet0Layout = {};
    m_ResolvePipeline = {};
    m_MsaaIdMeta.reset();
    m_MsaaIdSet0Layout = {};
    m_MsaaIdPipeline = {};
    m_ClodStampMeta.reset();
    m_ClodStampSet0Layout = {};
    m_ClodStampPipeline = {};
    m_PointSampler = {};
}

bool SurfaceBlendFeature::EnsureResources(IDevice& device)
{
    if (m_Device != &device)
    {
        ResetCachedResources();
        m_Device = &device;
    }
    if (m_ShadersReady)
        return true;
    if (m_LoadAttempted)
        return false;
    m_LoadAttempted = true;

    auto loadCompute = [&](const char* pkgPath, const char* debugName, std::unique_ptr<ShaderMeta>& outMeta,
                           DescriptorSetLayoutDesc& outLayout, ComputePipelineId& outPipe) -> bool {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("SurfaceBlendFeature: failed to load {}: {}", pkgPath, error);
            return false;
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
        {
            Logger::Log::Warning("SurfaceBlendFeature: {} missing compute stage", pkgPath);
            return false;
        }
        outMeta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
        ComputePipelineDesc desc{};
        desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
        desc.DebugName = debugName;
        auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout) {
            if (setIndex != 0u)
                return;
            for (auto& binding : layout.bindings)
            {
                if ((binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture) &&
                    !binding.imageIsUnsignedInteger && !binding.imageIsDepth && !binding.imageMultisample)
                {
                    binding.imageFilterableFloat = true;
                }
            }
            outLayout = layout;
        };
        std::string applyErr;
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(
                device, *outMeta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &applyErr))
        {
            Logger::Log::Warning("SurfaceBlendFeature: layout failed for {}: {}", pkgPath, applyErr);
            return false;
        }
        outPipe = device.InternComputePipeline(std::move(desc));
        return outPipe.IsValid();
    };

    const bool resolveOk = loadCompute("Shaders/surface_blend_resolve.shaderpkg", "SurfaceBlend.Resolve",
                                       m_ResolveMeta, m_ResolveSet0Layout, m_ResolvePipeline);
    (void)loadCompute("Shaders/surface_blend_id_resolve.shaderpkg", "SurfaceBlend.IdResolveMS",
                      m_MsaaIdMeta, m_MsaaIdSet0Layout, m_MsaaIdPipeline);
    (void)loadCompute("Shaders/surface_blend_clod_stamp.shaderpkg", "SurfaceBlend.ClodStamp",
                      m_ClodStampMeta, m_ClodStampSet0Layout, m_ClodStampPipeline);
    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("SurfaceBlend.PointClamp"));

    m_ShadersReady = resolveOk && m_PointSampler.IsValid();
    return m_ShadersReady;
}

PipelineBuildState SurfaceBlendFeature::RequestPipelinesAhead(IDevice& device, uint32_t samples, bool stampClusterLod)
{
    if (!EnsureResources(device))
        return PipelineBuildState::Failed;
    const auto resolve = device.RequestComputePipeline(m_ResolvePipeline);
    if (samples <= 1u && !stampClusterLod)
        return resolve;
    // The cluster stamp only accepts a single-sample ID texture.
    const auto ids = device.RequestComputePipeline(samples > 1u ? m_MsaaIdPipeline : m_ClodStampPipeline);
    if (resolve == PipelineBuildState::Failed || ids == PipelineBuildState::Failed)
        return PipelineBuildState::Failed;
    return resolve == PipelineBuildState::Pending ? resolve : ids;
}

void SurfaceBlendFeature::SetProjectSettings(const SurfaceBlendSettings& settings)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_ProjectSettings = settings;
}

SurfaceBlendSettings SurfaceBlendFeature::GetProjectSettings() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_ProjectSettings;
}

void SurfaceBlendFeature::SetEditorOverrideSettings(const SurfaceBlendSettings& settings)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_HasEditorOverride = true;
    m_EditorOverride = settings;
}

void SurfaceBlendFeature::ClearEditorOverrideSettings()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_HasEditorOverride = false;
}

bool SurfaceBlendFeature::HasEditorOverrideSettings() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_HasEditorOverride;
}

SurfaceBlendSettings SurfaceBlendFeature::ResolveEffectiveSettings(const PostProcessSettings& postProcess) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_HasEditorOverride)
        return m_EditorOverride;
    if (postProcess.SurfaceBlendVolumeActive != 0)
        return SettingsFromPostProcess(postProcess);
    return m_ProjectSettings;
}

void SurfaceBlendFeature::SyncWorldState(uint64_t worldId, SurfaceBlendWorldState state)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_WorldStates.InsertOrAssign(worldId, std::move(state));
}

void SurfaceBlendFeature::ClearWorldState(uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_WorldStates.Erase(worldId);
}

bool SurfaceBlendFeature::ShouldRunForView(uint64_t worldId, const PostProcessSettings& postProcess) const
{
    const SurfaceBlendSettings settings = ResolveEffectiveSettings(postProcess);
    if (!settings.IsEffectivelyActive())
        return false;
    if (settings.DebugMode != Components::SurfaceBlendDebugMode::Off || settings.BlendAllMeshesByDefault)
        return true;

    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto* state = m_WorldStates.Find(worldId);
    if (!state)
        return false;
    if (state->HasExplicitSurfaceBlend || state->HasActiveBlendEntities)
        return true;
    return settings.AutoBlendPlacedAssetsOnTerrain && state->HasTerrain;
}

uint32_t SurfaceBlendFeature::ResolveTerrainPackedId(uint64_t worldId, uint64_t entityBits) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto* state = m_WorldStates.Find(worldId);
    if (!state)
        return 0u;
    if (entityBits != 0u)
    {
        if (const auto* found = state->TerrainPackedIds.Find(entityBits))
            return *found;
    }
    return state->PrimaryTerrainPackedId;
}

SurfaceBlendFeature::WorldDiagnostics SurfaceBlendFeature::GetWorldDiagnostics(uint64_t worldId) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    WorldDiagnostics diag{};
    if (const auto* state = m_WorldStates.Find(worldId))
    {
        diag.HasTerrain = state->HasTerrain;
        diag.ActiveEntityCount = state->ActiveEntityCount;
        diag.TerrainEntityCount = state->TerrainEntityCount;
    }
    return diag;
}

BufferHandle SurfaceBlendFeature::EnsureIdUploadBuffer(IDevice& device, uint64_t frameIndex,
                                                       std::span<const uint32_t> ids)
{
    const uint32_t slot = static_cast<uint32_t>(frameIndex % kInstanceIdRingSize);
    const uint32_t count = static_cast<uint32_t>(std::max<size_t>(1u, ids.size()));
    const uint64_t bytesNeeded = static_cast<uint64_t>(count) * sizeof(uint32_t);
    BufferHandle& slotBuf = m_InstanceIdBuffers[slot];
    uint64_t& slotCap = m_InstanceIdBufferCapacities[slot];
    if (!slotBuf.IsValid() || slotCap < bytesNeeded)
    {
        if (slotBuf.IsValid())
            device.DestroyBuffer(slotBuf);
        const uint64_t allocBytes = std::max<uint64_t>(bytesNeeded, 4096u);
        BufferDesc desc{};
        desc.size = allocBytes;
        desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        desc.memoryUsage = BufferMemoryUsage::Upload;
        desc.persistent = true;
        desc.debugName = "SurfaceBlend.InstanceIdBuffer";
        slotBuf = device.CreateBuffer(desc);
        slotCap = slotBuf.IsValid() ? allocBytes : 0u;
    }
    if (!slotBuf.IsValid())
        return {};

    void* mapped = device.MapBuffer(slotBuf);
    if (mapped)
    {
        if (ids.empty())
        {
            const uint32_t zero = 0u;
            std::memcpy(mapped, &zero, sizeof(uint32_t));
            m_UploadedInstanceCount = 0u;
        }
        else
        {
            std::memcpy(mapped, ids.data(), ids.size_bytes());
            m_UploadedInstanceCount = static_cast<uint32_t>(ids.size());
        }
        device.UnmapBuffer(slotBuf);
    }
    return slotBuf;
}

bool SurfaceBlendFeature::AcquireWorldPassBinding(RenderGraph::RGFrame& frame, IDevice& device, uint64_t worldId,
                                                  const PostProcessSettings& postProcess,
                                                  SurfaceBlendWorldPassBinding& outBinding)
{
    if (m_Device != &device)
    {
        ResetCachedResources();
        m_Device = &device;
    }
    const SurfaceBlendSettings settings = ResolveEffectiveSettings(postProcess);
    std::vector<uint32_t> idsCopy;
    uint32_t defaultPreset = 0u;
    uint32_t defaultGroupMask = 0u;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (const auto* state = m_WorldStates.Find(worldId))
        {
            idsCopy = state->InstancePackedIds;
            defaultPreset = state->ForestDefaultPreset;
            defaultGroupMask = state->ForestDefaultGroupMask;
        }
    }
    if (defaultPreset == 0u && settings.BlendAllMeshesByDefault)
    {
        defaultPreset = static_cast<uint32_t>(settings.DefaultPreset);
        defaultGroupMask = settings.DefaultGroupMask;
    }

    const BufferHandle idBuf = EnsureIdUploadBuffer(device, frame.FrameIndex(), idsCopy);
    if (!idBuf.IsValid())
        return false;

    const auto uboUpload = frame.AllocUpload<SurfaceBlendPassUboGPU>();
    if (!uboUpload.Valid())
        return false;
    *uboUpload.Ptr = SurfaceBlendPassUboGPU{
        .InstanceCount = m_UploadedInstanceCount,
        .FallbackPacked = 0u,
        .DefaultPreset = defaultPreset,
        .DefaultGroupMask = defaultGroupMask,
    };

    outBinding.IdBuffer = idBuf;
    outBinding.IdBufferSize = std::max<uint64_t>(4u, static_cast<uint64_t>(m_UploadedInstanceCount) * sizeof(uint32_t));
    outBinding.PassUbo = uboUpload.Buffer;
    outBinding.PassUboOffset = uboUpload.Offset;
    outBinding.PassUboSize = sizeof(SurfaceBlendPassUboGPU);
    outBinding.InstanceCount = m_UploadedInstanceCount;
    outBinding.DefaultPreset = defaultPreset;
    outBinding.DefaultGroupMask = defaultGroupMask;
    return true;
}

RenderGraph::RGTexture SurfaceBlendFeature::DeclareResolvePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    RenderGraph::RGTexture sceneColor,
    RenderGraph::RGTexture depthResolved,
    RenderGraph::RGTexture surfaceBlendId,
    uint32_t width,
    uint32_t height,
    const Mathematics::Matrix4x4& invViewProj,
    const Mathematics::Vector3& renderOriginWorld,
    float preExposure,
    float jitterPhase,
    const SurfaceBlendSettings& settings,
    RenderGraph::RGTexture explicitOutput)
{
    if (!settings.IsEffectivelyActive() || width == 0u || height == 0u || !sceneColor.IsValid() ||
        !depthResolved.IsValid() || !surfaceBlendId.IsValid())
    {
        return sceneColor;
    }
    if (!EnsureResources(device))
        return sceneColor;

    // Resolve multisampled R32_UINT View.SurfaceBlendId to single-sample when MSAA is active.
    RenderGraph::RGTexture idTex = surfaceBlendId;
    const auto& idDesc = frame.Graph().ResourceDesc(surfaceBlendId.Id);
    if (idDesc.SampleCount > 1u)
    {
        if (!m_MsaaIdPipeline.IsValid() || !m_MsaaIdMeta)
            return sceneColor;
        TextureDesc resolvedIdDesc{};
        resolvedIdDesc.width = width;
        resolvedIdDesc.height = height;
        resolvedIdDesc.mipLevels = 1u;
        resolvedIdDesc.arrayLayers = 1u;
        resolvedIdDesc.sampleCount = 1u;
        resolvedIdDesc.format = static_cast<uint32_t>(TextureFormat::R32_UINT);
        resolvedIdDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        resolvedIdDesc.debugName = "SurfaceBlend.IdResolved";
        const RenderGraph::RGTexture resolvedId = frame.CreateTexture("SurfaceBlend.IdResolved", resolvedIdDesc);
        const uint32_t groupsX = (width + 7u) / 8u;
        const uint32_t groupsY = (height + 7u) / 8u;

        frame.AddComputePass(
            "SurfaceBlend.ResolveIdMS", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder) {
                builder.UsePipeline(m_MsaaIdPipeline);
                builder.Read(surfaceBlendId, RenderGraph::RGTextureRead::Sampled);
                builder.Write(resolvedId, RenderGraph::RGTextureWrite::Storage);
            },
            [this, surfaceBlendId, resolvedId, width, height, groupsX, groupsY](RenderGraph::RGContext& ctx) {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl || !m_MsaaIdMeta || !m_MsaaIdPipeline.IsValid())
                    return;
                const TextureHandle srcTex = ctx.GetTexture(surfaceBlendId);
                const TextureHandle dstTex = ctx.GetTexture(resolvedId);
                if (!srcTex.IsValid() || !dstTex.IsValid())
                    return;
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = m_MsaaIdSet0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "SurfaceBlend.IdResolveMS.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;
                NamedDescriptorWriter writer(dev, ds, *m_MsaaIdMeta, 0u);
                writer.AddCombinedImageSampler("uSurfaceBlendIdMS", srcTex, m_PointSampler);
                writer.Flush();
                Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_MsaaIdMeta, "oSurfaceBlendId", dstTex);
                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_MsaaIdPipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                if (!m_MsaaIdMeta->PushConstants.empty())
                {
                    NamedPushConstantWriter pc(*m_MsaaIdMeta, m_MsaaIdMeta->PushConstants[0].Name);
                    if (pc.IsValid())
                    {
                        pc.Add("width", width);
                        pc.Add("height", height);
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(groupsX, groupsY, 1u);
            });
        idTex = resolvedId;
    }

    TextureDesc outDesc{};
    outDesc.width = width;
    outDesc.height = height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::UnorderedAccess |
                                          TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    outDesc.debugName = "SurfaceBlend.Output";
    const RenderGraph::RGTexture output =
        explicitOutput.IsValid() ? explicitOutput : frame.CreateTexture("SurfaceBlend.Output", outDesc);
    if (!output.IsValid())
        return sceneColor;

    const SurfaceBlendQualityProfile profile = ResolveSurfaceBlendQualityProfile(settings.Quality);
    const uint32_t debugBits = static_cast<uint32_t>(settings.DebugMode) & 3u;
    const uint32_t worldNoiseBit = settings.UseWorldSpaceNoise ? 4u : 0u;
    const uint32_t ditherBit = settings.DitheredBlend ? 8u : 0u;
    const uint32_t antiHaloBit = profile.MidpointAntiHalo ? 16u : 0u;
    const uint32_t octavesBits = (std::clamp(profile.NoiseOctaves, 1u, 3u) & 3u) << 5u;

    const auto paramsUpload = frame.AllocUpload<SurfaceBlendParamsGPU>();
    if (!paramsUpload.Valid())
        return sceneColor;
    *paramsUpload.Ptr = SurfaceBlendParamsGPU{
        .InvViewProj = invViewProj,
        .RenderOriginWorldAndPreExposure = Mathematics::Vector4(renderOriginWorld.x, renderOriginWorld.y,
                                                                renderOriginWorld.z, std::max(preExposure, 1e-4f)),
        .PresetRadii = Mathematics::Vector4(settings.PresetRadiusMeters[1], settings.PresetRadiusMeters[2],
                                            settings.PresetRadiusMeters[3], settings.PresetRadiusMeters[4]),
        .PresetSoftness = Mathematics::Vector4(settings.PresetSoftness[1], settings.PresetSoftness[2],
                                               settings.PresetSoftness[3], settings.PresetSoftness[4]),
        .BlendParams = Mathematics::Vector4(Math::Clamp01(settings.BlendStrength),
                                            Math::Clamp01(settings.NoiseAmplitude),
                                            std::clamp(settings.NoiseScale, 0.1f, 50.0f),
                                            Math::Clamp01(settings.SplitPosition)),
        .QualityParams = Mathematics::Vector4(profile.MaxScreenRadiusPx, profile.BilateralNormalWeight, jitterPhase, 0.0f),
        .ExtentAndFlags = {width, height, profile.SampleCount,
                           debugBits | worldNoiseBit | ditherBit | antiHaloBit | octavesBits},
    };

    const BufferHandle paramsBuf = paramsUpload.Buffer;
    const uint64_t paramsOffset = paramsUpload.Offset;
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    frame.AddComputePass(
        "SurfaceBlend.Resolve", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder) {
            builder.UsePipeline(m_ResolvePipeline);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(depthResolved, RenderGraph::RGTextureRead::Sampled);
            builder.Read(idTex, RenderGraph::RGTextureRead::Sampled);
            builder.Write(output, RenderGraph::RGTextureWrite::Storage);
        },
        [this, sceneColor, depthResolved, idTex, output, paramsBuf, paramsOffset, groupsX,
         groupsY](RenderGraph::RGContext& ctx) {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl || !m_ResolveMeta || !m_ResolvePipeline.IsValid())
                return;

            const TextureHandle colorTex = ctx.GetTexture(sceneColor);
            const TextureHandle depthTex = ctx.GetTexture(depthResolved);
            const TextureHandle idHandle = ctx.GetTexture(idTex);
            const TextureHandle outTex = ctx.GetTexture(output);
            if (!colorTex.IsValid() || !depthTex.IsValid() || !idHandle.IsValid() || !outTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_ResolveSet0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "SurfaceBlend.Resolve.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter writer(dev, ds, *m_ResolveMeta, 0u);
            writer.AddCombinedImageSampler("uSceneColor", colorTex, m_PointSampler);
            writer.AddCombinedImageSampler("uDepth", depthTex, m_PointSampler);
            writer.AddCombinedImageSampler("uSurfaceBlendId", idHandle, m_PointSampler);
            writer.AddUniformBuffer("SurfaceBlendParamsUBO", paramsBuf, paramsOffset, sizeof(SurfaceBlendParamsGPU));
            writer.Flush();

            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_ResolveMeta, "oOutColor", outTex);

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_ResolvePipeline);
            if (!pipe.IsValid())
                return;

            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    return output;
}

RenderGraph::RGTexture SurfaceBlendFeature::DeclareClusterLodIdStampPass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    uint64_t worldId,
    const PostProcessSettings& postProcess,
    RenderGraph::RGTexture sceneBlendId,
    RenderGraph::RGTexture sceneDepth,
    RenderGraph::RGTexture clodDepth,
    RenderGraph::RGBuffer clodVisBuffer,
    uint32_t width,
    uint32_t height)
{
    if (width == 0u || height == 0u || !sceneBlendId.IsValid() || !sceneDepth.IsValid() ||
        !clodDepth.IsValid() || !clodVisBuffer.IsValid())
    {
        return sceneBlendId;
    }
    if (!EnsureResources(device) || !m_ClodStampPipeline.IsValid() || !m_ClodStampMeta)
        return sceneBlendId;
    if (frame.Graph().ResourceDesc(sceneBlendId.Id).SampleCount > 1u)
        return sceneBlendId;

    SurfaceBlendWorldPassBinding binding{};
    if (!AcquireWorldPassBinding(frame, device, worldId, postProcess, binding))
        return sceneBlendId;

    TextureDesc outDesc{};
    outDesc.width = width;
    outDesc.height = height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R32_UINT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    outDesc.debugName = "SurfaceBlend.IdWithClod";
    const RenderGraph::RGTexture outId = frame.CreateTexture("SurfaceBlend.IdWithClod", outDesc);
    if (!outId.IsValid())
        return sceneBlendId;

    const uint32_t defaultPresetAndMask = (binding.DefaultPreset & 0x7u) | ((binding.DefaultGroupMask & 0xFFu) << 8u);
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    frame.AddComputePass(
        "SurfaceBlend.ClodStamp", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder) {
            builder.UsePipeline(m_ClodStampPipeline);
            builder.Read(sceneDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(clodDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(sceneBlendId, RenderGraph::RGTextureRead::Sampled);
            builder.Read(clodVisBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Write(outId, RenderGraph::RGTextureWrite::Storage);
        },
        [this, sceneDepth, clodDepth, sceneBlendId, clodVisBuffer, outId, binding, width, height,
         defaultPresetAndMask, groupsX, groupsY](RenderGraph::RGContext& ctx) {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl || !m_ClodStampMeta || !m_ClodStampPipeline.IsValid())
                return;

            const TextureHandle sceneD = ctx.GetTexture(sceneDepth);
            const TextureHandle clodD = ctx.GetTexture(clodDepth);
            const TextureHandle sceneId = ctx.GetTexture(sceneBlendId);
            const BufferHandle visBuf = ctx.GetBuffer(clodVisBuffer);
            const TextureHandle dstId = ctx.GetTexture(outId);
            if (!sceneD.IsValid() || !clodD.IsValid() || !sceneId.IsValid() || !visBuf.IsValid() || !dstId.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_ClodStampSet0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "SurfaceBlend.ClodStamp.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            const uint64_t visBytes = static_cast<uint64_t>(width) * height * 2u * sizeof(uint32_t);
            NamedDescriptorWriter wd(dev, ds, *m_ClodStampMeta, 0u);
            wd.AddCombinedImageSampler("uSceneDepth", sceneD, m_PointSampler);
            wd.AddCombinedImageSampler("uClodDepth", clodD, m_PointSampler);
            wd.AddCombinedImageSampler("uSceneBlendId", sceneId, m_PointSampler);
            wd.AddStorageBuffer("ClodVisBuffer", visBuf, 0u, visBytes);
            wd.AddStorageBuffer("SurfaceBlendIdBuffer", binding.IdBuffer, 0u, binding.IdBufferSize);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_ClodStampMeta, "oCompositeBlendId", dstId);

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_ClodStampPipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (!m_ClodStampMeta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*m_ClodStampMeta, m_ClodStampMeta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("width", width);
                    pc.Add("height", height);
                    pc.Add("instanceCount", binding.InstanceCount);
                    pc.Add("defaultPresetAndMask", defaultPresetAndMask);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });
    return outId;
}

} // namespace GameEngine::Engine::Renderer
