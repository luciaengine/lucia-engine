#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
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
#include "Types/Fnv1a.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <string_view>
#include <utility>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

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

uint64_t ComputeProceduralFingerprint(const GaussianSplatSubmission& sub)
{
    uint64_t h = Hashing::Fnv1a64(sub.ProceduralGeneratorShader);
    h = Hashing::Fnv1a64Value(h, sub.ProceduralSplatCount);
    h = Hashing::Fnv1a64Value(h, sub.ProceduralSeed);
    h = Hashing::Fnv1a64Value(h, sub.ModifierParams.x);
    h = Hashing::Fnv1a64Value(h, sub.ModifierParams.y);
    h = Hashing::Fnv1a64Value(h, sub.ModifierParams.z);
    h = Hashing::Fnv1a64Value(h, sub.ModifierParams.w);
    return std::max<uint64_t>(1, h);
}

uint64_t ComputeAssetFingerprint(const GaussianSplatting::SplatCloud* cloud,
                                 const GaussianSplatting::SplatRegionTable* regions,
                                 uint32_t shDegree)
{
    uint64_t h = Hashing::HashPointer(cloud);
    h = Hashing::Fnv1a64Value(h, cloud ? cloud->Size() : 0u);
    h = Hashing::Fnv1a64Value(h, shDegree);
    h = Hashing::Fnv1a64Value(h, reinterpret_cast<uintptr_t>(regions));
    if (regions)
        h = Hashing::Fnv1a64Value(h, regions->SplatRegionIds.size());
    return std::max<uint64_t>(1, h);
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

void GaussianSplattingNode::SetCloud(GaussianSplatting::SplatCloud cloud)
{
    // The persistent pool outlives a node. A replacement node must not reuse the previous cloud's revision.
    static std::atomic<uint64_t> s_NextRevision{1};
    m_Cloud = std::move(cloud);
    m_LocalCloudRevision = s_NextRevision.fetch_add(1, std::memory_order_relaxed);
}

bool GaussianSplattingNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = "GaussianSplat." + nodeId + ".";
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
}

GaussianSplattingNode::FrameCloud GaussianSplattingNode::PrepareStaticCloud(
    RenderGraph::RGFrame& frame, const std::string& name, const GaussianSplatting::SplatCloud& cloud,
    const GaussianSplatting::SplatRegionTable* regions, uint32_t shDegree, uint64_t key, const char* uploadPass)
{
    const uint32_t count = static_cast<uint32_t>(cloud.Splats.size());
    const size_t rawBytes = cloud.Size() * sizeof(GaussianRawGPU);
    const size_t shRestBytes = shDegree > 0u ? cloud.Size() * 12u * sizeof(Mathematics::Vector4) : 0u;
    const auto rgBase = frame.ImportPersistentBuffer(
        (name + ".Base").c_str(), MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU),
            static_cast<uint32_t>(BufferUsage::TransferDst), "GaussianSplat.Base"));
    if (!rgBase.IsValid())
        return {};
    RenderGraph::RGBuffer rgSh{};
    if (shRestBytes > 0u)
    {
        rgSh = frame.ImportPersistentBuffer(
            (name + ".ShRest").c_str(), MakeDeviceStorageBufferDesc(shRestBytes, sizeof(Mathematics::Vector4),
                static_cast<uint32_t>(BufferUsage::TransferDst), "GaussianSplat.ShRest"));
        if (!rgSh.IsValid())
            return {};
    }

    const FrameCloud prepared{rgBase, rgSh, count, shDegree};
    if (frame.PersistentBufferContentKey(rgBase) == key &&
        (!rgSh.IsValid() || frame.PersistentBufferContentKey(rgSh) == key))
        return prepared;

    const auto rawUpload = frame.AllocUpload(rawBytes, 16u);
    if (!rawUpload.Valid())
        return {};

    const size_t regionCountForSub =
        (regions && !regions->Regions.empty()) ? regions->Regions.size() : 1u;

    auto* rawDst = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
    for (uint32_t i = 0u; i < count; ++i)
    {
        const auto& g = cloud.Splats[i];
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
            return {};
        auto* shDst = static_cast<Mathematics::Vector4*>(shUpload.Ptr);
        std::memset(shDst, 0, shRestBytes);
        for (uint32_t i = 0u; i < count; ++i)
        {
            std::memcpy(shDst + static_cast<size_t>(i) * 12u, cloud.Splats[i].ShRest.data(),
                        sizeof(float32) * 45u);
        }
    }

    frame.AddPass(
        uploadPass, PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& pass)
        {
            pass.Write(rgBase, RenderGraph::RGBufferWrite::CopyDst);
            pass.CommitsContentKey(rgBase);
            if (rgSh.IsValid())
            {
                pass.Write(rgSh, RenderGraph::RGBufferWrite::CopyDst);
                pass.CommitsContentKey(rgSh);
            }
        },
        [rawUpload, shUpload, rgBase, rgSh, rawBytes, shRestBytes, key](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rgBase), rawBytes, rawUpload.Offset, 0u);
            ctx.CommitContentKey(rgBase, key);
            if (rgSh.IsValid())
            {
                ctx.Cmd->CopyBuffer(shUpload.Buffer, ctx.GetBuffer(rgSh), shRestBytes, shUpload.Offset, 0u);
                ctx.CommitContentKey(rgSh, key);
            }
        });
    return prepared;
}

