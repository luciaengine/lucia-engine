#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <string_view>
#include <utility>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

constexpr uint64_t kNodeLocalCloudKey = 0xFFFFFFFFFFFFFFFEull;
constexpr uint64_t kBufferRetireDelayFrames = 8u;
constexpr uint64_t kCloudEvictIdleFrames = 180u;
constexpr size_t kDummyStorageBytes = 256u;

struct GaussianRawGPU
{
    Mathematics::Vector4 PosOpacity;
    Mathematics::Vector4 ScalePad;
    Mathematics::Vector4 RotQuat;
    Mathematics::Vector4 ShDcPad;
};
static_assert(sizeof(GaussianRawGPU) == 64u, "Must match GaussianRaw in splat_common.glsl");

struct ProjectedSplatGPU
{
    Mathematics::Vector2 CenterPx;
    Mathematics::Vector2 ConicAB;
    Mathematics::Vector4 ColorOpacity;
    float ConicC = 0.0f;
    float RadiusPx = 0.0f;
    float ReverseZDepth = 0.0f;
    float Pad = 0.0f;
};
static_assert(sizeof(ProjectedSplatGPU) == 48u, "Must match ProjectedSplatGPU in splat_common.glsl");

struct SplatIndirectArgsGPU
{
    uint32_t VertexCount = 4u;
    uint32_t InstanceCount = 0u;
    uint32_t FirstVertex = 0u;
    uint32_t FirstInstance = 0u;

    uint32_t SortGroupsX = 0u;
    uint32_t SortGroupsY = 1u;
    uint32_t SortGroupsZ = 1u;
    uint32_t VisibleCount = 0u;

    uint32_t ScanGroupsX = 0u;
    uint32_t ScanGroupsY = 1u;
    uint32_t ScanGroupsZ = 1u;
    uint32_t TotalHistEntries = 0u;
};
static_assert(sizeof(SplatIndirectArgsGPU) == 48u, "Must match SplatIndirectArgs in splat_common.glsl");

struct SplatRegionGPU
{
    Mathematics::Matrix4x4 WorldMatrix{glm::mat4(1.0f)};
    Mathematics::Vector4 OpacityPad{1.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(SplatRegionGPU) == 80u, "Must match SplatRegionGPU in splat_project.comp");

struct SplatProjectParamsUBO
{
    Mathematics::Matrix4x4 ViewMatrix;
    Mathematics::Matrix4x4 ProjMatrix;
    Mathematics::Vector2 ViewportSize;
    float NearZ = 0.1f;
    uint32_t SplatCount = 0u;
    Mathematics::Vector4 CameraPosWS;
    uint32_t ShDegree = 0u;
    uint32_t RegionCount = 0u;
    uint32_t RegionBaseIndex = 0u;
    uint32_t MaxProjectedCount = 0u;
    Mathematics::Vector4 RenderOriginWS{0.0f, 0.0f, 0.0f, 1.0f};
    Mathematics::Vector4 WdfSunDirAndTanAngle{0.0f, 1.0f, 0.0f, 0.06f};
    Mathematics::Vector4 WdfParams{0.0f, 0.0f, 24.0f, 48.0f};
    Mathematics::Vector4 SunColorAndRim{1.0f, 0.96f, 0.88f, 0.0f};
    Mathematics::Vector4 FogColorAndDensity{0.55f, 0.60f, 0.65f, 0.0f};
    Mathematics::Vector4 FogHeightParams{25.0f, 220.0f, 0.0f, 40.0f};
};
static_assert(sizeof(SplatProjectParamsUBO) == 272u,
              "Must match SplatProjectParams in splat_project.comp");

struct SplatModifierParamsUBO
{
    Mathematics::Matrix4x4 WorldMatrix{glm::mat4(1.0f)};
    float TimeSeconds = 0.0f;
    float DeltaTimeSeconds = 0.0f;
    uint32_t SplatCount = 0u;
    uint32_t Seed = 1337u;
    Mathematics::Vector4 WindVelocityAndStrength{0.82f, 0.0f, 0.57f, 1.0f};
    Mathematics::Vector4 WindGustParams{0.35f, 0.5f, 70.0f, 1.0f};
    Mathematics::Vector4 SunDirAndIntensity{0.0f, 0.16f, 0.987f, 1.0f};
    Mathematics::Vector4 SunColorAndRim{1.0f, 0.96f, 0.88f, 1.0f};
    Mathematics::Vector4 CameraPosAndFog{0.0f, 0.0f, 0.0f, 1.0f};
    Mathematics::Vector4 CustomParams{1.0f, 1.0f, 0.0f, 0.0f};
};
static_assert(sizeof(SplatModifierParamsUBO) == 176u,
              "Must match SplatModifierParams in splat generator/modifier shaders");

struct SplatPreparePushConstantsCPU
{
    uint32_t MaxProjectedCount = 0u;
};
static_assert(sizeof(SplatPreparePushConstantsCPU) == 4u,
              "Must match SplatPreparePC in splat_prepare_indirect.comp");

struct SplatRadixPushConstantsCPU
{
    uint32_t ShiftBits = 0u;
};
static_assert(sizeof(SplatRadixPushConstantsCPU) == 4u,
              "Must match SplatRadixPC in splat_radix_hist/scatter.comp");

struct SplatRenderPushConstantsCPU
{
    Mathematics::Vector2 ViewportSize;
};
static_assert(sizeof(SplatRenderPushConstantsCPU) == 8u,
              "Must match SplatRenderPC in splat_render.vert/.frag");

uint64_t HashCombine64(uint64_t seed, uint64_t value)
{
    seed ^= value + 0x9E3779B97F4A7C15ull + (seed << 6u) + (seed >> 2u);
    return seed;
}

uint64_t HashString64(std::string_view text)
{
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : text)
    {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t ComputeProceduralFingerprint(const GaussianSplatSubmission& sub)
{
    uint64_t h = HashString64(sub.ProceduralGeneratorShader);
    h = HashCombine64(h, sub.ProceduralSplatCount);
    h = HashCombine64(h, sub.ProceduralSeed);
    h = HashCombine64(h, std::bit_cast<uint32_t>(sub.ModifierParams.x));
    return h;
}

uint64_t ComputeAssetFingerprint(const GaussianSplatting::SplatCloud* cloud,
                                 const GaussianSplatting::SplatRegionTable* regions,
                                 uint32_t shDegree)
{
    uint64_t h = reinterpret_cast<uintptr_t>(cloud);
    h = HashCombine64(h, cloud ? cloud->Size() : 0u);
    h = HashCombine64(h, shDegree);
    h = HashCombine64(h, reinterpret_cast<uintptr_t>(regions));
    if (regions)
        h = HashCombine64(h, regions->SplatRegionIds.size());
    return h;
}

struct PrimarySunSample
{
    Mathematics::Vector3 TowardSun{0.0f, 0.16f, 0.987f};
    Mathematics::Vector3 Color{1.0f, 0.96f, 0.88f};
    float Intensity = 1.0f;
};

PrimarySunSample ResolvePrimarySun(RenderServices& services, uint64_t worldId)
{
    PrimarySunSample sample{};
    const auto lights = services.GetWorldLights(worldId);
    for (const auto& light : lights)
    {
        if (light.type != Components::LightType::Directional || light.castsLight == 0u)
            continue;
        const Mathematics::Vector3 toward{-light.directionWS[0], -light.directionWS[1], -light.directionWS[2]};
        sample.TowardSun = toward.NormalizeOr(sample.TowardSun);
        sample.Color = Mathematics::Vector3{light.color[0], light.color[1], light.color[2]};
        sample.Intensity = light.intensity;
        if (light.castsShadows != 0u)
            return sample;
    }
    return sample;
}

struct WorldWindSample
{
    Mathematics::Vector3 Velocity{0.82f, 0.0f, 0.57f};
    float Turbulence = 0.35f;
    float GustFrequency = 0.5f;
    float GustScale = 70.0f;
};

WorldWindSample ResolveWorldWind(RenderServices& services, uint64_t worldId)
{
    WorldWindSample sample{};
    const WeatherWindGPU* ww = services.FindWorldWeatherWind(worldId);
    if (!ww)
        return sample;
    const int count = std::clamp(static_cast<int>(ww->Count[0]), 0, static_cast<int>(kMaxWeatherWindVolumes));
    for (int i = 0; i < count; ++i)
    {
        const WeatherWindVolumeGPU& v = ww->Volumes[i];
        if (v.Gust[3] > 0.5f || i == 0)
        {
            sample.Velocity = Mathematics::Vector3{v.VelocityWeight[0], v.VelocityWeight[1], v.VelocityWeight[2]};
            sample.Turbulence = v.Gust[0];
            sample.GustFrequency = v.Gust[1];
            sample.GustScale = v.Gust[2];
            if (v.Gust[3] > 0.5f)
                return sample;
        }
    }
    return sample;
}

BufferDesc MakeDeviceStorageBufferDesc(size_t size, size_t stride, uint32_t extraUsage, const char* name)
{
    BufferDesc bd{};
    bd.size = std::max<size_t>(size, 16u);
    bd.stride = stride;
    bd.usage = static_cast<uint32_t>(BufferUsage::Storage) | extraUsage;
    bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
    bd.debugName = name;
    return bd;
}

} // namespace

GaussianSplattingNode::~GaussianSplattingNode()
{
    if (!m_Device)
        return;

    m_GpuClouds.ForEach(
        [this](const uint64_t&, const CachedGpuCloud& entry)
        {
            if (entry.BaseSplatsBuf.IsValid())
                m_Device->DestroyBuffer(entry.BaseSplatsBuf);
            if (entry.AttributesBuf.IsValid())
                m_Device->DestroyBuffer(entry.AttributesBuf);
            if (entry.ShRestBuf.IsValid())
                m_Device->DestroyBuffer(entry.ShRestBuf);
            if (entry.ActiveSplatsBuf.IsValid())
                m_Device->DestroyBuffer(entry.ActiveSplatsBuf);
            if (entry.PingPongSplatsBuf.IsValid())
                m_Device->DestroyBuffer(entry.PingPongSplatsBuf);
        });
    m_GpuClouds.Clear();
    FlushRetiredBuffers(/*forceAll=*/true);

    if (m_DummyStorageBuf.IsValid())
        m_Device->DestroyBuffer(m_DummyStorageBuf);
    if (m_PointSampler.IsValid())
        m_Device->DestroySampler(m_PointSampler);
}

bool GaussianSplattingNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (!j.is_object())
            return true;
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        m_NearZ = std::max(j.value("nearZ", 0.1f), 0.001f);
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("Invalid GaussianSplatting settings: ") + e.what();
        return false;
    }
    return true;
}

