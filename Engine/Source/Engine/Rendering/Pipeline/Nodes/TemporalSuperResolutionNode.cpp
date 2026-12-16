#include "Engine/Rendering/Pipeline/Nodes/TemporalSuperResolutionNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TemporalSuperResolutionFeature.h"
#include "Mathematics/Interpolation.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool TemporalSuperResolutionNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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
        if (j.contains("motion") && j["motion"].is_string())
            m_MotionKey = j["motion"].get<std::string>();
        if (j.contains("reactive") && j["reactive"].is_string())
            m_ReactiveKey = j["reactive"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("enableRcas") && j["enableRcas"].is_boolean())
            m_EnableRcas = j["enableRcas"].get<bool>();
        if (j.contains("sharpness") && j["sharpness"].is_number())
            m_Sharpness = Math::Clamp01(j["sharpness"].get<float>());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void TemporalSuperResolutionNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u ||
        ahead.OutputWidth == 0u || ahead.OutputHeight == 0u)
    {
        return;
    }
    const bool doRcas = m_EnableRcas && m_Sharpness > 1e-3f;
    ahead.Services.EnsureFeature<TemporalSuperResolutionFeature>().RequestPipelinesAhead(*device, doRcas);
}

void TemporalSuperResolutionNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture colorIn = d.ResolveTexture(m_InputKey);
    if (!colorIn.IsValid())
        return;

    const RenderGraph::RGTexture depthIn = d.ResolveTexture(m_DepthKey);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || !depthIn.IsValid() || d.RenderWidth == 0u || d.RenderHeight == 0u ||
        d.OutputWidth == 0u || d.OutputHeight == 0u)
    {
        d.PublishTexture(m_OutputKey, colorIn);
        return;
    }

    TemporalSuperResolutionInputs inputs{};
    inputs.ColorInput = colorIn;
    inputs.DepthInput = depthIn;
    inputs.MotionVectors = m_MotionKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_MotionKey);
    inputs.ReactiveMask = m_ReactiveKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_ReactiveKey);
    inputs.RenderWidth = d.RenderWidth;
    inputs.RenderHeight = d.RenderHeight;
    inputs.OutputWidth = d.OutputWidth;
    inputs.OutputHeight = d.OutputHeight;

    const glm::vec2 jitter = ComputeTsrHaltonJitter(static_cast<uint32_t>(d.Frame.FrameIndex()));
    TemporalSuperResolutionSettings settings{};
    settings.Enabled = true;
    settings.JitterX = jitter.x;
    settings.JitterY = jitter.y;
    settings.EnableRcas = m_EnableRcas;
    settings.Sharpness = m_Sharpness;

    auto& feature = d.Services.EnsureFeature<TemporalSuperResolutionFeature>();
    const TemporalSuperResolutionOutputs out = feature.DeclarePasses(d.Frame, *device, inputs, settings, output);
    if (out.UpscaledColor.IsValid())
    {
        if (d.IsPreExposed(colorIn))
            d.MarkPreExposed(out.UpscaledColor);
        d.PublishTexture(m_OutputKey, out.UpscaledColor);
    }
    else
    {
        d.PublishTexture(m_OutputKey, colorIn);
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
