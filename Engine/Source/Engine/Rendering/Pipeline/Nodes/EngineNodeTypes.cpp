#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"

#include "Engine/Rendering/Pipeline/Nodes/AONode.h"
#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LensDistortionNode.h"
#include "Engine/Rendering/Pipeline/Nodes/CameraRainNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ParticleMediaNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldSpaceUINode.h"
#include "Engine/Rendering/Pipeline/Nodes/AutoExposureNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LocalExposureNode.h"
#include "Engine/Rendering/Pipeline/Nodes/NeuralLookNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SubsurfaceScatteringNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SurfaceBlendNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VariableRateShadingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/FrameInterpolationNode.h"
#include "Engine/Rendering/Pipeline/Nodes/HairRenderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/NextGenDebugOverlayNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ReactiveMaskNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VisBufferDecalNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VolumetricFroxelLightingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldPosReconstructNode.h"
#include "Engine/Rendering/Pipeline/Nodes/AdaptiveVoxelOitNode.h"
#include "Engine/Rendering/Pipeline/Nodes/RestirDirectLightingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRadianceCacheNode.h"
#include "Engine/Rendering/Pipeline/Nodes/RadianceCascadesNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SpatiotemporalDenoiserNode.h"
#include "Engine/Rendering/Pipeline/Nodes/RestirSpecularGINode.h"
#include "Engine/Rendering/Pipeline/Nodes/ClusterLODVisPipelineNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ClusterLODSoftwareRasterNode.h"
#include "Engine/Rendering/Pipeline/Nodes/TemporalSuperResolutionNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ColorGradeParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ComicOutlineNode.h"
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
    (void)registry.RegisterNode<WorldRenderNode>(
        "WorldRender",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .StaticPublishNames = {Names::View::EffectiveColor, Names::View::NormalRoughness,
                                   Names::View::NormalRoughnessWritten,
                                   Names::View::SSRSpecularWeight, Names::View::SSRSpecularRadiance,
                                   Names::View::DDGIResolveLobes, Names::View::DDGIResolveIrradiance,
                                   Names::View::DDGIResolveGatherNormal, Names::View::SurfaceBlendId,
                                   Names::View::SurfaceBlendIdWritten},
            .ReadsViewResources = {RenderPipelineViewResource::ViewParameters,
                                   RenderPipelineViewResource::PrepassDepth,
                                   RenderPipelineViewResource::Shadows}});

    (void)registry.RegisterNode<TransmissivePassNode>(
        "TransmissiveRender",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output", "clouds"}});

    (void)registry.RegisterNode<DepthPrepassNode>(
        "DepthPrepass",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"depth", RenderGraph::RGResourceKind::Texture}},
            .PublishKeys = {{"depth", Names::View::Depth}},
            .ReadsViewResources = {RenderPipelineViewResource::ViewParameters},
            .WritesViewResources = {RenderPipelineViewResource::PrepassDepth}});

    (void)registry.RegisterNode<DepthResolveNode>(
        "DepthResolve",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"output", RenderGraph::RGResourceKind::Texture}},
            .PublishKeys = {{"output", Names::View::DepthResolved}},
            .StaticPublishNames = {Names::View::OccluderDepthResolved},
            .ReadsViewResources = {RenderPipelineViewResource::PrepassDepth}});

    (void)registry.RegisterNode<AONode>(
        "AmbientOcclusion",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::GTAO}}});

    (void)registry.RegisterNode<PlanarReflectionNode>(
        "PlanarReflection",
        /*perView*/ true);

    (void)registry.RegisterNode<ScreenSpaceReflectionsNode>(
        "ScreenSpaceReflections",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", "HDRSSSR"}},
                                         .StaticPublishNames = {Names::View::DepthResolvedPostOcean,
                                                                Names::View::SSRHiZ}});

    (void)registry.RegisterNode<PathTracingNode>(
        "PathTracing",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", "HDRPathTrace"}}});

    (void)registry.RegisterNode<FidelityFXDofNode>(
        "FidelityFXDepthOfField",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output", "exposureBuffer"},
                                         .PublishKeys = {{"output", ""}}});

    (void)registry.RegisterNode<MotionBlurNode>(
        "MotionBlur",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output"},
                                         .PublishKeys = {{"output", "HDRMotionBlur"}}});

    (void)registry.RegisterNode<LocalExposureNode>(
        "LocalExposure",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "exposureBuffer", "output"},
                                         .PublishKeys = {{"output", "HDRLocalExposure"}}});

    (void)registry.RegisterNode<NeuralLookNode>(
        "NeuralLook",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "normalRoughness", "exposureBuffer", "output"},
                                         .PublishKeys = {{"output", "HDRNeuralLook"}}});

    (void)registry.RegisterNode<SubsurfaceScatteringNode>(
        "SubsurfaceScattering",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "mask", "output"},
                                         .PublishKeys = {{"output", "HDRSubsurface"}}});

    (void)registry.RegisterNode<SurfaceBlendNode>(
        "SurfaceBlend",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "surfaceId", "output"},
                                         .PublishKeys = {{"output", "SceneColor"}}});

    (void)registry.RegisterNode<VariableRateShadingNode>(
        "VariableRateShading",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "motion", "output"},
                                         .PublishKeys = {{"output", Names::View::VRSRateImage}}});

    (void)registry.RegisterNode<FrameInterpolationNode>(
        "FrameInterpolation",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", "LDRAfterFrameInterpolation"}}});

    (void)registry.RegisterNode<WorldPosReconstructNode>(
        "WorldPosReconstruct",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {"depth", "sceneColor", "worldPosOut", "normalOut", "albedoMetallicOut"},
            .PublishKeys = {{"worldPosOut", Names::View::WorldPosDepth},
                            {"normalOut", Names::View::WorldNormalRoughness},
                            {"albedoMetallicOut", Names::View::AlbedoMetallic}}});

    (void)registry.RegisterNode<ReactiveMaskNode>(
        "ReactiveMask",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {"currentColor", "opaqueColor", "motion", "depth", "output"},
            .PublishKeys = {{"output", Names::View::ReactiveMask}},
            .StaticPublishNames = {"ReactiveMask"}});

    (void)registry.RegisterNode<AdaptiveVoxelOitNode>(
        "AdaptiveVoxelOit",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output",
                                                     {"fragments", RenderGraph::RGResourceKind::Buffer}},
                                         .PublishKeys = {{"output", "HDROit"}}});

    (void)registry.RegisterNode<RestirDirectLightingNode>(
        "RestirDirectLighting",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {"passthrough", "depth", "worldPos", "normalRoughness", "albedoMetallic", "shadowMask",
                        "output", {"lightBuffer", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"output", "ReSTIRDirectLight"}}});

    (void)registry.RegisterNode<WorldRadianceCacheNode>(
        "WorldRadianceCache",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"depth", "worldPos", "worldNormal", "albedoMetallic",
                                                     "directLight", "sceneColor", "hzb", "output"},
                                         .PublishKeys = {{"output", "IndirectGI"}}});

    (void)registry.RegisterNode<RadianceCascadesNode>(
        "RadianceCascades",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {"depth", "worldPos", "worldNormal", "sceneColor", "output"},
            .PublishKeys = {{"output", "IndirectGI"}}});

    (void)registry.RegisterNode<SpatiotemporalDenoiserNode>(
        "SpatiotemporalDenoiser",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "worldPos", "normalRoughness", "motion",
                                                     "output"},
                                         .PublishKeys = {{"output", "DenoisedRadiance"}}});

    (void)registry.RegisterNode<RestirSpecularGINode>(
        "RestirSpecularGI",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"depth", "worldPos", "normalRoughness", "albedoMetallic",
                                                     "sceneColor", "motion", "output"},
                                         .PublishKeys = {{"output", "SpecularGI"}}});

    (void)registry.RegisterNode<ClusterLODVisPipelineNode>(
        "ClusterLODVisPipeline",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {"virtualShadowMask", "hzb", "sceneColor", "sceneDepth", "output", "depthOut", "normalOut",
                        {"visBufferOut", RenderGraph::RGResourceKind::Buffer},
                        {"viewBuffer", RenderGraph::RGResourceKind::Buffer},
                        {"instances", RenderGraph::RGResourceKind::Buffer},
                        {"clusters", RenderGraph::RGResourceKind::Buffer},
                        {"candidates", RenderGraph::RGResourceKind::Buffer},
                        {"vertices", RenderGraph::RGResourceKind::Buffer},
                        {"indices", RenderGraph::RGResourceKind::Buffer},
                        {"materials", RenderGraph::RGResourceKind::Buffer},
                        {"cullState", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"output", "ClusterLODShadedColor"},
                            {"depthOut", "ClusterLODVisDepth"},
                            {"normalOut", "ClusterLODVisNormalRoughness"},
                            {"visBufferOut", "ClusterLODVisBuffer"}},
            .StaticPublishNames = {"ClusterLODVisDepth", "ClusterLODVisNormalRoughness"}});

    (void)registry.RegisterNode<HairRenderNode>(
        "HairRender",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output"},
                                         .PublishKeys = {{"output", "SceneColorHair"}}});

    (void)registry.RegisterNode<VisBufferDecalNode>(
        "VisBufferDecal",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "worldPos", "normalRoughness", "output"},
                                         .PublishKeys = {{"output", "HDRVisDecal"}}});

    (void)registry.RegisterNode<VolumetricFroxelLightingNode>(
        "VolumetricFroxelLighting",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "output"},
                                         .PublishKeys = {{"output", "HDRVolumetricFroxel"}}});

    (void)registry.RegisterNode<NextGenDebugOverlayNode>(
        "NextGenDebugOverlay",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", "HDRLocalExposure"}}});

    (void)registry.RegisterNode<TemporalSuperResolutionNode>(
        "TemporalSuperResolution",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "motion", "reactive", "output"},
                                         .PublishKeys = {{"output", "UpscaledColor"}}});

    (void)registry.RegisterNode<AutoExposureNode>(
        "AutoExposure",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input"}, .StaticPublishNames = {Names::Res::ExposureHistory}});

    // TemporalAA, TemporalFxaa, Smaa and RenderScaleUpscale publish their output
    // name whether they run or not: the passthrough stitches the input through
    // under the same name.
    (void)registry.RegisterNode<TemporalAANode>(
        "TemporalAA",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "HDRTemporalAA"}}});

    (void)registry.RegisterNode<TemporalFxaaNode>(
        "TemporalFxaa",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "LDRFxaa"}}});

    (void)registry.RegisterNode<SmaaNode>(
        "Smaa",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "LDRSmaa"}}});

    (void)registry.RegisterNode<PixelPerfectUpscaleNode>(
        "PixelPerfectUpscale",
        true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "HDRPixelPerfect"}}});

    (void)registry.RegisterNode<RenderScaleUpscaleNode>(
        "RenderScaleUpscale",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", "HDRUpscaled"}}});

    (void)registry.RegisterNode<LightUploadNode>(
        "LightUpload",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer", "forwardBuffer"},
                                         .PublishKeys = {{"buffer", Names::Res::LightBuffer}, {"forwardBuffer", ""}}});

    (void)registry.RegisterNode<ViewParamsUploadNode>(
        "ViewParamsUpload",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"buffer", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"buffer", Names::Res::ViewParams}},
            .WritesViewResources = {RenderPipelineViewResource::ViewParameters}});

    (void)registry.RegisterNode<HeightFogParamsUploadNode>(
        "HeightFogParamsUpload",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer"}, .PublishKeys = {{"buffer", Names::Res::HeightFogParams}}});

    (void)registry.RegisterNode<CpuTextureInputNode>(
        "CpuTextureInput",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output", "parameters"}, .PublishKeys = {{"output", ""}, {"parameters", ""}}});

    (void)registry.RegisterNode<VolumetricCloudsParamsUploadNode>(
        "VolumetricCloudsParamsUpload",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer"}, .PublishKeys = {{"buffer", Names::Res::CloudParams}}});

    (void)registry.RegisterNode<VolumetricCloudsVolumeNode>(
        "VolumetricCloudsVolume",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"cloudParams", RenderGraph::RGResourceKind::Buffer},
                        "shapeNoise",
                        "detailNoise",
                        "weatherMap",
                        "blueNoise",
                        "nearField",
                        "nearLight",
                        "nearDiffuse",
                        "farField",
                        "farLight",
                        "farDiffuse"},
            .StaticPublishNames = {"CloudShapeNoise", "CloudDetailNoise", "CloudWeatherMap",
                                   "CloudBlueNoise", "CloudNearField", "CloudNearLight",
                                   "CloudNearDiffuse", "CloudFarField", "CloudFarLight",
                                   "CloudFarDiffuse"}});

    (void)registry.RegisterNode<VolumetricCloudsWorldCouplingNode>(
        "VolumetricCloudsWorldCoupling",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"cloudParams", RenderGraph::RGResourceKind::Buffer},
                        "nearField",
                        "nearLight",
                        "farField",
                        "farLight"},
            .StaticPublishNames = {Names::Res::CloudPanorama}});

    (void)registry.RegisterNode<ColorGradeParamsUploadNode>(
        "ColorGradeParamsUpload",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"buffer"}, .PublishKeys = {{"buffer", Names::Res::ColorGradeParams}}});

    (void)registry.RegisterNode<FullscreenShaderNode>(
        "FullscreenShader",
        /*perView*/ true,
        FullscreenShaderResourceFields());

    (void)registry.RegisterNode<DepthPixelationNode>(
        "DepthPixelation",
        /*perView*/ true,
        FullscreenShaderResourceFields());

    (void)registry.RegisterNode<TemporalFullscreenShaderNode>(
        "TemporalFullscreenShader",
        /*perView*/ true,
        FullscreenShaderResourceFields());

    (void)registry.RegisterNode<ComputeShaderNode>(
        "ComputeShader",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"targetTexture", "targetBuffer"},
         .RefMapKeys = {"inputs", "buffers"},
         .PublishKeys = {{"targetTexture", ""}, {"targetBuffer", ""}},
         .WriteAccessKeys = {{.RefMapKey = "buffers", .AccessMapKeys = {"bufferUsages"}, .ReadWriteWrites = true},
                             {.RefMapKey = "buffers", .AccessMapKeys = {"uniformWrites"}},
                             {.RefMapKey = "inputs", .AccessMapKeys = {"inputUsages", "textureUsages"}}}});

    (void)registry.RegisterNode<SkyRenderNode>(
        "SkyRender",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}},
                                         .StaticPublishNames = {Names::Res::SkyBackdrop}});

    (void)registry.RegisterNode<ShadowMapNode>(
        "ShadowMap",
        /*perView*/ true,
        ShadowMapResourceFields());

    // IBL bake (environment cubes + BRDF LUT) is view-independent, so it
    // declares once per frame at frame scope — perView=false.
    (void)registry.RegisterNode<IBLGenNode>(
        "IBLGen",
        /*perView*/ false);

    // DDGI probe field is world-space, view-independent — same reasoning
    // as IBLGen: declares once per frame at frame scope, perView=false.
    (void)registry.RegisterNode<DDGINode>(
        "DDGIGen",
        /*perView*/ false);

    (void)registry.RegisterNode<DecalProjectorNode>("DecalProjector", true);

    (void)registry.RegisterNode<LensFlareRenderNode>(
        "LensFlare",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.RegisterNode<SunGlareRenderNode>(
        "SunGlare",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.RegisterNode<RainStreaksNode>(
        "RainStreaks",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output", "depth"},
                                         .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.RegisterNode<LightningBoltNode>(
        "LightningBolt",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {{"output", RenderGraph::RGResourceKind::Texture},
                                                     {"depth", RenderGraph::RGResourceKind::Texture},
                                                     {"viewParams", RenderGraph::RGResourceKind::Buffer},
                                                     {"exposure", RenderGraph::RGResourceKind::Buffer}},
                                         .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.RegisterNode<OutlineNode>(
        "Outline",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"}, .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.RegisterNode<ComicOutlineNode>(
        "ComicOutline",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "depth", "normalRoughness", "output"},
                                         .PublishKeys = {{"output", "HDRComicOutline"}}});

    (void)registry.RegisterNode<VolumetricFogNode>(
        "VolumetricFog",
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
    (void)registry.RegisterNode<HZBBuildNode>(
        "HZBBuild",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"}, .PublishKeys = {{"output", Names::View::HZB}}});

    (void)registry.RegisterNode<OcclusionCullP2Node>(
        "OcclusionCullP2",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input"}});

    (void)registry.RegisterNode<ScatterBNode>(
        "ScatterB",
        /*perView*/ true);

    // Sorted transparent (order-dependent Blend) drain, relocated out of
    // WorldRenderNode so it runs after HZBBuild/OcclusionCullP2/ScatterB
    // (transparency-scale S1). Placed after ScatterB in the ForwardPlus
    // blueprints; inert for views whose sorted set did not engage.
    (void)registry.RegisterNode<SortedTransparentNode>(
        "SortedTransparent",
        /*perView*/ true);

    (void)registry.RegisterNode<ClusterLODSoftwareRasterNode>(
        "ClusterLODSoftwareRaster",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{
            .RefKeys = {{"hzb", RenderGraph::RGResourceKind::Texture},
                        {"depthOut", RenderGraph::RGResourceKind::Texture},
                        {"normalUvOut", RenderGraph::RGResourceKind::Texture},
                        {"viewOut", RenderGraph::RGResourceKind::Buffer},
                        {"instancesOut", RenderGraph::RGResourceKind::Buffer},
                        {"clustersOut", RenderGraph::RGResourceKind::Buffer},
                        {"candidatesOut", RenderGraph::RGResourceKind::Buffer},
                        {"verticesOut", RenderGraph::RGResourceKind::Buffer},
                        {"indicesOut", RenderGraph::RGResourceKind::Buffer},
                        {"materialsOut", RenderGraph::RGResourceKind::Buffer},
                        {"cullStateOut", RenderGraph::RGResourceKind::Buffer}},
            .PublishKeys = {{"depthOut", "ClusterLODDepth"},
                            {"normalUvOut", "ClusterLODNormalUv"},
                            {"viewOut", "ClusterLODView"},
                            {"instancesOut", "ClusterLODInstances"},
                            {"clustersOut", "ClusterLODClusters"},
                            {"candidatesOut", "ClusterLODCandidates"},
                            {"verticesOut", "ClusterLODVertices"},
                            {"indicesOut", "ClusterLODIndices"},
                            {"materialsOut", "ClusterLODMaterials"},
                            {"cullStateOut", "ClusterLODCullState"}}});

    (void)registry.RegisterNode<LensDistortionNode>(
        "LensDistortion",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.RegisterNode<CameraRainNode>(
        "CameraRain",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"input", "output"},
                                         .PublishKeys = {{"output", Names::View::Resolve}}});

    (void)registry.RegisterNode<GaussianSplattingNode>(
        "GaussianSplatting",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}}});

    (void)registry.RegisterNode<ParticleMediaNode>(
        "ParticleMedia",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}}});

    (void)registry.RegisterNode<WorldSpaceUINode>(
        "WorldSpaceUI",
        /*perView*/ true,
        RenderPipelineNodeResourceFields{.RefKeys = {"output"},
                                         .PublishKeys = {{"output", Names::View::Color}}});
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
