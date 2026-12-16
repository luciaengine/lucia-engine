#include "Engine/Rendering/Pipeline/Nodes/VariableRateShadingNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/VariableRateShadingFeature.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool VariableRateShadingNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_PrevColorKey = j["input"].get<std::string>();
        if (j.contains("motion") && j["motion"].is_string())
            m_MotionKey = j["motion"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("varianceThreshold") && j["varianceThreshold"].is_number())
            m_VarianceThreshold = j["varianceThreshold"].get<float>();
        if (j.contains("motionThreshold") && j["motionThreshold"].is_number())
            m_MotionThreshold = j["motionThreshold"].get<float>();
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

void VariableRateShadingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    const auto mode = ::GameEngine::Rendering::Passes::GetVrsMode();
    if (!m_ForceEnabled && mode == ::GameEngine::Rendering::Passes::VrsMode::Off)
        return;
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    ahead.Services.EnsureFeature<VariableRateShadingFeature>().RequestPipelinesAhead(*device);
}

void VariableRateShadingNode::DeclareForView(ViewDeclare& d)
{
    const auto mode = ::GameEngine::Rendering::Passes::GetVrsMode();
    if (!m_ForceEnabled && mode == ::GameEngine::Rendering::Passes::VrsMode::Off)
        return;

    RenderGraph::RGTexture prevColor = d.ResolveTexture(m_PrevColorKey);
    if (prevColor.IsValid() && d.Frame.Graph().ResourceDesc(prevColor.Id).SampleCount > 1u)
        prevColor = d.ViewDepthResolved.IsValid() ? d.ViewDepthResolved : d.ViewResolve;
    if (!prevColor.IsValid())
        prevColor = d.ViewDepthResolved;

    IDevice* device = d.Services.GetDevice();
    if (!device || !prevColor.IsValid() || d.RenderWidth == 0u || d.RenderHeight == 0u)
        return;

    const RenderGraph::RGTexture motion =
        m_MotionKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_MotionKey);
    VariableRateShadingSettings settings{};
    settings.Enabled = true;
    settings.VarianceThreshold = m_VarianceThreshold;
    settings.MotionThreshold = m_MotionThreshold;
    if (mode == ::GameEngine::Rendering::Passes::VrsMode::Foveated)
        settings.FoveationRadius = ::GameEngine::Rendering::Passes::GetVrsFoveationRadius();

    auto& feature = d.Services.EnsureFeature<VariableRateShadingFeature>();
    const RenderGraph::RGTexture rateImage =
        feature.DeclareGeneratePass(d.Frame, *device, prevColor, motion, d.RenderWidth, d.RenderHeight, settings);
    if (rateImage.IsValid())
        d.PublishTexture(m_OutputKey, rateImage);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
