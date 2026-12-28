// The per-view DDGI resolve gathers at reduced resolution. The forward pass
// samples both reflection lobes from ge_ddgiResolveLobes.

#include "Engine/Rendering/DDGIProbeFeature.h"

#include <algorithm>
#include <cstdlib>
#include <string>

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"  // Pipeline::Nodes::Detail::BindStorageImageByName
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGFullscreen.h"

namespace GameEngine::Engine::Renderer
{

namespace
{
namespace RG = ::GameEngine::Rendering::RenderGraph;

// Numerator/denominator per Components::DDGIGlossyResolveScale step. Full is
// 1:1, not "no pass": the forward shader has no gather to fall back to, and a
// full-extent resolve is the exact-resolution option.
void ResolveScaleFraction(Components::DDGIGlossyResolveScale scale, uint32_t& outNum,
                          uint32_t& outDen)
{
    switch (scale)
    {
        case Components::DDGIGlossyResolveScale::Quarter:      outNum = 1; outDen = 4; break;
        case Components::DDGIGlossyResolveScale::ThreeQuarter: outNum = 3; outDen = 4; break;
        case Components::DDGIGlossyResolveScale::Full:         outNum = 1; outDen = 1; break;
        case Components::DDGIGlossyResolveScale::Half:
        default:                                               outNum = 1; outDen = 2; break;
    }
}

// Matches ddgi_glossy_resolve.comp's ResolvePush push block.
struct ResolvePush
{
    float DebugInvExposure;
    uint32_t PrevNormalValid;
};

// Matches ddgi_glossy_resolve_blur.comp's BlurParams push block.
struct BlurPush
{
    uint32_t LobesActive;
    float TemporalAlpha;
};

// Matches ssgi_probe_trace.comp's SsgiTraceParams push block.
struct SsgiTracePush
{
    uint32_t FrameIndex;
    uint32_t PrevSceneValid;
    float MaxDistance;
    float Thickness;
    Mathematics::Rect ViewportRect;
};
static_assert(sizeof(SsgiTracePush) == 32, "must match ssgi_probe_trace.comp SsgiTraceParams");

// Matches ssgi_probe_project.comp's SsgiProjectParams push block.
struct SsgiProjectPush
{
    uint32_t FrameIndex;
    uint32_t Mode;
    int32_t StepTiles;
    uint32_t Pad;
};
static_assert(sizeof(SsgiProjectPush) == 16, "must match ssgi_probe_project.comp SsgiProjectParams");

// Matches ssgi_probe_integrate.comp's SsgiIntegrateParams push block.
struct SsgiIntegratePush
{
    uint32_t FrameIndex;
    float Intensity;
    uint32_t Pad0;
    uint32_t Pad1;
};
static_assert(sizeof(SsgiIntegratePush) == 16, "must match ssgi_probe_integrate.comp SsgiIntegrateParams");

constexpr uint32_t kSsgiProbeTile = 8u;
constexpr uint32_t kSsgiProbeRays = 4u;
// GE_SsgiProbe std430 layout: position(16) + normal(16) + 9 * vec4 sh(144) = 176 bytes.
constexpr uint64_t kSsgiProbeBytes = 176ull;

// History retention for the resolve's temporal accumulation (see the blur
// shader). Averages the DDGI solve's per-frame probe-batch bursts out of the
// resolve so a sparse Manual-fit field stops jittering on bright surfaces;
// 0.9 is ~10-frame smoothing, low enough that diffuse GI still tracks a slow
// lighting change. Depth rejection in the shader drops stale history, so this
// only smooths where the surface persists frame to frame. GE_DDGI_RESOLVE_TEMPORAL
// overrides it (0 disables, for A/B and as a kill-switch); read once.
float ResolveTemporalAlpha()
{
    static const float alpha = []
    {
        if (const char* env = std::getenv("GE_DDGI_RESOLVE_TEMPORAL"))
            return std::clamp(static_cast<float>(std::atof(env)), 0.0f, 0.99f);
        return 0.9f;
    }();
    return alpha;
}
}  // namespace

bool DDGIProbeFeature::DeclareGlossyResolveForView(
    Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
    Rendering::BufferHandle viewParams, uint64_t viewParamsOffset, uint64_t viewParamsSize,
    Rendering::RenderGraph::RGTexture viewDepth, uint32_t renderWidth, uint32_t renderHeight,
    uint32_t viewId, float viewExposureScale, const char* passName,
    Rendering::RenderGraph::RGTexture& outLobes,
    Rendering::RenderGraph::RGTexture& outIrradiance, Rendering::RenderGraph::RGTexture& outGatherNormal,
    Rendering::RenderGraph::RGTexture& outShadingNormal,
    Rendering::RenderGraph::RGTexture contactGIHiZ,
    Rendering::RenderGraph::RGBuffer exposureHistoryRG,
    Rendering::BufferHandle exposureHistory, uint64_t exposureHistoryOffset, uint64_t exposureHistorySize,
    const Mathematics::Rect& viewportRect)
{
    // NOT gated on EnableGlossy. This pass resolves the diffuse irradiance as
    // well as the two specular lobes, and Includes/ibl.glsl deliberately keeps
    // no per-fragment diffuse fallback — so gating the pass on a specular
    // toggle left every volume that did not opt into glossy with no probe
    // diffuse at all. EnableGlossy gates the lobe blend/upload work and the
    // shader's specular composite (uParams1.z); it must not gate diffuse. On the
    // Compatibility profile this remains the only DDGI diffuse path (ibl.glsl is
    // resolve-only there); running unconditionally covers that case too.
    if (!m_Device)
        return false;
    if (!viewParams.IsValid() || !viewDepth.IsValid() || renderWidth == 0 || renderHeight == 0)
        return false;
    // The kernel reconstructs positions from a sampler2D depth; an MSAA depth
    // (a pipeline without a DepthResolve node) cannot feed it — the view
    // keeps the inline per-fragment gather instead.
    if (frame.Graph().ResourceDesc(viewDepth.Id).SampleCount > 1)
        return false;
    if (!LoadKernel("Shaders/ddgi_glossy_resolve.shaderpkg", m_GlossyResolve, "DDGI.GlossyResolve"))
        return false;
    // The blur is part of the path's quality contract (an unblurred reduced
    // resolve shows square texel steps on curved reflectors), so a missing
    // blur kernel disables the whole scaled path rather than shipping the
    // blocky look.
    if (!LoadKernel("Shaders/ddgi_glossy_resolve_blur.shaderpkg", m_GlossyResolveBlur,
                    "DDGI.GlossyResolveBlur"))
        return false;
    if (!m_GlossyResolveDepthSampler.IsValid())
        m_GlossyResolveDepthSampler = m_Device->CreateSampler(
            Rendering::SamplerDesc::PointClamp("DDGI.GlossyResolve.DepthSampler"));

    // With the specular composite off, the resolve carries irradiance only.
    // Native backends alias the unused lobe bindings to irradiance. Devices
    // that reject writable aliases need distinct placeholders instead; these
    // are only 1x1 because the kernels skip every lobe tap and store.
    // Includes/ibl.glsl reads the lobes only under the same C0 UBO flag.
    // Same expression UploadVolumeData writes into that flag.
    const bool lobes = GlossyLobesActive();
    const bool separateLobeBindings =
        lobes || !m_Device->GetCapabilities().supportsAliasedStorageTextureBindings;

    uint32_t num = 0;
    uint32_t den = 1;
    ResolveScaleFraction(m_Volume.GlossyResolveScale, num, den);
    const uint32_t w = std::max(1u, (renderWidth * num + den / 2) / den);
    const uint32_t h = std::max(1u, (renderHeight * num + den / 2) / den);

    // POOL imports, not transients: both textures enter the world pass's
    // declaration-time binding table (BuildPassResourcesRG needs the physical
    // at declaration) — same reason DepthResolve/GTAO pool their outputs.
    Rendering::TextureDesc td{};
    td.width = w;
    td.height = h;
    td.depth = 1;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
    td.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                     Rendering::TextureUsage::ShaderResource);
    const std::string irrPool = "DDGIGlossyResolve.Irradiance." + std::to_string(viewId);
    td.debugName = irrPool.c_str();
    const RG::RGTexture irradiance = frame.ImportPersistentTexture(irrPool.c_str(), td);
    // Blurred copies — what the world pass actually samples. The raw gather
    // targets stay private to this file's two passes.
    // The fresh flags say whether the pool kept each buffer's memory. A fresh
    // buffer holds undefined contents (pool memory is never zeroed, and freed
    // memory can hold NaN), so it must never be read as history.
    const std::string irrBlurPool = "DDGIGlossyResolve.IrradianceBlur." + std::to_string(viewId);
    td.debugName = irrBlurPool.c_str();
    bool irradianceBlurFresh = false;
    const RG::RGTexture irradianceBlur = frame.ImportPersistentTexture(irrBlurPool.c_str(), td, &irradianceBlurFresh);
    // Second buffer for the irradiance temporal accumulation: each frame reads
    // the previous result (reprojected) from one and writes this frame's into
    // the other, so the reprojected read can never touch a texel another thread
    // wrote this frame. Ping-pong by frame parity.
    const std::string irrBlurBPool = "DDGIGlossyResolve.IrradianceBlurB." + std::to_string(viewId);
    td.debugName = irrBlurBPool.c_str();
    bool irradianceBlurBFresh = false;
    const RG::RGTexture irradianceBlurB =
        frame.ImportPersistentTexture(irrBlurBPool.c_str(), td, &irradianceBlurBFresh);
    // The normal each irradiance texel was gathered for: the guide of the forward upsample.
    // The resolve writes every texel each frame.
    const std::string gatherNormalPool = "DDGIGlossyResolve.GatherNormal." + std::to_string(viewId);
    td.debugName = gatherNormalPool.c_str();
    const RG::RGTexture gatherNormal = frame.ImportPersistentTexture(gatherNormalPool.c_str(), td);
    if (!irradiance.IsValid() || !irradianceBlur.IsValid() || !irradianceBlurB.IsValid() ||
        !gatherNormal.IsValid())
        return false;
    const bool evenFrame = (frame.FrameIndex() & 1ull) == 0ull;
    const RG::RGTexture irrHistoryRead = evenFrame ? irradianceBlur : irradianceBlurB;
    const RG::RGTexture irrHistoryWrite = evenFrame ? irradianceBlurB : irradianceBlur;
    const bool irrHistoryAbsent = evenFrame ? irradianceBlurFresh : irradianceBlurBFresh;

