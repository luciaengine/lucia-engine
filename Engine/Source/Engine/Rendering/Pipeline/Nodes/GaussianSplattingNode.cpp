#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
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

struct SplatProjectParamsUBO
{
    Mathematics::Matrix4x4 ViewMatrix;
    Mathematics::Matrix4x4 ProjMatrix;
    Mathematics::Vector2 ViewportSize;
    float NearZ = 0.1f;
    uint32_t SplatCount = 0u;
};
static_assert(sizeof(SplatProjectParamsUBO) == 144u,
              "Must match SplatProjectParams in splat_project.comp");

struct SplatSortPushConstantsCPU
{
    uint32_t j = 1u;
    uint32_t k = 2u;
    uint32_t paddedCount = 2u;
    uint32_t rawCount = 0u;
};
static_assert(sizeof(SplatSortPushConstantsCPU) == 16u,
              "Must match SplatSortPC in splat_sort.comp");

struct SplatRenderPushConstantsCPU
{
    Mathematics::Vector2 ViewportSize;
};
static_assert(sizeof(SplatRenderPushConstantsCPU) == 8u,
              "Must match SplatRenderPC in splat_render.vert/.frag");

uint32_t NextPowerOfTwo(uint32_t n)
{
    uint32_t p = 2u;
    while (p < n && p < 0x80000000u)
        p <<= 1u;
    return p;
}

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
        };
        m_ProjectSet0.layout = projLayout;

        ComputePipelineDesc cp{};
        cp.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(compSpv));
        cp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(projLayout));
        cp.DebugName = "GaussianSplat.Project";
        m_ProjectPipeline = device->InternComputePipeline(std::move(cp));
    }

    std::vector<uint8_t> sortSpv = Utils::TryLoadShaderFile("Shaders/splat_sort.comp.spv");
    if (!sortSpv.empty())
    {
        DescriptorSetLayoutDesc sortLayout{};
        sortLayout.debugName = "GaussianSplat.Sort.Set0";
        sortLayout.bindings = {
            mkBinding(0u, DescriptorType::StorageBuffer, kShaderStageCompute, "ProjectedSplats"),
            mkBinding(1u, DescriptorType::StorageBuffer, kShaderStageCompute, "SortedIndices"),
        };
        m_SortSet0.layout = sortLayout;

        ComputePipelineDesc cp{};
        cp.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(sortSpv));
        cp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(sortLayout));
        cp.PushConstants.Size = sizeof(SplatSortPushConstantsCPU);
        cp.PushConstants.StageMask = kShaderStageCompute;
        cp.DebugName = "GaussianSplat.Sort";
        m_SortPipeline = device->InternComputePipeline(std::move(cp));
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
    if (m_SortPipeline.IsValid())
        device->RequestComputePipeline(m_SortPipeline);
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

    if (!m_ProjectPipeline.IsValid() || !m_SortPipeline.IsValid() || !m_RenderPipeline.IsValid() ||
        !m_PointSampler.IsValid())
        return;

    const uint32_t rawCount = static_cast<uint32_t>(totalSplats);
    const uint32_t paddedCount = NextPowerOfTwo(std::max(rawCount, 2u));
    const size_t rawBytes = static_cast<size_t>(rawCount) * sizeof(GaussianRawGPU);
    const size_t projBytes = static_cast<size_t>(rawCount) * sizeof(ProjectedSplatGPU);
    const size_t sortedBytes = static_cast<size_t>(paddedCount) * sizeof(uint32_t);

    const auto rawUpload = d.Frame.AllocUpload(rawBytes, 16u);
    const auto sortedUpload = d.Frame.AllocUpload(sortedBytes, 16u);
    if (!rawUpload.Valid() || !sortedUpload.Valid())
        return;

    const Mathematics::Vector3 originSectorWS = SectorToWorld(
        Mathematics::Vector3Int{cam->renderOriginSector[0], cam->renderOriginSector[1], cam->renderOriginSector[2]});

    auto* rawDst = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
    uint32_t writeCursor = 0u;
    for (const auto& g : m_Cloud.Splats)
    {
        const auto& q = g.Rotation.GetGLM();
        rawDst[writeCursor].PosOpacity = Mathematics::Vector4{
            g.Position.x - originSectorWS.x, g.Position.y - originSectorWS.y, g.Position.z - originSectorWS.z,
            g.Opacity};
        rawDst[writeCursor].ScalePad = Mathematics::Vector4{g.Scale.x, g.Scale.y, g.Scale.z, 0.0f};
        rawDst[writeCursor].RotQuat = Mathematics::Vector4{q.w, q.x, q.y, q.z};
        rawDst[writeCursor].ShDcPad = Mathematics::Vector4{g.ShDc.x, g.ShDc.y, g.ShDc.z, 0.0f};
        ++writeCursor;
    }

    for (const auto& sub : worldSplats)
    {
        if (!sub.Cloud || sub.Cloud->Empty())
            continue;
        const glm::mat4& wm = sub.WorldMatrix.GetGLM();
        const glm::vec3 c0(wm[0]);
        const glm::vec3 c1(wm[1]);
        const glm::vec3 c2(wm[2]);
        const float sx = std::max(glm::length(c0), 1.0e-5f);
        const float sy = std::max(glm::length(c1), 1.0e-5f);
        const float sz = std::max(glm::length(c2), 1.0e-5f);
        const glm::mat3 rotBasis(c0 / sx, c1 / sy, c2 / sz);
        const glm::quat worldRot = glm::quat_cast(rotBasis);

        for (const auto& g : sub.Cloud->Splats)
        {
            const glm::vec4 wp = wm * glm::vec4(g.Position.x, g.Position.y, g.Position.z, 1.0f);
            const glm::quat combinedRot = glm::normalize(worldRot * g.Rotation.GetGLM());
            rawDst[writeCursor].PosOpacity = Mathematics::Vector4{
                wp.x - originSectorWS.x, wp.y - originSectorWS.y, wp.z - originSectorWS.z,
                Math::Clamp01(g.Opacity * sub.OpacityScale)};
            rawDst[writeCursor].ScalePad =
                Mathematics::Vector4{g.Scale.x * sx, g.Scale.y * sy, g.Scale.z * sz, 0.0f};
            rawDst[writeCursor].RotQuat =
                Mathematics::Vector4{combinedRot.w, combinedRot.x, combinedRot.y, combinedRot.z};
            rawDst[writeCursor].ShDcPad = Mathematics::Vector4{g.ShDc.x, g.ShDc.y, g.ShDc.z, 0.0f};
            ++writeCursor;
        }
    }

    auto* sortedDst = static_cast<uint32_t*>(sortedUpload.Ptr);
    for (uint32_t i = 0u; i < paddedCount; ++i)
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
    const auto projBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.Proj").c_str(),
        makeStorageDesc(projBytes, sizeof(ProjectedSplatGPU), 0u, "GaussianSplat.Proj"));
    const auto sortedBuf = d.Frame.CreateBuffer(
        d.PassName("GaussianSplat.Sorted").c_str(),
        makeStorageDesc(sortedBytes, sizeof(uint32_t), static_cast<uint32_t>(BufferUsage::TransferDst),
                        "GaussianSplat.Sorted"));
    if (!rawBuf.IsValid() || !projBuf.IsValid() || !sortedBuf.IsValid())
        return;

    d.Frame.AddPass(
        d.PassName("GaussianSplatUpload").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Write(rawBuf, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(sortedBuf, RenderGraph::RGBufferWrite::CopyDst);
        },
        [rawUpload, sortedUpload, rawBuf, sortedBuf, rawBytes, sortedBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rawBuf), rawBytes, rawUpload.Offset, 0u);
            ctx.Cmd->CopyBuffer(sortedUpload.Buffer, ctx.GetBuffer(sortedBuf), sortedBytes,
                                sortedUpload.Offset, 0u);
        });

    const auto paramsUpload = d.Frame.AllocUpload(sizeof(SplatProjectParamsUBO), 256u);
    if (!paramsUpload.Valid())
        return;

    auto* projParams = static_cast<SplatProjectParamsUBO*>(paramsUpload.Ptr);
    projParams->ViewMatrix = cam->viewRel;
    projParams->ProjMatrix = cam->proj;
    projParams->ViewportSize =
        Mathematics::Vector2{static_cast<float>(td.Width), static_cast<float>(td.Height)};
    projParams->NearZ = m_NearZ;
    projParams->SplatCount = rawCount;

    const ComputePipelineId projPipeId = m_ProjectPipeline;
    const DescriptorSetDesc projSet0 = m_ProjectSet0;
    d.Frame.AddComputePass(
        d.PassName("GaussianSplatProject").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(projPipeId);
            p.Read(rawBuf, RenderGraph::RGBufferRead::Storage);
            p.Write(projBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [rawBuf, projBuf, rawBytes, projBytes, rawCount, projPipeId, projSet0, paramsUpload](
            RenderGraph::RGContext& ctx)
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
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((rawCount + 127u) / 128u, 1u, 1u);
        });

    const ComputePipelineId sortPipeId = m_SortPipeline;
    const DescriptorSetDesc sortSet0 = m_SortSet0;
    d.Frame.AddComputePass(
        d.PassName("GaussianSplatSort").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(sortPipeId);
            p.Read(projBuf, RenderGraph::RGBufferRead::Storage);
            p.Write(sortedBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [projBuf, sortedBuf, projBytes, sortedBytes, paddedCount, rawCount, sortPipeId, sortSet0](
            RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(sortPipeId);
            if (!pipe.IsValid())
                return;
            auto ds = dev->CreateDescriptorSet(sortSet0);
            if (!ds.IsValid())
                return;
            const BufferHandle sortedHw = ctx.GetBuffer(sortedBuf);
            dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(projBuf), 0u, projBytes);
            dev->UpdateStorageBufferBinding(ds, 1u, sortedHw, 0u, sortedBytes);
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);

            const uint32_t groups = (paddedCount + 127u) / 128u;
            for (uint32_t k = 2u; k <= paddedCount; k <<= 1u)
            {
                for (uint32_t j = k >> 1u; j >= 1u; j >>= 1u)
                {
                    const SplatSortPushConstantsCPU sortPc{j, k, paddedCount, rawCount};
                    cl->SetPushConstants(sortPc);
                    cl->Dispatch(groups, 1u, 1u);
                    cl->Barrier(ResourceBarrier::CreateBufferBarrier(sortedHw, ResourceState::UnorderedAccess,
                                                                     ResourceState::UnorderedAccess));
                }
            }
        });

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