bool GaussianSplattingNode::LoadComputeShaderPkg(IDevice* device,
                                                 const std::string& path,
                                                 const char* debugName,
                                                 CachedComputeShader& outShader)
{
    if (!device || path.empty())
        return false;
    outShader.LoadAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg(path, device->PreferredShaderSource(), pkg, &err))
    {
        LOG_WARNING("GaussianSplattingNode: failed to load {}: {}", path, err);
        return false;
    }

    const auto it = pkg.stageBytes.find("cs");
    if (it == pkg.stageBytes.end() || it->second.empty())
    {
        LOG_WARNING("GaussianSplattingNode: {} missing cs stage", path);
        return false;
    }

    outShader.Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
    outShader.Set0 = {};
    outShader.Set0.debugName = debugName;
    outShader.Set0.transient = true;

    ComputePipelineDesc cd{};
    cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(it->second));
    cd.DebugName = debugName;

    auto patchLayout = [&](uint32_t set, DescriptorSetLayoutDesc& layout)
    {
        if (set == 0u)
            outShader.Set0.layout = layout;
    };
    if (!MaterialHelper::ApplyShaderMetaToComputeDesc(
            *device, *outShader.Meta, cd, MaterialBuilder::MergeMode::Auto, {true, 256}, patchLayout, &err))
    {
        LOG_WARNING("GaussianSplattingNode: failed to reflect {}: {}", path, err);
        return false;
    }

    outShader.Pipeline = device->InternComputePipeline(std::move(cd));
    return outShader.Pipeline.IsValid();
}

GaussianSplattingNode::CachedComputeShader* GaussianSplattingNode::ResolveCustomComputeShader(
    IDevice* device, const std::string& path)
{
    if (!device || path.empty())
        return nullptr;

    if (CachedComputeShader* existing = m_CustomComputeShaders.Find(path))
        return existing->Pipeline.IsValid() ? existing : nullptr;

    CachedComputeShader shader{};
    LoadComputeShaderPkg(device, path, "GaussianSplat.CustomCompute", shader);
    CachedComputeShader& stored = m_CustomComputeShaders.InsertOrAssign(path, std::move(shader));
    return stored.Pipeline.IsValid() ? &stored : nullptr;
}

void GaussianSplattingNode::EnsureResources(IDevice* device)
{
    if (!device || m_LoadAttempted)
        return;
    m_LoadAttempted = true;
    m_Device = device;

    LoadComputeShaderPkg(device, "Shaders/splat_project.shaderpkg", "GaussianSplat.Project", m_ProjectShader);
    LoadComputeShaderPkg(device, "Shaders/splat_prepare_indirect.shaderpkg", "GaussianSplat.PrepareIndirect",
                         m_PrepareIndirectShader);
    LoadComputeShaderPkg(device, "Shaders/splat_radix_hist.shaderpkg", "GaussianSplat.RadixHist", m_RadixHistShader);
    LoadComputeShaderPkg(device, "Shaders/splat_radix_scan_blocks.shaderpkg", "GaussianSplat.RadixScanBlocks",
                         m_RadixScanBlocksShader);
    LoadComputeShaderPkg(device, "Shaders/splat_radix_scan.shaderpkg", "GaussianSplat.RadixScan", m_RadixScanShader);
    LoadComputeShaderPkg(device, "Shaders/splat_radix_scan_apply.shaderpkg", "GaussianSplat.RadixScanApply",
                         m_RadixScanApplyShader);
    LoadComputeShaderPkg(device, "Shaders/splat_radix_scatter.shaderpkg", "GaussianSplat.RadixScatter",
                         m_RadixScatterShader);

    ShaderPackage renderPkg{};
    std::string renderErr;
    if (LoadShaderPkg("Shaders/splat_render.shaderpkg", device->PreferredShaderSource(), renderPkg, &renderErr))
    {
        const auto itVs = renderPkg.stageBytes.find("vs");
        const auto itFs = renderPkg.stageBytes.find("fs");
        if (itVs != renderPkg.stageBytes.end() && !itVs->second.empty() &&
            itFs != renderPkg.stageBytes.end() && !itFs->second.empty())
        {
            auto mkBinding = [](uint32_t binding, DescriptorType type, uint32_t stages, const char* name,
                                bool readOnly, bool filterable = false)
            {
                DescriptorBinding b{};
                b.binding = binding;
                b.type = type;
                b.count = 1u;
                b.shaderStages = stages;
                b.storageReadOnly = readOnly;
                b.imageFilterableFloat = filterable;
                b.debugName = name;
                return b;
            };

            DescriptorSetLayoutDesc renderLayout{};
            renderLayout.debugName = "GaussianSplat.Render.Set0";
            renderLayout.bindings = {
                mkBinding(0u, DescriptorType::StorageBuffer, kShaderStageVertex, "ProjectedSplats", true),
                mkBinding(1u, DescriptorType::StorageBuffer, kShaderStageVertex, "SortedIndices", true),
                mkBinding(2u, DescriptorType::CombinedImageSampler, kShaderStageFragment, "uSceneDepth", false, true),
            };
            m_RenderSet0.layout = renderLayout;

            GraphicsPipelineDesc gp{};
            gp.Kind = GraphicsPipelineKind::VertexFragment;
            gp.VertexShader = std::make_shared<const std::vector<uint8_t>>(std::move(itVs->second));
            gp.PixelShader = std::make_shared<const std::vector<uint8_t>>(std::move(itFs->second));
            gp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(renderLayout));
            gp.Topology = PrimitiveTopology::TriangleStrip;
            gp.Rasterization.cullMode = CullModeFlagBits::None;
            gp.DepthStencil.depthTestEnable = false;
            gp.DepthStencil.depthWriteEnable = false;
            ColorBlendAttachmentState blend{};
            blend.blendEnable = true;
            blend.srcColorBlendFactor = BlendFactor::One;
            blend.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
            blend.colorBlendOp = BlendOp::Add;
            blend.srcAlphaBlendFactor = BlendFactor::One;
            blend.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
            blend.alphaBlendOp = BlendOp::Add;
            gp.ColorBlend.attachments = {blend};
            gp.PushConstants.Size = sizeof(SplatRenderPushConstantsCPU);
            gp.PushConstants.StageMask = kShaderStageVertex | kShaderStageFragment;
            gp.DebugName = "GaussianSplat.Render";
            m_RenderPipeline = device->InternGraphicsPipeline(std::move(gp));
        }
    }
    else
    {
        LOG_WARNING("GaussianSplattingNode: failed to load Shaders/splat_render.shaderpkg: {}", renderErr);
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("GaussianSplat.DepthPointClamp"));

    if (!m_DummyStorageBuf.IsValid())
    {
        m_DummyStorageBuf = device->CreateBuffer(
            MakeDeviceStorageBufferDesc(kDummyStorageBytes, 16u, static_cast<uint32_t>(BufferUsage::TransferDst),
                                        "GaussianSplat.DummyStorage"));
    }
}

void GaussianSplattingNode::RetireBuffer(BufferHandle& handle)
{
    if (!handle.IsValid())
        return;
    m_RetiredBuffers.push_back(RetiredBuffer{m_FrameCounter, handle});
    handle = {};
}