    // Shading-normal history at RENDER extent: the world pass rasterizes its
    // normal MRT slice into one buffer while the resolve reads the other,
    // ping-pong by the same parity as the irradiance history (whose alpha
    // carries the depth the reprojection tests against). Persistent, not
    // transient, so last frame's write survives into this frame. Same
    // format and clear contract as ReflectionsProvider's own slice.
    Rendering::TextureDesc nd{};
    nd.width = renderWidth;
    nd.height = renderHeight;
    nd.depth = 1;
    nd.mipLevels = 1;
    nd.arrayLayers = 1;
    nd.sampleCount = 1;
    nd.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
    nd.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                     Rendering::TextureUsage::ShaderResource);
    // The fresh flags say whether the pool kept each buffer's memory: a
    // resize or age-out hands back undefined contents under the same name.
    const std::string normalPool = "DDGIGlossyResolve.Normal." + std::to_string(viewId);
    nd.debugName = normalPool.c_str();
    bool normalAFresh = false;
    const RG::RGTexture normalA = frame.ImportPersistentTexture(normalPool.c_str(), nd, &normalAFresh);
    const std::string normalBPool = "DDGIGlossyResolve.NormalB." + std::to_string(viewId);
    nd.debugName = normalBPool.c_str();
    bool normalBFresh = false;
    const RG::RGTexture normalB = frame.ImportPersistentTexture(normalBPool.c_str(), nd, &normalBFresh);
    if (!normalA.IsValid() || !normalB.IsValid())
        return false;
    const RG::RGTexture normalRead = evenFrame ? normalA : normalB;
    const RG::RGTexture normalWrite = evenFrame ? normalB : normalA;
    const bool normalReadFresh = evenFrame ? normalAFresh : normalBFresh;
    const bool prevNormalValid =
        !normalReadFresh && frame.FrameIndex() > 0ull &&
        GlossyResolveNormalWrittenFrame(viewId) == frame.FrameIndex() - 1ull;
    RG::RGTexture rough = irradiance;
    RG::RGTexture glossy = irradiance;
    if (separateLobeBindings)
    {
        if (!lobes)
        {
            td.width = 1;
            td.height = 1;
        }
        const std::string roughPool = "DDGIGlossyResolve.Rough." + std::to_string(viewId);
        td.debugName = roughPool.c_str();
        rough = frame.ImportPersistentTexture(roughPool.c_str(), td);
        const std::string glossyPool = "DDGIGlossyResolve.Glossy." + std::to_string(viewId);
        td.debugName = glossyPool.c_str();
        glossy = frame.ImportPersistentTexture(glossyPool.c_str(), td);
        if (!rough.IsValid() || !glossy.IsValid())
            return false;
    }

    // The blur always binds the array as storage, even when the specular
    // composite is off and the kernel skips the lobe writes.
    td.width = lobes ? w : 1;
    td.height = lobes ? h : 1;
    td.arrayLayers = 2;
    const std::string lobesBlurPool = "DDGIGlossyResolve.LobesBlur." + std::to_string(viewId);
    td.debugName = lobesBlurPool.c_str();
    const RG::RGTexture lobesBlur = frame.ImportPersistentTexture(lobesBlurPool.c_str(), td);
    if (!lobesBlur.IsValid())
        return false;

    // Everything the gather include (Includes/ddgi_probes.glsl) binds,
    // resolved with the SAME fallback contract RenderServicesWorldPass uses
    // for the forward pass: black textures / zero-weighted UBO / all-zero
    // probe state whenever a cascade's resources are absent, so the
    // descriptor set is always complete and the UBO enabled flags remain the
    // only sampling gate.
    auto& textures = services.Textures();
    const Rendering::TextureHandle blackTex = textures.GetDefaultBlackTexture();
    const Rendering::SamplerHandle fallbackSampler =
        textures.GetSampler(Rendering::SamplerPreset::LinearClamp);
    Rendering::SamplerHandle atlasSampler = m_AtlasSampler;
    if (!atlasSampler.IsValid())
        atlasSampler = fallbackSampler;
    auto atlasOrBlack = [&](Rendering::TextureHandle atlas)
    { return atlas.IsValid() ? atlas : blackTex; };

    const Rendering::BufferHandle volumeData = UploadVolumeData(m_Device);
    const Rendering::BufferHandle volumeDataFine = UploadVolumeDataFine(m_Device);
    const ProbeStateBinding probeState = GetProbeStateBinding();
    const ProbeStateBinding probeStateFine = GetProbeStateBindingFine();
    const Rendering::TextureHandle irradianceAtlas = atlasOrBlack(m_C0.IrradianceAtlas);
    const Rendering::TextureHandle depthAtlas = atlasOrBlack(m_C0.DepthAtlas);
    const Rendering::TextureHandle irradianceAtlasFine = atlasOrBlack(m_C1.IrradianceAtlas);
    const Rendering::TextureHandle depthAtlasFine = atlasOrBlack(m_C1.DepthAtlas);
    const Rendering::TextureHandle roughAtlas = atlasOrBlack(m_C0Refl.RoughAtlas);
    const Rendering::TextureHandle glossyAtlas = atlasOrBlack(m_C0Refl.GlossyAtlas);
    const Rendering::TextureHandle roughAtlasFine = atlasOrBlack(m_C1Refl.RoughAtlas);
    const Rendering::TextureHandle glossyAtlasFine = atlasOrBlack(m_C1Refl.GlossyAtlas);
    if (!volumeData.IsValid() || !volumeDataFine.IsValid())
        return false;
    // Each cascade's upload passes write the atlases in DDGIGen, recorded
    // before the views, and a cascade (re)allocation clears its probe state
    // with a compute pass in the same frame. Only declared reads order the
    // resolve after them: without the probe-state read the resolve could read
    // the uncleared allocation, and one non-finite frame of irradiance stays
    // in the temporal history for good.
    const GatherReadsRG gatherReads = ImportGatherReads(frame);

    const Rendering::ComputePipelineId pipelineId = m_GlossyResolve.PipelineId;
    const Rendering::DescriptorSetLayoutDesc set0Layout = m_GlossyResolve.Set0Layout;
    const Rendering::ShaderMeta* meta = m_GlossyResolve.Meta.get();
    const Rendering::SamplerHandle depthSampler = m_GlossyResolveDepthSampler;
    // The static (Fixed/Manual/Physical) scale only: the debug overlay is a
    // diagnostic and does not chase auto-exposure adaptation.
    const ResolvePush resolvePush{1.0f / std::max(viewExposureScale, 1.0e-6f),
                                  prevNormalValid ? 1u : 0u};

    frame.AddComputePass(
        passName, Rendering::PassPhase::kDefault,
        [&](RG::RGPassBuilder& p)
        {
            p.UsePipeline(pipelineId);
            p.Read(viewDepth, RG::RGTextureRead::Sampled);
            // Declared reads even when the kernel is told not to sample them
            // (prevNormalValid 0): the descriptor set stays complete and the
            // graph keeps the persistent textures in a sampled layout.
            p.Read(normalRead, RG::RGTextureRead::Sampled);
            p.Read(irrHistoryRead, RG::RGTextureRead::Sampled);
            for (const RG::RGTexture& atlas : gatherReads.Atlases)
                if (atlas.IsValid())
                    p.Read(atlas, RG::RGTextureRead::Sampled);
            for (const RG::RGBuffer& probeStateRG : gatherReads.ProbeStates)
                if (probeStateRG.IsValid())
                    p.Read(probeStateRG, RG::RGBufferRead::Storage);
            if (separateLobeBindings)
            {
                p.Write(rough, RG::RGTextureWrite::Storage);
                p.Write(glossy, RG::RGTextureWrite::Storage);
            }
            p.Write(irradiance, RG::RGTextureWrite::Storage);
            p.Write(gatherNormal, RG::RGTextureWrite::Storage);
        },
        [viewDepth, rough, glossy, irradiance, gatherNormal, normalRead, irrHistoryRead, viewParams,
         viewParamsOffset, viewParamsSize, volumeData,
         volumeDataFine, probeState, probeStateFine, irradianceAtlas, depthAtlas,
         irradianceAtlasFine, depthAtlasFine, roughAtlas, glossyAtlas, roughAtlasFine,
         glossyAtlasFine, atlasSampler, depthSampler, pipelineId, set0Layout, meta, resolvePush,
         w, h](RG::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl || !meta)
                return;
            const auto depthTex = ctx.GetTexture(viewDepth);
            const auto roughTex = ctx.GetTexture(rough);
            const auto glossyTex = ctx.GetTexture(glossy);
            const auto irradianceTex = ctx.GetTexture(irradiance);
            const auto gatherNormalTex = ctx.GetTexture(gatherNormal);
            const auto prevNormalTex = ctx.GetTexture(normalRead);
            const auto prevIrradianceTex = ctx.GetTexture(irrHistoryRead);
            if (!depthTex.IsValid() || !roughTex.IsValid() || !glossyTex.IsValid() ||
                !irradianceTex.IsValid() || !gatherNormalTex.IsValid() || !prevNormalTex.IsValid() ||
                !prevIrradianceTex.IsValid())
                return;

            Rendering::DescriptorSetDesc dsDesc{};
            dsDesc.layout = set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "DDGI.GlossyResolve.Set0";
            auto ds = dev->CreateDescriptorSet(dsDesc);

            Rendering::NamedDescriptorWriter wd(dev, ds, *meta, 0);
            wd.AddCombinedImageSampler("uViewDepth", depthTex, depthSampler);
            // Point-sampled like the depth: an octahedral code and a depth
            // guide both stop being themselves under a bilinear mix.
            wd.AddCombinedImageSampler("uPrevNormal", prevNormalTex, depthSampler);
            wd.AddCombinedImageSampler("uPrevIrradiance", prevIrradianceTex, depthSampler);
            wd.AddUniformBuffer("ViewParams", viewParams, viewParamsOffset, viewParamsSize);
            // Instance names for the UBOs, block names for the SSBOs — what
            // SPIRV-Reflect surfaces (RenderServicesWorldPass's doc on
            // "DDGIVolume"). Try* for the samplers the gather never touches
            // (e.g. the irradiance atlases): the compiler may strip them.
            wd.AddUniformBuffer("DDGIVolume", volumeData, 0, GetVolumeDataSize());
            wd.AddUniformBuffer("DDGIVolumeFine", volumeDataFine, 0, GetVolumeDataSize());
            wd.AddStorageBuffer("DDGIProbeStateRO", probeState.Buffer, 0, probeState.Bytes);
            wd.AddStorageBuffer("DDGIProbeStateFineRO", probeStateFine.Buffer, 0,
                                probeStateFine.Bytes);
            // The atlases are separate images over the shared linear clamp sampler (frame_samplers.glsl).
            wd.TryAddTexture("ge_ddgiIrradianceAtlasTex", irradianceAtlas);
            wd.TryAddTexture("ge_ddgiIrradianceAtlasFineTex", irradianceAtlasFine);
            wd.AddTexture("ge_ddgiDepthAtlasTex", depthAtlas);
            wd.AddTexture("ge_ddgiDepthAtlasFineTex", depthAtlasFine);
            wd.AddTexture("ge_ddgiRoughAtlasTex", roughAtlas);
            wd.AddTexture("ge_ddgiGlossyAtlasTex", glossyAtlas);
            wd.AddTexture("ge_ddgiRoughAtlasFineTex", roughAtlasFine);
            wd.AddTexture("ge_ddgiGlossyAtlasFineTex", glossyAtlasFine);
            wd.AddSampler("ge_linearClampSampler", atlasSampler);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *meta, "uResolveRough",
                                                            roughTex);
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *meta, "uResolveGlossy",
                                                            glossyTex);
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *meta, "uResolveIrradiance",
                                                            irradianceTex);
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *meta, "uResolveNormal",
                                                            gatherNormalTex);

            Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipelineId);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0, ds, pipe);
            cl->SetPushConstants(resolvePush);
            cl->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
        });

    // Screen-space sparse-probe Contact GI (Solstice): layers near-field HZB
    // screen bounce in front of DDGI resolve irradiance before the spatial/temporal
    // resolve blur so World / ForwardPlus IBL consumes it with zero extra forward cost.
    RG::RGTexture blurIrradianceInput = irradiance;
    if (IsContactGIActive() && contactGIHiZ.IsValid() && exposureHistory.IsValid() &&
        LoadKernel("Shaders/ssgi_probe_trace.shaderpkg", m_SsgiTrace, "SSGI.ProbeTrace") &&
        LoadKernel("Shaders/ssgi_probe_project.shaderpkg", m_SsgiProject, "SSGI.ProbeProject") &&
        LoadKernel("Shaders/ssgi_probe_integrate.shaderpkg", m_SsgiIntegrate, "SSGI.ProbeIntegrate"))
    {
        const uint32_t gridX = std::max(1u, (w + kSsgiProbeTile - 1u) / kSsgiProbeTile);
        const uint32_t gridY = std::max(1u, (h + kSsgiProbeTile - 1u) / kSsgiProbeTile);
        const uint32_t probeCount = gridX * gridY;
        const uint64_t probeBufBytes = static_cast<uint64_t>(probeCount) * kSsgiProbeBytes;

        Rendering::TextureDesc rayDesc{};
        rayDesc.width = gridX * kSsgiProbeRays;
        rayDesc.height = gridY * kSsgiProbeRays;
        rayDesc.depth = 1;
        rayDesc.mipLevels = 1;
        rayDesc.arrayLayers = 1;
        rayDesc.sampleCount = 1;
        rayDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
        rayDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                              Rendering::TextureUsage::ShaderResource);
        rayDesc.debugName = "DDGIContactGI.TracedRays";
        const RG::RGTexture tracedRays =
            frame.CreateTexture((std::string(passName) + ".ContactGITraced").c_str(), rayDesc);

        Rendering::TextureDesc combinedDesc = td;
        combinedDesc.width = w;
        combinedDesc.height = h;
        combinedDesc.arrayLayers = 1;
        combinedDesc.debugName = "DDGIContactGI.CombinedIrradiance";
        const RG::RGTexture combinedIrr =
            frame.CreateTexture((std::string(passName) + ".ContactGICombined").c_str(), combinedDesc);

        Rendering::BufferDesc probeBufDesc{};
        probeBufDesc.size = static_cast<size_t>(probeBufBytes);
        probeBufDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        probeBufDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        probeBufDesc.debugName = "DDGIContactGI.ProbesA";
        const RG::RGBuffer probesA =
            frame.CreateBuffer((std::string(passName) + ".ContactGIProbesA").c_str(), probeBufDesc);
        probeBufDesc.debugName = "DDGIContactGI.ProbesB";
        const RG::RGBuffer probesB =
            frame.CreateBuffer((std::string(passName) + ".ContactGIProbesB").c_str(), probeBufDesc);

        // Previous frame's scene color ping-ponged by frame parity, matching the
        // irradiance/normal history parity.
        Rendering::TextureDesc sceneDesc{};
        sceneDesc.width = renderWidth;
        sceneDesc.height = renderHeight;
        sceneDesc.depth = 1;
        sceneDesc.mipLevels = 1;
        sceneDesc.arrayLayers = 1;
        sceneDesc.sampleCount = 1;
        sceneDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
        sceneDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                                Rendering::TextureUsage::ShaderResource);
        const std::string scenePoolA = "DDGIContactGI.SceneColorA." + std::to_string(viewId);
        sceneDesc.debugName = scenePoolA.c_str();
        bool sceneAFresh = false;
        const RG::RGTexture sceneA = frame.ImportPersistentTexture(scenePoolA.c_str(), sceneDesc, &sceneAFresh);
        const std::string scenePoolB = "DDGIContactGI.SceneColorB." + std::to_string(viewId);
        sceneDesc.debugName = scenePoolB.c_str();
        bool sceneBFresh = false;
        const RG::RGTexture sceneB = frame.ImportPersistentTexture(scenePoolB.c_str(), sceneDesc, &sceneBFresh);

        if (tracedRays.IsValid() && combinedIrr.IsValid() && probesA.IsValid() && probesB.IsValid() &&
            sceneA.IsValid() && sceneB.IsValid())
        {
            const RG::RGTexture prevSceneRead = evenFrame ? sceneA : sceneB;
            const bool prevSceneFresh = evenFrame ? sceneAFresh : sceneBFresh;
            const bool prevSceneValid =
                !prevSceneFresh && frame.FrameIndex() > 0ull &&
                ContactGISceneWrittenFrame(viewId) == frame.FrameIndex() - 1ull;

            const uint32_t ssgiFrameIndex = static_cast<uint32_t>(frame.FrameIndex() & 0xFFFFFFFFu);
            const Rendering::SamplerHandle linearClamp =
                textures.GetSampler(Rendering::SamplerPreset::LinearClamp);
            const float thickness = std::max(0.08f, m_Volume.ContactGIMaxDistance * 0.025f);

            // Pass 1: Trace 4x4 stratified rays/probe against View.ContactGIHiZ.
            {
                const Rendering::ComputePipelineId tracePipe = m_SsgiTrace.PipelineId;
                const Rendering::DescriptorSetLayoutDesc traceLayout = m_SsgiTrace.Set0Layout;
                const Rendering::ShaderMeta* traceMeta = m_SsgiTrace.Meta.get();
                const SsgiTracePush tracePush{ssgiFrameIndex, prevSceneValid ? 1u : 0u,
                                              m_Volume.ContactGIMaxDistance, thickness, viewportRect};
                const uint32_t rayW = gridX * kSsgiProbeRays;
                const uint32_t rayH = gridY * kSsgiProbeRays;
                frame.AddComputePass(
                    (std::string(passName) + ".ContactGITrace").c_str(), Rendering::PassPhase::kDefault,
                    [=](RG::RGPassBuilder& p)
                    {
                        p.UsePipeline(tracePipe);
                        p.Read(viewDepth, RG::RGTextureRead::SampledCompute);
                        p.Read(contactGIHiZ, RG::RGTextureRead::SampledCompute);
                        p.Read(irradiance, RG::RGTextureRead::SampledCompute);
                        p.Read(gatherNormal, RG::RGTextureRead::SampledCompute);
                        p.Read(prevSceneRead, RG::RGTextureRead::SampledCompute);
                        p.Read(irrHistoryRead, RG::RGTextureRead::SampledCompute);
                        if (exposureHistoryRG.IsValid())
                            p.Read(exposureHistoryRG, RG::RGBufferRead::Storage);
                        p.Write(tracedRays, RG::RGTextureWrite::Storage);
                    },
                    [viewDepth, contactGIHiZ, irradiance, gatherNormal, prevSceneRead, irrHistoryRead, tracedRays,
                     viewParams, viewParamsOffset, viewParamsSize, exposureHistory, exposureHistoryOffset,
                     exposureHistorySize, depthSampler, linearClamp, tracePipe, traceLayout, traceMeta,
                     tracePush, rayW, rayH](RG::RGContext& ctx)
                    {
                        auto* dev = ctx.GetDevice();
                        auto* cl = ctx.Cmd;
                        if (!dev || !cl || !traceMeta)
                            return;
                        const auto depthTex = ctx.GetTexture(viewDepth);
                        const auto hzbTex = ctx.GetTexture(contactGIHiZ);
                        const auto irrTex = ctx.GetTexture(irradiance);
                        const auto normTex = ctx.GetTexture(gatherNormal);
                        const auto sceneTex = ctx.GetTexture(prevSceneRead);
                        const auto prevIrrTex = ctx.GetTexture(irrHistoryRead);
                        const auto raysOutTex = ctx.GetTexture(tracedRays);
                        if (!depthTex.IsValid() || !hzbTex.IsValid() || !irrTex.IsValid() ||
                            !normTex.IsValid() || !sceneTex.IsValid() || !prevIrrTex.IsValid() ||
                            !raysOutTex.IsValid())
                            return;

                        Rendering::DescriptorSetDesc dsDesc{};
                        dsDesc.layout = traceLayout;
                        dsDesc.transient = true;
                        dsDesc.debugName = "DDGI.ContactGITrace.Set0";
                        auto ds = dev->CreateDescriptorSet(dsDesc);
                        Rendering::NamedDescriptorWriter wd(dev, ds, *traceMeta, 0);
                        wd.AddCombinedImageSampler("uViewDepth", depthTex, depthSampler);
                        wd.AddCombinedImageSampler("uDepthPyramid", hzbTex, depthSampler);
                        wd.AddCombinedImageSampler("uResolveIrradiance", irrTex, depthSampler);
                        wd.AddCombinedImageSampler("uResolveNormal", normTex, depthSampler);
                        wd.AddCombinedImageSampler("uPrevSceneColor", sceneTex, linearClamp);
                        wd.AddCombinedImageSampler("uPrevIrradiance", prevIrrTex, depthSampler);
                        wd.AddStorageBuffer("uExposure", exposureHistory, exposureHistoryOffset,
                                            exposureHistorySize);
                        wd.AddUniformBuffer("ViewParams", viewParams, viewParamsOffset, viewParamsSize);
                        wd.Flush();
                        Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *traceMeta, "uTracedRays",
                                                                        raysOutTex);

                        Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(tracePipe);
                        if (!pipe.IsValid())
                            return;
                        cl->SetPipeline(pipe);
                        cl->BindDescriptorSet(0, ds, pipe);
                        cl->SetPushConstants(tracePush);
                        cl->Dispatch((rayW + 7u) / 8u, (rayH + 7u) / 8u, 1u);
                    });
            }

            // Pass 2..4: Project rays -> SH (probesA) -> Filter step 1 (probesB) -> Filter step 2 (probesA).
            const Rendering::ComputePipelineId projectPipe = m_SsgiProject.PipelineId;
            const Rendering::DescriptorSetLayoutDesc projectLayout = m_SsgiProject.Set0Layout;
            const Rendering::ShaderMeta* projectMeta = m_SsgiProject.Meta.get();
            auto addProjectPass = [&](const char* suffix, uint32_t mode, int32_t stepTiles,
                                      RG::RGBuffer inProbes, RG::RGBuffer outProbes)
            {
                const SsgiProjectPush projPush{ssgiFrameIndex, mode, stepTiles, 0u};
                frame.AddComputePass(
                    (std::string(passName) + suffix).c_str(), Rendering::PassPhase::kDefault,
                    [=](RG::RGPassBuilder& p)
                    {
                        p.UsePipeline(projectPipe);
                        p.Read(irradiance, RG::RGTextureRead::SampledCompute);
                        p.Read(gatherNormal, RG::RGTextureRead::SampledCompute);
                        p.Read(tracedRays, RG::RGTextureRead::SampledCompute);
                        p.Read(inProbes, RG::RGBufferRead::Storage);
                        p.Write(outProbes, RG::RGBufferWrite::Storage);
                    },
                    [irradiance, gatherNormal, tracedRays, inProbes, outProbes, viewParams,
                     viewParamsOffset, viewParamsSize, depthSampler, probeBufBytes, projectPipe,
                     projectLayout, projectMeta, projPush, gridX, gridY](RG::RGContext& ctx)
                    {
                        auto* dev = ctx.GetDevice();
                        auto* cl = ctx.Cmd;
                        if (!dev || !cl || !projectMeta)
                            return;
                        const auto irrTex = ctx.GetTexture(irradiance);
                        const auto normTex = ctx.GetTexture(gatherNormal);
                        const auto raysTex = ctx.GetTexture(tracedRays);
                        const auto inBuf = ctx.GetBuffer(inProbes);
                        const auto outBuf = ctx.GetBuffer(outProbes);
                        if (!irrTex.IsValid() || !normTex.IsValid() || !raysTex.IsValid() ||
                            !inBuf.IsValid() || !outBuf.IsValid())
                            return;

                        Rendering::DescriptorSetDesc dsDesc{};
                        dsDesc.layout = projectLayout;
                        dsDesc.transient = true;
                        dsDesc.debugName = "DDGI.ContactGIProject.Set0";
                        auto ds = dev->CreateDescriptorSet(dsDesc);
                        Rendering::NamedDescriptorWriter wd(dev, ds, *projectMeta, 0);
                        wd.AddCombinedImageSampler("uResolveIrradiance", irrTex, depthSampler);
                        wd.AddCombinedImageSampler("uResolveNormal", normTex, depthSampler);
                        wd.AddCombinedImageSampler("uTracedRays", raysTex, depthSampler);
                        wd.AddStorageBuffer("SsgiProbesIn", inBuf, 0, probeBufBytes);
                        wd.AddStorageBuffer("SsgiProbesOut", outBuf, 0, probeBufBytes);
                        wd.AddUniformBuffer("ViewParams", viewParams, viewParamsOffset, viewParamsSize);
                        wd.Flush();

                        Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(projectPipe);
                        if (!pipe.IsValid())
                            return;
                        cl->SetPipeline(pipe);
                        cl->BindDescriptorSet(0, ds, pipe);
                        cl->SetPushConstants(projPush);
                        cl->Dispatch((gridX + 7u) / 8u, (gridY + 7u) / 8u, 1u);
                    });
            };
            addProjectPass(".ContactGIProject", 0u, 1, probesB, probesA);
            addProjectPass(".ContactGIFilter1", 1u, 1, probesA, probesB);
            addProjectPass(".ContactGIFilter2", 1u, 2, probesB, probesA);

            // Pass 5: Integrate filtered screen probes with DDGI irradiance.
            {
                const Rendering::ComputePipelineId intPipe = m_SsgiIntegrate.PipelineId;
                const Rendering::DescriptorSetLayoutDesc intLayout = m_SsgiIntegrate.Set0Layout;
                const Rendering::ShaderMeta* intMeta = m_SsgiIntegrate.Meta.get();
                const SsgiIntegratePush intPush{ssgiFrameIndex, m_Volume.ContactGIIntensity, 0u, 0u};
                frame.AddComputePass(
                    (std::string(passName) + ".ContactGIIntegrate").c_str(), Rendering::PassPhase::kDefault,
                    [=](RG::RGPassBuilder& p)
                    {
                        p.UsePipeline(intPipe);
                        p.Read(viewDepth, RG::RGTextureRead::SampledCompute);
                        p.Read(irradiance, RG::RGTextureRead::SampledCompute);
                        p.Read(gatherNormal, RG::RGTextureRead::SampledCompute);
                        p.Read(probesA, RG::RGBufferRead::Storage);
                        p.Write(combinedIrr, RG::RGTextureWrite::Storage);
                    },
                    [viewDepth, irradiance, gatherNormal, probesA, combinedIrr, viewParams,
                     viewParamsOffset, viewParamsSize, depthSampler, probeBufBytes, intPipe,
                     intLayout, intMeta, intPush, w, h](RG::RGContext& ctx)
                    {
                        auto* dev = ctx.GetDevice();
                        auto* cl = ctx.Cmd;
                        if (!dev || !cl || !intMeta)
                            return;
                        const auto depthTex = ctx.GetTexture(viewDepth);
                        const auto irrTex = ctx.GetTexture(irradiance);
                        const auto normTex = ctx.GetTexture(gatherNormal);
                        const auto probesBuf = ctx.GetBuffer(probesA);
                        const auto combinedTex = ctx.GetTexture(combinedIrr);
                        if (!depthTex.IsValid() || !irrTex.IsValid() || !normTex.IsValid() ||
                            !probesBuf.IsValid() || !combinedTex.IsValid())
                            return;

                        Rendering::DescriptorSetDesc dsDesc{};
                        dsDesc.layout = intLayout;
                        dsDesc.transient = true;
                        dsDesc.debugName = "DDGI.ContactGIIntegrate.Set0";
                        auto ds = dev->CreateDescriptorSet(dsDesc);
                        Rendering::NamedDescriptorWriter wd(dev, ds, *intMeta, 0);
                        wd.AddCombinedImageSampler("uViewDepth", depthTex, depthSampler);
                        wd.AddCombinedImageSampler("uResolveIrradiance", irrTex, depthSampler);
                        wd.AddCombinedImageSampler("uResolveNormal", normTex, depthSampler);
                        wd.AddStorageBuffer("SsgiProbesIn", probesBuf, 0, probeBufBytes);
                        wd.AddUniformBuffer("ViewParams", viewParams, viewParamsOffset, viewParamsSize);
                        wd.Flush();
                        Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *intMeta,
                                                                        "uCombinedIrradiance", combinedTex);

                        Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(intPipe);
                        if (!pipe.IsValid())
                            return;
                        cl->SetPipeline(pipe);
                        cl->BindDescriptorSet(0, ds, pipe);
                        cl->SetPushConstants(intPush);
                        cl->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1u);
                    });
                blurIrradianceInput = combinedIrr;
            }
        }
    }

    // 3x3 tent over both lobes at resolve resolution (see
    // ddgi_glossy_resolve_blur.comp for why the pre-blur exists). One
    // dispatch handles both textures.
    const Rendering::ComputePipelineId blurPipelineId = m_GlossyResolveBlur.PipelineId;
    const Rendering::DescriptorSetLayoutDesc blurSet0Layout = m_GlossyResolveBlur.Set0Layout;
    const Rendering::ShaderMeta* blurMeta = m_GlossyResolveBlur.Meta.get();
    // RGBA16F supports filtering on every backend. Preserve the fractional
    // blur taps and history reprojection; only the depth guide uses point reads.
    const Rendering::SamplerHandle blurSampler = fallbackSampler;
    const std::string blurPassName = std::string(passName) + "Blur";
    frame.AddComputePass(
        blurPassName.c_str(), Rendering::PassPhase::kDefault,
        [&](RG::RGPassBuilder& p)
        {
            p.UsePipeline(blurPipelineId);
            if (separateLobeBindings)
            {
                p.Read(rough, RG::RGTextureRead::Sampled);
                p.Read(glossy, RG::RGTextureRead::Sampled);
            }
            // The kernel rejects taps whose depth disagrees with the centre's,
            // so it needs the same 1-sample depth the resolve reconstructed from.
            p.Read(viewDepth, RG::RGTextureRead::Sampled);
            p.Read(blurIrradianceInput, RG::RGTextureRead::Sampled);
            // Lobes take the spatial blur only (reflections would ghost).
            p.Write(lobesBlur, RG::RGTextureWrite::Storage);
            // Reproject last frame's irradiance (read) into this frame's buffer
            // (write); the two are distinct so the read is race-free.
            p.Read(irrHistoryRead, RG::RGTextureRead::Sampled);
            p.Write(irrHistoryWrite, RG::RGTextureWrite::Storage);
        },
        [rough, glossy, blurIrradianceInput, lobesBlur, irrHistoryRead, irrHistoryWrite,
         viewParams, viewParamsOffset, viewParamsSize, viewDepth, depthSampler,
         blurPipelineId, blurSet0Layout, blurMeta, blurSampler, lobes, irrHistoryAbsent, w,
         h](RG::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl || !blurMeta)
                return;
            const auto roughIn = ctx.GetTexture(rough);
            const auto glossyIn = ctx.GetTexture(glossy);
            const auto lobesOut = ctx.GetTexture(lobesBlur);
            const auto depthTex = ctx.GetTexture(viewDepth);
            const auto irradianceIn = ctx.GetTexture(blurIrradianceInput);
            const auto historyIn = ctx.GetTexture(irrHistoryRead);
            const auto irradianceOut = ctx.GetTexture(irrHistoryWrite);
            if (!roughIn.IsValid() || !glossyIn.IsValid() || !lobesOut.IsValid() ||
                !depthTex.IsValid() || !irradianceIn.IsValid() ||
                !historyIn.IsValid() || !irradianceOut.IsValid())
                return;

            Rendering::DescriptorSetDesc dsDesc{};
            dsDesc.layout = blurSet0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "DDGI.GlossyResolveBlur.Set0";
            auto ds = dev->CreateDescriptorSet(dsDesc);
            Rendering::NamedDescriptorWriter wd(dev, ds, *blurMeta, 0);
            wd.AddCombinedImageSampler("uRoughIn", roughIn, blurSampler);
            wd.AddCombinedImageSampler("uGlossyIn", glossyIn, blurSampler);
            wd.AddCombinedImageSampler("uViewDepth", depthTex, depthSampler);
            wd.AddCombinedImageSampler("uIrradianceIn", irradianceIn, blurSampler);
            wd.AddCombinedImageSampler("uHistoryIrr", historyIn, blurSampler);
            wd.AddUniformBuffer("ViewParams", viewParams, viewParamsOffset, viewParamsSize);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *blurMeta, "uLobesOut", lobesOut);
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *blurMeta, "uIrradianceOut",
                                                            irradianceOut);

            Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(blurPipelineId);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0, ds, pipe);
            // No history to blend on a fresh buffer: the frame is the pure spatial blur.
            const BlurPush pc{lobes ? 1u : 0u, irrHistoryAbsent ? 0.0f : ResolveTemporalAlpha()};
            cl->SetPushConstants(pc);
            cl->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
        });

    // The blur stores every texel of the irradiance target, so this frame's
    // write is the buffer's full contents and discharges its fresh arm.
    frame.MarkPersistentTextureInitialized(irrHistoryWrite);

    outLobes = lobesBlur;
    outIrradiance = irrHistoryWrite;
    outGatherNormal = gatherNormal;
    outShadingNormal = normalWrite;
    return true;
}

