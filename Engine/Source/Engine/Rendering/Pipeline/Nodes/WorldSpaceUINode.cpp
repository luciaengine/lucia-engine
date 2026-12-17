#include "Engine/Rendering/Pipeline/Nodes/WorldSpaceUINode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

struct WorldSpaceUIParamsUBO
{
    Mathematics::Matrix4x4 ViewProjRel;
    Mathematics::Vector4 CenterRelWidth;
    Mathematics::Vector4 RightHeight;
    Mathematics::Vector4 UpLit;
    Mathematics::Vector4 TintOpacity;
    Mathematics::Vector4 ViewportSizePad;
};
static_assert(sizeof(WorldSpaceUIParamsUBO) == 144u,
              "Must match WorldSpaceUIParams in world_space_ui.vert/.frag");

} // namespace

WorldSpaceUINode::~WorldSpaceUINode()
{
    if (!m_Device)
        return;
    if (m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
    if (m_PointSampler.IsValid())
        m_Device->DestroySampler(m_PointSampler);
}

bool WorldSpaceUINode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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
        m_Enabled = j.value("enabled", true);
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("Invalid WorldSpaceUI settings: ") + e.what();
        return false;
    }
    return true;
}

void WorldSpaceUINode::EnsureResources(IDevice* device)
{
    if (!device || m_LoadAttempted)
        return;
    m_LoadAttempted = true;
    m_Device = device;

    if (device->PreferredShaderSource() != ShaderSourceKind::SpirV)
        return;

    std::vector<uint8_t> vs = Utils::TryLoadShaderFile("Shaders/world_space_ui.vert.spv");
    std::vector<uint8_t> fs = Utils::TryLoadShaderFile("Shaders/world_space_ui.frag.spv");
    if (vs.empty() || fs.empty())
        return;

    auto mkBinding = [](uint32_t binding, DescriptorType type, uint32_t stages, bool filterable, const char* name)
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

    DescriptorSetLayoutDesc set0{};
    set0.debugName = "WorldSpaceUI.Set0";
    set0.bindings = {
        mkBinding(0u, DescriptorType::UniformBuffer, kShaderStageVertex | kShaderStageFragment, false,
                  "WorldSpaceUIParams"),
        mkBinding(1u, DescriptorType::CombinedImageSampler, kShaderStageFragment, true, "uPanelTex"),
        mkBinding(2u, DescriptorType::CombinedImageSampler, kShaderStageFragment, true, "uSceneDepth"),
    };
    m_Set0.layout = set0;

    GraphicsPipelineDesc gp{};
    gp.Kind = GraphicsPipelineKind::VertexFragment;
    gp.VertexShader = std::make_shared<const std::vector<uint8_t>>(std::move(vs));
    gp.PixelShader = std::make_shared<const std::vector<uint8_t>>(std::move(fs));
    gp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
    gp.Topology = PrimitiveTopology::TriangleStrip;
    gp.Rasterization.cullMode = CullModeFlagBits::None;
    gp.DepthStencil.depthTestEnable = false;
    gp.DepthStencil.depthWriteEnable = false;

    ColorBlendAttachmentState blend{};
    blend.blendEnable = true;
    blend.srcColorBlendFactor = BlendFactor::SrcAlpha;
    blend.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
    blend.colorBlendOp = BlendOp::Add;
    blend.srcAlphaBlendFactor = BlendFactor::One;
    blend.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
    blend.alphaBlendOp = BlendOp::Add;
    gp.ColorBlend.attachments = {blend};
    gp.DebugName = "WorldSpaceUI";
    m_Pipeline = device->InternGraphicsPipeline(std::move(gp));

    if (!m_LinearSampler.IsValid())
        m_LinearSampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("WorldSpaceUI.LinearClamp"));
    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("WorldSpaceUI.PointClamp"));
}

void WorldSpaceUINode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& /*ctx*/)
{
    if (auto* dev = instance.GetRenderServices().GetDevice())
        EnsureResources(dev);
}

void WorldSpaceUINode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    if (!m_Enabled || ahead.Services.GetWorldSpaceUIQuads(ahead.View.worldId).empty() ||
        !ahead.Services.Views().FindCameraData(ahead.View.cameraId))
    {
        return;
    }
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    EnsureResources(device);
    if (m_Pipeline.IsValid())
    {
        if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputKey))
            device->RequestGraphicsPipeline(m_Pipeline, *key);
    }
}

