#include "Engine/Rendering/Pipeline/Nodes/RestirSpecularGINode.h"

#include "Engine/Rendering/Pipeline/Features/WorldPosReconstructFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RestirSpecularGIFeature.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool RestirSpecularGINode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("worldPos") && j["worldPos"].is_string())
            m_WorldPosKey = j["worldPos"].get<std::string>();
        if (j.contains("normalRoughness") && j["normalRoughness"].is_string())
            m_NormalRoughnessKey = j["normalRoughness"].get<std::string>();
        if (j.contains("albedoMetallic") && j["albedoMetallic"].is_string())
            m_AlbedoMetallicKey = j["albedoMetallic"].get<std::string>();
        if (j.contains("sceneColor") && j["sceneColor"].is_string())
            m_SceneColorKey = j["sceneColor"].get<std::string>();
        if (j.contains("motion") && j["motion"].is_string())
            m_MotionKey = j["motion"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("roughnessCutoff") && j["roughnessCutoff"].is_number())
            m_RoughnessCutoff = std::clamp(j["roughnessCutoff"].get<float>(), 0.05f, 1.0f);
        if (j.contains("spatialNeighbors") && j["spatialNeighbors"].is_number_unsigned())
            m_SpatialNeighbors = std::min(6u, j["spatialNeighbors"].get<uint32_t>());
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

void RestirSpecularGINode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetSpecularGiMode() ==
            ::GameEngine::Rendering::Passes::SpecularGiMode::RestirSpecularGI;
    if (!device || !active || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    const bool enableRayQuery =
        ahead.Services.GetRTShadowTlasSlot().IsValid() && device->GetCapabilities().supportsRayQuery;
    ahead.Services.EnsureFeature<RestirSpecularGIFeature>().RequestPipelinesAhead(
        *device, m_SpatialNeighbors > 0u, enableRayQuery);
    ahead.Services.EnsureFeature<WorldPosReconstructFeature>().RequestPipelinesAhead(*device);
}

void RestirSpecularGINode::DeclareForView(ViewDeclare& d)
{
    auto stitchPassthrough = [&]()
    {
        const RenderGraph::RGTexture passthrough =
            !m_SceneColorKey.empty() ? d.ResolveTexture(m_SceneColorKey) : RenderGraph::RGTexture{};
        if (passthrough.IsValid())
        {
            d.PublishTexture(m_OutputKey, passthrough);
            if (d.IsPreExposed(passthrough))
                d.MarkPreExposed(passthrough);
        }
    };

    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetSpecularGiMode() ==
            ::GameEngine::Rendering::Passes::SpecularGiMode::RestirSpecularGI;
    if (!active)
    {
        stitchPassthrough();
        return;
    }

    RenderGraph::RGTexture depthTex = m_DepthKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_DepthKey);
    if (!depthTex.IsValid() && m_DepthKey == Names::View::DepthResolved)
        depthTex = d.ViewDepthResolved;
    const RenderGraph::RGTexture worldPos = d.ResolveTexture(m_WorldPosKey);
    const RenderGraph::RGTexture normalRoughness = d.ResolveTexture(m_NormalRoughnessKey);
    const RenderGraph::RGTexture albedoMetallic = d.ResolveTexture(m_AlbedoMetallicKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || (!depthTex.IsValid() && !worldPos.IsValid()) || !normalRoughness.IsValid() || !albedoMetallic.IsValid() ||
        d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        stitchPassthrough();
        return;
    }

    RestirSpecularGIInputs inputs{};
    inputs.Depth = depthTex;
    inputs.WorldPosDepth = worldPos;
    inputs.NormalRoughness = normalRoughness;
    inputs.AlbedoMetallic = albedoMetallic;
    inputs.SceneColor = m_SceneColorKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_SceneColorKey);
    inputs.MotionVectors = m_MotionKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_MotionKey);
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;

    RestirSpecularSettings settings{};
    settings.Enabled = true;
    settings.RoughnessCutoff = m_RoughnessCutoff;
    settings.SpatialNeighbors = m_SpatialNeighbors;
    settings.FrameIndex = static_cast<uint32_t>(d.Frame.FrameIndex());
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        const Mathematics::Vector3 camRel = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        settings.CameraPos = glm::vec3(camRel.x, camRel.y, camRel.z);
        settings.PrevCameraPos = settings.CameraPos;
        settings.ViewProj = cam->viewProjRel.GetGLM();
        settings.InvViewProj = Mathematics::Inverse(cam->viewProjRel).GetGLM();
        settings.PrevInvViewProj = settings.InvViewProj;
    }

    const TlasSlotHandle tlasSlot = d.Services.GetRTShadowTlasSlot();
    if (tlasSlot.IsValid() && device->GetCapabilities().supportsRayQuery)
    {
        inputs.TlasSlot = tlasSlot;
        inputs.TlasRG = d.Frame.ImportAccelerationStructure("ReSTIRSpec.TLAS", tlasSlot);
        settings.EnableRayQuery = true;
    }

    const RenderGraph::RGTexture explicitOut = d.ResolveTexture(m_OutputKey);
    auto& feature = d.Services.EnsureFeature<RestirSpecularGIFeature>();
    const RestirSpecularGIOutputs out = feature.DeclarePasses(
        d.Frame, *device, inputs, settings, inputs.SceneColor.IsValid() ? RenderGraph::RGTexture{} : explicitOut);
    if (out.SpecularRadiance.IsValid())
    {
        RenderGraph::RGTexture published = out.SpecularRadiance;
        if (inputs.SceneColor.IsValid())
        {
            auto& compositeFeature = d.Services.EnsureFeature<WorldPosReconstructFeature>();
            const RenderGraph::RGTexture maskTex = depthTex.IsValid() ? depthTex : worldPos;
            const RenderGraph::RGTexture composited = compositeFeature.DeclareCompositePass(
                d.Frame, *device, inputs.SceneColor, out.SpecularRadiance, maskTex, d.RenderWidth, d.RenderHeight,
                1.0f, 1.0f, explicitOut, depthTex.IsValid());
            if (composited.IsValid())
                published = composited;
            if (d.IsPreExposed(inputs.SceneColor))
                d.MarkPreExposed(published);
        }
        d.PublishTexture(m_OutputKey, published);
    }
    else
    {
        stitchPassthrough();
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