void GaussianSplattingNode::RetireCloudBuffers(CachedGpuCloud& entry)
{
    RetireBuffer(entry.BaseSplatsBuf);
    RetireBuffer(entry.AttributesBuf);
    RetireBuffer(entry.ShRestBuf);
    RetireBuffer(entry.ActiveSplatsBuf);
    RetireBuffer(entry.PingPongSplatsBuf);
}

void GaussianSplattingNode::FlushRetiredBuffers(bool forceAll)
{
    if (!m_Device || m_RetiredBuffers.empty())
        return;

    std::erase_if(m_RetiredBuffers,
                  [&](const RetiredBuffer& r)
                  {
                      if (!forceAll && m_FrameCounter < r.RetireFrame + kBufferRetireDelayFrames)
                          return false;
                      if (r.Handle.IsValid())
                          m_Device->DestroyBuffer(r.Handle);
                      return true;
                  });
}

void GaussianSplattingNode::EvictStaleClouds()
{
    std::vector<uint64_t> staleKeys;
    m_GpuClouds.ForEach(
        [&](const uint64_t& key, const CachedGpuCloud& entry)
        {
            if (m_FrameCounter > entry.LastUsedFrame + kCloudEvictIdleFrames)
                staleKeys.push_back(key);
        });
    for (uint64_t key : staleKeys)
    {
        if (CachedGpuCloud* entry = m_GpuClouds.Find(key))
            RetireCloudBuffers(*entry);
        m_GpuClouds.Erase(key);
    }
}

GaussianSplattingNode::CachedGpuCloud* GaussianSplattingNode::PrepareLocalCloud(
    IDevice* device, RenderGraph::RGFrame& frame)
{
    if (!device || m_Cloud.Empty())
        return nullptr;

    const uint32_t count = static_cast<uint32_t>(m_Cloud.Splats.size());
    const uint32_t shDegree = std::min(m_Cloud.ShDegree, 3u);
    const uint64_t fp = HashCombine64(m_LocalCloudRevision, count);

    CachedGpuCloud* entry = m_GpuClouds.Find(kNodeLocalCloudKey);
    if (!entry)
    {
        CachedGpuCloud fresh{};
        entry = &m_GpuClouds.InsertOrAssign(kNodeLocalCloudKey, std::move(fresh));
    }
    entry->LastUsedFrame = m_FrameCounter;

    const size_t rawBytes = static_cast<size_t>(count) * sizeof(GaussianRawGPU);
    const size_t shRestBytes = (shDegree > 0u) ? (static_cast<size_t>(count) * 12u * sizeof(Mathematics::Vector4)) : 0u;

    if (entry->SourceFingerprint != fp || !entry->BaseSplatsBuf.IsValid())
    {
        RetireCloudBuffers(*entry);
        entry->BaseSplatsBuf = device->CreateBuffer(
            MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU),
                                        static_cast<uint32_t>(BufferUsage::TransferDst), "GaussianSplat.Local.Base"));
        if (shRestBytes > 0u)
        {
            entry->ShRestBuf = device->CreateBuffer(
                MakeDeviceStorageBufferDesc(shRestBytes, sizeof(Mathematics::Vector4),
                                            static_cast<uint32_t>(BufferUsage::TransferDst),
                                            "GaussianSplat.Local.ShRest"));
        }
        if (!entry->BaseSplatsBuf.IsValid())
            return nullptr;

        const auto rawUpload = frame.AllocUpload(rawBytes, 16u);
        if (!rawUpload.Valid())
            return nullptr;

        auto* rawDst = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
        for (uint32_t i = 0u; i < count; ++i)
        {
            const auto& g = m_Cloud.Splats[i];
            const auto& q = g.Rotation.GetGLM();
            rawDst[i].PosOpacity = Mathematics::Vector4{g.Position.x, g.Position.y, g.Position.z, g.Opacity};
            rawDst[i].ScalePad = Mathematics::Vector4{g.Scale.x, g.Scale.y, g.Scale.z, std::bit_cast<float>(0u)};
            rawDst[i].RotQuat = Mathematics::Vector4{q.w, q.x, q.y, q.z};
            rawDst[i].ShDcPad = Mathematics::Vector4{g.ShDc.x, g.ShDc.y, g.ShDc.z, 0.0f};
        }

        RenderGraph::RGUploadRing::Alloc shUpload{};
        if (shRestBytes > 0u)
        {
            shUpload = frame.AllocUpload(shRestBytes, 16u);
            if (!shUpload.Valid())
                return nullptr;
            auto* shDst = static_cast<Mathematics::Vector4*>(shUpload.Ptr);
            std::memset(shDst, 0, shRestBytes);
            for (uint32_t i = 0u; i < count; ++i)
            {
                std::memcpy(shDst + static_cast<size_t>(i) * 12u, m_Cloud.Splats[i].ShRest.data(),
                            sizeof(float32) * 45u);
            }
        }

        const auto rgBase = frame.ImportExternalBuffer("GaussianSplat.Local.Base", entry->BaseSplatsBuf, rawBytes);
        const auto rgSh = (shRestBytes > 0u && entry->ShRestBuf.IsValid())
                              ? frame.ImportExternalBuffer("GaussianSplat.Local.ShRest", entry->ShRestBuf, shRestBytes)
                              : RenderGraph::RGBuffer{};

        frame.AddPass(
            "GaussianSplat.UploadLocal", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.Write(rgBase, RenderGraph::RGBufferWrite::CopyDst);
                if (rgSh.IsValid())
                    p.Write(rgSh, RenderGraph::RGBufferWrite::CopyDst);
            },
            [rawUpload, shUpload, rgBase, rgSh, rawBytes, shRestBytes](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rgBase), rawBytes, rawUpload.Offset, 0u);
                if (rgSh.IsValid() && shUpload.Valid())
                    ctx.Cmd->CopyBuffer(shUpload.Buffer, ctx.GetBuffer(rgSh), shRestBytes, shUpload.Offset, 0u);
            });

        entry->SplatCount = count;
        entry->ShDegree = shDegree;
        entry->Procedural = false;
        entry->HasActiveModifiers = false;
        entry->SourceFingerprint = fp;
    }

    entry->PreparedFrame = m_FrameCounter;
    return entry;
}

