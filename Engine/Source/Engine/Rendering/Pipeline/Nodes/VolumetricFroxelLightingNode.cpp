#include "Engine/Rendering/Pipeline/Nodes/VolumetricFroxelLightingNode.h"

#include "Components/Rendering/Light.h"
#include "Engine/Rendering/ExposureReadbackFeature.h"
#include "Engine/Rendering/Pipeline/Features/VolumetricFroxelLightingFeature.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool VolumetricFroxelLightingNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("force") && j["force"].is_boolean())
            m_Force = j["force"].get<bool>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void VolumetricFroxelLightingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const bool active =
        m_Force || Passes::GetVolumetricFroxelLightingMode() == Passes::VolumetricFroxelLightingMode::Unified;
    if (!device || ahead.View.worldPaused || !active || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    ahead.Services.EnsureFeature<VolumetricFroxelLightingFeature>().RequestPipelinesAhead(*device);
}

void VolumetricFroxelLightingNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture sceneColor = d.ResolveTexture(m_InputKey);
    if (!sceneColor.IsValid())
        return;

    const bool active =
        m_Force || Passes::GetVolumetricFroxelLightingMode() == Passes::VolumetricFroxelLightingMode::Unified;
    IDevice* device = d.Services.GetDevice();
    if (!device || !active || d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        d.PublishTexture(m_OutputKey, sceneColor);
        return;
    }

    VolumetricFroxelInputs inputs{};
    inputs.SceneColor = sceneColor;
    inputs.Depth = m_DepthKey.empty() ? d.ViewDepthResolved : d.ResolveTexture(m_DepthKey);
    if (!inputs.Depth.IsValid())
        inputs.Depth = d.ViewDepthResolved;
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;

    const CameraData* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    if (cam)
    {
        inputs.InvViewProj = Mathematics::Inverse(cam->viewProjRel);
        inputs.CameraPos = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        const float* v = cam->viewRel.Data();
        const Mathematics::Vector3 fwd(v[2], v[6], v[10]);
        inputs.CameraForward = fwd.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
        const float* pm = cam->proj.Data();
        if (pm[10] < -1e-6f && pm[14] > 1e-6f)
        {
            const float nearEst = pm[14] / (1.0f + pm[10]);
            const float farEst = -pm[14] / pm[10];
            inputs.Settings.NearPlane = std::clamp(nearEst, 0.05f, 10.0f);
            inputs.Settings.FarPlane = std::clamp(farEst, 20.0f, 250.0f);
        }
    }

    std::vector<VolumetricFroxelLightGPU> gpuLights;
    float preExposureScale = 1.0f;
    if (d.IsPreExposed(sceneColor))
    {
        const PostProcessSettings pp =
            d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
        float scale = pp.Exposure;
        if (pp.IsAutoExposureActive())
        {
            auto& readback = d.Services.EnsureFeature<ExposureReadbackFeature>(d.Services.Views());
            readback.SetReadbackEnabled(d.View.id, true);
            float adapted = 0.0f;
            if (readback.TryResolveAdaptedExposure(d.View.id, adapted))
                scale = adapted;
        }
        preExposureScale = std::clamp(scale, 1.0e-6f, 1.0e4f);
    }

    const auto lights = d.Services.GetWorldLights(d.View.worldId);
    for (const auto& lgt : lights)
    {
        if (lgt.castsLight == 0u || lgt.intensity <= 0.0f)
            continue;
        if (lgt.type == GameEngine::Components::LightType::Directional)
        {
            inputs.Settings.SunDirection =
                Mathematics::Vector3(-lgt.directionWS[0], -lgt.directionWS[1], -lgt.directionWS[2]);
            inputs.Settings.SunColor = Mathematics::Vector3(lgt.color[0], lgt.color[1], lgt.color[2]);
            inputs.Settings.SunIntensity = lgt.intensity * preExposureScale;
            continue;
        }
        if ((lgt.type == GameEngine::Components::LightType::Point ||
             lgt.type == GameEngine::Components::LightType::Spot) &&
            gpuLights.size() < 64u)
        {
            const Mathematics::Vector3 posRel = cam
                ? ViewRelativePoint(*cam, lgt.positionWS)
                : Mathematics::Vector3(static_cast<float>(lgt.positionWS.X), static_cast<float>(lgt.positionWS.Y),
                                       static_cast<float>(lgt.positionWS.Z));
            VolumetricFroxelLightGPU g{};
            g.PositionAndRange = Mathematics::Vector4(posRel.x, posRel.y, posRel.z, std::max(lgt.range, 0.1f));
            g.ColorAndIntensity = Mathematics::Vector4(
                lgt.color[0], lgt.color[1], lgt.color[2],
                lgt.intensity * std::max(lgt.fogContribution, 0.0f) * preExposureScale);
            const float cosCone = (lgt.type == GameEngine::Components::LightType::Spot)
                ? std::cos(std::clamp(lgt.outerAngle, 0.01f, 1.56f))
                : -1.0f;
            g.DirectionAndCone = Mathematics::Vector4(
                lgt.directionWS[0], lgt.directionWS[1], lgt.directionWS[2], cosCone);
            gpuLights.push_back(g);
        }
    }
    inputs.Lights = gpuLights;

    auto& feature = d.Services.EnsureFeature<VolumetricFroxelLightingFeature>();
    const RenderGraph::RGTexture explicitOut =
        (m_OutputKey != m_InputKey) ? d.ResolveTexture(m_OutputKey) : RenderGraph::RGTexture{};
    const VolumetricFroxelOutputs out = feature.DeclarePasses(d.Frame, *device, inputs, explicitOut);
    if (out.OutputColor.IsValid() && d.IsPreExposed(sceneColor))
        d.MarkPreExposed(out.OutputColor);
    d.PublishTexture(m_OutputKey, out.OutputColor.IsValid() ? out.OutputColor : sceneColor);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
