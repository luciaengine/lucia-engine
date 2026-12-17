#include "Engine/Rendering/Pipeline/Nodes/WorldPosReconstructNode.h"

#include "Engine/Rendering/Pipeline/Features/WorldPosReconstructFeature.h"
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

bool WorldPosReconstructNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("sceneColor") && j["sceneColor"].is_string())
            m_SceneColorKey = j["sceneColor"].get<std::string>();
        if (j.contains("worldPosOut") && j["worldPosOut"].is_string())
            m_WorldPosOutKey = j["worldPosOut"].get<std::string>();
        if (j.contains("normalOut") && j["normalOut"].is_string())
            m_NormalOutKey = j["normalOut"].get<std::string>();
        if (j.contains("albedoMetallicOut") && j["albedoMetallicOut"].is_string())
            m_AlbedoOutKey = j["albedoMetallicOut"].get<std::string>();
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

void WorldPosReconstructNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const bool active = m_ForceEnabled || Passes::IsAnyNextGenGBufferConsumerActive();
    if (!device || !active || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    ahead.Services.EnsureFeature<WorldPosReconstructFeature>().RequestPipelinesAhead(*device);
}

void WorldPosReconstructNode::DeclareForView(ViewDeclare& d)
{
    const bool active = m_ForceEnabled || Passes::IsAnyNextGenGBufferConsumerActive();
    if (!active || d.RenderWidth == 0u || d.RenderHeight == 0u)
        return;

    IDevice* device = d.Services.GetDevice();
    RenderGraph::RGTexture depth = d.ResolveTexture(m_DepthKey);
    if (!depth.IsValid())
        depth = d.ViewDepthResolved;
    if (!device || !depth.IsValid())
        return;

    WorldPosReconstructInputs inputs{};
    inputs.Depth = depth;
    inputs.SceneColor = m_SceneColorKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_SceneColorKey);
    inputs.ViewNormalRoughness = d.ResolveTexture(Names::View::NormalRoughnessWritten);
    inputs.SpecularWeight = d.ResolveTexture(Names::View::SSRSpecularWeightWritten);
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;
    inputs.WriteWorldPosDepth = !m_WorldPosOutKey.empty();
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        inputs.InvViewProj = Mathematics::Inverse(cam->viewProjRel);
        inputs.InvView = Mathematics::Inverse(cam->viewRel);
        inputs.CameraPosRel = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
    }

    const RenderGraph::RGTexture explicitWorldPos =
        m_WorldPosOutKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_WorldPosOutKey);
    const RenderGraph::RGTexture explicitNormal = d.ResolveTexture(m_NormalOutKey);
    const RenderGraph::RGTexture explicitAlbedo = d.ResolveTexture(m_AlbedoOutKey);
    auto& feature = d.Services.EnsureFeature<WorldPosReconstructFeature>();
    const WorldPosReconstructOutputs out =
        feature.DeclareReconstructPasses(d.Frame, *device, inputs, explicitWorldPos, explicitNormal, explicitAlbedo);
    if (!m_WorldPosOutKey.empty() && out.WorldPosDepth.IsValid())
        d.PublishTexture(m_WorldPosOutKey, out.WorldPosDepth);
    if (out.WorldNormalRoughness.IsValid())
        d.PublishTexture(m_NormalOutKey, out.WorldNormalRoughness);
    if (out.AlbedoMetallic.IsValid())
        d.PublishTexture(m_AlbedoOutKey, out.AlbedoMetallic);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
