#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"

#include "Engine/Rendering/Pipeline/Nodes/AONode.h"
#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LensDistortionNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ParticleMediaNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldSpaceUINode.h"
#include "Engine/Rendering/Pipeline/Nodes/AutoExposureNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LocalExposureNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SubsurfaceScatteringNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VariableRateShadingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/AdaptiveVoxelOitNode.h"
#include "Engine/Rendering/Pipeline/Nodes/RestirDirectLightingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRadianceCacheNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SpatiotemporalDenoiserNode.h"
#include "Engine/Rendering/Pipeline/Nodes/RestirSpecularGINode.h"
#include "Engine/Rendering/Pipeline/Nodes/ClusterLODVisPipelineNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ClusterLODSoftwareRasterNode.h"
#include "Engine/Rendering/Pipeline/Nodes/TemporalSuperResolutionNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ColorGradeParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ComputeShaderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/CpuTextureInputNode.h"
#include "Engine/Rendering/Pipeline/Nodes/DDGINode.h"
#include "Engine/Rendering/Pipeline/Nodes/DepthPrepassNode.h"
#include "Engine/Rendering/Pipeline/Nodes/DepthResolveNode.h"
#include "Engine/Rendering/Pipeline/Nodes/FidelityFXDofNode.h"
#include "Engine/Rendering/Pipeline/Nodes/MotionBlurNode.h"
#include "Engine/Rendering/Pipeline/Nodes/FullscreenShaderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/HeightFogParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/HZBBuildNode.h"
#include "Engine/Rendering/Pipeline/Nodes/IBLGenNode.h"
#include "Engine/Rendering/Pipeline/Nodes/DecalProjectorNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LensFlareRenderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LightUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LightningBoltNode.h"
#include "Engine/Rendering/Pipeline/Nodes/OcclusionCullP2Node.h"
#include "Engine/Rendering/Pipeline/Nodes/OutlineNode.h"
#include "Engine/Rendering/Pipeline/Nodes/PathTracingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/RainStreaksNode.h"
#include "Engine/Rendering/Pipeline/Nodes/RenderScaleUpscaleNode.h"
#include "Engine/Rendering/Pipeline/Nodes/PixelPerfectUpscaleNode.h"
#include "Engine/Rendering/Pipeline/Nodes/PlanarReflectionNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ScatterBNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ScreenSpaceReflectionsNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ShadowMapNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SkyRenderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SmaaNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SortedTransparentNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SunGlareRenderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/TemporalAANode.h"
#include "Engine/Rendering/Pipeline/Nodes/TemporalFxaaNode.h"
#include "Engine/Rendering/Pipeline/Nodes/TransmissivePassNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VolumetricCloudsParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VolumetricCloudsVolumeNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VolumetricCloudsWorldCouplingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VolumetricFogNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <memory>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
namespace
{
RenderPipelineNodeResourceFields FullscreenShaderResourceFields()
{
    return {.RefKeys = {"output"},
            .RefMapKeys = {"inputs", "buffers"},
            .InputKey = "passthroughInput",
            .PublishKeys = {{"output", Names::View::Resolve}},
            .WriteAccessKeys = {{.RefMapKey = "inputs", .AccessMapKeys = {"inputUsages"}},
                                {.RefMapKey = "buffers", .AccessMapKeys = {"bufferUsages"}}}};
}

// An empty "buffer" ref still publishes ShadowData at runtime, so the default
// keeps that name a valid target.
RenderPipelineNodeResourceFields ShadowMapResourceFields()
{
    return {.RefKeys = {{"buffer", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"buffer", Names::Res::ShadowData}},
            .WritesViewResources = {RenderPipelineViewResource::Shadows}};
}
} // namespace

