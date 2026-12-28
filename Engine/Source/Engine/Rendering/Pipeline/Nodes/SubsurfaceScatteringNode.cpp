#include "Engine/Rendering/Pipeline/Nodes/SubsurfaceScatteringNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SubsurfaceScatteringFeature.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool SubsurfaceScatteringNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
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
        if (j.contains("mask") && j["mask"].is_string())
            m_MaskKey = j["mask"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("forceEnabled") && j["forceEnabled"].is_boolean())
            m_ForceEnabled = j["forceEnabled"].get<bool>();
        if (j.contains("useProfileTable") && j["useProfileTable"].is_boolean())
            m_UseProfileTable = j["useProfileTable"].get<bool>();
        if (j.contains("profile") && j["profile"].is_string())
        {
            const std::string profileName = j["profile"].get<std::string>();
            SubsurfaceProfileId parsed{};
            if (TryParseSubsurfaceProfileId(profileName, parsed))
            {
                m_ProfileId = parsed;
                m_HasProfileOverride = true;
            }
        }
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void SubsurfaceScatteringNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    const PostProcessSettings pp =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!m_ForceEnabled && !pp.IsSubsurfaceScatteringActive())
        return;
    ahead.Services.EnsureFeature<SubsurfaceScatteringFeature>().RequestPipelinesAhead(*device);
}

void SubsurfaceScatteringNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const PostProcessSettings pp =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    const bool activeFromVolume = pp.IsSubsurfaceScatteringActive();
    if (!m_ForceEnabled && !activeFromVolume)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture depth = d.ResolveTexture(m_DepthKey);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || !depth.IsValid() || !output.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const auto& srcDesc = d.Frame.Graph().ResourceDesc(source.Id);
    if (srcDesc.Width == 0u || srcDesc.Height == 0u)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    float projScaleX = 1.0f;
    float projScaleY = 1.0f;
    float nearPlane = 0.1f;
    const float farPlane = 0.0f;
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        const float* m = cam->proj.Data();
        if (std::abs(m[0]) > 0.01f)
            projScaleX = std::abs(m[0]);
        if (std::abs(m[5]) > 0.01f)
            projScaleY = std::abs(m[5]);
    }
    const CameraRanges ranges = d.Services.Views().FindCameraRanges(d.View.cameraId);
    if (ranges.Near > 1e-4f)
        nearPlane = ranges.Near;

    const RenderGraph::RGTexture mask =
        m_MaskKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_MaskKey);

    SubsurfaceScatteringSettings settings{};
    settings.Enabled = true;
    settings.ProfileId = m_ProfileId;
    settings.UseProfileTable = m_UseProfileTable && !activeFromVolume;
    if (m_HasProfileOverride && !activeFromVolume)
        settings.Profile = SubsurfaceProfile::FromPreset(m_ProfileId);
    if (activeFromVolume)
    {
        settings.Profile.ScatterScale = pp.SubsurfaceScatterScale;
        settings.Profile.MeanFreePathMeters[0] = pp.SubsurfaceMeanFreePathR;
        settings.Profile.MeanFreePathMeters[1] = pp.SubsurfaceMeanFreePathG;
        settings.Profile.MeanFreePathMeters[2] = pp.SubsurfaceMeanFreePathB;
        settings.Profile.DepthFalloff = pp.SubsurfaceDepthFalloff;
        settings.Profile.MaxDepthDeltaMeters = pp.SubsurfaceMaxDepthDeltaMeters;
        settings.Profile.MaxScreenRadiusPixels = pp.SubsurfaceMaxScreenRadiusPixels;
        settings.HalfKernelTaps = static_cast<uint32_t>(std::clamp(pp.SubsurfaceHalfKernelTaps, 2, 16));
    }

    auto& feature = d.Services.EnsureFeature<SubsurfaceScatteringFeature>();
    const RenderGraph::RGTexture result = feature.DeclareSeparablePasses(
        d.Frame, *device, source, depth, mask, srcDesc.Width, srcDesc.Height, projScaleX, projScaleY, nearPlane,
        farPlane, settings, output);
    if (result.Id == output.Id)
        d.MarkPreExposed(output);
    d.PublishTexture(m_OutputKey, result);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
