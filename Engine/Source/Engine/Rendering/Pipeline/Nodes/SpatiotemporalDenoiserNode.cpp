#include "Engine/Rendering/Pipeline/Nodes/SpatiotemporalDenoiserNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SpatiotemporalDenoiserFeature.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool SpatiotemporalDenoiserNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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
        if (j.contains("worldPos") && j["worldPos"].is_string())
            m_WorldPosKey = j["worldPos"].get<std::string>();
        if (j.contains("normalRoughness") && j["normalRoughness"].is_string())
            m_NormalRoughnessKey = j["normalRoughness"].get<std::string>();
        if (j.contains("motion") && j["motion"].is_string())
            m_MotionKey = j["motion"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("atrousIterations") && j["atrousIterations"].is_number_unsigned())
            m_AtrousIterations = std::min(j["atrousIterations"].get<uint32_t>(), 5u);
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

void SpatiotemporalDenoiserNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetDenoiserMode() ==
            ::GameEngine::Rendering::Passes::DenoiserMode::SpatiotemporalSVGF;
    if (!device || !active || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    ahead.Services.EnsureFeature<SpatiotemporalDenoiserFeature>().RequestPipelinesAhead(*device, m_AtrousIterations);
}

void SpatiotemporalDenoiserNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture noisy = d.ResolveTexture(m_InputKey);
    if (!noisy.IsValid())
        return;

    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetDenoiserMode() ==
            ::GameEngine::Rendering::Passes::DenoiserMode::SpatiotemporalSVGF;
    if (!active)
    {
        if (d.IsPreExposed(noisy))
            d.MarkPreExposed(noisy);
        d.PublishTexture(m_OutputKey, noisy);
        return;
    }

    RenderGraph::RGTexture depthTex = m_DepthKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_DepthKey);
    if (!depthTex.IsValid() && m_DepthKey == Names::View::DepthResolved)
        depthTex = d.ViewDepthResolved;
    const RenderGraph::RGTexture worldPos = d.ResolveTexture(m_WorldPosKey);
    const RenderGraph::RGTexture normalRoughness = d.ResolveTexture(m_NormalRoughnessKey);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || (!depthTex.IsValid() && !worldPos.IsValid()) || !normalRoughness.IsValid() ||
        d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        if (d.IsPreExposed(noisy))
            d.MarkPreExposed(noisy);
        d.PublishTexture(m_OutputKey, noisy);
        return;
    }

    SpatiotemporalDenoiserInputs inputs{};
    inputs.NoisyInput = noisy;
    inputs.Depth = depthTex;
    inputs.WorldPosDepth = worldPos;
    inputs.NormalRoughness = normalRoughness;
    inputs.MotionVectors = m_MotionKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_MotionKey);
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;

    SpatiotemporalDenoiserSettings settings{};
    settings.Enabled = true;
    settings.AtrousIterations = m_AtrousIterations;
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        settings.InvViewProj = Mathematics::Inverse(cam->viewProjRel).GetGLM();
        settings.PrevInvViewProj = settings.InvViewProj;
        const Mathematics::Vector3 camRel = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        settings.CameraPos = glm::vec3(camRel.x, camRel.y, camRel.z);
        settings.PrevCameraPos = settings.CameraPos;
    }

    auto& feature = d.Services.EnsureFeature<SpatiotemporalDenoiserFeature>();
    const SpatiotemporalDenoiserOutputs out = feature.DeclarePasses(d.Frame, *device, inputs, settings, output);
    if (out.DenoisedColor.IsValid())
    {
        if (d.IsPreExposed(noisy))
            d.MarkPreExposed(out.DenoisedColor);
        d.PublishTexture(m_OutputKey, out.DenoisedColor);
    }
    else
    {
        if (d.IsPreExposed(noisy))
            d.MarkPreExposed(noisy);
        d.PublishTexture(m_OutputKey, noisy);
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
