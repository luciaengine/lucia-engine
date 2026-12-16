#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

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

void GaussianSplattingNode::Declare(RenderPipelineInstance& /*instance*/, const PipelineDeclareContext& /*ctx*/)
{
}

void GaussianSplattingNode::DeclareForView(ViewDeclare& d)
{
    if (m_Cloud.Empty())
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

    m_SortedSplats = GaussianSplatting::SortSplatsBackToFront(
        m_Cloud,
        Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z),
        cam->viewRel,
        cam->proj,
        td.Width,
        td.Height,
        m_NearZ);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
