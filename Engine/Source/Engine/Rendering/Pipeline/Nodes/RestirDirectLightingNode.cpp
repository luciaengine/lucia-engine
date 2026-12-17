#include "Engine/Rendering/Pipeline/Nodes/RestirDirectLightingNode.h"

#include "Engine/Rendering/ExposureReadbackFeature.h"
#include "Engine/Rendering/LightBvh.h"
#include "Engine/Rendering/Pipeline/Features/WorldPosReconstructFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/LightUploadNode.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RestirDirectLightingFeature.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool RestirDirectLightingNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("passthrough") && j["passthrough"].is_string())
            m_PassthroughKey = j["passthrough"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("worldPos") && j["worldPos"].is_string())
            m_WorldPosKey = j["worldPos"].get<std::string>();
        if (j.contains("normalRoughness") && j["normalRoughness"].is_string())
            m_NormalRoughnessKey = j["normalRoughness"].get<std::string>();
        if (j.contains("albedoMetallic") && j["albedoMetallic"].is_string())
            m_AlbedoMetallicKey = j["albedoMetallic"].get<std::string>();
        if (j.contains("shadowMask") && j["shadowMask"].is_string())
            m_ShadowMaskKey = j["shadowMask"].get<std::string>();
        if (j.contains("lightBuffer") && j["lightBuffer"].is_string())
            m_LightBufferKey = j["lightBuffer"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("candidateCount") && j["candidateCount"].is_number_unsigned())
            m_CandidateCount = std::clamp(j["candidateCount"].get<uint32_t>(), 1u, 64u);
        if (j.contains("enableDenoise") && j["enableDenoise"].is_boolean())
            m_EnableDenoise = j["enableDenoise"].get<bool>();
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

void RestirDirectLightingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetDirectLightingMode() ==
            ::GameEngine::Rendering::Passes::DirectLightingMode::RestirDI;
    if (!device || !active || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    const bool enableRayQuery =
        ahead.Services.GetRTShadowTlasSlot().IsValid() && device->GetCapabilities().supportsRayQuery;
    ahead.Services.EnsureFeature<RestirDirectLightingFeature>().RequestPipelinesAhead(
        *device, enableRayQuery, m_EnableDenoise);
    ahead.Services.EnsureFeature<WorldPosReconstructFeature>().RequestPipelinesAhead(*device);
}

