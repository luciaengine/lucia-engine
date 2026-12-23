#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

struct GaussianRawGPU
{
    Mathematics::Vector4 PosOpacity;
    Mathematics::Vector4 ScalePad;
    Mathematics::Vector4 RotQuat;
    Mathematics::Vector4 ShDcPad;
};
static_assert(sizeof(GaussianRawGPU) == 64u, "Must match GaussianRaw in splat_project.comp");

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
static_assert(sizeof(ProjectedSplatGPU) == 48u, "Must match ProjectedSplatGPU in splat_project.comp");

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
    uint32_t Pad1 = 0u;
    uint32_t Pad2 = 0u;
    Mathematics::Vector4 RenderOriginWS{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 WdfSunDirAndTanAngle{0.0f, 1.0f, 0.0f, 0.06f};
    Mathematics::Vector4 WdfParams{0.0f, 0.0f, 24.0f, 48.0f};
};
static_assert(sizeof(SplatProjectParamsUBO) == 224u,
              "Must match SplatProjectParams in splat_project.comp");

struct SplatRadixPushConstantsCPU
{
    uint32_t ShiftBits = 0u;
    uint32_t SplatCount = 0u;
    uint32_t NumGroups = 1u;
    uint32_t Pad = 0u;
};
static_assert(sizeof(SplatRadixPushConstantsCPU) == 16u,
              "Must match SplatRadixPC in splat_radix_hist/scatter.comp");

struct SplatRadixScanPushConstantsCPU
{
    uint32_t TotalEntries = 16u;
};
static_assert(sizeof(SplatRadixScanPushConstantsCPU) == 4u,
              "Must match SplatRadixScanPC in splat_radix_scan.comp");

struct SplatRenderPushConstantsCPU
{
    Mathematics::Vector2 ViewportSize;
};
static_assert(sizeof(SplatRenderPushConstantsCPU) == 8u,
              "Must match SplatRenderPC in splat_render.vert/.frag");

} // namespace

