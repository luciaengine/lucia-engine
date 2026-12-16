#include "Engine/Rendering/Pipeline/Nodes/ReactiveMaskNode.h"

#include "Engine/Rendering/AntiAliasing.h"
#include "Engine/Rendering/Pipeline/Features/ReactiveMaskFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "Rendering/Passes/TemporalAAOptions.h"

#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
bool ShouldGenerateReactiveMask(const RenderServices& services, ViewId viewId, bool forceEnabled)
{
    if (forceEnabled)
        return true;
    if (Passes::GetDenoisedUpscaleMode() != Passes::DenoisedUpscaleMode::Off ||
        Passes::GetFrameGenerationMode() != Passes::FrameGenerationMode::Off ||
        Passes::GetNextGenDebugView() == Passes::NextGenDebugView::ReactiveMask)
    {
        return true;
    }
    const auto* aa = services.Views().FindViewAntiAliasing(viewId);
    const bool taaActive = (aa != nullptr && aa->Mode == AntiAliasingMode::TAA);
    return taaActive || Passes::IsTemporalSuperResolutionEnabled();
}
} // namespace

bool ReactiveMaskNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("currentColor") && j["currentColor"].is_string())
            m_CurrentColorKey = j["currentColor"].get<std::string>();
        if (j.contains("opaqueColor") && j["opaqueColor"].is_string())
            m_OpaqueColorKey = j["opaqueColor"].get<std::string>();
        if (j.contains("motion") && j["motion"].is_string())
            m_MotionKey = j["motion"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("forceEnabled") && j["forceEnabled"].is_boolean())
            m_ForceEnabled = j["forceEnabled"].get<bool>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void ReactiveMaskNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u ||
        ahead.Services.Views().GetViewLetterbox(ahead.View.id).active ||
        !ShouldGenerateReactiveMask(ahead.Services, ahead.View.id, m_ForceEnabled))
    {
        return;
    }
    ahead.Services.EnsureFeature<ReactiveMaskFeature>().RequestPipelinesAhead(*device);
}

void ReactiveMaskNode::DeclareForView(ViewDeclare& d)
{
    if (d.RenderWidth == 0u || d.RenderHeight == 0u ||
        d.Services.Views().GetViewLetterbox(d.View.id).active ||
        !ShouldGenerateReactiveMask(d.Services, d.View.id, m_ForceEnabled))
    {
        return;
    }

    IDevice* device = d.Services.GetDevice();
    const RenderGraph::RGTexture currentColor = d.ResolveTexture(m_CurrentColorKey);
    if (!device || !currentColor.IsValid())
        return;

    ReactiveMaskInputs inputs{};
    inputs.CurrentColor = currentColor;
    inputs.OpaqueColor = m_OpaqueColorKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_OpaqueColorKey);
    inputs.MotionVectors = m_MotionKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_MotionKey);
    inputs.Depth = m_DepthKey.empty() ? d.ViewDepthResolved : d.ResolveTexture(m_DepthKey);
    if (!inputs.Depth.IsValid())
        inputs.Depth = d.ViewDepthResolved;
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;

    const RenderGraph::RGTexture explicitOut = d.ResolveTexture(m_OutputKey);
    auto& feature = d.Services.EnsureFeature<ReactiveMaskFeature>();
    const RenderGraph::RGTexture out = feature.DeclarePass(d.Frame, *device, inputs, explicitOut);
    if (out.IsValid())
    {
        d.PublishTexture(m_OutputKey, out);
        d.PublishTexture("ReactiveMask", out);
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