void RestirDirectLightingNode::DeclareForView(ViewDeclare& d)
{
    auto stitchPassthrough = [&]()
    {
        const RenderGraph::RGTexture passthrough =
            !m_PassthroughKey.empty() ? d.ResolveTexture(m_PassthroughKey) : d.ResolveTexture(m_AlbedoMetallicKey);
        if (passthrough.IsValid())
        {
            d.PublishTexture(m_OutputKey, passthrough);
            if (d.IsPreExposed(passthrough))
                d.MarkPreExposed(passthrough);
        }
    };

    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetDirectLightingMode() ==
            ::GameEngine::Rendering::Passes::DirectLightingMode::RestirDI;
    if (!active)
    {
        stitchPassthrough();
        return;
    }

    RenderGraph::RGTexture depthTex = m_DepthKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_DepthKey);
    if (!depthTex.IsValid() && m_DepthKey == Names::View::DepthResolved)
        depthTex = d.ViewDepthResolved;
    RenderGraph::RGTexture worldPos = d.ResolveTexture(m_WorldPosKey);
    if (!depthTex.IsValid() && worldPos.IsValid())
    {
        const auto worldPosFmt = static_cast<TextureFormat>(d.Frame.Graph().ResourceDesc(worldPos.Id).Format);
        if (worldPosFmt == TextureFormat::R32_FLOAT || IsDepthFormat(worldPosFmt))
        {
            depthTex = worldPos;
            worldPos = {};
        }
    }
    const RenderGraph::RGTexture normalRoughness = d.ResolveTexture(m_NormalRoughnessKey);
    const RenderGraph::RGTexture albedoMetallic = d.ResolveTexture(m_AlbedoMetallicKey);
    const PipelineBufferBindingRG lightBuf = d.ResolveBuffer(m_LightBufferKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || (!depthTex.IsValid() && !worldPos.IsValid()) || !normalRoughness.IsValid() || !albedoMetallic.IsValid() ||
        !lightBuf.Graph.IsValid() || lightBuf.Size == 0u || d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        stitchPassthrough();
        return;
    }

    RestirDiInputs inputs{};
    inputs.Depth = depthTex;
    inputs.WorldPosDepth = worldPos;
    inputs.NormalRoughness = normalRoughness;
    inputs.AlbedoMetallic = albedoMetallic;
    inputs.ShadowVisibilityMask =
        m_ShadowMaskKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_ShadowMaskKey);
    if (!inputs.ShadowVisibilityMask.IsValid())
        inputs.ShadowVisibilityMask = d.Services.GetViewRTShadowMask(d.Frame, d.View.id);
    inputs.LightBuffer = lightBuf.Graph;
    inputs.LightBufferBytes = lightBuf.Size;
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;

    RestirDiSettings settings{};
    settings.Enabled = true;
    settings.CandidateCount = m_CandidateCount;
    settings.EnableDenoise = m_EnableDenoise;
    settings.EnableVisibility = inputs.ShadowVisibilityMask.IsValid();
    settings.EnablePbrSpecular = true;
    settings.FrameIndex = static_cast<uint32_t>(d.Frame.FrameIndex());
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        settings.ViewProj = cam->viewProjRel.GetGLM();
        settings.InvViewProj = Mathematics::Inverse(cam->viewProjRel).GetGLM();
        settings.PrevInvViewProj = settings.InvViewProj;
        const Mathematics::Vector3 camRel = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        settings.CameraPosRel = glm::vec3(camRel.x, camRel.y, camRel.z);
        settings.PrevCameraPosRel = settings.CameraPosRel;
    }

    const TlasSlotHandle tlasSlot = d.Services.GetRTShadowTlasSlot();
    if (tlasSlot.IsValid() && device->GetCapabilities().supportsRayQuery)
    {
        inputs.TlasSlot = tlasSlot;
        inputs.TlasRG = d.Frame.ImportAccelerationStructure("ReSTIR.TLAS", tlasSlot);
        settings.EnableRayQueryVisibility = true;
    }

    auto& feature = d.Services.EnsureFeature<RestirDirectLightingFeature>();
    {
        const auto lights = d.Services.GetWorldLights(d.View.worldId);
        const auto bvhCamera = d.Services.Views().ResolveCameraData(d.View.id);
        std::vector<LightUploadNode::GPULightPacked> packedLights;
        LightUploadNode::CollectPackedLights(lights, bvhCamera, {}, packedLights);
        std::vector<RestirLightBvhNodeGPU> bvhNodes;
        uint32_t activeLights = 0u;
        BuildRestirLightBvh(packedLights, bvhNodes, &activeLights);
        if (!bvhNodes.empty())
            inputs.LightBvhBuffer = feature.UploadLightBvh(d.Frame, bvhNodes, activeLights, &inputs.LightBvhBufferBytes);
    }

    const RenderGraph::RGTexture explicitOut = d.ResolveTexture(m_OutputKey);
    const RenderGraph::RGTexture passthrough =
        !m_PassthroughKey.empty() ? d.ResolveTexture(m_PassthroughKey) : RenderGraph::RGTexture{};
    const RestirDiOutputs out = feature.DeclarePassesWithViewHistory(
        d.Frame, *device, d.View.id, inputs, settings, passthrough.IsValid() ? RenderGraph::RGTexture{} : explicitOut);
    if (out.DirectLighting.IsValid())
    {
        RenderGraph::RGTexture published = out.DirectLighting;
        if (passthrough.IsValid())
        {
            float addWeight = 1.0f;
            if (d.IsPreExposed(passthrough))
            {
                const PostProcessSettings pp =
                    d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
                float scale = pp.Exposure;
                if (pp.IsAutoExposureActive())
                {
                    auto& readback =
                        d.Services.EnsureFeature<ExposureReadbackFeature>(d.Services.Views());
                    readback.SetReadbackEnabled(d.View.id, true);
                    float adapted = 0.0f;
                    if (readback.TryResolveAdaptedExposure(d.View.id, adapted))
                        scale = adapted;
                }
                addWeight = std::clamp(scale, 1.0e-6f, 1.0e4f);
            }
            auto& compositeFeature = d.Services.EnsureFeature<WorldPosReconstructFeature>();
            const RenderGraph::RGTexture maskTex = depthTex.IsValid() ? depthTex : worldPos;
            const RenderGraph::RGTexture composited = compositeFeature.DeclareCompositePass(
                d.Frame, *device, passthrough, out.DirectLighting, maskTex, d.RenderWidth, d.RenderHeight, 1.0f,
                addWeight, explicitOut, depthTex.IsValid());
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
