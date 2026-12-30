#include "Engine/Rendering/Pipeline/Nodes/NextGenDebugOverlayNode.h"

#include "Engine/Rendering/Pipeline/Features/NextGenDebugOverlayFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool NextGenDebugOverlayNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void NextGenDebugOverlayNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    if (auto* wdf = ahead.Services.GetFeature<WorldDistanceFieldFeature>();
        wdf && wdf->GetDebugMode() != WdfDebugMode::Off && wdf->HasWorldData(ahead.View.worldId))
    {
        wdf->RequestPipelines(*device);
    }
    if (Passes::GetNextGenDebugView() == Passes::NextGenDebugView::Off)
        return;
    ahead.Services.EnsureFeature<NextGenDebugOverlayFeature>().RequestPipelinesAhead(*device);
}

void NextGenDebugOverlayNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture sceneColor = d.ResolveTexture(m_InputKey);
    if (!sceneColor.IsValid())
        return;

    IDevice* device = d.Services.GetDevice();
    if (auto* wdf = d.Services.GetFeature<WorldDistanceFieldFeature>();
        device && wdf && wdf->GetDebugMode() != WdfDebugMode::Off && wdf->HasWorldData(d.View.worldId) &&
        d.RenderWidth > 0u && d.RenderHeight > 0u)
    {
        RenderGraph::RGTexture depth = d.ResolveTexture(Names::View::DepthResolved);
        if (!depth.IsValid())
            depth = d.ViewDepthResolved;
        const RenderGraph::RGTexture gtao = d.ResolveTexture(Names::View::GTAO);
        if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId); cam && depth.IsValid())
        {
            const RenderGraph::RGTexture explicitOut =
                (m_OutputKey != m_InputKey) ? d.ResolveTexture(m_OutputKey) : RenderGraph::RGTexture{};
            const Mathematics::Vector3 focus{cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z};
            const RenderGraph::RGTexture out = wdf->DeclareDebugOverlay(
                d.Frame, *device, d.View.worldId, static_cast<uint32_t>(d.View.id), focus,
                Mathematics::Inverse(cam->viewProj), sceneColor, depth, gtao, d.RenderWidth, d.RenderHeight,
                explicitOut);
            if (out.IsValid() && d.IsPreExposed(sceneColor))
                d.MarkPreExposed(out);
            d.PublishTexture(m_OutputKey, out.IsValid() ? out : sceneColor);
            return;
        }
    }

    const Passes::NextGenDebugView mode = Passes::GetNextGenDebugView();
    if (mode == Passes::NextGenDebugView::Off || !device || d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        d.PublishTexture(m_OutputKey, sceneColor);
        return;
    }

    NextGenDebugOverlayInputs inputs{};
    inputs.SceneColor = sceneColor;
    inputs.VrsRateImage = d.ResolveTexture(Names::View::VRSRateImage);
    inputs.Depth = d.ResolveTexture(Names::View::DepthResolved);
    if (!inputs.Depth.IsValid())
        inputs.Depth = d.ViewDepthResolved;
    inputs.WorldPosDepth = d.ResolveTexture(Names::View::WorldPosDepth);
    inputs.WorldNormalRoughness = d.ResolveTexture(Names::View::WorldNormalRoughness);
    inputs.ReactiveMask = d.ResolveTexture(Names::View::ReactiveMask);
    inputs.RestirDirect = d.ResolveTexture("HDRRestirDirect");
    const PipelineBufferBindingRG clodVis = d.ResolveBuffer("ClusterLODVisBuffer");
    inputs.ClusterLodVisBuffer = clodVis.Graph;
    inputs.ClusterLodVisBufferBytes = clodVis.Size;
    const PipelineBufferBindingRG clodVisible = d.ResolveBuffer("ClusterLODVisible");
    inputs.ClusterLodVisibleBuffer = clodVisible.Graph;
    inputs.ClusterLodVisibleBufferBytes = clodVisible.Size;
    inputs.SplitPosition = Passes::GetNextGenDebugSplitPosition();
    inputs.IsolatedInstance = Passes::GetNextGenDebugIsolatedInstance();
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        inputs.InvViewProj = Mathematics::Inverse(cam->viewProjRel);
        inputs.CameraPosRel = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
    }
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;
    inputs.Mode = mode;

    const RenderGraph::RGTexture explicitOut =
        (m_OutputKey != m_InputKey) ? d.ResolveTexture(m_OutputKey) : RenderGraph::RGTexture{};
    auto& feature = d.Services.EnsureFeature<NextGenDebugOverlayFeature>();
    const RenderGraph::RGTexture out = feature.DeclarePass(d.Frame, *device, inputs, explicitOut);
    if (out.IsValid() && d.IsPreExposed(sceneColor))
        d.MarkPreExposed(out);
    d.PublishTexture(m_OutputKey, out.IsValid() ? out : sceneColor);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
