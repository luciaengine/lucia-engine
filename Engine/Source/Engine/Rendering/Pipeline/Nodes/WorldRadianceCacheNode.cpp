#include "Engine/Rendering/Pipeline/Nodes/WorldRadianceCacheNode.h"

#include "Engine/Rendering/Pipeline/Features/WorldPosReconstructFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WorldRadianceCacheFeature.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool WorldRadianceCacheNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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
        if (j.contains("worldNormal") && j["worldNormal"].is_string())
            m_WorldNormalKey = j["worldNormal"].get<std::string>();
        if (j.contains("albedoMetallic") && j["albedoMetallic"].is_string())
            m_AlbedoMetallicKey = j["albedoMetallic"].get<std::string>();
        if (j.contains("directLight") && j["directLight"].is_string())
            m_DirectLightKey = j["directLight"].get<std::string>();
        if (j.contains("sceneColor") && j["sceneColor"].is_string())
            m_SceneColorKey = j["sceneColor"].get<std::string>();
        if (j.contains("hzb") && j["hzb"].is_string())
            m_HzbKey = j["hzb"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("baseCellSize") && j["baseCellSize"].is_number())
            m_BaseCellSize = std::max(0.05f, j["baseCellSize"].get<float>());
        if (j.contains("raysPerProbe") && j["raysPerProbe"].is_number_unsigned())
            m_RaysPerProbe = std::clamp(j["raysPerProbe"].get<uint32_t>(), 16u, 256u);
        if (j.contains("enableScreenSpaceTrace") && j["enableScreenSpaceTrace"].is_boolean())
            m_EnableScreenSpaceTrace = j["enableScreenSpaceTrace"].get<bool>();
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

void WorldRadianceCacheNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetGiMode() ==
            ::GameEngine::Rendering::Passes::GiMode::WorldRadianceCache;
    if (!device || !active || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    const bool enableRayQuery =
        ahead.Services.GetRTShadowTlasSlot().IsValid() && device->GetCapabilities().supportsRayQuery;
    ahead.Services.EnsureFeature<WorldRadianceCacheFeature>().RequestPipelinesAhead(*device, enableRayQuery);
    ahead.Services.EnsureFeature<WorldPosReconstructFeature>().RequestPipelinesAhead(*device);
}

void WorldRadianceCacheNode::DeclareForView(ViewDeclare& d)
{
    auto resolvePassthrough = [&]()
    {
        const RenderGraph::RGTexture sc =
            !m_SceneColorKey.empty() ? d.ResolveTexture(m_SceneColorKey) : RenderGraph::RGTexture{};
        return sc.IsValid() ? sc : d.ResolveTexture(m_DirectLightKey);
    };
    auto stitchPassthrough = [&]()
    {
        const RenderGraph::RGTexture passthrough = resolvePassthrough();
        if (passthrough.IsValid())
        {
            d.PublishTexture(m_OutputKey, passthrough);
            if (d.IsPreExposed(passthrough))
                d.MarkPreExposed(passthrough);
        }
    };

    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetGiMode() ==
            ::GameEngine::Rendering::Passes::GiMode::WorldRadianceCache;
    if (!active)
    {
        stitchPassthrough();
        return;
    }

    RenderGraph::RGTexture depthTex = m_DepthKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_DepthKey);
    if (!depthTex.IsValid() && m_DepthKey == Names::View::DepthResolved)
        depthTex = d.ViewDepthResolved;
    const RenderGraph::RGTexture worldPos = d.ResolveTexture(m_WorldPosKey);
    const RenderGraph::RGTexture worldNormal = d.ResolveTexture(m_WorldNormalKey);
    const RenderGraph::RGTexture albedoMetallic = d.ResolveTexture(m_AlbedoMetallicKey);
    const RenderGraph::RGTexture directLight = d.ResolveTexture(m_DirectLightKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || (!depthTex.IsValid() && !worldPos.IsValid()) || !worldNormal.IsValid() || !albedoMetallic.IsValid() ||
        !directLight.IsValid() || d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        stitchPassthrough();
        return;
    }

    WorldRadianceCacheInputs inputs{};
    inputs.Depth = depthTex;
    inputs.WorldPosDepth = worldPos;
    inputs.WorldNormal = worldNormal;
    inputs.AlbedoMetallic = albedoMetallic;
    inputs.DirectLight = directLight;
    inputs.SceneColor = m_SceneColorKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_SceneColorKey);
    inputs.HZB = d.ResolveTexture(Names::View::SSRHiZ);
    if (!inputs.HZB.IsValid() && !m_HzbKey.empty())
        inputs.HZB = d.ResolveTexture(m_HzbKey);
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;

    WorldRadianceCacheSettings settings{};
    settings.Enabled = true;
    settings.BaseCellSize = m_BaseCellSize;
    settings.RaysPerProbe = m_RaysPerProbe;
    settings.EnableScreenSpaceTrace = m_EnableScreenSpaceTrace;
    settings.EnableHzbTrace = inputs.HZB.IsValid();
    settings.FrameIndex = static_cast<uint32_t>(d.Frame.FrameIndex());
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        const Mathematics::Vector3 camRel = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        settings.CameraPos = glm::vec3(camRel.x, camRel.y, camRel.z);
        settings.ViewProj = cam->viewProjRel.GetGLM();
        settings.InvViewProj = Mathematics::Inverse(cam->viewProjRel).GetGLM();
    }

    const TlasSlotHandle tlasSlot = d.Services.GetRTShadowTlasSlot();
    if (tlasSlot.IsValid() && device->GetCapabilities().supportsRayQuery)
    {
        inputs.TlasSlot = tlasSlot;
        inputs.TlasRG = d.Frame.ImportAccelerationStructure("GI.TLAS", tlasSlot);
        settings.EnableRayQuery = true;
    }

    const RenderGraph::RGTexture explicitOut = d.ResolveTexture(m_OutputKey);
    const RenderGraph::RGTexture passthrough = resolvePassthrough();
    auto& feature = d.Services.EnsureFeature<WorldRadianceCacheFeature>();
    const WorldRadianceCacheOutputs out = feature.DeclarePasses(
        d.Frame, *device, inputs, settings, passthrough.IsValid() ? RenderGraph::RGTexture{} : explicitOut);
    if (out.IndirectLight.IsValid())
    {
        RenderGraph::RGTexture published = out.IndirectLight;
        if (passthrough.IsValid())
        {
            auto& compositeFeature = d.Services.EnsureFeature<WorldPosReconstructFeature>();
            const RenderGraph::RGTexture maskTex = depthTex.IsValid() ? depthTex : worldPos;
            const RenderGraph::RGTexture composited = compositeFeature.DeclareCompositePass(
                d.Frame, *device, passthrough, out.IndirectLight, maskTex, d.RenderWidth, d.RenderHeight, 1.0f, 1.0f,
                explicitOut, depthTex.IsValid());
            if (composited.IsValid())
                published = composited;
            if (d.IsPreExposed(passthrough))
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