GaussianSplattingNode::FrameCloud GaussianSplattingNode::PrepareWorldSubmission(
    IDevice* device,
    RenderGraph::RGFrame& frame,
    RenderServices& services,
    uint64_t worldId,
    const GaussianSplatSubmission& sub)
{
    const uint32_t count = sub.Procedural
                               ? sub.ProceduralSplatCount
                               : (sub.Cloud ? static_cast<uint32_t>(sub.Cloud->Size()) : 0u);
    if (count == 0u)
        return {};

    const uint64_t entity = sub.EntityKey != 0u ? sub.EntityKey : Hashing::HashPointer(&sub);
    const std::string name = m_Id + std::to_string(worldId) + "." + std::to_string(entity);
    const size_t rawBytes = static_cast<size_t>(count) * sizeof(GaussianRawGPU);
    const size_t attrBytes = static_cast<size_t>(count) * sizeof(Mathematics::Vector4);
    FrameCloud prepared{};
    RenderGraph::RGBuffer rgAttr = m_DummyStorage;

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

    if (!sub.Procedural)
    {
        const uint32_t shDegree = std::min(sub.Cloud->ShDegree, sub.MaxShDegree);
        const uint64_t key = ComputeAssetFingerprint(sub.Cloud.get(), sub.Regions.get(), shDegree);
        prepared = PrepareStaticCloud(frame, name + ".Asset", *sub.Cloud, sub.Regions.get(), shDegree, key,
                                      "GaussianSplat.UploadAsset");
        if (!prepared.Splats.IsValid())
            return {};
    }
    else
    {
        const auto* genShader = ResolveCustomComputeShader(device, sub.ProceduralGeneratorShader);
        if (!genShader)
            return {};
        const uint64_t key = ComputeProceduralFingerprint(sub);
        const auto rgBase = frame.ImportPersistentBuffer(
            (name + ".Proc.Base").c_str(), MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU), 0u,
                                                                      "GaussianSplat.Proc.Base"));
        rgAttr = frame.ImportPersistentBuffer(
            (name + ".Proc.Attr").c_str(), MakeDeviceStorageBufferDesc(attrBytes, sizeof(Mathematics::Vector4), 0u,
                                                                      "GaussianSplat.Proc.Attr"));
        if (!rgBase.IsValid() || !rgAttr.IsValid())
            return {};
        if (frame.PersistentBufferContentKey(rgBase) != key || frame.PersistentBufferContentKey(rgAttr) != key)
        {
            const auto genUboUpload = frame.AllocUpload(sizeof(SplatModifierParamsUBO), 256u);
            if (!genUboUpload.Valid())
            {
                LOG_WARNING("GaussianSplattingNode: failed to allocate generator UBO upload");
                return {};
            }
            fillModifierUbo(*static_cast<SplatModifierParamsUBO*>(genUboUpload.Ptr));
            LOG_INFO("GaussianSplattingNode: dispatching procedural generator '{}' for {} splats",
                     sub.ProceduralGeneratorShader, count);

            const ComputePipelineId genPipe = genShader->Pipeline;
            const DescriptorSetDesc genSet0 = genShader->Set0;

            frame.AddComputePass(
                "GaussianSplat.GenerateProcedural", PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(genPipe);
                    p.Write(rgBase, RenderGraph::RGBufferWrite::Storage);
                    p.Write(rgAttr, RenderGraph::RGBufferWrite::Storage);
                    p.CommitsContentKey(rgBase);
                    p.CommitsContentKey(rgAttr);
                },
                [rgBase, rgAttr, rawBytes, attrBytes, count, genPipe, genSet0,
                 genUboUpload, key](RenderGraph::RGContext& ctx)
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
                    ctx.CommitContentKey(rgBase, key);
                    ctx.CommitContentKey(rgAttr, key);
                });
        }
        prepared = {rgBase, {}, count, 0u};
    }

    // Finish inserting before taking pointers into the sorted shader table.
    for (const auto& path : sub.ModifierShaders)
        ResolveCustomComputeShader(device, path);
    std::vector<const CachedComputeShader*> activeModifiers;
    activeModifiers.reserve(sub.ModifierShaders.size());
    for (const auto& path : sub.ModifierShaders)
    {
        const auto* shader = m_CustomComputeShaders.Find(path);
        if (shader && shader->Pipeline.IsValid())
            activeModifiers.push_back(shader);
    }
    const size_t modCount = activeModifiers.size();
    if (modCount == 0)
        return prepared;

    const auto modUboUpload = frame.AllocUpload(sizeof(SplatModifierParamsUBO), 256u);
    if (!modUboUpload.Valid())
        return prepared;
    fillModifierUbo(*static_cast<SplatModifierParamsUBO*>(modUboUpload.Ptr));

    const auto rgActive = frame.CreateBuffer("GaussianSplat.ModA",
        MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU), 0u, "GaussianSplat.ModifiedA"));
    RenderGraph::RGBuffer rgPingPong{};
    if (modCount > 1)
    {
        rgPingPong = frame.CreateBuffer("GaussianSplat.ModB",
            MakeDeviceStorageBufferDesc(rawBytes, sizeof(GaussianRawGPU), 0u, "GaussianSplat.ModifiedB"));
    }
    if (!rgActive.IsValid() || (modCount > 1 && !rgPingPong.IsValid()))
        return prepared;

    const size_t attrBindBytes = sub.Procedural ? attrBytes : kDummyStorageBytes;
    for (size_t m = 0u; m < modCount; ++m)
    {
        const RenderGraph::RGBuffer outBuf = (modCount - m) % 2 == 0 ? rgPingPong : rgActive;
        const RenderGraph::RGBuffer inBuf = prepared.Splats;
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
        prepared.Splats = outBuf;
    }
    return prepared;
}

void GaussianSplattingNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx)
{
    m_LocalFrameCloud = {};
    m_WorldFrameClouds.Clear();
    m_DummyStorage = {};
    m_CloudFrame.Stamp(ctx.Frame);
    m_LastDeltaTimeSeconds = std::clamp(ctx.DeltaTimeSeconds, 0.0f, 0.1f);
    m_ElapsedTimeSeconds += m_LastDeltaTimeSeconds;
    if (m_Cloud.Empty() && std::ranges::none_of(ctx.Views, [&](const ViewDesc& view)
        { return !ctx.Services.GetWorldGaussianSplats(view.worldId).empty(); }))
        return;

    IDevice* device = instance.GetRenderServices().GetDevice();
    if (!device)
        return;
    EnsureResources(device);
    if (!HasGpuPipelines())
        return;

    bool needsZeroInit = false;
    m_DummyStorage = ctx.Frame.ImportPersistentBuffer(
        (m_Id + "Dummy").c_str(), MakeDeviceStorageBufferDesc(kDummyStorageBytes, 16u,
            static_cast<uint32_t>(BufferUsage::TransferDst), "GaussianSplat.DummyStorage"), &needsZeroInit);
    if (!m_DummyStorage.IsValid())
        return;
    if (needsZeroInit)
        ctx.Frame.AddBufferZeroInit(m_DummyStorage, "GaussianSplat.ZeroDummy");

    for (const auto& view : ctx.Views)
    {
        if (m_WorldFrameClouds.Contains(view.worldId))
            continue;
        const auto submissions = ctx.Services.GetWorldGaussianSplats(view.worldId);
        auto& clouds = m_WorldFrameClouds.GetOrInsert(view.worldId);
        clouds.reserve(submissions.size());
        for (const auto& sub : submissions)
            clouds.push_back(PrepareWorldSubmission(device, ctx.Frame, ctx.Services, view.worldId, sub));
    }

    if (!m_Cloud.Empty())
        m_LocalFrameCloud = PrepareStaticCloud(ctx.Frame, m_Id + "Local", m_Cloud, nullptr,
                                               std::min(m_Cloud.ShDegree, 3u), m_LocalCloudRevision,
                                               "GaussianSplat.UploadLocal");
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
    if (!m_CloudFrame.IsFor(d.Frame) || !HasGpuPipelines() || !m_DummyStorage.IsValid())
        return;
    const auto rgDummy = m_DummyStorage;
    const SamplerHandle pointSampler = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    if (!pointSampler.IsValid())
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

    auto appendDispatch = [&](const FrameCloud& cloud, uint32_t region, float rim, float fog)
    {
        const size_t rawBytes = static_cast<size_t>(cloud.SplatCount) * sizeof(GaussianRawGPU);
        const size_t shBytes = cloud.ShRest.IsValid()
                                   ? static_cast<size_t>(cloud.SplatCount) * 12u * sizeof(Mathematics::Vector4)
                                   : kDummyStorageBytes;
        dispatches.push_back({cloud.Splats, rawBytes, cloud.ShRest.IsValid() ? cloud.ShRest : m_DummyStorage,
                              shBytes, cloud.SplatCount, cloud.ShDegree, region, rim, fog});
    };
    if (m_LocalFrameCloud.Splats.IsValid())
    {
        appendDispatch(m_LocalFrameCloud, static_cast<uint32_t>(gpuRegions.size()), 0.0f, 0.0f);
        gpuRegions.push_back(SplatRegionGPU{Mathematics::Matrix4x4(originShift),
                                            Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f}});
    }

    const auto* clouds = m_WorldFrameClouds.Find(d.View.worldId);
    for (size_t i = 0; clouds && i < clouds->size() && i < worldSplats.size(); ++i)
    {
        const auto& cached = (*clouds)[i];
        if (!cached.Splats.IsValid())
            continue;
        const auto& sub = worldSplats[i];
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

        appendDispatch(cached, baseRegion, sub.SunRimStrength, sub.AtmosphericFogStrength);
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