void RegisterEngineNodeTypes(RenderPipelineNodeRegistry& registry)
{
    // The world pass draws into the reflection G-buffer slices and publishes the DDGI resolves,
    // declared by the graph or not.
    (void)registry.Register(
        "WorldRender",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<WorldRenderNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .StaticPublishNames = {Names::View::EffectiveColor, Names::View::NormalRoughness,
                                   Names::View::SSRSpecularWeight, Names::View::SSRSpecularRadiance,
                                   Names::View::DDGIResolveLobes, Names::View::DDGIResolveIrradiance,
                                   Names::View::DDGIResolveGatherNormal},
            .ReadsViewResources = {RenderPipelineViewResource::ViewParameters,
                                   RenderPipelineViewResource::PrepassDepth,
                                   RenderPipelineViewResource::Shadows}});

    (void)registry.Register(
        "TransmissiveRender",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<TransmissivePassNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output", "clouds"}});

    (void)registry.Register(
        "DepthPrepass",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<DepthPrepassNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"depth", RenderGraph::RGResourceKind::Texture}},
            .PublishKeys = {{"depth", Names::View::Depth}},
            .ReadsViewResources = {RenderPipelineViewResource::ViewParameters},
            .WritesViewResources = {RenderPipelineViewResource::PrepassDepth}});

    (void)registry.Register(
        "DepthResolve",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<DepthResolveNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"output", RenderGraph::RGResourceKind::Texture}},
            .PublishKeys = {{"output", Names::View::DepthResolved}},
            .StaticPublishNames = {Names::View::OccluderDepthResolved},
            .ReadsViewResources = {RenderPipelineViewResource::PrepassDepth}});

    (void)registry.Register(
        "AmbientOcclusion",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<AONode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::GTAO}}});

    (void)registry.Register(
        "PlanarReflection",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<PlanarReflectionNode>(); },
        /*perView*/ true);

    (void)registry.Register(
        "ScreenSpaceReflections",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ScreenSpaceReflectionsNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", "HDRSSSR"}},
                                         .StaticPublishNames = {Names::View::DepthResolvedPostOcean,
                                                                Names::View::SSRHiZ}});

    (void)registry.Register(
        "PathTracing",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<PathTracingNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", "HDRPathTrace"}}});

    (void)registry.Register(
        "FidelityFXDepthOfField",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<FidelityFXDofNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output", "exposureBuffer"},
                                         .PublishKeys = {{"output", ""}}});

    (void)registry.Register(
        "MotionBlur",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<MotionBlurNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output"},
                                         .PublishKeys = {{"output", "HDRMotionBlur"}}});

    (void)registry.Register(
        "LocalExposure",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<LocalExposureNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "exposureBuffer", "output"},
                                         .PublishKeys = {{"output", "HDRLocalExposure"}}});

    (void)registry.Register(
        "SubsurfaceScattering",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<SubsurfaceScatteringNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "mask", "output"},
                                         .PublishKeys = {{"output", "HDRSubsurface"}}});

    (void)registry.Register(
        "VariableRateShading",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<VariableRateShadingNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "motion", "output"},
                                         .PublishKeys = {{"output", Names::View::VRSRateImage}}});

    (void)registry.Register(
        "AdaptiveVoxelOit",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<AdaptiveVoxelOitNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output",
                                                     {"fragments", RenderGraph::RGResourceKind::Buffer}},
                                         .PublishKeys = {{"output", "HDROit"}}});

    (void)registry.Register(
        "RestirDirectLighting",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<RestirDirectLightingNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {"passthrough", "worldPos", "normalRoughness", "albedoMetallic", "shadowMask", "output",
                        {"lightBuffer", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"output", "ReSTIRDirectLight"}}});

    (void)registry.Register(
        "WorldRadianceCache",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<WorldRadianceCacheNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"worldPos", "worldNormal", "albedoMetallic", "directLight",
                                                     "sceneColor", "hzb", "output"},
                                         .PublishKeys = {{"output", "IndirectGI"}}});

    (void)registry.Register(
        "SpatiotemporalDenoiser",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<SpatiotemporalDenoiserNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "worldPos", "normalRoughness", "motion", "output"},
                                         .PublishKeys = {{"output", "DenoisedRadiance"}}});

    (void)registry.Register(
        "RestirSpecularGI",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<RestirSpecularGINode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"worldPos", "normalRoughness", "albedoMetallic", "sceneColor",
                                                     "motion", "output"},
                                         .PublishKeys = {{"output", "SpecularGI"}}});

    (void)registry.Register(
        "ClusterLODVisPipeline",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ClusterLODVisPipelineNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {"virtualShadowMask", "output",
                        {"viewBuffer", RenderGraph::RGResourceKind::Buffer},
                        {"instances", RenderGraph::RGResourceKind::Buffer},
                        {"clusters", RenderGraph::RGResourceKind::Buffer},
                        {"candidates", RenderGraph::RGResourceKind::Buffer},
                        {"vertices", RenderGraph::RGResourceKind::Buffer},
                        {"indices", RenderGraph::RGResourceKind::Buffer},
                        {"materials", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"output", "ClusterLODShadedColor"}}});

    (void)registry.Register(
        "TemporalSuperResolution",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<TemporalSuperResolutionNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "motion", "reactive", "output"},
                                         .PublishKeys = {{"output", "UpscaledColor"}}});

    (void)registry.Register(
        "AutoExposure",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<AutoExposureNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input"}, .StaticPublishNames = {Names::Res::ExposureHistory}});

    // TemporalAA, TemporalFxaa, Smaa and RenderScaleUpscale publish their output
    // name whether they run or not: the passthrough stitches the input through
    // under the same name.
    (void)registry.Register(
        "TemporalAA",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<TemporalAANode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "HDRTemporalAA"}}});

    (void)registry.Register(
        "TemporalFxaa",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<TemporalFxaaNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "LDRFxaa"}}});

    (void)registry.Register(
        "Smaa",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<SmaaNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "LDRSmaa"}}});

    (void)registry.Register(
        "PixelPerfectUpscale",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<PixelPerfectUpscaleNode>(); },
        true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "HDRPixelPerfect"}}});

    (void)registry.Register(
        "RenderScaleUpscale",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<RenderScaleUpscaleNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "HDRUpscaled"}}});

    (void)registry.Register(
        "LightUpload",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<LightUploadNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer", "forwardBuffer"},
                                         .PublishKeys = {{"buffer", Names::Res::LightBuffer}, {"forwardBuffer", ""}}});

    (void)registry.Register(
        "ViewParamsUpload",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ViewParamsUploadNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"buffer", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"buffer", Names::Res::ViewParams}},
            .WritesViewResources = {RenderPipelineViewResource::ViewParameters}});

    (void)registry.Register(
        "HeightFogParamsUpload",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<HeightFogParamsUploadNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer"}, .PublishKeys = {{"buffer", Names::Res::HeightFogParams}}});

    (void)registry.Register(
        "CpuTextureInput",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<CpuTextureInputNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output", "parameters"}, .PublishKeys = {{"output", ""}, {"parameters", ""}}});

    (void)registry.Register(
        "VolumetricCloudsParamsUpload",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<VolumetricCloudsParamsUploadNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer"}, .PublishKeys = {{"buffer", Names::Res::CloudParams}}});

    (void)registry.Register(
        "VolumetricCloudsVolume",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<VolumetricCloudsVolumeNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"cloudParams", RenderGraph::RGResourceKind::Buffer},
                        "shapeNoise",
                        "detailNoise",
                        "weatherMap",
                        "blueNoise",
                        "nearField",
                        "nearLight",
                        "farField",
                        "farLight"},
            .StaticPublishNames = {"CloudShapeNoise", "CloudDetailNoise", "CloudWeatherMap",
                                   "CloudBlueNoise", "CloudNearField", "CloudNearLight",
                                   "CloudFarField", "CloudFarLight"}});

    (void)registry.Register(
        "VolumetricCloudsWorldCoupling",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<VolumetricCloudsWorldCouplingNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"cloudParams", RenderGraph::RGResourceKind::Buffer},
                        "nearField",
                        "nearLight",
                        "farField",
                        "farLight"}});

    (void)registry.Register(
        "ColorGradeParamsUpload",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ColorGradeParamsUploadNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer"}, .PublishKeys = {{"buffer", Names::Res::ColorGradeParams}}});

    (void)registry.Register(
        "FullscreenShader",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<FullscreenShaderNode>(); },
        /*perView*/ true,
        FullscreenShaderResourceFields());

    (void)registry.Register(
        "DepthPixelation",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<DepthPixelationNode>(); },
        /*perView*/ true,
        FullscreenShaderResourceFields());

    (void)registry.Register(
        "TemporalFullscreenShader",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<TemporalFullscreenShaderNode>(); },
        /*perView*/ true,
        FullscreenShaderResourceFields());

    (void)registry.Register(
        "ComputeShader",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ComputeShaderNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"targetTexture", "targetBuffer"},
         .RefMapKeys = {"inputs", "buffers"},
         .PublishKeys = {{"targetTexture", ""}, {"targetBuffer", ""}},
         .WriteAccessKeys = {{.RefMapKey = "buffers", .AccessMapKeys = {"bufferUsages"}, .ReadWriteWrites = true},
                             {.RefMapKey = "buffers", .AccessMapKeys = {"uniformWrites"}},
                             {.RefMapKey = "inputs", .AccessMapKeys = {"inputUsages", "textureUsages"}}}});

    (void)registry.Register(
        "SkyRender",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<SkyRenderNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}},
                                         .StaticPublishNames = {Names::Res::SkyBackdrop}});

    (void)registry.Register(
        "ShadowMap",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ShadowMapNode>(); },
        /*perView*/ true,
        ShadowMapResourceFields());

    // IBL bake (environment cubes + BRDF LUT) is view-independent, so it
    // declares once per frame at frame scope — perView=false.
    (void)registry.Register(
        "IBLGen",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<IBLGenNode>(); },
        /*perView*/ false);

    // DDGI probe field is world-space, view-independent — same reasoning
    // as IBLGen: declares once per frame at frame scope, perView=false.
    (void)registry.Register(
        "DDGIGen",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<DDGINode>(); },
        /*perView*/ false);

    (void)registry.Register("DecalProjector", [] { return std::make_unique<DecalProjectorNode>(); }, true);

    (void)registry.Register(
        "LensFlare",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<LensFlareRenderNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.Register(
        "SunGlare",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<SunGlareRenderNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.Register(
        "RainStreaks",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<RainStreaksNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output", "depth"},
                                         .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.Register(
        "LightningBolt",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<LightningBoltNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {{"output", RenderGraph::RGResourceKind::Texture},
                                                     {"depth", RenderGraph::RGResourceKind::Texture},
                                                     {"viewParams", RenderGraph::RGResourceKind::Buffer},
                                                     {"exposure", RenderGraph::RGResourceKind::Buffer}},
                                         .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.Register(
        "Outline",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<OutlineNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.Register(
        "VolumetricFog",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<VolumetricFogNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
         .PublishKeys = {{"output", Names::View::Resolve}},
         .StaticPublishNames = {Names::View::DepthResolvedPostOcean, Names::Res::VolumetricFogParams,
                                Names::Res::VolumetricFog}});

    // Two-phase HZB occlusion (R2.1) nodes, wired into the ForwardPlus
    // blueprints after WorldRender. HZBBuild builds the MIN/occlusion
    // pyramid for a view that opted in via HzbCullingStrategy, nothing for
    // any other view. (The MAX/nearest reflection pyramid is built by the
    // reflections node from the final depth, with its own instance.) The phase-B
    // cull/scatter nodes stay inert without a slicePhase==1 reservation, so
    // probes and thumbnails still pay zero cost; scene panes and the Game
    // View DO opt in, so one frame commonly carries several HZB views
    // through the single node object this registration creates.
    (void)registry.Register(
        "HZBBuild",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<HZBBuildNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", Names::View::HZB}}});

    (void)registry.Register(
        "OcclusionCullP2",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<OcclusionCullP2Node>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input"}});

    (void)registry.Register(
        "ScatterB",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ScatterBNode>(); },
        /*perView*/ true);

    // Sorted transparent (order-dependent Blend) drain, relocated out of
    // WorldRenderNode so it runs after HZBBuild/OcclusionCullP2/ScatterB
    // (transparency-scale S1). Placed after ScatterB in the ForwardPlus
    // blueprints; inert for views whose sorted set did not engage.
    (void)registry.Register(
        "SortedTransparent",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<SortedTransparentNode>(); },
        /*perView*/ true);

    (void)registry.Register(
        "ClusterLODSoftwareRaster",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ClusterLODSoftwareRasterNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {{"hzb", RenderGraph::RGResourceKind::Texture},
                                                     {"depthOut", RenderGraph::RGResourceKind::Texture},
                                                     {"normalUvOut", RenderGraph::RGResourceKind::Texture}}});

    (void)registry.Register(
        "LensDistortion",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<LensDistortionNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.Register(
        "GaussianSplatting",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<GaussianSplattingNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}}});

    (void)registry.Register(
        "ParticleMedia",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<ParticleMediaNode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}}});

    (void)registry.Register(
        "WorldSpaceUI",
        []() -> std::unique_ptr<IRenderPipelineNode>
        { return std::make_unique<WorldSpaceUINode>(); },
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}}});
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
