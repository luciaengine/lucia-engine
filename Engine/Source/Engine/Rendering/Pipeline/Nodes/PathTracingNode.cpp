#include "Engine/Rendering/Pipeline/Nodes/PathTracingNode.h"

#include "Engine/Rendering/PathTracingService.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"

#include "CBTTerrainECS/CBTRenderFeature.h"
#include "Ocean/OceanRenderFeature.h"
#include "TerrainECS/TerrainRenderFeature.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

bool PathTracingNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }

    return true;
}

void PathTracingNode::Declare(RenderPipelineInstance& /*instance*/, const PipelineDeclareContext& /*ctx*/)
{
}

namespace
{
PathTracingOutdoorDesc ResolveOutdoor(RenderServices& services)
{
    PathTracingOutdoorDesc outdoorDesc{};
    if (const auto* terrainFeat = services.GetFeature<TerrainECS::TerrainRenderFeature>())
    {
        if (const std::optional<TerrainECS::TerrainInstanceInfo> t = terrainFeat->GetDrawnTerrain())
        {
            const uint32_t hIdx = (t->HeightmapBindlessIndex != 0u) ? t->HeightmapBindlessIndex : t->AtlasCoarseBindlessIndex;
            const uint32_t nIdx = (t->NormalmapBindlessIndex != 0u) ? t->NormalmapBindlessIndex : t->AtlasNormalCoarseBindlessIndex;
            const uint32_t cIdx = (t->ColorMapBindlessIndex != 0u) ? t->ColorMapBindlessIndex : t->AtlasColorCoarseBindlessIndex;
            if (hIdx != 0u && t->AuthoredSizeX > 0.0f && t->AuthoredSizeZ > 0.0f)
            {
                outdoorDesc.HasTerrain = true;
                outdoorDesc.TerrainCornerX = t->Corner.Float32X();
                outdoorDesc.TerrainCornerZ = t->Corner.Float32Z();
                outdoorDesc.TerrainSizeX = t->AuthoredSizeX;
                outdoorDesc.TerrainSizeZ = t->AuthoredSizeZ;
                outdoorDesc.TerrainOriginY = t->WorldOriginY;
                outdoorDesc.TerrainHeightScale = t->HeightScale;
                outdoorDesc.TerrainMinY = t->WorldMinY;
                outdoorDesc.TerrainMaxY = t->WorldMaxY;
                outdoorDesc.TerrainHeightBindless = hIdx;
                outdoorDesc.TerrainNormalBindless = nIdx;
                outdoorDesc.TerrainColorBindless = cIdx;
                outdoorDesc.TerrainHeightNormalized = true;
            }
        }
    }
    if (const auto* oceanFeat = services.GetFeature<Ocean::OceanRenderFeature>();
        oceanFeat && oceanFeat->HasOcean())
    {
        const Ocean::OceanParamsGPU op = oceanFeat->GetParams();
        outdoorDesc.HasWater = true;
        outdoorDesc.WaterY = op.SeaLevel;
        outdoorDesc.WaterRoughness = std::clamp(op.Roughness, 0.02f, 0.25f);
        outdoorDesc.WaterIor = std::clamp(op.IorWater, 1.01f, 2.0f);
        outdoorDesc.WaterScatter.x = std::clamp(op.SubSurfaceColour.r * 0.45f + 0.03f, 0.02f, 0.98f);
        outdoorDesc.WaterScatter.y = std::clamp(op.SubSurfaceColour.g * 0.85f + 0.04f, 0.02f, 0.98f);
        outdoorDesc.WaterScatter.z = std::clamp(op.SubSurfaceColour.b * 0.90f + 0.06f, 0.02f, 0.98f);
        const float meanDens = (op.DepthFogDensity.x + op.DepthFogDensity.y + op.DepthFogDensity.z) / 3.0f;
        outdoorDesc.WaterAbsorption = std::max(0.05f, meanDens * 0.35f);
        outdoorDesc.WaterTime = op.Time;
        outdoorDesc.WaterWaveAmplitude = std::clamp(0.05f * op.ChoppyScale, 0.01f, 0.25f);
    }
    else if (const auto* cbtFeat = services.GetFeature<CBTTerrainECS::CBTRenderFeature>())
    {
        const CBTTerrainECS::CBTWaterPlane wp = cbtFeat->GetWaterPlane();
        if (wp.HasPlane())
        {
            outdoorDesc.HasWater = true;
            outdoorDesc.WaterY = wp.SurfaceY;
        }
    }
    return outdoorDesc;
}

bool UsesHeightFog(RenderServices& services, const Rendering::ViewDesc& view)
{
    // The upload node publishes a buffer even at zero intensity.
    return services.GetEffectivePostProcessSettings(view.id, view.worldId).HeightFogIntensity > 0.0f;
}
} // namespace

void PathTracingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    const ResolvedPathTracingSettings& pt = ahead.Services.GetWorldPathTracingSettings(ahead.View.worldId);
    PathTracingService* ptService = ahead.Services.GetPathTracingService();
    if (!pt.Enabled || !ptService || !ahead.Services.Views().FindCameraData(ahead.View.cameraId))
        return;
    ptService->RequestPipelinesAhead(pt, ResolveOutdoor(ahead.Services), UsesHeightFog(ahead.Services, ahead.View));
}

void PathTracingNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const ResolvedPathTracingSettings& pt = d.Services.GetWorldPathTracingSettings(d.View.worldId);
    PathTracingService* ptService = d.Services.GetPathTracingService();
    if (!pt.Enabled || !ptService || !ptService->CanDeclarePass())
    {
        if (pt.Enabled && ptService && d.Services.GetDevice() &&
            d.Services.GetDevice()->BuildsPipelineRequestsOffCallingThread() &&
            d.Services.Views().FindCameraData(d.View.cameraId))
        {
            ptService->RequestPipelinesAhead(pt, ResolveOutdoor(d.Services), UsesHeightFog(d.Services, d.View));
        }
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    const PipelineBufferBindingRG exposure = ResolveViewExposureHistory(d);
    const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    if (!output.IsValid() || !exposure.IsValid() || !cam)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture sceneDepth =
        pt.HybridGBufferPrimary ? d.ViewDepthResolved : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture motionVectors =
        pt.HybridGBufferPrimary ? m_MotionVectors.Declare(d) : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture normalRoughness =
        pt.HybridGBufferPrimary ? d.ResolveTexture(Names::View::NormalRoughnessWritten) : RenderGraph::RGTexture{};
    const auto heightFogParams = UsesHeightFog(d.Services, d.View)
        ? d.ResolveBuffer(Names::Res::HeightFogParams) : PipelineBufferBindingRG{};
    const RenderGraph::RGTexture skyBackdrop = d.ResolveTexture(Names::Res::SkyBackdrop);

    const auto outdoorDesc = ResolveOutdoor(d.Services);
    RenderGraph::RGTexture reactiveMask{};
    const RenderGraph::RGTexture produced = ptService->DeclareViewPass(
        d.Services, d.Frame, d.View.id, d.View.worldId, source, output, exposure, *cam, pt,
        sceneDepth, motionVectors, normalRoughness, &reactiveMask,
        heightFogParams, skyBackdrop, &outdoorDesc, d.ResolveTexture(Names::View::PathTracingAlbedoWritten));
    if (produced.Id == output.Id)
    {
        d.MarkPreExposed(output);
        if (pt.Accumulate && reactiveMask.IsValid())
            d.PublishTexture(Names::View::PathTracingColorWritten, output);
    }
    d.PublishTexture(m_OutputKey, produced);
    if (reactiveMask.IsValid())
        d.PublishTexture("ReactiveMask", reactiveMask);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
