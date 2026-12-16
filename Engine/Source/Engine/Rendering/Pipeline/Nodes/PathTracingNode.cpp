#include "Engine/Rendering/Pipeline/Nodes/PathTracingNode.h"

#include "Engine/Rendering/PathTracingService.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

bool PathTracingNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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

void PathTracingNode::Declare(RenderPipelineInstance& /*instance*/, const PipelineDeclareContext& /*ctx*/)
{
}

void PathTracingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    const ResolvedPathTracingSettings& pt = ahead.Services.GetWorldPathTracingSettings(ahead.View.worldId);
    PathTracingService* ptService = ahead.Services.GetPathTracingService();
    if (!pt.Enabled || !ptService || !ahead.Services.Views().FindCameraData(ahead.View.cameraId))
        return;
    ptService->RequestPipelinesAhead(pt);
}

void PathTracingNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const ResolvedPathTracingSettings& pt = d.Services.GetWorldPathTracingSettings(d.View.worldId);
    PathTracingService* ptService = d.Services.GetPathTracingService();
    if (!pt.Enabled || !ptService || !ptService->CanDeclarePass())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    const PipelineBufferBindingRG exposure = ResolveViewExposureHistory(d);
    const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    if (!output.IsValid() || !exposure.IsValid() || !cam)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture sceneDepth =
        pt.HybridGBufferPrimary ? d.ViewDepthResolved : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture motionVectors =
        pt.HybridGBufferPrimary ? m_MotionVectors.Declare(d) : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture normalRoughness =
        pt.HybridGBufferPrimary ? d.ResolveTexture(Names::View::NormalRoughnessWritten) : RenderGraph::RGTexture{};

    RenderGraph::RGTexture reactiveMask{};
    const RenderGraph::RGTexture produced = ptService->DeclareViewPass(
        d.Services, d.Frame, d.View.id, d.View.worldId, source, output, exposure, *cam, pt,
        sceneDepth, motionVectors, normalRoughness, &reactiveMask);
    if (produced.Id == output.Id)
        d.MarkPreExposed(output);
    d.PublishTexture(m_OutputKey, produced);
    if (reactiveMask.IsValid())
        d.PublishTexture("ReactiveMask", reactiveMask);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
