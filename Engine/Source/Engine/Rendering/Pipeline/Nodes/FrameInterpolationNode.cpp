#include "Engine/Rendering/Pipeline/Nodes/FrameInterpolationNode.h"

#include "Engine/Rendering/Pipeline/Features/FrameInterpolationFeature.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool FrameInterpolationNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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

void FrameInterpolationNode::RequestPipelinesAhead(const ViewPipelinesAhead& /*ahead*/)
{
    // Frame interpolator instances depend on per-view runtime formats and extents, so prewarm is a no-op.
}

void FrameInterpolationNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture input = d.ResolveTexture(m_InputKey);
    if (!input.IsValid())
        return;

    if (Passes::GetFrameGenerationMode() == Passes::FrameGenerationMode::Off)
    {
        d.PublishTexture(m_OutputKey, input);
        return;
    }

    auto& feature = d.Services.EnsureFeature<FrameInterpolationFeature>();
    const RenderGraph::RGTexture output = feature.DeclareForView(d, input, m_OutputKey);
    d.PublishTexture(m_OutputKey, output.IsValid() ? output : input);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
