#include "Engine/Rendering/Pipeline/Nodes/SurfaceBlendNode.h"

#include "Engine/Rendering/ExposureReadbackFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool SurfaceBlendNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("surfaceId") && j["surfaceId"].is_string())
            m_SurfaceIdKey = j["surfaceId"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("forceEnabled") && j["forceEnabled"].is_boolean())
            m_ForceEnabled = j["forceEnabled"].get<bool>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("SurfaceBlend node JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void SurfaceBlendNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    const PostProcessSettings pp =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    auto& feature = ahead.Services.EnsureFeature<SurfaceBlendFeature>();
    if (!m_ForceEnabled && !feature.ShouldRunForView(ahead.View.worldId, pp))
        return;
    feature.RequestPipelinesAhead(*device, ahead.DepthSampleCount(),
                                  Passes::GetClusterLodMode() != Passes::ClusterLodMode::Off);
}

void SurfaceBlendNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const PostProcessSettings pp =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    auto& feature = d.Services.EnsureFeature<SurfaceBlendFeature>();
    if (!m_ForceEnabled && !feature.ShouldRunForView(d.View.worldId, pp))
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture depth = d.ResolveTexture(m_DepthKey);
    const RenderGraph::RGTexture surfaceId = d.ResolveTexture(m_SurfaceIdKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || !depth.IsValid() || !surfaceId.IsValid())
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    const auto& srcDesc = d.Frame.Graph().ResourceDesc(source.Id);
    if (srcDesc.Width == 0u || srcDesc.Height == 0u)
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    // Terrain edits can activate blending between prewarm and draw.
    // Keep the original color until every pass that writes the replacement can run.
    if (d.View.purpose == ViewPurpose::EditorScene && device->BuildsPipelineRequestsOffCallingThread())
    {
        const auto state = feature.RequestPipelinesAhead(*device, d.Frame.Graph().ResourceDesc(surfaceId.Id).SampleCount);
        if (state == PipelineBuildState::Pending)
            d.Services.Views().RequestViewFrame(d.View.id);
        if (state != PipelineBuildState::Warm)
        {
            if (m_OutputKey != m_InputKey)
                d.PublishTexture(m_OutputKey, source);
            return;
        }
    }

    const CameraData camera =
        d.Services.Views().ResolveJitteredCameraData(d.View.id, d.Frame.FrameIndex(), srcDesc.Width, srcDesc.Height);
    const Mathematics::Matrix4x4 invViewProj = Mathematics::Inverse(camera.viewProjRel);
    // viewProjRel transforms from sector-relative world space (not camera-relative space):
    // add the active render-origin sector offset so reconstructed world-space noise stays
    // strictly world-locked and invariant under camera motion.
    const Mathematics::Vector3 renderOriginWorld =
        (camera.renderOriginSector[3] != 0)
            ? SectorToWorld(Mathematics::Vector3Int(camera.renderOriginSector[0], camera.renderOriginSector[1],
                                                    camera.renderOriginSector[2]))
            : Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    // Compute the exact display-referred scale in `source`'s exposure space so debug
    // visualizations (Preset+Seam Map, Heatmap, Split divider) stay vivid and crisp
    // under both fixed EV and AutoExposure, whether `source` is pre-exposed or not.
    float effectiveExposure = std::max(pp.Exposure, 1e-6f);
    float viewPreExposure = 1.0f;
    if (auto* readback = d.Services.GetFeature<ExposureReadbackFeature>())
    {
        readback->SetReadbackEnabled(d.View.id, true);
        float adapted = 0.0f;
        if (pp.IsAutoExposureActive() && readback->TryResolveAdaptedExposure(d.View.id, adapted) && adapted > 1e-6f)
            effectiveExposure = adapted;
        if (d.IsPreExposed(source))
        {
            float pre = 1.0f;
            if (readback->TryResolvePreExposure(d.View.id, pre) && pre > 1e-6f)
                viewPreExposure = pre;
            else
                viewPreExposure = effectiveExposure;
        }
    }
    else if (d.IsPreExposed(source))
    {
        viewPreExposure = effectiveExposure;
    }
    const float debugDisplayScale = 1.4f * (viewPreExposure / effectiveExposure);
    const float jitterPhase = static_cast<float>(d.Frame.FrameIndex() & 63u);

    SurfaceBlendSettings settings = feature.ResolveEffectiveSettings(pp);
    if (m_ForceEnabled)
        settings.Enabled = true;

    const RenderGraph::RGTexture blended = feature.DeclareResolvePass(
        d.Frame, *device, source, depth, surfaceId, srcDesc.Width, srcDesc.Height,
        invViewProj, renderOriginWorld, debugDisplayScale, jitterPhase, settings);
    if (!blended.IsValid() || blended.Id == source.Id)
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    if (d.IsPreExposed(source))
        d.MarkPreExposed(blended);

    // When single-sample View.Color aliases SceneColor and transparent passes draw over View.Color
    // next, copy the blended opaque pixels back into View.Color so translucency composites cleanly
    // over the blended seams.
    if (d.Services.IsSortedTransparentActive(d.View.id) && d.ViewColor.IsValid() &&
        d.Frame.Graph().ResourceDesc(d.ViewColor.Id).SampleCount == 1u &&
        d.Frame.Graph().ResourceDesc(d.ViewColor.Id).Width == srcDesc.Width &&
        d.Frame.Graph().ResourceDesc(d.ViewColor.Id).Height == srcDesc.Height)
    {
        const RenderGraph::RGTexture dstColor = d.ViewColor;
        d.Frame.AddPass(
            d.PassName("SurfaceBlend.CopyToViewColor").c_str(), PassPhase::kDefault,
            [blended, dstColor](RenderGraph::RGPassBuilder& p) {
                p.Read(blended, RenderGraph::RGTextureRead::CopySrc);
                p.Write(dstColor, RenderGraph::RGTextureWrite::CopyDst);
            },
            [blended, dstColor](RenderGraph::RGContext& ctx) {
                if (!ctx.Cmd)
                    return;
                const TextureHandle srcTex = ctx.GetTexture(blended);
                const TextureHandle dstTex = ctx.GetTexture(dstColor);
                if (srcTex.IsValid() && dstTex.IsValid())
                    ctx.Cmd->CopyTexture(srcTex, dstTex);
            });
        d.PublishTexture(m_OutputKey, dstColor);
        d.PublishTexture(Names::View::EffectiveColor, dstColor);
        if (d.ViewResolve.IsValid())
            d.PublishTexture(Names::View::Resolve, dstColor);
        return;
    }

    d.PublishTexture(m_OutputKey, blended);
    d.PublishTexture(Names::View::EffectiveColor, blended);
    if (d.ViewResolve.IsValid())
        d.PublishTexture(Names::View::Resolve, blended);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