void DDGIProbeFeature::MarkGlossyResolveNormalWritten(uint32_t viewId, uint64_t frameIndex)
{
    for (auto& v : m_GlossyResolveViews)
    {
        if (v.ViewId == viewId)
        {
            v.NormalWrittenFrame = frameIndex;
            return;
        }
    }
    m_GlossyResolveViews.push_back({viewId, frameIndex});
}

uint64_t DDGIProbeFeature::GlossyResolveNormalWrittenFrame(uint32_t viewId) const
{
    for (const auto& v : m_GlossyResolveViews)
        if (v.ViewId == viewId)
            return v.NormalWrittenFrame;
    return 0ull;
}

uint64_t DDGIProbeFeature::ContactGISceneWrittenFrame(uint32_t viewId) const
{
    for (const auto& v : m_GlossyResolveViews)
        if (v.ViewId == viewId)
            return v.SceneColorWrittenFrame;
    return ~0ull;
}

void DDGIProbeFeature::MarkContactGISceneWritten(uint32_t viewId, uint64_t frameIndex)
{
    for (auto& v : m_GlossyResolveViews)
    {
        if (v.ViewId == viewId)
        {
            v.SceneColorWrittenFrame = frameIndex;
            return;
        }
    }
    m_GlossyResolveViews.push_back({viewId, 0ull, frameIndex});
}

