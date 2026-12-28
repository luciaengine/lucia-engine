#include "Engine/Rendering/Pipeline/Nodes/PathTracingNode.h"

#include "Engine/Rendering/PathTracingService.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"

#include "CBTTerrainECS/CBTRenderFeature.h"
#include "Ocean/OceanRenderFeature.h"
#include "TerrainECS/TerrainRenderFeature.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <nlohmann/json.hpp>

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
void ResolveOceanWaves(ViewDeclare& view, Ocean::OceanRenderFeature& ocean, const Ocean::OceanParamsGPU& params,
                       PathTracingOutdoorDesc& outdoor)
{
    static_assert(Ocean::kMaxGerstnerWaves == 16 && Ocean::kMaxOceanLodCascades == 7);
    outdoor.CameraSubmerged = ocean.GetSubmergedDepthForView(view.View.id) > 0.0f;
    auto& waves = outdoor.Waves;
    const auto* device = view.Services.GetDevice();
    // The extracted cascade count also selects the surface on the first frame of FFT initialization.
    if (!params.FFTCascadeCount || !device || !ocean.IsFFTReadyForFrame(device->GetFrameIndex()))
    {
        waves.Counts[0] = std::min(params.GerstnerWaveCount, Ocean::kMaxGerstnerWaves);
        float bound = 0.0f;
        for (uint32_t i = 0; i < waves.Counts[0]; ++i)
        {
            const auto& wave = params.Waves[i];
            waves.Waves[2 * i] =
                Mathematics::Vector4(wave.DirectionX, wave.DirectionZ, wave.Amplitude, wave.Wavelength);
            waves.Waves[2 * i + 1] = Mathematics::Vector4(wave.Steepness, wave.Speed, wave.SectorPhase, 0.0f);
            bound += std::abs(wave.Amplitude);
        }
        waves.Shape = Mathematics::Vector4(bound, 1.0f, bound, params.ChoppyScale);
        return;
    }

    if (params.Weight <= 0.0f || params.MaxVerticalDisplacement <= 0.0f)
        return;
    auto& fft = ocean.GetFFT();
    outdoor.Displacement = fft.ImportDisplacementRG(view.Frame);
    outdoor.DisplacementSampler = fft.GetSampler();
    if (!outdoor.Displacement.IsValid() || !outdoor.DisplacementSampler.IsValid())
        return;
    // A zero slice count selects analytic waves. Even in still air keep the FFT path
    // so the combined displacement (including local waves) remains available.
    waves.Counts[1] = std::max(1u, std::min(params.FFTCascadeCount, fft.GetActiveCascadeCount()));
    waves.Shape = Mathematics::Vector4(params.MaxVerticalDisplacement, params.Weight,
                                       params.MaxHorizontalDisplacement, params.ChoppyScale);
    if (!ocean.IsCombineReadyForFrame(device->GetFrameIndex()))
        return;
    auto& combine = ocean.GetCombineSim();
    outdoor.Combined = combine.ImportRG(view.Frame);
    outdoor.CombinedSampler = combine.GetSampler();
    if (!outdoor.Combined.IsValid() || !outdoor.CombinedSampler.IsValid())
        return;
    const auto layout = combine.LayoutInAnchor(Ocean::OceanAnchor{});
    waves.Counts[2] = std::min(layout.LodCount, Ocean::kMaxOceanLodCascades);
    for (uint32_t i = 0; i < waves.Counts[2]; ++i)
        waves.Layers[i] = layout.CascadeOriginScale[i];
}