GaussianSplattingNode::CachedGpuCloud* GaussianSplattingNode::PrepareWorldSubmission(
    IDevice* device,
    RenderGraph::RGFrame& frame,
    RenderServices& services,
    uint64_t worldId,
    const GaussianSplatSubmission& sub)
{
    if (!device)
        return nullptr;

    const uint32_t count = sub.Procedural
                               ? sub.ProceduralSplatCount
                               : (sub.Cloud ? static_cast<uint32_t>(sub.Cloud->Splats.size()) : 0u);
    if (count == 0u)
        return nullptr;

    const uint64_t key = (sub.EntityKey != 0u)
                             ? sub.EntityKey
                             : (sub.Procedural ? ComputeProceduralFingerprint(sub)
                                               : reinterpret_cast<uintptr_t>(sub.Cloud.get()));

    CachedGpuCloud* entry = m_GpuClouds.Find(key);
    if (!entry)
    {
        CachedGpuCloud fresh{};
        entry = &m_GpuClouds.InsertOrAssign(key, std::move(fresh));
    }
    entry->LastUsedFrame = m_FrameCounter;

    if (entry->PreparedFrame == m_FrameCounter && entry->BaseSplatsBuf.IsValid())
        return entry;

    const size_t rawBytes = static_cast<size_t>(count) * sizeof(GaussianRawGPU);
    const size_t attrBytes = static_cast<size_t>(count) * sizeof(Mathematics::Vector4);
    const uint32_t shDegree = sub.Procedural ? 0u : std::min(sub.Cloud->ShDegree, sub.MaxShDegree);
    const size_t shRestBytes =
        (shDegree > 0u) ? (static_cast<size_t>(count) * 12u * sizeof(Mathematics::Vector4)) : 0u;
    const uint64_t fp = sub.Procedural
                            ? ComputeProceduralFingerprint(sub)
                            : ComputeAssetFingerprint(sub.Cloud.get(), sub.Regions.get(), shDegree);

    const PrimarySunSample sun = ResolvePrimarySun(services, worldId);
    const WorldWindSample wind = ResolveWorldWind(services, worldId);

    auto fillModifierUbo = [&](SplatModifierParamsUBO& ubo)
    {
        ubo.WorldMatrix = sub.WorldMatrix;
        ubo.TimeSeconds = m_ElapsedTimeSeconds;
        ubo.DeltaTimeSeconds = m_LastDeltaTimeSeconds;
        ubo.SplatCount = count;
        ubo.Seed = sub.ProceduralSeed;
        ubo.WindVelocityAndStrength =
            Mathematics::Vector4{wind.Velocity.x, wind.Velocity.y, wind.Velocity.z, sub.WindStrength};
        ubo.WindGustParams =
            Mathematics::Vector4{wind.Turbulence, wind.GustFrequency, wind.GustScale, sub.AnimationSpeed};
        ubo.SunDirAndIntensity =
            Mathematics::Vector4{sun.TowardSun.x, sun.TowardSun.y, sun.TowardSun.z, sun.Intensity};
        ubo.SunColorAndRim =
            Mathematics::Vector4{sun.Color.x, sun.Color.y, sun.Color.z, sub.SunRimStrength};
        ubo.CameraPosAndFog = Mathematics::Vector4{0.0f, 0.0f, 0.0f, sub.AtmosphericFogStrength};
        ubo.CustomParams = sub.ModifierParams;
    };

    const bool needsBuild = (entry->SourceFingerprint != fp) || !entry->BaseSplatsBuf.IsValid() ||
                            (entry->SplatCount != count) || (entry->Procedural != sub.Procedural);

    if (needsBuild)
    {
        RetireCloudBuffers(*entry);

        if (sub.Procedural)
        {
            CachedComputeShader* genShader = ResolveCustomComputeShader(device, sub.ProceduralGeneratorShader);
            if (!genShader)
            {
                LOG_WARNING("GaussianSplattingNode: procedural generator shader unavailable: '{}'",
                            sub.ProceduralGeneratorShader);
                return nullptr;
            }

            entry->BaseSplatsBuf = device->CreateBuffer(
                MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU), 0u, "GaussianSplat.Proc.Base"));
            entry->AttributesBuf = device->CreateBuffer(
                MakeDeviceStorageBufferDesc(attrBytes, sizeof(Mathematics::Vector4), 0u, "GaussianSplat.Proc.Attr"));
            if (!entry->BaseSplatsBuf.IsValid() || !entry->AttributesBuf.IsValid())
            {
                LOG_WARNING("GaussianSplattingNode: failed to allocate procedural GPU buffers ({} splats, {} + {} bytes)",
                            count, rawBytes, attrBytes);
                RetireCloudBuffers(*entry);
                return nullptr;
            }

            const auto genUboUpload = frame.AllocUpload(sizeof(SplatModifierParamsUBO), 256u);
            if (!genUboUpload.Valid())
            {
                LOG_WARNING("GaussianSplattingNode: failed to allocate generator UBO upload");
                return nullptr;
            }
            fillModifierUbo(*static_cast<SplatModifierParamsUBO*>(genUboUpload.Ptr));
            LOG_INFO("GaussianSplattingNode: dispatching procedural generator '{}' for {} splats",
                     sub.ProceduralGeneratorShader, count);

            const auto rgBase = frame.ImportExternalBuffer("GaussianSplat.Proc.Base", entry->BaseSplatsBuf, rawBytes);
            const auto rgAttr = frame.ImportExternalBuffer("GaussianSplat.Proc.Attr", entry->AttributesBuf, attrBytes);
            const ComputePipelineId genPipe = genShader->Pipeline;
            const DescriptorSetDesc genSet0 = genShader->Set0;

            frame.AddComputePass(
                "GaussianSplat.GenerateProcedural", PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(genPipe);
                    p.Write(rgBase, RenderGraph::RGBufferWrite::Storage);
                    p.Write(rgAttr, RenderGraph::RGBufferWrite::Storage);
                },
                [rgBase, rgAttr, rawBytes, attrBytes, count, genPipe, genSet0,
                 genUboUpload](RenderGraph::RGContext& ctx)
                {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl)
                        return;
                    const auto pipe = ctx.GetOrCreatePipelineVariant(genPipe);
                    if (!pipe.IsValid())
                        return;
                    auto ds = dev->CreateDescriptorSet(genSet0);
                    if (!ds.IsValid())
                        return;
                    dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(rgBase), 0u, rawBytes);
                    dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(rgAttr), 0u, attrBytes);
                    dev->UpdateBufferBinding(ds, 2u, genUboUpload.Buffer, genUboUpload.Offset,
                                             sizeof(SplatModifierParamsUBO));
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0u, ds, pipe);
                    cl->Dispatch((count + 255u) / 256u, 1u, 1u);
                });
        }
        else
        {
            entry->BaseSplatsBuf = device->CreateBuffer(
                MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU),
                                            static_cast<uint32_t>(BufferUsage::TransferDst),
                                            "GaussianSplat.Asset.Base"));
            if (shRestBytes > 0u)
            {
                entry->ShRestBuf = device->CreateBuffer(
                    MakeDeviceStorageBufferDesc(shRestBytes, sizeof(Mathematics::Vector4),
                                                static_cast<uint32_t>(BufferUsage::TransferDst),
                                                "GaussianSplat.Asset.ShRest"));
            }
            if (!entry->BaseSplatsBuf.IsValid())
                return nullptr;

            const auto rawUpload = frame.AllocUpload(rawBytes, 16u);
            if (!rawUpload.Valid())
                return nullptr;

            const auto* regions = sub.Regions.get();
            const size_t regionCountForSub =
                (regions && !regions->Regions.empty()) ? regions->Regions.size() : 1u;

            auto* rawDst = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
            for (uint32_t i = 0u; i < count; ++i)
            {
                const auto& g = sub.Cloud->Splats[i];
                const auto& q = g.Rotation.GetGLM();
                uint32_t localRegion = 0u;
                if (regions && i < regions->SplatRegionIds.size() &&
                    regions->SplatRegionIds[i] < regionCountForSub)
                {
                    localRegion = regions->SplatRegionIds[i];
                }
                rawDst[i].PosOpacity = Mathematics::Vector4{g.Position.x, g.Position.y, g.Position.z, g.Opacity};
                rawDst[i].ScalePad =
                    Mathematics::Vector4{g.Scale.x, g.Scale.y, g.Scale.z, std::bit_cast<float>(localRegion)};
                rawDst[i].RotQuat = Mathematics::Vector4{q.w, q.x, q.y, q.z};
                rawDst[i].ShDcPad = Mathematics::Vector4{g.ShDc.x, g.ShDc.y, g.ShDc.z, 0.0f};
            }

            RenderGraph::RGUploadRing::Alloc shUpload{};
            if (shRestBytes > 0u)
            {
                shUpload = frame.AllocUpload(shRestBytes, 16u);
                if (!shUpload.Valid())
                    return nullptr;
                auto* shDst = static_cast<Mathematics::Vector4*>(shUpload.Ptr);
                std::memset(shDst, 0, shRestBytes);
                for (uint32_t i = 0u; i < count; ++i)
                {
                    std::memcpy(shDst + static_cast<size_t>(i) * 12u, sub.Cloud->Splats[i].ShRest.data(),
                                sizeof(float32) * 45u);
                }
            }

            const auto rgBase = frame.ImportExternalBuffer("GaussianSplat.Asset.Base", entry->BaseSplatsBuf, rawBytes);
            const auto rgSh =
                (shRestBytes > 0u && entry->ShRestBuf.IsValid())
                    ? frame.ImportExternalBuffer("GaussianSplat.Asset.ShRest", entry->ShRestBuf, shRestBytes)
                    : RenderGraph::RGBuffer{};

            frame.AddPass(
                "GaussianSplat.UploadAsset", PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgBase, RenderGraph::RGBufferWrite::CopyDst);
                    if (rgSh.IsValid())
                        p.Write(rgSh, RenderGraph::RGBufferWrite::CopyDst);
                },
                [rawUpload, shUpload, rgBase, rgSh, rawBytes, shRestBytes](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rgBase), rawBytes, rawUpload.Offset, 0u);
                    if (rgSh.IsValid() && shUpload.Valid())
                        ctx.Cmd->CopyBuffer(shUpload.Buffer, ctx.GetBuffer(rgSh), shRestBytes, shUpload.Offset, 0u);
                });
        }

        entry->SplatCount = count;
        entry->ShDegree = shDegree;
        entry->Procedural = sub.Procedural;
        entry->SourceFingerprint = fp;
    }

    // Execute stackable GPU Splat Shader Modifiers (once per frame, shared across all views).
    std::vector<CachedComputeShader*> activeModifiers;
    activeModifiers.reserve(sub.ModifierShaders.size());
    for (const std::string& modPath : sub.ModifierShaders)
    {
        if (CachedComputeShader* modShader = ResolveCustomComputeShader(device, modPath))
            activeModifiers.push_back(modShader);
    }

    entry->HasActiveModifiers = !activeModifiers.empty();
    if (!activeModifiers.empty())
    {
        if (!entry->ActiveSplatsBuf.IsValid())
        {
            entry->ActiveSplatsBuf = device->CreateBuffer(
                MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU), 0u, "GaussianSplat.ModifiedA"));
        }
        if (activeModifiers.size() > 1u && !entry->PingPongSplatsBuf.IsValid())
        {
            entry->PingPongSplatsBuf = device->CreateBuffer(
                MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU), 0u, "GaussianSplat.ModifiedB"));
        }

        if (entry->ActiveSplatsBuf.IsValid())
        {
            const auto modUboUpload = frame.AllocUpload(sizeof(SplatModifierParamsUBO), 256u);
            if (modUboUpload.Valid())
            {
                fillModifierUbo(*static_cast<SplatModifierParamsUBO*>(modUboUpload.Ptr));

                const auto rgBase = frame.ImportExternalBuffer("GaussianSplat.Base", entry->BaseSplatsBuf, rawBytes);
                const BufferHandle attrHandle =
                    entry->AttributesBuf.IsValid() ? entry->AttributesBuf : m_DummyStorageBuf;
                const size_t attrBindBytes = entry->AttributesBuf.IsValid() ? attrBytes : kDummyStorageBytes;
                const auto rgAttr = frame.ImportExternalBuffer("GaussianSplat.Attr", attrHandle, attrBindBytes);
                const auto rgActive =
                    frame.ImportExternalBuffer("GaussianSplat.ModA", entry->ActiveSplatsBuf, rawBytes);
                const auto rgPingPong =
                    entry->PingPongSplatsBuf.IsValid()
                        ? frame.ImportExternalBuffer("GaussianSplat.ModB", entry->PingPongSplatsBuf, rawBytes)
                        : RenderGraph::RGBuffer{};

                // Ensure the final modifier pass always lands in entry->ActiveSplatsBuf.
                const size_t modCount = activeModifiers.size();
                for (size_t m = 0u; m < modCount; ++m)
                {
                    const bool isLast = (m + 1u == modCount);
                    const bool usePingPongOut = (!isLast && ((modCount - 1u - m) & 1u) == 1u && rgPingPong.IsValid());
                    const RenderGraph::RGBuffer inBuf =
                        (m == 0u) ? rgBase : ((((modCount - m) & 1u) == 1u && rgPingPong.IsValid()) ? rgPingPong : rgActive);
                    const RenderGraph::RGBuffer outBuf = usePingPongOut ? rgPingPong : rgActive;

                    const ComputePipelineId modPipe = activeModifiers[m]->Pipeline;
                    const DescriptorSetDesc modSet0 = activeModifiers[m]->Set0;
                    const std::string passName = "GaussianSplat.Modifier." + std::to_string(m);

                    frame.AddComputePass(
                        passName.c_str(), PassPhase::kDefault,
                        [&](RenderGraph::RGPassBuilder& p)
                        {
                            p.UsePipeline(modPipe);
                            p.Read(inBuf, RenderGraph::RGBufferRead::Storage);
                            p.Read(rgAttr, RenderGraph::RGBufferRead::Storage);
                            p.Write(outBuf, RenderGraph::RGBufferWrite::Storage);
                        },
                        [inBuf, outBuf, rgAttr, rawBytes, attrBindBytes, count, modPipe, modSet0,
                         modUboUpload](RenderGraph::RGContext& ctx)
                        {
                            auto* dev = ctx.GetDevice();
                            auto* cl = ctx.Cmd;
                            if (!dev || !cl)
                                return;
                            const auto pipe = ctx.GetOrCreatePipelineVariant(modPipe);
                            if (!pipe.IsValid())
                                return;
                            auto ds = dev->CreateDescriptorSet(modSet0);
                            if (!ds.IsValid())
                                return;
                            dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(inBuf), 0u, rawBytes);
                            dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(outBuf), 0u, rawBytes);
                            dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(rgAttr), 0u, attrBindBytes);
                            dev->UpdateBufferBinding(ds, 3u, modUboUpload.Buffer, modUboUpload.Offset,
                                                     sizeof(SplatModifierParamsUBO));
                            cl->SetPipeline(pipe);
                            cl->BindDescriptorSet(0u, ds, pipe);
                            cl->Dispatch((count + 255u) / 256u, 1u, 1u);
                        });
                }
            }
        }
    }

    entry->PreparedFrame = m_FrameCounter;
    return entry;
}

void GaussianSplattingNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx)
{
    ++m_FrameCounter;
    m_LastDeltaTimeSeconds = std::clamp(ctx.DeltaTimeSeconds, 0.0f, 0.1f);
    m_ElapsedTimeSeconds += m_LastDeltaTimeSeconds;

    IDevice* device = instance.GetRenderServices().GetDevice();
    if (!device)
        return;

    EnsureResources(device);
    FlushRetiredBuffers(/*forceAll=*/false);

    if (!HasGpuPipelines())
        return;

    // Prepare each active world's splat buffers and run per-frame modifiers once (shared across views).
    std::vector<uint64_t> seenWorlds;
    seenWorlds.reserve(ctx.Views.size());
    for (const auto& view : ctx.Views)
    {
        if (std::find(seenWorlds.begin(), seenWorlds.end(), view.worldId) != seenWorlds.end())
            continue;
        seenWorlds.push_back(view.worldId);
        for (const auto& sub : ctx.Services.GetWorldGaussianSplats(view.worldId))
            PrepareWorldSubmission(device, ctx.Frame, ctx.Services, view.worldId, sub);
    }

    if (!m_Cloud.Empty())
        PrepareLocalCloud(device, ctx.Frame);

    EvictStaleClouds();
}

void GaussianSplattingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    const auto worldSplats = ahead.Services.GetWorldGaussianSplats(ahead.View.worldId);
    bool hasSplats = !m_Cloud.Empty();
    if (!hasSplats)
    {
        for (const auto& sub : worldSplats)
        {
            if ((sub.Procedural && sub.ProceduralSplatCount > 0u) || (sub.Cloud && !sub.Cloud->Empty()))
            {
                hasSplats = true;
                break;
            }
        }
    }
    if (!hasSplats || !ahead.Services.Views().FindCameraData(ahead.View.cameraId))
        return;

    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    EnsureResources(device);

    const CachedComputeShader* coreShaders[] = {
        &m_ProjectShader,         &m_PrepareIndirectShader, &m_RadixHistShader,
        &m_RadixScanBlocksShader, &m_RadixScanShader,       &m_RadixScanApplyShader,
        &m_RadixScatterShader,
    };
    for (const CachedComputeShader* s : coreShaders)
    {
        if (s->Pipeline.IsValid())
            device->RequestComputePipeline(s->Pipeline);
    }

    for (const auto& sub : worldSplats)
    {
        if (sub.Procedural && !sub.ProceduralGeneratorShader.empty())
        {
            if (auto* gen = ResolveCustomComputeShader(device, sub.ProceduralGeneratorShader))
                device->RequestComputePipeline(gen->Pipeline);
        }
        for (const std::string& modPath : sub.ModifierShaders)
        {
            if (auto* mod = ResolveCustomComputeShader(device, modPath))
                device->RequestComputePipeline(mod->Pipeline);
        }
    }

    if (m_RenderPipeline.IsValid())
    {
        if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputKey))
            device->RequestGraphicsPipeline(m_RenderPipeline, *key);
    }
}