bool DDGIProbeFeature::EnsureContactGICopyPipeline()
{
    if (!m_Device)
        return false;
    if (m_ContactGICopyPipeline.IsValid())
        return true;
    Rendering::PipelineDesc copyPipeDesc{};
    if (!RG::LoadCopyPipelineDesc(m_Device->PreferredShaderSource(), "DDGIContactGI.Copy",
                                  "DDGIContactGI.Copy.Set0", m_ContactGICopyLayout, copyPipeDesc))
        return false;
    m_ContactGICopyPipeline =
        Rendering::PipelineDescTranslator::InternGraphics(*m_Device, copyPipeDesc);
    return m_ContactGICopyPipeline.IsValid();
}

Rendering::PipelineBuildState DDGIProbeFeature::RequestGlossyResolvePipelinesAhead(
    Rendering::PipelineBuildState* contactGI)
{
    using State = Rendering::PipelineBuildState;
    if (contactGI)
        *contactGI = State::Warm;
    if (!m_Device)
        return State::Failed;
    State result = State::Warm;
    const auto include = [&](State state) {
        if (state != State::Warm && result != State::Failed)
            result = state;
    };
    const auto request = [&](const char* path, KernelPipeline& kernel, const char* name) {
        if (LoadKernel(path, kernel, name))
            include(m_Device->RequestComputePipeline(kernel.PipelineId));
        else
            include(State::Failed);
    };
    // Both kernels resolve diffuse irradiance even with the glossy lobes disabled.
    request("Shaders/ddgi_glossy_resolve.shaderpkg", m_GlossyResolve, "DDGI.GlossyResolve");
    request("Shaders/ddgi_glossy_resolve_blur.shaderpkg", m_GlossyResolveBlur, "DDGI.GlossyResolveBlur");
    if (!IsContactGIActive())
        return result;
    const State resolve = result;
    result = State::Warm;
    request("Shaders/ssgi_probe_trace.shaderpkg", m_SsgiTrace, "SSGI.ProbeTrace");
    request("Shaders/ssgi_probe_project.shaderpkg", m_SsgiProject, "SSGI.ProbeProject");
    request("Shaders/ssgi_probe_integrate.shaderpkg", m_SsgiIntegrate, "SSGI.ProbeIntegrate");
    if (EnsureContactGICopyPipeline())
    {
        Rendering::PipelineFormatKey copyKey{};
        copyKey.ColorFormats[0] = Rendering::TextureFormat::R16G16B16A16_FLOAT;
        copyKey.ColorCount = 1u;
        copyKey.RasterizationSamples = 1u;
        include(m_Device->RequestGraphicsPipeline(m_ContactGICopyPipeline, copyKey));
    }
    else
        include(State::Failed);
    if (contactGI)
        *contactGI = result;
    return resolve;
}