GaussianSplattingNode::~GaussianSplattingNode()
{
    if (m_Device && m_PointSampler.IsValid())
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

void GaussianSplattingNode::EnsureResources(IDevice* device)
{
    if (!device || m_LoadAttempted)
        return;
    m_LoadAttempted = true;
    m_Device = device;

    if (device->PreferredShaderSource() != ShaderSourceKind::SpirV)
        return;

    auto mkBinding = [](uint32_t binding, DescriptorType type, uint32_t stages, const char* name,
                        bool filterable = false)
    {
        DescriptorBinding b{};
        b.binding = binding;
        b.type = type;
        b.count = 1u;
        b.shaderStages = stages;
        b.imageFilterableFloat = filterable;
        b.debugName = name;
        return b;
    };

    std::vector<uint8_t> compSpv = Utils::TryLoadShaderFile("Shaders/splat_project.comp.spv");
    if (!compSpv.empty())
    {
        DescriptorSetLayoutDesc projLayout{};
        projLayout.debugName = "GaussianSplat.Project.Set0";
        projLayout.bindings = {
            mkBinding(0u, DescriptorType::StorageBuffer, kShaderStageCompute, "InGaussians"),
            mkBinding(1u, DescriptorType::StorageBuffer, kShaderStageCompute, "OutProjected"),
            mkBinding(2u, DescriptorType::UniformBuffer, kShaderStageCompute, "SplatProjectParams"),
            mkBinding(3u, DescriptorType::StorageBuffer, kShaderStageCompute, "InShRest"),
            mkBinding(4u, DescriptorType::StorageBuffer, kShaderStageCompute, "InRegionTransforms"),
            mkBinding(5u, DescriptorType::StorageBuffer, kShaderStageCompute, "WdfCascadesSSBO"),
            mkBinding(6u, DescriptorType::StorageBuffer, kShaderStageCompute, "WorldDFBufferSSBO"),
        };
        m_ProjectSet0.layout = projLayout;

        ComputePipelineDesc cp{};
        cp.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(compSpv));
        cp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(projLayout));
        cp.DebugName = "GaussianSplat.Project";
        m_ProjectPipeline = device->InternComputePipeline(std::move(cp));
    }

    if (std::vector<uint8_t> histSpv = Utils::TryLoadShaderFile("Shaders/splat_radix_hist.comp.spv"); !histSpv.empty())
    {
        DescriptorSetLayoutDesc histLayout{};
        histLayout.debugName = "GaussianSplat.RadixHist.Set0";
        histLayout.bindings = {
            mkBinding(0u, DescriptorType::StorageBuffer, kShaderStageCompute, "ProjectedSplats"),
            mkBinding(1u, DescriptorType::StorageBuffer, kShaderStageCompute, "InIndices"),
            mkBinding(2u, DescriptorType::StorageBuffer, kShaderStageCompute, "Histograms"),
        };
        m_RadixHistSet0.layout = histLayout;

        ComputePipelineDesc cp{};
        cp.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(histSpv));
        cp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(histLayout));
        cp.PushConstants.Size = sizeof(SplatRadixPushConstantsCPU);
        cp.PushConstants.StageMask = kShaderStageCompute;
        cp.DebugName = "GaussianSplat.RadixHist";
        m_RadixHistPipeline = device->InternComputePipeline(std::move(cp));
    }

    if (std::vector<uint8_t> scanSpv = Utils::TryLoadShaderFile("Shaders/splat_radix_scan.comp.spv"); !scanSpv.empty())
    {
        DescriptorSetLayoutDesc scanLayout{};
        scanLayout.debugName = "GaussianSplat.RadixScan.Set0";
        scanLayout.bindings = {
            mkBinding(0u, DescriptorType::StorageBuffer, kShaderStageCompute, "Histograms"),
        };
        m_RadixScanSet0.layout = scanLayout;

        ComputePipelineDesc cp{};
        cp.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(scanSpv));
        cp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(scanLayout));
        cp.PushConstants.Size = sizeof(SplatRadixScanPushConstantsCPU);
        cp.PushConstants.StageMask = kShaderStageCompute;
        cp.DebugName = "GaussianSplat.RadixScan";
        m_RadixScanPipeline = device->InternComputePipeline(std::move(cp));
    }

    if (std::vector<uint8_t> scatterSpv = Utils::TryLoadShaderFile("Shaders/splat_radix_scatter.comp.spv"); !scatterSpv.empty())
    {
        DescriptorSetLayoutDesc scatterLayout{};
        scatterLayout.debugName = "GaussianSplat.RadixScatter.Set0";
        scatterLayout.bindings = {
            mkBinding(0u, DescriptorType::StorageBuffer, kShaderStageCompute, "ProjectedSplats"),
            mkBinding(1u, DescriptorType::StorageBuffer, kShaderStageCompute, "InIndices"),
            mkBinding(2u, DescriptorType::StorageBuffer, kShaderStageCompute, "GlobalOffsets"),
            mkBinding(3u, DescriptorType::StorageBuffer, kShaderStageCompute, "OutIndices"),
        };
        m_RadixScatterSet0.layout = scatterLayout;

        ComputePipelineDesc cp{};
        cp.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(scatterSpv));
        cp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(scatterLayout));
        cp.PushConstants.Size = sizeof(SplatRadixPushConstantsCPU);
        cp.PushConstants.StageMask = kShaderStageCompute;
        cp.DebugName = "GaussianSplat.RadixScatter";
        m_RadixScatterPipeline = device->InternComputePipeline(std::move(cp));
    }

    std::vector<uint8_t> vertSpv = Utils::TryLoadShaderFile("Shaders/splat_render.vert.spv");
    std::vector<uint8_t> fragSpv = Utils::TryLoadShaderFile("Shaders/splat_render.frag.spv");
    if (!vertSpv.empty() && !fragSpv.empty())
    {
        DescriptorSetLayoutDesc renderLayout{};
        renderLayout.debugName = "GaussianSplat.Render.Set0";
        renderLayout.bindings = {
            mkBinding(0u, DescriptorType::StorageBuffer, kShaderStageVertex, "ProjectedSplats"),
            mkBinding(1u, DescriptorType::StorageBuffer, kShaderStageVertex, "SortedIndices"),
            mkBinding(2u, DescriptorType::CombinedImageSampler, kShaderStageFragment, "uSceneDepth", true),
        };
        m_RenderSet0.layout = renderLayout;

        GraphicsPipelineDesc gp{};
        gp.Kind = GraphicsPipelineKind::VertexFragment;
        gp.VertexShader = std::make_shared<const std::vector<uint8_t>>(std::move(vertSpv));
        gp.PixelShader = std::make_shared<const std::vector<uint8_t>>(std::move(fragSpv));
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

    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("GaussianSplat.DepthPointClamp"));
}

void GaussianSplattingNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& /*ctx*/)
{
    if (auto* device = instance.GetRenderServices().GetDevice())
        EnsureResources(device);
}

void GaussianSplattingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    bool hasSplats = !m_Cloud.Empty();
    if (!hasSplats)
    {
        for (const auto& sub : ahead.Services.GetWorldGaussianSplats(ahead.View.worldId))
        {
            if (sub.Cloud && !sub.Cloud->Empty())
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
    if (m_ProjectPipeline.IsValid())
        device->RequestComputePipeline(m_ProjectPipeline);
    if (m_RadixHistPipeline.IsValid())
        device->RequestComputePipeline(m_RadixHistPipeline);
    if (m_RadixScanPipeline.IsValid())
        device->RequestComputePipeline(m_RadixScanPipeline);
    if (m_RadixScatterPipeline.IsValid())
        device->RequestComputePipeline(m_RadixScatterPipeline);
    if (m_RenderPipeline.IsValid())
    {
        if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputKey))
            device->RequestGraphicsPipeline(m_RenderPipeline, *key);
    }
}

void GaussianSplattingNode::DeclareForView(ViewDeclare& d)
{
    const auto worldSplats = d.Services.GetWorldGaussianSplats(d.View.worldId);
    size_t totalSplats = m_Cloud.Splats.size();
    for (const auto& sub : worldSplats)
    {
        if (sub.Cloud)
            totalSplats += sub.Cloud->Splats.size();
    }

    if (totalSplats == 0u)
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

    if (!HasGpuPipelines() || !m_PointSampler.IsValid())
        return;

    const uint32_t rawCount = static_cast<uint32_t>(totalSplats);
    const uint32_t numGroups = std::max(1u, (rawCount + 127u) / 128u);
    const size_t rawBytes = static_cast<size_t>(rawCount) * sizeof(GaussianRawGPU);
    const size_t shRestBytes = static_cast<size_t>(rawCount) * 12u * sizeof(Mathematics::Vector4);
    const size_t projBytes = static_cast<size_t>(rawCount) * sizeof(ProjectedSplatGPU);
    const size_t sortedBytes = static_cast<size_t>(rawCount) * sizeof(uint32_t);
    const size_t histBytes = static_cast<size_t>(numGroups) * 16u * sizeof(uint32_t);

    const auto rawUpload = d.Frame.AllocUpload(rawBytes, 16u);
    const auto shRestUpload = d.Frame.AllocUpload(shRestBytes, 16u);
    const auto sortedUpload = d.Frame.AllocUpload(sortedBytes, 16u);
    if (!rawUpload.Valid() || !shRestUpload.Valid() || !sortedUpload.Valid())
        return;

    const Mathematics::Vector3 originSectorWS = SectorToWorld(
        Mathematics::Vector3Int{cam->renderOriginSector[0], cam->renderOriginSector[1], cam->renderOriginSector[2]});
    const glm::mat4 originShift =
        glm::translate(glm::mat4(1.0f), glm::vec3(-originSectorWS.x, -originSectorWS.y, -originSectorWS.z));

    std::vector<SplatRegionGPU> gpuRegions;
    gpuRegions.reserve(1u + worldSplats.size());
    gpuRegions.push_back(SplatRegionGPU{Mathematics::Matrix4x4(originShift),
                                        Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f}});

    auto* rawDst = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
    auto* shRestDst = static_cast<Mathematics::Vector4*>(shRestUpload.Ptr);
    std::memset(shRestDst, 0, shRestBytes);
    uint32_t writeCursor = 0u;
    uint32_t maxShDegree = m_Cloud.ShDegree;

    auto writeShRest = [&](uint32_t dstIdx, const std::array<float32, 45>& rest)
    {
        Mathematics::Vector4* base = shRestDst + static_cast<size_t>(dstIdx) * 12u;
        std::memcpy(base, rest.data(), sizeof(float32) * 45u);
    };

    for (const auto& g : m_Cloud.Splats)
    {
        const auto& q = g.Rotation.GetGLM();
        rawDst[writeCursor].PosOpacity = Mathematics::Vector4{g.Position.x, g.Position.y, g.Position.z, g.Opacity};
        rawDst[writeCursor].ScalePad =
            Mathematics::Vector4{g.Scale.x, g.Scale.y, g.Scale.z, std::bit_cast<float>(0u)};
        rawDst[writeCursor].RotQuat = Mathematics::Vector4{q.w, q.x, q.y, q.z};
        rawDst[writeCursor].ShDcPad = Mathematics::Vector4{g.ShDc.x, g.ShDc.y, g.ShDc.z, 0.0f};
        writeShRest(writeCursor, g.ShRest);
        ++writeCursor;
    }

    for (const auto& sub : worldSplats)
    {
        if (!sub.Cloud || sub.Cloud->Empty())
            continue;
        maxShDegree = std::max(maxShDegree, std::min(sub.Cloud->ShDegree, sub.MaxShDegree));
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

        const size_t regionCountForSub =
            (regions && !regions->Regions.empty()) ? regions->Regions.size() : 1u;

        for (size_t splatIdx = 0u; splatIdx < sub.Cloud->Splats.size(); ++splatIdx)
        {
            const auto& g = sub.Cloud->Splats[splatIdx];
            const auto& q = g.Rotation.GetGLM();
            uint32_t localRegion = 0u;
            if (regions && splatIdx < regions->SplatRegionIds.size() &&
                regions->SplatRegionIds[splatIdx] < regionCountForSub)
            {
                localRegion = regions->SplatRegionIds[splatIdx];
            }
            const uint32_t globalRegion = baseRegion + localRegion;
            rawDst[writeCursor].PosOpacity =
                Mathematics::Vector4{g.Position.x, g.Position.y, g.Position.z, g.Opacity};
            rawDst[writeCursor].ScalePad =
                Mathematics::Vector4{g.Scale.x, g.Scale.y, g.Scale.z, std::bit_cast<float>(globalRegion)};
            rawDst[writeCursor].RotQuat = Mathematics::Vector4{q.w, q.x, q.y, q.z};
            rawDst[writeCursor].ShDcPad = Mathematics::Vector4{g.ShDc.x, g.ShDc.y, g.ShDc.z, 0.0f};
            writeShRest(writeCursor, g.ShRest);
            ++writeCursor;
        }
    }

    const size_t regionsBytes = gpuRegions.size() * sizeof(SplatRegionGPU);
    const auto regionsUpload = d.Frame.AllocUpload(regionsBytes, 16u);
    if (!regionsUpload.Valid())
        return;
    std::memcpy(regionsUpload.Ptr, gpuRegions.data(), regionsBytes);

    auto* sortedDst = static_cast<uint32_t*>(sortedUpload.Ptr);
    for (uint32_t i = 0u; i < rawCount; ++i)
        sortedDst[i] = i;

    auto makeStorageDesc = [](size_t size, size_t stride, uint32_t extraUsage, const char* name)
    {
        BufferDesc bd{};
        bd.size = size;
        bd.stride = stride;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage) | extraUsage;
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = name;
        return bd;
    };

    const auto rawBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.Raw").c_str(),
        makeStorageDesc(rawBytes, sizeof(GaussianRawGPU), static_cast<uint32_t>(BufferUsage::TransferDst),
                        "GaussianSplat.Raw"));
    const auto shRestBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.ShRest").c_str(),
        makeStorageDesc(shRestBytes, sizeof(Mathematics::Vector4), static_cast<uint32_t>(BufferUsage::TransferDst),
                        "GaussianSplat.ShRest"));
    const auto regionsBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.Regions").c_str(),
        makeStorageDesc(regionsBytes, sizeof(SplatRegionGPU), static_cast<uint32_t>(BufferUsage::TransferDst),
                        "GaussianSplat.Regions"));
    const auto projBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.Proj").c_str(),
        makeStorageDesc(projBytes, sizeof(ProjectedSplatGPU), 0u, "GaussianSplat.Proj"));
    const auto sortedABuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.SortedA").c_str(),
        makeStorageDesc(sortedBytes, sizeof(uint32_t), static_cast<uint32_t>(BufferUsage::TransferDst),
                        "GaussianSplat.SortedA"));
    const auto sortedBBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.SortedB").c_str(),
        makeStorageDesc(sortedBytes, sizeof(uint32_t), 0u, "GaussianSplat.SortedB"));
    const auto histBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.RadixHist").c_str(),
        makeStorageDesc(histBytes, sizeof(uint32_t), 0u, "GaussianSplat.RadixHist"));
    if (!rawBuf.IsValid() || !shRestBuf.IsValid() || !regionsBuf.IsValid() || !projBuf.IsValid() ||
        !sortedABuf.IsValid() || !sortedBBuf.IsValid() || !histBuf.IsValid())
        return;

    d.Frame.AddPass(
        d.PassName("GaussianSplatUpload").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Write(rawBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(shRestBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(regionsBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(sortedABuf, RenderGraph::RGBufferWrite::CopyDst);
        },
        [rawUpload, shRestUpload, regionsUpload, sortedUpload, rawBuf, shRestBuf, regionsBuf, sortedABuf,
         rawBytes, shRestBytes, regionsBytes, sortedBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rawBuf), rawBytes, rawUpload.Offset, 0u);
            ctx.Cmd->CopyBuffer(shRestUpload.Buffer, ctx.GetBuffer(shRestBuf), shRestBytes, shRestUpload.Offset, 0u);
            ctx.Cmd->CopyBuffer(regionsUpload.Buffer, ctx.GetBuffer(regionsBuf), regionsBytes,
                                regionsUpload.Offset, 0u);
            ctx.Cmd->CopyBuffer(sortedUpload.Buffer, ctx.GetBuffer(sortedABuf), sortedBytes,
                                sortedUpload.Offset, 0u);
        });

    const auto paramsUpload = d.Frame.AllocUpload(sizeof(SplatProjectParamsUBO), 256u);
    if (!paramsUpload.Valid())
        return;

    const Mathematics::Vector3 eyeRel = Engine::Renderer::CameraEyeRelativeToOrigin(*cam);
    auto* projParams = static_cast<SplatProjectParamsUBO*>(paramsUpload.Ptr);
    projParams->ViewMatrix = cam->viewRel;
    projParams->ProjMatrix = cam->proj;
    projParams->ViewportSize =
        Mathematics::Vector2{static_cast<float>(td.Width), static_cast<float>(td.Height)};
    projParams->NearZ = m_NearZ;
    projParams->SplatCount = rawCount;
    projParams->CameraPosWS = Mathematics::Vector4{eyeRel.x, eyeRel.y, eyeRel.z, 0.0f};
    projParams->ShDegree = std::min(maxShDegree, 3u);
    projParams->RegionCount = static_cast<uint32_t>(gpuRegions.size());

    const auto& shadowSettings = d.Services.GetWorldShadowSettings(d.View.worldId);
    auto* wdf = d.Services.GetFeature<WorldDistanceFieldFeature>();
    IDevice* device = d.Services.GetDevice();
    WdfViewClipmapRG wdfClipmap{};
    if (wdf && device && shadowSettings.DistanceFieldShadows)
    {
        if (const auto towardLight = TowardShadowCastingPrimaryDirectional(d.Services.GetWorldLights(d.View.worldId)))
        {
            const Mathematics::Vector3 focusPos{cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z};
            wdfClipmap = wdf->EnsureViewClipmap(d.Frame, *device, d.View.worldId, static_cast<uint32_t>(d.View.id),
                                                focusPos, shadowSettings.DistanceFieldShadowMaxDistance);
            if (wdfClipmap.IsValid())
            {
                const Mathematics::Vector3 originWS = SectorToWorld(CameraRenderOriginSector(*cam));
                const Mathematics::Vector3 sunDir =
                    Mathematics::Vector3{towardLight->v[0], towardLight->v[1], towardLight->v[2]}.NormalizeOr({0.0f, 1.0f, 0.0f});
                projParams->RenderOriginWS = Mathematics::Vector4{originWS.x, originWS.y, originWS.z, 0.0f};
                projParams->WdfSunDirAndTanAngle =
                    Mathematics::Vector4{sunDir.x, sunDir.y, sunDir.z,
                                         std::clamp(shadowSettings.DistanceFieldShadowSoftness, 0.005f, 0.5f)};
                projParams->WdfParams =
                    Mathematics::Vector4{static_cast<float>(wdfClipmap.Resolution),
                                         static_cast<float>(wdfClipmap.CascadeCount),
                                         wdfClipmap.MaxDistance,
                                         std::clamp(shadowSettings.DistanceFieldShadowMaxDistance, 4.0f, 256.0f)};
            }
        }
    }
    const bool hasWdf = wdfClipmap.IsValid();
    const RenderGraph::RGBuffer wdfCasBuf = hasWdf ? wdfClipmap.CascadesBuf : regionsBuf;
    const RenderGraph::RGBuffer wdfDfBuf = hasWdf ? wdfClipmap.DistanceFieldBuf : regionsBuf;

    const ComputePipelineId projPipeId = m_ProjectPipeline;
    const DescriptorSetDesc projSet0 = m_ProjectSet0;
    d.Frame.AddComputePass(
        d.PassName("GaussianSplatProject").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(projPipeId);
            p.Read(rawBuf, RenderGraph::RGBufferRead::Storage);
            p.Read(shRestBuf, RenderGraph::RGBufferRead::Storage);
            p.Read(regionsBuf, RenderGraph::RGBufferRead::Storage);
            if (hasWdf)
            {
                p.Read(wdfCasBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(wdfDfBuf, RenderGraph::RGBufferRead::Storage);
            }
            p.Write(projBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [rawBuf, shRestBuf, regionsBuf, wdfCasBuf, wdfDfBuf, projBuf, rawBytes, shRestBytes, regionsBytes, projBytes,
         rawCount, projPipeId, projSet0, paramsUpload](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            if (!dev || !ctx.Cmd)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(projPipeId);
            if (!pipe.IsValid())
                return;
            auto ds = dev->CreateDescriptorSet(projSet0);
            if (!ds.IsValid())
                return;
            dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(rawBuf), 0u, rawBytes);
            dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(projBuf), 0u, projBytes);
            dev->UpdateBufferBinding(ds, 2u, paramsUpload.Buffer, paramsUpload.Offset,
                                     sizeof(SplatProjectParamsUBO));
            dev->UpdateStorageBufferBinding(ds, 3u, ctx.GetBuffer(shRestBuf), 0u, shRestBytes);
            dev->UpdateStorageBufferBinding(ds, 4u, ctx.GetBuffer(regionsBuf), 0u, regionsBytes);
            dev->UpdateStorageBufferBinding(ds, 5u, ctx.GetBuffer(wdfCasBuf), 0u, 0u);
            dev->UpdateStorageBufferBinding(ds, 6u, ctx.GetBuffer(wdfDfBuf), 0u, 0u);
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((rawCount + 127u) / 128u, 1u, 1u);
        });

    const ComputePipelineId histPipeId = m_RadixHistPipeline;
    const ComputePipelineId scanPipeId = m_RadixScanPipeline;
    const ComputePipelineId scatterPipeId = m_RadixScatterPipeline;
    const DescriptorSetDesc histSet0 = m_RadixHistSet0;
    const DescriptorSetDesc scanSet0 = m_RadixScanSet0;
    const DescriptorSetDesc scatterSet0 = m_RadixScatterSet0;
    const SplatRadixScanPushConstantsCPU scanPc{numGroups * 16u};

    for (uint32_t pass = 0u; pass < 4u; ++pass)
    {
        const RenderGraph::RGBuffer inBuf = ((pass & 1u) == 0u) ? sortedABuf : sortedBBuf;
        const RenderGraph::RGBuffer outBuf = ((pass & 1u) == 0u) ? sortedBBuf : sortedABuf;
        const SplatRadixPushConstantsCPU radixPc{pass * 4u, rawCount, numGroups, 0u};

        const std::string histPass = d.PassName("GaussianSplatRadixHist.") + std::to_string(pass);
        d.Frame.AddComputePass(
            histPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(histPipeId);
                p.Read(projBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(inBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(histBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(histBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [projBuf, inBuf, histBuf, projBytes, sortedBytes, histBytes, numGroups, radixPc,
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
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(projBuf), 0u, projBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(inBuf), 0u, sortedBytes);
                dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(histBuf), 0u, histBytes);
                cl->SetPipeline(pipe);
                cl->SetPushConstants(radixPc);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(numGroups, 1u, 1u);
            });

        const std::string scanPass = d.PassName("GaussianSplatRadixScan.") + std::to_string(pass);
        d.Frame.AddComputePass(
            scanPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(scanPipeId);
                p.Read(histBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(histBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [histBuf, histBytes, scanPc, scanPipeId, scanSet0](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(scanPipeId);
                if (!pipe.IsValid())
                    return;
                auto ds = dev->CreateDescriptorSet(scanSet0);
                if (!ds.IsValid())
                    return;
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(histBuf), 0u, histBytes);
                cl->SetPipeline(pipe);
                cl->SetPushConstants(scanPc);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(1u, 1u, 1u);
            });

        const std::string scatterPass = d.PassName("GaussianSplatRadixScatter.") + std::to_string(pass);
        d.Frame.AddComputePass(
            scatterPass.c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(scatterPipeId);
                p.Read(projBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(inBuf, RenderGraph::RGBufferRead::Storage);
                p.Read(histBuf, RenderGraph::RGBufferRead::Storage);
                p.Write(outBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [projBuf, inBuf, histBuf, outBuf, projBytes, sortedBytes, histBytes, numGroups, radixPc,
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
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(projBuf), 0u, projBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(inBuf), 0u, sortedBytes);
                dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(histBuf), 0u, histBytes);
                dev->UpdateStorageBufferBinding(ds, 3u, ctx.GetBuffer(outBuf), 0u, sortedBytes);
                cl->SetPipeline(pipe);
                cl->SetPushConstants(radixPc);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(numGroups, 1u, 1u);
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
            if (depth.IsValid())
                p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.AttachColor(0u, target,
                          {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
        },
        [projBuf, sortedBuf, depth, fallbackDepth, pointSampler, projBytes, sortedBytes, rawCount, width, height,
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
            cl->Draw(4u, rawCount, 0u, 0u);
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