void GaussianSplattingNode::DeclareForView(ViewDeclare& d)
{
    const auto worldSplats = d.Services.GetWorldGaussianSplats(d.View.worldId);
    size_t maxTotalSplats = m_Cloud.Splats.size();
    for (const auto& sub : worldSplats)
    {
        if (sub.Procedural)
            maxTotalSplats += sub.ProceduralSplatCount;
        else if (sub.Cloud)
            maxTotalSplats += sub.Cloud->Splats.size();
    }

    if (maxTotalSplats == 0u)
    {
        m_SortedSplats.clear();
        return;
    }

    const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    const RenderGraph::RGTexture target = d.ResolveTexture(m_OutputKey);
    if (!cam || !target.IsValid())
        return;

    const auto& td = d.Frame.Graph().ResourceDesc(target.Id);
    if (td.Width == 0u || td.Height == 0u)
        return;

    if (!m_Cloud.Empty())
    {
        m_SortedSplats = GaussianSplatting::SortSplatsBackToFront(
            m_Cloud,
            Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z),
            cam->viewRel,
            cam->proj,
            td.Width,
            td.Height,
            m_NearZ);
    }
    else
    {
        m_SortedSplats.clear();
    }

    IDevice* device = d.Services.GetDevice();
    if (!device)
        return;
    EnsureResources(device);
    if (!HasGpuPipelines() || !m_PointSampler.IsValid() || !m_DummyStorageBuf.IsValid())
        return;

    const Mathematics::Vector3 originSectorWS = SectorToWorld(
        Mathematics::Vector3Int{cam->renderOriginSector[0], cam->renderOriginSector[1], cam->renderOriginSector[2]});
    const glm::mat4 originShift =
        glm::translate(glm::mat4(1.0f), glm::vec3(-originSectorWS.x, -originSectorWS.y, -originSectorWS.z));

    struct DispatchItem
    {
        RenderGraph::RGBuffer SplatsBuf{};
        size_t SplatsBytes = 0u;
        RenderGraph::RGBuffer ShRestBuf{};
        size_t ShRestBytes = 0u;
        uint32_t SplatCount = 0u;
        uint32_t ShDegree = 0u;
        uint32_t RegionBaseIndex = 0u;
        float SunRimStrength = 0.0f;
        float AtmosphericFogStrength = 0.0f;
    };

    std::vector<SplatRegionGPU> gpuRegions;
    std::vector<DispatchItem> dispatches;
    gpuRegions.reserve(1u + worldSplats.size());
    dispatches.reserve(1u + worldSplats.size());

    const auto rgDummy =
        d.Frame.ImportExternalBuffer("GaussianSplat.Dummy", m_DummyStorageBuf, kDummyStorageBytes);
    if (!m_DummyStorageCleared)
    {
        if (const auto zeroDummy = d.Frame.AllocUpload(kDummyStorageBytes, 16u); zeroDummy.Valid())
        {
            std::memset(zeroDummy.Ptr, 0, kDummyStorageBytes);
            d.Frame.AddPass(
                "GaussianSplat.ZeroDummy", PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& p) { p.Write(rgDummy, RenderGraph::RGBufferWrite::CopyDst); },
                [zeroDummy, rgDummy](RenderGraph::RGContext& ctx)
                {
                    if (ctx.Cmd)
                        ctx.Cmd->CopyBuffer(zeroDummy.Buffer, ctx.GetBuffer(rgDummy), kDummyStorageBytes,
                                            zeroDummy.Offset, 0u);
                });
            m_DummyStorageCleared = true;
        }
    }

    if (!m_Cloud.Empty())
    {
        if (CachedGpuCloud* local = PrepareLocalCloud(device, d.Frame))
        {
            const uint32_t baseRegion = static_cast<uint32_t>(gpuRegions.size());
            gpuRegions.push_back(SplatRegionGPU{Mathematics::Matrix4x4(originShift),
                                                Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f}});
            const size_t rawBytes = static_cast<size_t>(local->SplatCount) * sizeof(GaussianRawGPU);
            const size_t shBytes = (local->ShDegree > 0u && local->ShRestBuf.IsValid())
                                       ? (static_cast<size_t>(local->SplatCount) * 12u * sizeof(Mathematics::Vector4))
                                       : kDummyStorageBytes;
            const auto rgSplats = d.Frame.ImportExternalBuffer("GaussianSplat.Local.Base", local->BaseSplatsBuf, rawBytes);
            const auto rgSh = (local->ShDegree > 0u && local->ShRestBuf.IsValid())
                                  ? d.Frame.ImportExternalBuffer("GaussianSplat.Local.ShRest", local->ShRestBuf, shBytes)
                                  : rgDummy;

            dispatches.push_back(DispatchItem{
                rgSplats, rawBytes, rgSh, shBytes, local->SplatCount, local->ShDegree, baseRegion, 0.0f, 0.0f});
        }
    }

    for (const auto& sub : worldSplats)
    {
        CachedGpuCloud* cached = PrepareWorldSubmission(device, d.Frame, d.Services, d.View.worldId, sub);
        if (!cached || cached->SplatCount == 0u)
            continue;

        const glm::mat4 subOriginWorld = originShift * sub.WorldMatrix.GetGLM();
        const uint32_t baseRegion = static_cast<uint32_t>(gpuRegions.size());
        const auto* regions = sub.Regions.get();
        if (regions && !regions->Regions.empty())
        {
            for (const auto& reg : regions->Regions)
            {
                const float opacityScale =
                    reg.Visible ? Math::Clamp01(sub.OpacityScale * reg.OpacityScale) : 0.0f;
                gpuRegions.push_back(SplatRegionGPU{
                    Mathematics::Matrix4x4(subOriginWorld * reg.ToLocalMatrix().GetGLM()),
                    Mathematics::Vector4{opacityScale, 0.0f, 0.0f, 0.0f}});
            }
        }
        else
        {
            gpuRegions.push_back(SplatRegionGPU{
                Mathematics::Matrix4x4(subOriginWorld),
                Mathematics::Vector4{std::max(sub.OpacityScale, 0.0f), 0.0f, 0.0f, 0.0f}});
        }

        const BufferHandle srcHandle =
            (cached->HasActiveModifiers && cached->ActiveSplatsBuf.IsValid()) ? cached->ActiveSplatsBuf
                                                                              : cached->BaseSplatsBuf;
        const size_t rawBytes = static_cast<size_t>(cached->SplatCount) * sizeof(GaussianRawGPU);
        const auto rgSplats = d.Frame.ImportExternalBuffer("GaussianSplat.Src", srcHandle, rawBytes);

        const bool hasShRest = (cached->ShDegree > 0u && cached->ShRestBuf.IsValid());
        const size_t shBytes = hasShRest
                                   ? (static_cast<size_t>(cached->SplatCount) * 12u * sizeof(Mathematics::Vector4))
                                   : kDummyStorageBytes;
        const auto rgSh = hasShRest
                              ? d.Frame.ImportExternalBuffer("GaussianSplat.ShRest", cached->ShRestBuf, shBytes)
                              : rgDummy;

        dispatches.push_back(DispatchItem{
            rgSplats, rawBytes, rgSh, shBytes, cached->SplatCount, cached->ShDegree, baseRegion,
            sub.SunRimStrength, sub.AtmosphericFogStrength});
    }

    if (dispatches.empty() || gpuRegions.empty())
        return;

    uint32_t totalCapacity = 0u;
    for (const DispatchItem& item : dispatches)
        totalCapacity += item.SplatCount;
    if (totalCapacity == 0u)
        return;

    const uint32_t maxSortGroups = std::max(1u, (totalCapacity + 255u) / 256u);
    const uint32_t maxHistEntries = maxSortGroups * 16u;
    const uint32_t maxScanGroups = std::max(1u, (maxHistEntries + 255u) / 256u);

    const size_t regionsBytes = gpuRegions.size() * sizeof(SplatRegionGPU);
    const size_t projBytes = static_cast<size_t>(totalCapacity) * sizeof(ProjectedSplatGPU);
    const size_t keysBytes = static_cast<size_t>(totalCapacity) * sizeof(uint32_t);
    const size_t sortedBytes = static_cast<size_t>(totalCapacity) * sizeof(uint32_t);
    const size_t histBytes = static_cast<size_t>(maxHistEntries) * sizeof(uint32_t);
    const size_t blockSumsBytes = static_cast<size_t>(maxScanGroups) * sizeof(uint32_t);
    constexpr size_t kCounterBytes = 16u;
    constexpr size_t kIndirectBytes = sizeof(SplatIndirectArgsGPU);

    const auto regionsUpload = d.Frame.AllocUpload(regionsBytes, 16u);
    const auto zeroCounterUpload = d.Frame.AllocUpload(kCounterBytes, 16u);
    if (!regionsUpload.Valid() || !zeroCounterUpload.Valid())
        return;
    std::memcpy(regionsUpload.Ptr, gpuRegions.data(), regionsBytes);
    std::memset(zeroCounterUpload.Ptr, 0, kCounterBytes);

    const auto regionsBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.Regions").c_str(),
        MakeDeviceStorageBufferDesc(regionsBytes, sizeof(SplatRegionGPU),
                                    static_cast<uint32_t>(BufferUsage::TransferDst), "GaussianSplat.Regions"));
    const auto counterBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.VisibleCounter").c_str(),
        MakeDeviceStorageBufferDesc(kCounterBytes, sizeof(uint32_t),
                                    static_cast<uint32_t>(BufferUsage::TransferDst), "GaussianSplat.VisibleCounter"));
    const auto indirectBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.IndirectArgs").c_str(),
        MakeDeviceStorageBufferDesc(kIndirectBytes, sizeof(uint32_t),
                                    static_cast<uint32_t>(BufferUsage::Indirect), "GaussianSplat.IndirectArgs"));
    const auto projBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.Proj").c_str(),
        MakeDeviceStorageBufferDesc(projBytes, sizeof(ProjectedSplatGPU), 0u, "GaussianSplat.Proj"));
    const auto sortKeysBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.SortKeys").c_str(),
        MakeDeviceStorageBufferDesc(keysBytes, sizeof(uint32_t), 0u, "GaussianSplat.SortKeys"));
    const auto sortedABuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.SortedA").c_str(),
        MakeDeviceStorageBufferDesc(sortedBytes, sizeof(uint32_t), 0u, "GaussianSplat.SortedA"));
    const auto sortedBBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.SortedB").c_str(),
        MakeDeviceStorageBufferDesc(sortedBytes, sizeof(uint32_t), 0u, "GaussianSplat.SortedB"));
    const auto histBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.RadixHist").c_str(),
        MakeDeviceStorageBufferDesc(histBytes, sizeof(uint32_t), 0u, "GaussianSplat.RadixHist"));
    const auto blockSumsBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.RadixBlockSums").c_str(),
        MakeDeviceStorageBufferDesc(blockSumsBytes, sizeof(uint32_t), 0u, "GaussianSplat.RadixBlockSums"));
    if (!regionsBuf.IsValid() || !counterBuf.IsValid() || !indirectBuf.IsValid() || !projBuf.IsValid() ||
        !sortKeysBuf.IsValid() || !sortedABuf.IsValid() || !sortedBBuf.IsValid() || !histBuf.IsValid() ||
        !blockSumsBuf.IsValid())
    {
        LOG_WARNING("GaussianSplattingNode: failed to allocate per-view RG buffers for {} splats", totalCapacity);
        return;
    }

    // Upload per-view region matrices and reset the atomic visible counter to 0.
    d.Frame.AddPass(
        d.PassName("GaussianSplatViewSetup").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Write(regionsBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(counterBuf, RenderGraph::RGBufferWrite::CopyDst);
        },
        [regionsUpload, zeroCounterUpload, regionsBuf, counterBuf, regionsBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBuffer(regionsUpload.Buffer, ctx.GetBuffer(regionsBuf), regionsBytes, regionsUpload.Offset, 0u);
            ctx.Cmd->CopyBuffer(zeroCounterUpload.Buffer, ctx.GetBuffer(counterBuf), kCounterBytes,
                                zeroCounterUpload.Offset, 0u);
        });

    const PrimarySunSample sun = ResolvePrimarySun(d.Services, d.View.worldId);
    const PostProcessSettings& post = d.Services.GetWorldPostProcessSettings(d.View.worldId);
    const auto& shadowSettings = d.Services.GetWorldShadowSettings(d.View.worldId);
    auto* wdf = d.Services.GetFeature<WorldDistanceFieldFeature>();
    WdfViewClipmapRG wdfClipmap{};
    if (wdf && shadowSettings.DistanceFieldShadows)
    {
        if (const auto towardLight = TowardShadowCastingPrimaryDirectional(d.Services.GetWorldLights(d.View.worldId)))
        {
            const Mathematics::Vector3 focusPos{cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z};
            wdfClipmap = wdf->EnsureViewClipmap(d.Frame, *device, d.View.worldId, static_cast<uint32_t>(d.View.id),
                                                focusPos, shadowSettings.DistanceFieldShadowMaxDistance);
        }
    }
    const bool hasWdf = wdfClipmap.IsValid();
    const RenderGraph::RGBuffer wdfCasBuf = hasWdf ? wdfClipmap.CascadesBuf : rgDummy;
    const RenderGraph::RGBuffer wdfDfBuf = hasWdf ? wdfClipmap.DistanceFieldBuf : rgDummy;

    const Mathematics::Vector3 eyeRel = Engine::Renderer::CameraEyeRelativeToOrigin(*cam);
    const Mathematics::Vector3 originWS = SectorToWorld(CameraRenderOriginSector(*cam));

    const float fogEnabled = (post.HeightFogIntensity > 1e-4f && post.HeightFogDensity > 1e-4f)
                                 ? (post.HeightFogIntensity * post.HeightFogDensity)
                                 : 0.0f;
    const Mathematics::Vector3 fogColor{post.HeightFogEmissiveR, post.HeightFogEmissiveG, post.HeightFogEmissiveB};
    const float fogMinDist = std::max(post.HeightFogMinDistance, 0.0f);
    const float fogMaxDist = std::max(post.HeightFogMaxDistance, fogMinDist + 10.0f);
    const float fogBaseHeight = post.HeightFogBaseHeight;
    const float fogTransLen = std::max(post.HeightFogTransitionLength, 4.0f);

    // Project and compact visible splats across all submissions in one shared per-view buffer.
    const ComputePipelineId projPipeId = m_ProjectShader.Pipeline;
    const DescriptorSetDesc projSet0 = m_ProjectShader.Set0;
    for (size_t i = 0u; i < dispatches.size(); ++i)
    {
        const DispatchItem& item = dispatches[i];
        const auto paramsUpload = d.Frame.AllocUpload(sizeof(SplatProjectParamsUBO), 256u);
        if (!paramsUpload.Valid())
            return;

        auto* projParams = static_cast<SplatProjectParamsUBO*>(paramsUpload.Ptr);
        projParams->ViewMatrix = cam->viewRel;
        projParams->ProjMatrix = cam->proj;
        projParams->ViewportSize =
            Mathematics::Vector2{static_cast<float>(td.Width), static_cast<float>(td.Height)};
        projParams->NearZ = m_NearZ;
        projParams->SplatCount = item.SplatCount;
        projParams->CameraPosWS = Mathematics::Vector4{eyeRel.x, eyeRel.y, eyeRel.z, 0.0f};
        projParams->ShDegree = std::min(item.ShDegree, 3u);
        projParams->RegionCount = static_cast<uint32_t>(gpuRegions.size());
        projParams->RegionBaseIndex = item.RegionBaseIndex;
        projParams->MaxProjectedCount = totalCapacity;
        projParams->RenderOriginWS = Mathematics::Vector4{originWS.x, originWS.y, originWS.z, 1.0f};
        projParams->WdfSunDirAndTanAngle =
            Mathematics::Vector4{sun.TowardSun.x, sun.TowardSun.y, sun.TowardSun.z,
                                 std::clamp(shadowSettings.DistanceFieldShadowSoftness, 0.005f, 0.5f)};
        projParams->WdfParams = hasWdf
                                    ? Mathematics::Vector4{
                                          static_cast<float>(wdfClipmap.Resolution),
                                          static_cast<float>(wdfClipmap.CascadeCount),
                                          wdfClipmap.MaxDistance,
                                          std::clamp(shadowSettings.DistanceFieldShadowMaxDistance, 4.0f, 256.0f)}
                                    : Mathematics::Vector4{0.0f, 0.0f, 24.0f, 48.0f};
        projParams->SunColorAndRim =
            Mathematics::Vector4{sun.Color.x, sun.Color.y, sun.Color.z, item.SunRimStrength};
        projParams->FogColorAndDensity =
            Mathematics::Vector4{fogColor.x, fogColor.y, fogColor.z, fogEnabled * item.AtmosphericFogStrength};
        projParams->FogHeightParams =
            Mathematics::Vector4{fogMinDist, fogMaxDist, fogBaseHeight, fogTransLen};

        const std::string passName = d.PassName("GaussianSplatProject.") + std::to_string(i);
        d.Frame.AddComputePass(
            passName.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(projPipeId);
                p.Read(item.SplatsBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(item.ShRestBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(regionsBuf, RenderGraph::RGBufferRead::Storage);
                if (hasWdf)
                {
                    p.Read(wdfCasBuf, RenderGraph::RGBufferRead::Storage);
                    p.Read(wdfDfBuf, RenderGraph::RGBufferRead::Storage);
                }
                else
                {
                    p.Read(rgDummy, RenderGraph::RGBufferRead::Storage);
                }
                p.Read(counterBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(counterBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(projBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(sortKeysBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(sortedABuf, RenderGraph::RGBufferWrite::Storage);
            },
            [item, regionsBuf, wdfCasBuf, wdfDfBuf, counterBuf, projBuf, sortKeysBuf, sortedABuf,
             regionsBytes, projBytes, keysBytes, sortedBytes, projPipeId, projSet0,
             paramsUpload](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(projPipeId);
                if (!pipe.IsValid())
                    return;
                auto ds = dev->CreateDescriptorSet(projSet0);
                if (!ds.IsValid())
                    return;
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(item.SplatsBuf), 0u, item.SplatsBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(projBuf), 0u, projBytes);
                dev->UpdateBufferBinding(ds, 2u, paramsUpload.Buffer, paramsUpload.Offset,
                                         sizeof(SplatProjectParamsUBO));
                dev->UpdateStorageBufferBinding(ds, 3u, ctx.GetBuffer(item.ShRestBuf), 0u, item.ShRestBytes);
                dev->UpdateStorageBufferBinding(ds, 4u, ctx.GetBuffer(regionsBuf), 0u, regionsBytes);
                dev->UpdateStorageBufferBinding(ds, 5u, ctx.GetBuffer(wdfCasBuf), 0u, 0u);
                dev->UpdateStorageBufferBinding(ds, 6u, ctx.GetBuffer(wdfDfBuf), 0u, 0u);
                dev->UpdateStorageBufferBinding(ds, 7u, ctx.GetBuffer(counterBuf), 0u, kCounterBytes);
                dev->UpdateStorageBufferBinding(ds, 8u, ctx.GetBuffer(sortKeysBuf), 0u, keysBytes);
                dev->UpdateStorageBufferBinding(ds, 9u, ctx.GetBuffer(sortedABuf), 0u, sortedBytes);
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch((item.SplatCount + 255u) / 256u, 1u, 1u);
            });
    }

    // Build indirect draw & sort dispatch arguments from the exact compacted visible count.
    const ComputePipelineId prepPipeId = m_PrepareIndirectShader.Pipeline;
    const DescriptorSetDesc prepSet0 = m_PrepareIndirectShader.Set0;
    const SplatPreparePushConstantsCPU prepPc{totalCapacity};
    d.Frame.AddComputePass(
        d.PassName("GaussianSplatPrepareIndirect").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(prepPipeId);
            p.Read(counterBuf, RenderGraph::RGBufferRead::Storage);
            p.Write(indirectBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [counterBuf, indirectBuf, prepPipeId, prepSet0, prepPc](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(prepPipeId);
            if (!pipe.IsValid())
                return;
            auto ds = dev->CreateDescriptorSet(prepSet0);
            if (!ds.IsValid())
                return;
            dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(counterBuf), 0u, kCounterBytes);
            dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(indirectBuf), 0u, kIndirectBytes);
            cl->SetPipeline(pipe);
            cl->SetPushConstants(prepPc);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(1u, 1u, 1u);
        });

    // 4-pass 4-bit GPU radix sort over compact 16-bit reverse-Z keys using a 2-level parallel scan.
    const ComputePipelineId histPipeId = m_RadixHistShader.Pipeline;
    const ComputePipelineId scanBlocksPipeId = m_RadixScanBlocksShader.Pipeline;
    const ComputePipelineId scanTopPipeId = m_RadixScanShader.Pipeline;
    const ComputePipelineId scanApplyPipeId = m_RadixScanApplyShader.Pipeline;
    const ComputePipelineId scatterPipeId = m_RadixScatterShader.Pipeline;
    const DescriptorSetDesc histSet0 = m_RadixHistShader.Set0;
    const DescriptorSetDesc scanBlocksSet0 = m_RadixScanBlocksShader.Set0;
    const DescriptorSetDesc scanTopSet0 = m_RadixScanShader.Set0;
    const DescriptorSetDesc scanApplySet0 = m_RadixScanApplyShader.Set0;
    const DescriptorSetDesc scatterSet0 = m_RadixScatterShader.Set0;

    for (uint32_t pass = 0u; pass < 4u; ++pass)
    {
        const RenderGraph::RGBuffer inBuf = ((pass & 1u) == 0u) ? sortedABuf : sortedBBuf;
        const RenderGraph::RGBuffer outBuf = ((pass & 1u) == 0u) ? sortedBBuf : sortedABuf;
        const SplatRadixPushConstantsCPU radixPc{pass * 4u};

        const std::string histPass = d.PassName("GaussianSplatRadixHist.") + std::to_string(pass);
        d.Frame.AddComputePass(
            histPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(histPipeId);
                p.Read(sortKeysBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(inBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(histBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [sortKeysBuf, inBuf, histBuf, indirectBuf, keysBytes, sortedBytes, histBytes, radixPc,
             histPipeId, histSet0](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(histPipeId);
                if (!pipe.IsValid())
                    return;
                auto ds = dev->CreateDescriptorSet(histSet0);
                if (!ds.IsValid())
                    return;
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(sortKeysBuf), 0u, keysBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(inBuf), 0u, sortedBytes);
                dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(histBuf), 0u, histBytes);
                dev->UpdateStorageBufferBinding(ds, 3u, ctx.GetBuffer(indirectBuf), 0u, kIndirectBytes);
                cl->SetPipeline(pipe);
                cl->SetPushConstants(radixPc);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->DispatchIndirect(ctx.GetBuffer(indirectBuf), 16u);
            });

        const std::string scanBlocksPass = d.PassName("GaussianSplatRadixScanBlocks.") + std::to_string(pass);
        d.Frame.AddComputePass(
            scanBlocksPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(scanBlocksPipeId);
                p.Read(histBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(histBuf, RenderGraph::RGBufferWrite::Storage);
                p.Write(blockSumsBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [histBuf, blockSumsBuf, indirectBuf, histBytes, blockSumsBytes, scanBlocksPipeId,
             scanBlocksSet0](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(scanBlocksPipeId);
                if (!pipe.IsValid())
                    return;
                auto ds = dev->CreateDescriptorSet(scanBlocksSet0);
                if (!ds.IsValid())
                    return;
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(histBuf), 0u, histBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(blockSumsBuf), 0u, blockSumsBytes);
                dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(indirectBuf), 0u, kIndirectBytes);
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->DispatchIndirect(ctx.GetBuffer(indirectBuf), 32u);
            });

        const std::string scanTopPass = d.PassName("GaussianSplatRadixScanTop.") + std::to_string(pass);
        d.Frame.AddComputePass(
            scanTopPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(scanTopPipeId);
                p.Read(blockSumsBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(blockSumsBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [blockSumsBuf, indirectBuf, blockSumsBytes, scanTopPipeId, scanTopSet0](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(scanTopPipeId);
                if (!pipe.IsValid())
                    return;
                auto ds = dev->CreateDescriptorSet(scanTopSet0);
                if (!ds.IsValid())
                    return;
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(blockSumsBuf), 0u, blockSumsBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(indirectBuf), 0u, kIndirectBytes);
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(1u, 1u, 1u);
            });

        const std::string scanApplyPass = d.PassName("GaussianSplatRadixScanApply.") + std::to_string(pass);
        d.Frame.AddComputePass(
            scanApplyPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(scanApplyPipeId);
                p.Read(histBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(blockSumsBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(histBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [histBuf, blockSumsBuf, indirectBuf, histBytes, blockSumsBytes, scanApplyPipeId,
             scanApplySet0](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(scanApplyPipeId);
                if (!pipe.IsValid())
                    return;
                auto ds = dev->CreateDescriptorSet(scanApplySet0);
                if (!ds.IsValid())
                    return;
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(histBuf), 0u, histBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(blockSumsBuf), 0u, blockSumsBytes);
                dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(indirectBuf), 0u, kIndirectBytes);
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->DispatchIndirect(ctx.GetBuffer(indirectBuf), 32u);
            });

        const std::string scatterPass = d.PassName("GaussianSplatRadixScatter.") + std::to_string(pass);
        d.Frame.AddComputePass(
            scatterPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(scatterPipeId);
                p.Read(sortKeysBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(inBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(histBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
                p.Read(indirectBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(outBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [sortKeysBuf, inBuf, histBuf, outBuf, indirectBuf, keysBytes, sortedBytes, histBytes, radixPc,
             scatterPipeId, scatterSet0](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(scatterPipeId);
                if (!pipe.IsValid())
                    return;
                auto ds = dev->CreateDescriptorSet(scatterSet0);
                if (!ds.IsValid())
                    return;
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(sortKeysBuf), 0u, keysBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(inBuf), 0u, sortedBytes);
                dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(histBuf), 0u, histBytes);
                dev->UpdateStorageBufferBinding(ds, 3u, ctx.GetBuffer(outBuf), 0u, sortedBytes);
                dev->UpdateStorageBufferBinding(ds, 4u, ctx.GetBuffer(indirectBuf), 0u, kIndirectBytes);
                cl->SetPipeline(pipe);
                cl->SetPushConstants(radixPc);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->DispatchIndirect(ctx.GetBuffer(indirectBuf), 16u);
            });
    }

    const RenderGraph::RGBuffer sortedBuf = sortedABuf;

    RenderGraph::RGTexture depth = d.ResolveTexture(Names::View::DepthResolved);
    if (!depth.IsValid())
        depth = d.ResolveTexture(Names::View::DepthResolvedPostOcean);
    const TextureHandle fallbackDepth = d.Services.GetAreaShadowFallbackTexture();
    const SamplerHandle pointSampler = m_PointSampler;

    const SplatRenderPushConstantsCPU renderPc{
        Mathematics::Vector2{static_cast<float>(td.Width), static_cast<float>(td.Height)}};
    const GraphicsPipelineId renderPipeId = m_RenderPipeline;
    const DescriptorSetDesc renderSet0 = m_RenderSet0;
    const uint32_t width = td.Width;
    const uint32_t height = td.Height;

    d.Frame.AddPass(
        d.PassName("GaussianSplatDraw").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(renderPipeId);
            p.Read(projBuf, RenderGraph::RGBufferRead::Storage);
            p.Read(sortedBuf, RenderGraph::RGBufferRead::Storage);
            p.Read(indirectBuf, RenderGraph::RGBufferRead::Indirect);
            if (depth.IsValid())
                p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.AttachColor(0u, target,
                          {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
        },
        [projBuf, sortedBuf, indirectBuf, depth, fallbackDepth, pointSampler, projBytes, sortedBytes, width, height,
         renderPipeId, renderSet0, renderPc](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(renderPipeId);
            if (!pipe.IsValid())
                return;
            auto ds = dev->CreateDescriptorSet(renderSet0);
            if (!ds.IsValid())
                return;
            const TextureHandle depthTex = depth.IsValid() ? ctx.GetTexture(depth) : fallbackDepth;
            if (!depthTex.IsValid())
                return;
            dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(projBuf), 0u, projBytes);
            dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(sortedBuf), 0u, sortedBytes);
            dev->UpdateCombinedImageSamplers(ds, 2u, std::vector<TextureHandle>{depthTex},
                                             std::vector<SamplerHandle>{pointSampler});
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
            cl->SetScissor(0, 0, width, height);
            cl->SetPipeline(pipe);
            cl->SetPushConstants(renderPc);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->DrawIndirect(ctx.GetBuffer(indirectBuf), 1u, 16u);
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