void WorldSpaceUINode::DeclareForView(ViewDeclare& d)
{
    if (!m_Enabled || !m_Pipeline.IsValid() || !m_LinearSampler.IsValid() || !m_PointSampler.IsValid())
        return;

    const std::vector<WorldSpaceUIQuadSubmission> quads = d.Services.GetWorldSpaceUIQuads(d.View.worldId);
    if (quads.empty())
        return;

    const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    const RenderGraph::RGTexture target = d.ResolveTexture(m_OutputKey);
    if (!cam || !target.IsValid())
        return;

    const auto& td = d.Frame.Graph().ResourceDesc(target.Id);
    if (td.Width == 0u || td.Height == 0u)
        return;

    RenderGraph::RGTexture depth = d.ResolveTexture(Names::View::DepthResolved);
    if (!depth.IsValid())
        depth = d.ResolveTexture(Names::View::DepthResolvedPostOcean);

    const Mathematics::Vector3 originSectorWS = SectorToWorld(
        Mathematics::Vector3Int{cam->renderOriginSector[0], cam->renderOriginSector[1], cam->renderOriginSector[2]});

    struct PreparedQuad
    {
        RenderGraph::RGTexture PanelRG{};
        TextureHandle PanelHandle{};
        RenderGraph::RGUploadRing::Alloc ParamsUpload{};
    };

    std::vector<PreparedQuad> prepared;
    prepared.reserve(quads.size());

    for (size_t i = 0; i < quads.size(); ++i)
    {
        const WorldSpaceUIQuadSubmission& q = quads[i];
        if (q.WidthMeters <= 0.0f || q.HeightMeters <= 0.0f)
            continue;

        RenderGraph::RGTexture panelRG{};
        TextureHandle panelHandle = q.PanelTexture;

        if (!panelHandle.IsValid())
        {
            if (!q.RenderPanelFn)
                continue;

            TextureDesc panelDesc{};
            panelDesc.width = std::clamp(q.PixelWidth, 16u, 4096u);
            panelDesc.height = std::clamp(q.PixelHeight, 16u, 4096u);
            panelDesc.depth = 1u;
            panelDesc.mipLevels = 1u;
            panelDesc.arrayLayers = 1u;
            panelDesc.sampleCount = 1u;
            panelDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
            panelDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
            panelDesc.debugName = "WorldSpaceUI.PanelRT";
            const std::string panelName =
                "WorldSpaceUI.Panel." + std::to_string(q.EntityBits ^ q.OwnerToken);
            bool needsFreshInit = false;
            panelRG = d.Frame.ImportPersistentTexture(panelName.c_str(), panelDesc, &needsFreshInit);
            if (!panelRG.IsValid())
                continue;
            if (q.PanelDirty || needsFreshInit)
            {
                if (!q.RenderPanelFn(d.Frame, panelRG))
                    continue;
                d.Frame.MarkPersistentTextureInitialized(panelRG);
            }
        }

        const auto upload = d.Frame.AllocUpload(sizeof(WorldSpaceUIParamsUBO), 256u);
        if (!upload.Valid())
            continue;

        const Mathematics::Vector3 centerRel{
            static_cast<float>(q.CenterWS.X) - originSectorWS.x,
            static_cast<float>(q.CenterWS.Y) - originSectorWS.y,
            static_cast<float>(q.CenterWS.Z) - originSectorWS.z,
        };
        const Mathematics::Vector3 rightDir = q.RightDirWS.NormalizeOr(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
        const Mathematics::Vector3 upDir = q.UpDirWS.NormalizeOr(Mathematics::Vector3{0.0f, 1.0f, 0.0f});

        auto* ubo = static_cast<WorldSpaceUIParamsUBO*>(upload.Ptr);
        ubo->ViewProjRel = cam->viewProjRel;
        ubo->CenterRelWidth = Mathematics::Vector4{centerRel.x, centerRel.y, centerRel.z, q.WidthMeters};
        ubo->RightHeight = Mathematics::Vector4{rightDir.x, rightDir.y, rightDir.z, q.HeightMeters};
        ubo->UpLit = Mathematics::Vector4{upDir.x, upDir.y, upDir.z, q.Lit ? 1.0f : 0.0f};
        ubo->TintOpacity = q.TintOpacity;
        ubo->ViewportSizePad = Mathematics::Vector4{static_cast<float>(td.Width), static_cast<float>(td.Height),
                                                    0.0f, 0.0f};

        prepared.push_back(PreparedQuad{panelRG, panelHandle, upload});
    }

    if (prepared.empty())
        return;

    const GraphicsPipelineId pipeId = m_Pipeline;
    const DescriptorSetDesc set0Desc = m_Set0;
    const SamplerHandle linearSampler = m_LinearSampler;
    const SamplerHandle pointSampler = m_PointSampler;
    const TextureHandle fallbackDepth = d.Services.GetAreaShadowFallbackTexture();
    const uint32_t width = td.Width;
    const uint32_t height = td.Height;

    d.Frame.AddPass(
        d.PassName("WorldSpaceUIDraw").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(pipeId);
            for (const auto& pq : prepared)
            {
                if (pq.PanelRG.IsValid())
                    p.Read(pq.PanelRG, RenderGraph::RGTextureRead::Sampled);
            }
            if (depth.IsValid())
                p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.AttachColor(0u, target,
                          {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
        },
        [prepared = std::move(prepared), depth, fallbackDepth, pipeId, set0Desc, linearSampler, pointSampler, width,
         height](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
            if (!pipe.IsValid())
                return;

            const TextureHandle depthTex = depth.IsValid() ? ctx.GetTexture(depth) : fallbackDepth;
            if (!depthTex.IsValid())
                return;

            cl->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
            cl->SetScissor(0, 0, width, height);
            cl->SetPipeline(pipe);

            for (const auto& pq : prepared)
            {
                const TextureHandle panelTex = pq.PanelRG.IsValid() ? ctx.GetTexture(pq.PanelRG) : pq.PanelHandle;
                if (!panelTex.IsValid())
                    continue;
                auto ds = dev->CreateDescriptorSet(set0Desc);
                if (!ds.IsValid())
                    continue;
                dev->UpdateBufferBinding(ds, 0u, pq.ParamsUpload.Buffer, pq.ParamsUpload.Offset,
                                         sizeof(WorldSpaceUIParamsUBO));
                dev->UpdateCombinedImageSamplers(ds, 1u, std::vector<TextureHandle>{panelTex},
                                                 std::vector<SamplerHandle>{linearSampler});
                dev->UpdateCombinedImageSamplers(ds, 2u, std::vector<TextureHandle>{depthTex},
                                                 std::vector<SamplerHandle>{pointSampler});
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Draw(4u, 1u, 0u, 0u);
            }
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
