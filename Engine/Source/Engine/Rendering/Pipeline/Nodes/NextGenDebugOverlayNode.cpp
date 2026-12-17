#include "Engine/Rendering/Pipeline/Nodes/NextGenDebugOverlayNode.h"

#include "Engine/Rendering/Pipeline/Features/NextGenDebugOverlayFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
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
    if (!device || ahead.View.worldPaused || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u ||
        Passes::GetNextGenDebugView() == Passes::NextGenDebugView::Off)
    {
        return;
    }
    ahead.Services.EnsureFeature<NextGenDebugOverlayFeature>().RequestPipelinesAhead(*device);
}

void NextGenDebugOverlayNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture sceneColor = d.ResolveTexture(m_InputKey);
    if (!sceneColor.IsValid())
        return;

    const Passes::NextGenDebugView mode = Passes::GetNextGenDebugView();
    IDevice* device = d.Services.GetDevice();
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