PathTracingOutdoorDesc ResolveOutdoor(RenderServices& services, ViewDeclare* view = nullptr)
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
    if (auto* oceanFeat = services.GetFeature<Ocean::OceanRenderFeature>();
        oceanFeat && oceanFeat->HasOcean())
    {
        const Ocean::OceanParamsGPU op = oceanFeat->GetParams();
        outdoorDesc.HasWater = true;
        outdoorDesc.WaterY = op.SeaLevel;
        outdoorDesc.WaterRoughness = std::clamp(op.Roughness, 0.02f, 0.25f);
        outdoorDesc.WaterIor = std::clamp(op.IorWater / std::max(op.IorAir, 1e-4f), 1.01f, 2.0f);
        // The ocean shades diffuse sky and forward-scattered sunlight separately.
        // Neither tint describes transmission through a meter of water.
        const auto& density = op.DepthFogDensity;
        outdoorDesc.OceanExtinction = Mathematics::Vector4(std::max(density.x, 0.0f), std::max(density.y, 0.0f),
                                                           std::max(density.z, 0.0f), 1.0f);
        outdoorDesc.OceanBody = Mathematics::Vector4(op.DeepColor.r + op.Diffuse.r, op.DeepColor.g + op.Diffuse.g,
                                                     op.DeepColor.b + op.Diffuse.b, std::max(op.ReflectionStrength, 0.0f));
        const auto& shallow = op.SubSurfaceShallowCol;
        const auto underwater = oceanFeat->GetUnderwaterSettings();
        outdoorDesc.OceanShallow = Mathematics::Vector4(shallow.r, shallow.g, shallow.b,
                                                        std::max(op.DepthFogStartDistance, 0.0f));
        outdoorDesc.OceanInscatter = Mathematics::Vector4(underwater.Inscatter ? 1.0f : 0.0f,
                                                          std::max(underwater.Inscatter_Strength, 0.0f),
                                                          std::clamp(underwater.Inscatter_PhaseG, -0.99f, 0.99f),
                                                          op.DepthFogEndDistance);
        outdoorDesc.WaterScatter = Mathematics::Vector3(op.SubSurfaceColour.r, op.SubSurfaceColour.g,
                                                         op.SubSurfaceColour.b) * std::max(op.SubsurfaceStrength, 0.0f);
        outdoorDesc.WaterTime = op.Time;
        // A flat ocean has no terrain-water ripple normal.
        outdoorDesc.WaterWaveAmplitude = 0.0f;
        if (view)
            ResolveOceanWaves(*view, *oceanFeat, op, outdoorDesc);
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
    // The live editor queues the exact view variants in DeclareViewPass.
    // A broad request here would also build all unused ray generation variants.
    if (ahead.View.purpose == Rendering::ViewPurpose::EditorScene && !ahead.View.worldPaused)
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
    if (!pt.Enabled || !ptService)
    {
        if (!pt.Enabled && d.View.purpose == Rendering::ViewPurpose::EditorScene &&
            d.View.DrawsWorld() && !d.View.worldHidden && d.Services.Views().FindCameraData(d.View.cameraId))
        {
            if (auto* warmup = d.Services.TakeEditorPathTracingWarmup(d.Frame))
                warmup->WarmEditorPipelines(d.Services, d.View.worldId, ResolveOutdoor(d.Services),
                                            UsesHeightFog(d.Services, d.View));
        }
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    // A view containing only procedural geometry has no mesh instances in its TLAS.
    const auto outdoorDesc = ResolveOutdoor(d.Services, &d);
    if (!ptService->CanDeclarePass(outdoorDesc))
    {
        if (d.View.purpose != Rendering::ViewPurpose::EditorScene && d.Services.GetDevice() &&
            d.Services.GetDevice()->BuildsPipelineRequestsOffCallingThread() &&
            d.Services.Views().FindCameraData(d.View.cameraId))
        {
            ptService->RequestPipelinesAhead(pt, outdoorDesc, UsesHeightFog(d.Services, d.View));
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

    const auto* ocean = d.Services.GetFeature<Ocean::OceanRenderFeature>();
    const bool needsCloudDepth = ocean && ocean->HasOcean() &&
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId).IsVolumetricCloudsActive();
    RenderGraph::RGTexture cloudDepth{};
    RenderGraph::RGTexture reactiveMask{};
    const RenderGraph::RGTexture produced = ptService->DeclareViewPass(
        d.Services, d.Frame, d.View.id, d.View.worldId, source, output, exposure, *cam, pt,
        sceneDepth, motionVectors, normalRoughness, &reactiveMask,
        heightFogParams, skyBackdrop, &outdoorDesc, d.ResolveTexture(Names::View::PathTracingAlbedoWritten),
        needsCloudDepth ? &cloudDepth : nullptr);
    if (produced.Id == output.Id)
    {
        d.MarkPreExposed(output);
        if (cloudDepth.IsValid())
            d.PublishTexture(Names::View::PathTracingCloudDepth, cloudDepth);
        if (pt.Accumulate && reactiveMask.IsValid())
            d.PublishTexture(Names::View::PathTracingColorWritten, output);
    }
    d.PublishTexture(m_OutputKey, produced);
    if (reactiveMask.IsValid())
        d.PublishTexture("ReactiveMask", reactiveMask);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