void DDGIProbeFeature::DeclareContactGISceneHistoryCapture(
    Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
    Rendering::RenderGraph::RGTexture sourceColor, uint32_t viewId,
    uint32_t renderWidth, uint32_t renderHeight)
{
    if (!m_Device || !IsContactGIActive() || !sourceColor.IsValid() ||
        renderWidth == 0 || renderHeight == 0)
        return;
    const RG::RGResourceDesc srcDesc = frame.Graph().ResourceDesc(sourceColor.Id);
    if (srcDesc.SampleCount > 1u)
        return;

    if (!EnsureContactGICopyPipeline())
        return;
    if (!m_ContactGICopySampler.IsValid())
        m_ContactGICopySampler = services.Textures().GetSampler(Rendering::SamplerPreset::LinearClamp);
    if (!m_ContactGICopySampler.IsValid())
        return;

    Rendering::TextureDesc sceneDesc{};
    sceneDesc.width = renderWidth;
    sceneDesc.height = renderHeight;
    sceneDesc.depth = 1;
    sceneDesc.mipLevels = 1;
    sceneDesc.arrayLayers = 1;
    sceneDesc.sampleCount = 1;
    sceneDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
    sceneDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                            Rendering::TextureUsage::ShaderResource);
    const bool evenFrame = (frame.FrameIndex() & 1ull) == 0ull;
    const std::string writePool =
        std::string(evenFrame ? "DDGIContactGI.SceneColorB." : "DDGIContactGI.SceneColorA.") +
        std::to_string(viewId);
    sceneDesc.debugName = writePool.c_str();
    const RG::RGTexture sceneWrite = frame.ImportPersistentTexture(writePool.c_str(), sceneDesc);
    if (!sceneWrite.IsValid())
        return;

    const std::string copyName = "DDGIContactGI.Copy." + std::to_string(viewId);
    RG::AddCopyPass(frame, sourceColor, sceneWrite, copyName.c_str(),
                    Rendering::PassPhase::kWorldRender, m_ContactGICopyPipeline,
                    Rendering::GraphicsPipelineId{}, &m_ContactGICopyLayout, nullptr,
                    m_ContactGICopySampler, renderWidth, renderHeight);

    // Keep the persistent snapshot live even when later passes read no other copy of it,
    // transitioning it into ShaderResource for next frame's Contact GI trace.
    frame.AddPass(
        ("DDGIContactGI.Settle." + std::to_string(viewId)).c_str(),
        Rendering::PassPhase::kWorldRender,
        [sceneWrite](RG::RGPassBuilder& p)
        {
            p.Read(sceneWrite, RG::RGTextureRead::SampledCompute);
            p.PreventCulling();
        },
        [](RG::RGContext&) {});

    frame.MarkPersistentTextureInitialized(sceneWrite);
    MarkContactGISceneWritten(viewId, frame.FrameIndex());
}

}  // namespace GameEngine::Engine::Renderer
