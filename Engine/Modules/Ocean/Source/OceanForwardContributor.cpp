#include "Ocean/OceanForwardContributor.h"
#include "Ocean/OceanRenderFeature.h"
#include "Ocean/OceanSurfaceMaterial.h"
#include "Ocean/OceanTypes.h"
#include "OceanSurfaceMaterialInternal.h"

#include "Engine/Rendering/DrawBindings.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SkyBackdrop.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/BackgroundPipelineRequest.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderProfileDefines.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "Logger/Logger.h"
#include "AssetCore/GUID.h"

#include <array>
#include <cassert>
#include <cstring>

namespace GameEngine::Ocean
{

namespace
{
// Asset previews render isolated worlds and must never grow an ocean surface.
// Keyed on the view's declared PURPOSE, not its debug name — the old strcmp
// list had already rotted (one compared name matched no existing view).
bool IsAssetPreviewView(const ::GameEngine::Rendering::ViewDesc* view)
{
    return view && view->purpose == ::GameEngine::Rendering::ViewPurpose::EditorPreview;
}

bool DynamicWavesActive(OceanRenderFeature& feature)
{
    return feature.IsDynWavesReady() && feature.IsDynWavesEnabled() && !feature.GetDynWaves().IsQuiescent();
}

Rendering::MaterialKeyword WithFogToggled(Rendering::MaterialKeyword keywords)
{
    constexpr auto kFog = Rendering::MaterialKeyword::HeightFog;
    return Rendering::HasKeyword(keywords, kFog) ? keywords & ~kFog : keywords | kFog;
}

} // namespace

OceanForwardContributor::OceanForwardContributor(
    OceanRenderFeature& feature, Engine::Renderer::RenderServices& renderServices)
    : m_Feature(feature)
    , m_RenderServices(renderServices)
    , m_ViewReleased(renderServices.Views().RegisterViewReleased(
          [this](::GameEngine::Rendering::ViewId viewId) { ReleaseView(viewId); }))
{
    // Do not inject the ocean into reflection-probe captures. The surface also
    // consumes those probes, so capturing it creates recursive self-reflection;
    // with a camera-following LOD mesh the six cube faces then expose different
    // ring boundaries as large wedges on the main ocean. This matches the
    // reference setup, where ocean tiles do not participate in light/reflection
    // probes. Planar reflections already exclude the ocean for the same reason.
}

OceanForwardContributor::ViewScratch& OceanForwardContributor::ScratchForView(::GameEngine::Rendering::ViewId viewId)
{
    return m_Scratch.GetOrInsert(viewId);
}

void OceanForwardContributor::ReleaseView(::GameEngine::Rendering::ViewId viewId)
{
    m_Scratch.Erase(viewId);
}

OceanForwardContributor::~OceanForwardContributor()
{
    if (!m_FallbackCascadeDevice)
        return;
    if (m_FallbackCascade.IsValid())
        m_FallbackCascadeDevice->DestroyTexture(m_FallbackCascade);
    if (m_FallbackCascadeSampler.IsValid())
        m_FallbackCascadeDevice->DestroySampler(m_FallbackCascadeSampler);
}

bool OceanForwardContributor::EnsureFallbackCascade(::GameEngine::Rendering::IDevice& device)
{
    if (m_FallbackCascade.IsValid() && m_FallbackCascadeSampler.IsValid())
        return true;

    m_FallbackCascadeDevice = &device;
    using namespace ::GameEngine::Rendering;
    // A retry after a failed sampler keeps the texture it made before.
    if (!m_FallbackCascade.IsValid())
    {
        TextureDesc d{};
        d.width = 1;
        d.height = 1;
        d.arrayLayers = 1;
        d.mipLevels = 1;
        d.format = static_cast<uint32>(TextureFormat::R16G16B16A16_FLOAT);
        d.usage = static_cast<uint32>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        d.flags = TextureCreateFlags::ForceArrayView;
        d.persistent = true;
        d.initialState = ResourceState::ShaderResource;
        d.debugName = "Ocean_FallbackCascade";
        m_FallbackCascade = device.CreateTexture(d);
        if (m_FallbackCascade.IsValid())
        {
            const uint16_t zeroTexel[4] = {0, 0, 0, 0};
            UploadTexture2D(&device, m_FallbackCascade, zeroTexel, 1, 1, sizeof(zeroTexel),
                            "Ocean_FallbackCascade_Upload");
        }
    }
    if (!m_FallbackCascadeSampler.IsValid())
        m_FallbackCascadeSampler =
            device.CreateSampler(SamplerDesc::MaterialLinearRepeat("Ocean_FallbackCascadeSampler"));
    return m_FallbackCascade.IsValid() && m_FallbackCascadeSampler.IsValid();
}

Engine::Renderer::Material* OceanForwardContributor::EnsureMaterial(Rendering::MaterialKeyword passKeywords,
                                                                    bool compileOnWorker)
{
    const size_t index = OceanSurfacePassKeywordSetIndex(passKeywords);
    if (m_MaterialInitAttempted[index])
        return m_Materials[index];

    const GUID& guid = OceanSurfaceMaterialGuid(passKeywords);
    auto& materials = m_RenderServices.Materials();
    if (!m_Materials[index])
        m_Materials[index] = materials.Registry().Find(guid);
    if (m_Materials[index] && m_Materials[index]->GetGraphicsPipelineId().IsValid())
    {
        m_MaterialInitAttempted[index] = true;
        return m_Materials[index];
    }

    // A speculative registration does not consume the real draw's attempt. The editor can wait
    // for its publish, but a game view needs the same shader synchronously in this frame.
    const bool background = Rendering::BackgroundPipelineRequest::Active();
    if (m_Materials[index] && (background || (compileOnWorker && materials.IsBaseCompileInFlight(guid))))
        return m_Materials[index];
    m_MaterialInitAttempted[index] = !background;

    const Rendering::MaterialKeyword surfacePassKeywords = passKeywords & kOceanSurfacePassKeywords;
    const Rendering::MaterialKeyword keywords =
        OceanSurfaceMaterialKeywords(Rendering::IsCompatShaderProfile()) | surfacePassKeywords;
    using CompileMode = Engine::Renderer::MaterialSystem::BaseCompileMode;
    m_Materials[index] = materials.RegisterMaterialFromDocument(
        guid, BuildOceanSurfaceMaterialDocument(), keywords,
        compileOnWorker ? CompileMode::Async : CompileMode::Synchronous);

    const bool heightFog = Rendering::HasKeyword(surfacePassKeywords, Rendering::MaterialKeyword::HeightFog);
    const bool reflectionSlices =
        Rendering::HasKeyword(surfacePassKeywords, Rendering::MaterialKeyword::SSSRNormalRoughness);
    if (!m_Materials[index])
    {
        // A background request can arrive before shader sources have mounted. Retry next frame.
        if (background)
            return nullptr;
        Logger::Log::Error("OceanForwardContributor: failed to register the {}{}material",
                           heightFog ? "height fog " : "", reflectionSlices ? "reflection slices " : "");
        return nullptr;
    }

    Logger::Log::Info("OceanForwardContributor: {}{}material registered; {}", heightFog ? "height fog " : "",
                      reflectionSlices ? "reflection slices " : "",
                      compileOnWorker ? "its pipeline builds on a worker" : "its pipeline is built");
    return m_Materials[index];
}

const Rendering::CameraData* OceanForwardContributor::ViewCamera(Rendering::ViewId viewId) const
{
    const Rendering::ViewDesc* view = m_RenderServices.Views().FindViewDesc(viewId);
    return view && view->cameraId != 0 ? m_RenderServices.Views().FindCameraData(view->cameraId) : nullptr;
}

bool OceanForwardContributor::DrawsSurfaceInto(Rendering::ViewId viewId) const
{
    if (!m_Feature.IsInitialized() || !m_Feature.HasOcean())
        return false;
    if (IsAssetPreviewView(m_RenderServices.Views().FindViewDesc(viewId)))
        return false;
    // Never emit the surface into auxiliary ocean scene-capture views. The
    // reflection view must not recurse the ocean into its own mirror, and the
    // raster-depth view must not capture the water plane as seabed.
    if (m_Feature.GetPlanarReflection().IsReflectionView(viewId))
        return false;
    const auto rasterDepthViewId = m_Feature.GetRasterDepthCapture().GetCaptureViewId();
    if (rasterDepthViewId != 0 && viewId == rasterDepthViewId)
        return false;
    return m_Feature.GetGridVB().IsValid() && m_Feature.GetGridIB().IsValid() && m_Feature.GetGridIndexCount() != 0;
}

Rendering::GraphicsPipelineId OceanForwardContributor::SurfacePipelineId(Rendering::IDevice& device,
                                                                          const Engine::Renderer::Material& material,
                                                                          Rendering::MaterialKeyword passKeywords,
                                                                          bool twoSided)
{
    // The material's base pipeline has the standard mesh layout; ocean vertices carry local XZ, LOD
    // and skirt scale in one vec4. A material recompile drops both cached variants.
    const size_t materialIndex = OceanSurfacePassKeywordSetIndex(passKeywords);
    const uint32_t materialVersion = material.GetVersion();
    if (m_PipelineMaterialVersions[materialIndex] != materialVersion)
    {
        m_OceanPipelineIds[materialIndex][0] = {};
        m_OceanPipelineIds[materialIndex][1] = {};
        m_PipelineMaterialVersions[materialIndex] = materialVersion;
    }

    auto& oceanPipelineId = m_OceanPipelineIds[materialIndex][twoSided ? 1 : 0];
    if (oceanPipelineId.IsValid())
        return oceanPipelineId;
    const auto* base = device.LookupGraphicsPipeline(material.GetGraphicsPipelineId());
    if (!base)
        return {};
    Rendering::GraphicsPipelineDesc gd = *base;
    gd.VertexBindings = {{0, sizeof(float) * 4, 0}};
    gd.VertexAttributes = {{0, 0, Rendering::Format::R32G32B32A32_FLOAT, 0}};
    if (twoSided)
        gd.Rasterization.cullMode = Rendering::CullModeFlagBits::None;
    oceanPipelineId = device.InternGraphicsPipeline(std::move(gd));
    return oceanPipelineId;
}

void OceanForwardContributor::ViewScratch::SetDrawSpecialization(bool localFFT, bool dynamicWaves,
                                                                 bool waterMaterials,
                                                                 bool cloudReflection)
{
    constexpr uint32_t kOceanLocalFFTConstant = 318u;
    constexpr uint32_t kOceanDynWavesConstant = 319u;
    constexpr uint32_t kOceanWaterMaterialsConstant = 320u;
    constexpr uint32_t kOceanCloudReflectionConstant = 326u;
    const std::array<uint32_t, 4> specState{
        localFFT ? 1u : 0u,
        dynamicWaves ? 1u : 0u,
        waterMaterials ? 1u : 0u,
        cloudReflection ? 1u : 0u,
    };
    if (DrawSpecState != specState)
    {
        DrawSpecialization = {};
        DrawSpecialization.AddConstant(kOceanLocalFFTConstant, specState[0]);
        DrawSpecialization.AddConstant(kOceanDynWavesConstant, specState[1]);
        DrawSpecialization.AddConstant(kOceanWaterMaterialsConstant, specState[2]);
        DrawSpecialization.AddConstant(kOceanCloudReflectionConstant, specState[3]);
        DrawSpecState = specState;
    }
}

bool OceanForwardContributor::RequestSurfacePipeline(Rendering::ViewId viewId, Rendering::MaterialKeyword passKeywords,
                                                     const Rendering::PipelineFormatKey& formats)
{
    Rendering::IDevice* device = m_RenderServices.GetDevice();
    const auto* view = m_RenderServices.Views().FindViewDesc(viewId);
    const bool editor = view && view->purpose == Rendering::ViewPurpose::EditorScene;
    const bool beforeCreation = editor && !m_Feature.HasOcean() && !m_Feature.IsInitialized();
    if (!device || (!beforeCreation && !DrawsSurfaceInto(viewId)))
        return false;
    // The paused frame compiles nothing on the main thread. The surface pipeline is asked for on a
    // paused frame after the material's publish.
    const Engine::Renderer::Material* material = EnsureMaterial(passKeywords, true);
    if (!material)
        return false;
    // The first request can arrive before wave simulation has a surface to draw.
    const auto alternate = WithFogToggled(passKeywords);
    const auto* alternateMaterial = editor ? EnsureMaterial(alternate, true) : nullptr;
    // Create Ocean places the surface at sea level zero. Its simulation and grid stay unallocated
    // until creation. Use the same culling choice as a default ocean at the current camera height.
    const auto* camera = beforeCreation ? ViewCamera(viewId) : nullptr;
    const bool twoSided = camera ? camera->cameraPos.y < OceanRenderFeature::kSurfaceCullClearance
                                 : m_Feature.IsSurfaceUndersideVisible(viewId);
    const Rendering::SpecializationConstants* draw = nullptr;
    if (device->GetCapabilities().prefersForwardShaderSpecialization)
    {
        // A paused view has no dispatch stamp yet. Predict the streams available on resume.
        auto& scratch = ScratchForView(viewId);
        scratch.SetDrawSpecialization(m_Feature.IsLocalFFTReady(), DynamicWavesActive(m_Feature),
                                      m_Feature.HasWaterMaterials(), true);
        draw = &scratch.DrawSpecialization;
    }
    const auto request = [&](const Engine::Renderer::Material* surface, Rendering::MaterialKeyword keywords)
    {
        if (!surface)
            return false;
        if (!surface->GetGraphicsPipelineId().IsValid())
            return beforeCreation && !m_RenderServices.Materials().IsBaseCompileInFlight(OceanSurfaceMaterialGuid(keywords));
        auto id = SurfacePipelineId(*device, *surface, keywords, twoSided);
        if (!id.IsValid())
            return false;
        if (draw)
            id = m_ForwardSpecialization.ResolveWarmPipeline(m_RenderServices, view, id, draw);
        const auto state = device->RequestGraphicsPipeline(id, formats);
        // A dropped request leaves no cache entry. Keep checking both variants until settled.
        return !beforeCreation || state != Rendering::PipelineBuildState::Pending;
    };
    const bool requested = request(material, passKeywords);
    if (!beforeCreation)
        return requested;
    const bool alternateRequested = request(alternateMaterial, alternate);
    return requested && alternateRequested;
}

bool OceanForwardContributor::RequestBoundSurfacePipeline(Rendering::ViewId viewId,
                                                          const Rendering::PipelineFormatKey& formats)
{
    Rendering::IDevice* device = m_RenderServices.GetDevice();
    const ViewScratch* scratch = m_Scratch.Find(viewId);
    if (!device || !scratch || !scratch->SurfacePipeline.IsValid())
        return false;
    const auto* view = m_RenderServices.Views().FindViewDesc(viewId);
    for (const auto id : {scratch->SurfacePipeline, scratch->AlternateFogPipeline})
    {
        if (id.IsValid())
        {
            const auto warmId = m_ForwardSpecialization.ResolveWarmPipeline(
                m_RenderServices, view, id, &scratch->DrawSpecialization);
            device->RequestGraphicsPipeline(warmId, formats);
        }
    }
    return true;
}

bool OceanForwardContributor::BuildForwardCommand(
    Engine::Renderer::ForwardEmitContext& ctx, Rendering::MaterialKeyword passKeywords,
    ::GameEngine::Rendering::RenderGraph::RGTexture cloudPanorama,
    Engine::Renderer::DrawCommand& outCommand,
    std::span<const ::GameEngine::Rendering::RenderGraph::RGTexture>* outSampledCascades)
{
    const auto viewId = ctx.ViewId;
    if (!DrawsSurfaceInto(viewId))
        return false;

    // The surface takes the height fog when its pass draws it, and writes the reflection slices
    // when its pass has them attached.
    const auto* view = m_RenderServices.Views().FindViewDesc(viewId);
    const bool editorScene = view && view->purpose == Rendering::ViewPurpose::EditorScene;
    Engine::Renderer::Material* material = EnsureMaterial(passKeywords, editorScene);
    // The Scene View fog toggle changes the program. Start its other variant alongside
    // the visible one so the surface stays drawn through the first toggle.
    const auto alternate = WithFogToggled(passKeywords);
    const auto* alternateMaterial = editorScene && material ? EnsureMaterial(alternate, true) : nullptr;
    if (!material)
        return false;
    if (!material->GetGraphicsPipelineId().IsValid())
    {
        const auto& guid = OceanSurfaceMaterialGuid(passKeywords);
        if (editorScene && m_RenderServices.Materials().ReportSkippedBaseDraw(guid))
            m_RenderServices.Views().RequestViewFrame(viewId);
        return false;
    }

    auto* device = ctx.Device;
    if (!device)
        return false;

    const uint32 frameIndex = ctx.FrameIndex;
    // The mirror is stamped with the render-graph frame it was produced in.
    const uint64 graphFrame = ctx.Frame ? ctx.Frame->FrameIndex() : OceanFrameStamp::kNever;

    const auto gridVB = m_Feature.GetGridVB();
    const auto gridIB = m_Feature.GetGridIB();
    const uint32 indexCount = m_Feature.GetGridIndexCount();

    // Refraction grab: bound only when the node grabbed this view in this frame
    // (a source colour and the copy or resolve package). When it declined, the surface
    // reads opaque — the flag stamped into the params buffer gates the shader.
    const bool refractionReady = ctx.Frame && m_Feature.GetSceneGrab().GetGrabTexture(viewId, *ctx.Frame).IsValid();

    // Seabed depth: bound + sampled only when the bake is ready AND at least one
    // depth content was supplied this frame. Otherwise the surface reads deep
    // water (the shallow/shoreline terms stay off), stamped via
    // SeabedDepthAvailable below.
    const bool seabedReady =
        m_Feature.IsSeabedDepthReady() && m_Feature.GetSeabedDepth().HasSeabeds();

    // Caustics modulate the grabbed scene colour, so they only contribute when
    // refraction is active. Gate on the texture being available (procedural OR a
    // user override) and the refraction grab being bound this frame.
    const bool causticsReady =
        (m_Feature.IsCausticsReady() || m_Feature.HasUserCausticsTexture()) && refractionReady;
    // A user-assigned caustics image overrides the procedural web. It has no encoded
    // R,G distortion channel, so the surface skips the distortion for it (flag).
    const bool causticsTextureReady = m_Feature.HasUserCausticsTexture() && refractionReady;

    // Flow: bound + sampled only when the bake is ready, the authored toggle is on,
    // AND at least one flow source was tagged this frame. Otherwise the surface
    // reads no flow (detail UVs stay stationary), stamped via FlowAvailable below.
    const bool flowReady = m_Feature.IsFlowReady() && m_Feature.IsFlowEnabled() &&
                           m_Feature.GetFlow().HasSources();

    // Dynamic waves: bound + sampled only while the sim is active this frame.
    // Once quiescent, the render node intentionally skips BeginFrame/dispatch;
    // sampling that stale camera-snapped cascade while panning makes the field
    // swim against the FFT surface. Stamped via DynamicWavesAvailable below.
    const bool dynWavesReady = DynamicWavesActive(m_Feature);

    // Wave mask: bound + sampled only when at least one local wave override source
    // was tagged this frame. Otherwise the surface uses default multipliers (1,1).
    const bool waveMaskReady = m_Feature.IsWaveMaskReady() && m_Feature.GetWaveMask().HasSources();
    const uint32 localFFTReadyMask = m_Feature.GetLocalFFTReadyMaskForFrame(frameIndex);
    const bool localFFTReady = localFFTReadyMask != 0u;

    // Clip: bound + sampled only when the bake is ready, the authored toggle is on,
    // AND at least one clip source was tagged this frame. Otherwise the surface
    // reads the default clip state (solid), stamped via ClipAvailable below.
    const bool clipReady = m_Feature.IsClipReady() && m_Feature.IsClipEnabled() &&
                           m_Feature.GetClip().HasSources();

    // Albedo: bound + sampled only when the bake is ready, the authored toggle is
    // on, AND at least one albedo source was tagged this frame. Otherwise the
    // surface keeps its base water colour, stamped via AlbedoAvailable below.
    const bool albedoReady = m_Feature.IsAlbedoReady() && m_Feature.IsAlbedoEnabled() &&
                             m_Feature.GetAlbedo().HasSources();

    // User foam-bubble texture: bound + sampled (in place of the analytic Worley)
    // whenever the component slot resolved to a valid texture this frame. With no
    // user texture the surface uses the procedural foam (user-controllable via the
    // OceanSurface foam parameters).
    const bool foamTextureReady = m_Feature.HasUserFoamTexture();
    // Planar reflections: bound + sampled when the authored toggle is on AND the
    // capture produced a reflection texture this frame. Otherwise the surface
    // reads the procedural sky dome (PlanarReflectionAvailable stays 0).
    const bool allowPlanarReflection =
        ctx.Purpose != Engine::Renderer::ForwardEmitPurpose::ReflectionProbeCapture;
    const OceanPlanarReflection::Mirror* planarReflection =
        allowPlanarReflection && m_Feature.GetParams().PlanarReflections != 0u
            ? m_Feature.GetPlanarReflection().Find(viewId)
            : nullptr;
    const bool planarReflectionReady = planarReflection && planarReflection->IsReady(graphFrame);

    // Combine cascade: currently only bound if a world-stable bake was scheduled.
    // Otherwise the surface sums the FFT cascades directly (CombineWavesAvailable 0).
    const bool combineReady = m_Feature.IsCombineReadyForFrame(frameIndex);

    // The surface draws in the frame of its view's sector: every XZ it reads is relative to that
    // sector's origin, and every anchor-frame layout and footprint below is moved into it.
    const ::GameEngine::Rendering::CameraData* camera = ViewCamera(viewId);
    assert(camera && "a view that draws the ocean surface has a camera");
    if (!camera)
        return false;
    const OceanAnchor viewFrame = OceanCameraSector(*camera);

    // Per-view params live in the frame's upload ring (host-coherent, written
    // here at declare/emit time) — no per-view persistent buffer ring.
    if (!ctx.Frame)
        return false;
    const auto paramsAlloc = ctx.Frame->AllocUpload<OceanParamsGPU>();
    if (!paramsAlloc.Valid())
        return false;
    m_Feature.FillViewParams(*paramsAlloc.Ptr, *camera, viewFrame, viewId, frameIndex, refractionReady,
                             seabedReady, causticsReady, flowReady, dynWavesReady, waveMaskReady, clipReady,
                             albedoReady, foamTextureReady, causticsTextureReady,
                             planarReflectionReady);
    paramsAlloc.Ptr->NormalTextureAvailable = m_Feature.HasUserNormalTexture() ? 1u : 0u;
    paramsAlloc.Ptr->RefractionDepthMatched =
        refractionReady && m_Feature.GetSceneGrab().IsDepthMatched(viewId, *ctx.Frame) ? 1u : 0u;

    // Two-sided only while this view's camera can see the underside: from above a height
    // field, a view ray meets a front face first. Overhanging choppy crests cull from above.
    // This controls culling only; the shader reads the Underwater flag for underside shading.
    const bool twoSided = m_Feature.IsSurfaceUndersideVisible(viewId);

    const auto oceanPipelineId = SurfacePipelineId(*device, *material, passKeywords, twoSided);
    if (!oceanPipelineId.IsValid())
        return false;

    using namespace Engine::Renderer;

    ViewScratch& scratch = ScratchForView(viewId);
    // The reflection slices add attachments that the view's world colour and depth key lacks.
    scratch.SurfacePipeline = Rendering::HasKeyword(passKeywords, Rendering::MaterialKeyword::SSSRNormalRoughness)
                                  ? Rendering::GraphicsPipelineId{}
                                  : oceanPipelineId;
    scratch.AlternateFogPipeline = {};
    if (scratch.SurfacePipeline.IsValid() && alternateMaterial && alternateMaterial->GetGraphicsPipelineId().IsValid())
        scratch.AlternateFogPipeline = SurfacePipelineId(*device, *alternateMaterial, alternate, twoSided);
    scratch.Buffers.clear();
    scratch.Buffers.push_back({HashStringId("OceanParamsBuffer"), paramsAlloc.Buffer,
                               paramsAlloc.Offset, static_cast<uint64_t>(sizeof(OceanParamsGPU))});

    uint64 materialBytes = 0;
    const auto materialUpload = m_Feature.UploadWaterMaterials(*ctx.Frame, viewFrame, materialBytes);
    if (!materialUpload.Valid())
        return false;
    scratch.Buffers.push_back(
        {HashStringId("OceanWaterMaterials"), materialUpload.Buffer, materialUpload.Offset, materialBytes});

    // Collect the RG import for each DYNAMIC cascade bound below, so the
    // consuming pass declares real sampled reads (layout transition + hazard
    // edge). Collection mirrors the bind conditions exactly — a texture is
    // declared iff it is bound.
    scratch.SampledRG.clear();
    auto collectRG = [&](auto&& importFn)
    {
        if (!ctx.Frame)
            return; // no frame stream — nothing to import into or declare
        const ::GameEngine::Rendering::RenderGraph::RGTexture t = importFn();
        if (t.IsValid())
            scratch.SampledRG.push_back(t);
    };

    // Bind the FFT displacement cascade array (sampled in the vertex modifier and
    // for the surface normal). The OceanParamsBuffer's FFTCascadeCount gates
    // whether the shader actually samples it.
    scratch.Textures.clear();
    // The repeat sampler of the ocean set (ocean_common.glsl): the tiling textures read through it.
    {
        DrawBindings::TextureEntry sampler{};
        sampler.Name = HashStringId("uOceanRepeatSampler");
        sampler.Sampler = m_Feature.GetRepeatSampler();
        scratch.Textures.push_back(sampler);
    }
    // The fallback cascade completes the compat set-2 contract: the compat
    // shader profile declares displacement + foam unconditionally, and WebGPU
    // refuses a bind group with a declared entry unwritten. Sampling stays
    // gated by the availability flags either way.
    const bool haveFallbackCascade = EnsureFallbackCascade(*device);
    bool boundDisplacement = false;
    if (m_Feature.IsFFTReady())
    {
        const auto dispTex = m_Feature.GetDisplacementTexture();
        if (dispTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanDisplacementTex");
            tex.Texture = dispTex;
            tex.Sampler = m_Feature.GetDisplacementSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetFFT().ImportDisplacementRG(*ctx.Frame); });
            boundDisplacement = true;
        }
    }
    if (!boundDisplacement && haveFallbackCascade)
    {
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId("uOceanDisplacementTex");
        tex.Texture = m_FallbackCascade;
        tex.Sampler = m_FallbackCascadeSampler;
        tex.ArrayIndex = 0;
        scratch.Textures.push_back(tex);
    }
    const auto bindArrayFallback = [&](const char* name) {
        if (!haveFallbackCascade)
            return;
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId(name);
        tex.Texture = m_FallbackCascade;
        tex.Sampler = m_FallbackCascadeSampler;
        tex.ArrayIndex = 0;
        scratch.Textures.push_back(tex);
    };
    const auto bind2DFallback = [&](const char* name) {
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId(name);
        tex.Texture = m_RenderServices.Textures().GetDefaultBlackTexture();
        tex.Sampler = m_Feature.GetRepeatSampler();
        tex.ArrayIndex = 0;
        scratch.Textures.push_back(tex);
    };

    const auto localNames = std::array{
        "uOceanLocalDisplacement0Tex",
        "uOceanLocalDisplacement1Tex",
        "uOceanLocalDisplacement2Tex",
        "uOceanLocalDisplacement3Tex",
        "uOceanLocalDisplacement4Tex",
        "uOceanLocalDisplacement5Tex",
        "uOceanLocalDisplacement6Tex",
        "uOceanLocalDisplacement7Tex"};
    const auto localMaskNames = std::array{
        "uOceanLocalFFTMask0Tex",
        "uOceanLocalFFTMask1Tex"};
    for (uint32 stream = 0; stream < kMaxOceanLocalFFTStreams; ++stream)
    {
        bool bound = false;
        if (localFFTReady && (localFFTReadyMask & (1u << stream)) != 0u)
        {
            const auto localDispTex = m_Feature.GetLocalDisplacementTexture(stream);
            if (localDispTex.IsValid())
            {
                DrawBindings::TextureEntry tex{};
                tex.Name = HashStringId(localNames[stream]);
                tex.Texture = localDispTex;
                tex.Sampler = m_Feature.GetLocalDisplacementSampler(stream);
                tex.ArrayIndex = 0;
                scratch.Textures.push_back(tex);
                collectRG([&] { return m_Feature.GetLocalFFT(stream).ImportDisplacementRG(*ctx.Frame); });
                bound = true;
            }
        }
        if (!bound)
            bindArrayFallback(localNames[stream]);
    }
    for (uint32 page = 0u; page < kOceanLocalFFTMaskPages; ++page)
    {
        bool bound = false;
        if (localFFTReady && waveMaskReady)
        {
            const auto localFFTMaskTex = m_Feature.GetWaveMask().GetLocalFFTMaskTexture(page);
            if (localFFTMaskTex.IsValid())
            {
                DrawBindings::TextureEntry tex{};
                tex.Name = HashStringId(localMaskNames[page]);
                tex.Texture = localFFTMaskTex;
                tex.Sampler = m_Feature.GetWaveMaskSampler();
                tex.ArrayIndex = 0;
                scratch.Textures.push_back(tex);
                collectRG([&] { return m_Feature.GetWaveMask().ImportLocalFFTMaskRG(*ctx.Frame, page); });
                bound = true;
            }
        }
        if (!bound)
            bindArrayFallback(localMaskNames[page]);
    }

    // Bind the simulated foam cascade (set 2 binding 3) and the layout of every
    // camera-snapped cascade the surface samples (set 2 binding 4, one layout per
    // cascade). Each sim snaps on its own schedule (a bake whenever it is
    // considered, the foam and dynamic waves only on the frames they step), so
    // each texture is sampled with the layout it was written with. The layout
    // UBO is ALWAYS bound; a cascade whose sim is not running keeps LodCount 0,
    // which its sample helper reads as unavailable (without the UBO the binder's
    // fallback would feed a garbage LodCount). The foam texture itself binds only
    // when ready (the default-slot fallback covers the unbound case exactly like
    // uOceanDisplacement).
    bool boundFoam = false;
    if (m_Feature.IsFoamReady())
    {
        const auto foamTex = m_Feature.GetFoamTexture(*ctx.Frame);
        if (foamTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanFoamTex");
            tex.Texture = foamTex;
            tex.Sampler = m_Feature.GetFoamSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetFoamSim().ImportWriteRG(*ctx.Frame); });
            boundFoam = true;
        }
    }
    if (!boundFoam && haveFallbackCascade)
    {
        // Completes the compat set-2 contract (see uOceanDisplacement above);
        // LodCount 0 in the layout keeps every foam sample on its fallback path.
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId("uOceanFoamTex");
        tex.Texture = m_FallbackCascade;
        tex.Sampler = m_FallbackCascadeSampler;
        tex.ArrayIndex = 0;
        scratch.Textures.push_back(tex);
    }
    OceanRenderFeature::SampledCascadeAvailability available{};
    available[OceanSampledCascade::Foam] = boundFoam;
    available[OceanSampledCascade::SeabedDepth] = seabedReady;
    available[OceanSampledCascade::Flow] = flowReady;
    available[OceanSampledCascade::DynWaves] = dynWavesReady;
    available[OceanSampledCascade::WaveMask] = waveMaskReady;
    available[OceanSampledCascade::Clip] = clipReady;
    available[OceanSampledCascade::Albedo] = albedoReady;
    if (const auto layoutAlloc = ctx.Frame->AllocUpload<OceanSampledCascadeLayoutsGPU>();
        layoutAlloc.Valid())
    {
        *layoutAlloc.Ptr = m_Feature.SampledCascadeLayouts(*ctx.Frame, available, viewFrame);
        scratch.Buffers.push_back({HashStringId("OceanCascadeLayout"), layoutAlloc.Buffer,
                                   layoutAlloc.Offset,
                                   static_cast<uint64_t>(sizeof(OceanSampledCascadeLayoutsGPU))});
    }

    // Combined displacement cascade (set 2 binding 14) + its own snapped layout (set
    // 2 binding 15). Bound only when a stable combine bake was scheduled; otherwise
    // the binder's default-slot fallback covers the off case. The layout UBO is
    // always bound (zeroed LodCount when off) so the binder never feeds garbage. The
    // shader gates the path on uCombineWavesAvailable (stamped in UploadParams).
    bool boundCombine = false;
    if (combineReady)
    {
        const auto combTex = m_Feature.GetCombineSim().GetTexture();
        if (combTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanCombinedDisplacementTex");
            tex.Texture = combTex;
            tex.Sampler = m_Feature.GetCombineSim().GetSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetCombineSim().ImportRG(*ctx.Frame); });
            boundCombine = true;
        }
    }
    if (!boundCombine)
        bindArrayFallback("uOceanCombinedDisplacementTex");
    OceanCascadeLayoutGPU combineLayout{};
    if (combineReady)
        combineLayout = m_Feature.GetCombineSim().LayoutInAnchor(viewFrame);
    if (const auto combineAlloc = ctx.Frame->AllocUpload<OceanCascadeLayoutGPU>();
        combineAlloc.Valid())
    {
        *combineAlloc.Ptr = m_Feature.ClampCascadeLayout(combineLayout);
        scratch.Buffers.push_back({HashStringId("OceanCombineCascadeLayout"), combineAlloc.Buffer,
                                   combineAlloc.Offset,
                                   static_cast<uint64_t>(sizeof(OceanCascadeLayoutGPU))});
    }

    // Scene-colour grab (set 2 binding 5): the opaque scene snapshot the surface
    // refracts. Bound only when ready; the shader's RefractionAvailable flag (set
    // above) gates the sample, so the binder's default-slot fallback covers the
    // unbound case exactly like uOceanDisplacement / uOceanFoam.
    bool boundSceneColor = false;
    if (refractionReady)
    {
        const auto grabTex = m_Feature.GetSceneGrab().GetGrabTexture(viewId, *ctx.Frame);
        if (grabTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanSceneColorTex");
            tex.Texture = grabTex;
            tex.Sampler = m_Feature.GetSceneGrab().GetSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetSceneGrab().GetGrabTextureRG(viewId, *ctx.Frame); });
            boundSceneColor = true;
        }
    }
    if (!boundSceneColor)
        bind2DFallback("uOceanSceneColorTex");

    // Sea-floor depth cascade (set 2 binding 6): the top-down seabed depth the
    // surface reads for the shallow-water colour + shoreline foam. Bound only when
    // ready + a seabed is present; the shader's SeabedDepthAvailable flag (set
    // above) gates the sample, so the binder's default-slot fallback covers the
    // unbound case exactly like uOceanDisplacement / uOceanFoam.
    bool boundSeabed = false;
    if (seabedReady)
    {
        const auto depthTex = m_Feature.GetSeabedDepthTexture();
        if (depthTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanSeabedDepthTex");
            tex.Texture = depthTex;
            tex.Sampler = m_Feature.GetSeabedDepthSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetSeabedDepth().ImportRG(*ctx.Frame); });
            boundSeabed = true;
        }
    }
    if (!boundSeabed)
        bindArrayFallback("uOceanSeabedDepthTex");

    // Procedural caustics (set 2 binding 7): the underwater light-focusing web the
    // surface multiplies into the refracted scene colour. Bound only when ready +
    // refraction is active; the shader's CausticsAvailable flag (set above) gates
    // the sample, so the binder's default-slot fallback covers the unbound case
    // exactly like the other ocean sim textures.
    bool boundCaustics = false;
    if (causticsReady)
    {
        // A user-assigned caustics image (if any) overrides the procedural web on the
        // same uOceanCaustics slot; otherwise the procedural texture is bound.
        const auto userCaustics = m_Feature.GetUserCausticsTexture();
        const auto causticsTex = userCaustics.IsValid() ? userCaustics : m_Feature.GetCausticsTexture();
        if (causticsTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanCausticsTex");
            tex.Texture = causticsTex;
            tex.Sampler = userCaustics.IsValid() ? m_Feature.GetRepeatSampler()
                                                 : m_Feature.GetCausticsSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            boundCaustics = true;
        }
    }
    if (!boundCaustics)
        bind2DFallback("uOceanCausticsTex");

    // User foam-bubble texture (set 2 binding 12): the optional whitecap/bubble image
    // the surface samples for the foam dissolve instead of the analytic Worley. Bound
    // only when the component slot resolved; the shader's FoamTextureAvailable flag
    // gates the sample, so the binder's default-slot fallback covers the unbound case.
    if (m_Feature.HasUserNormalTexture())
    {
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId("uOceanDetailNormalTex");
        tex.Texture = m_Feature.GetUserNormalTexture();
        tex.Sampler = m_Feature.GetRepeatSampler();
        tex.ArrayIndex = 0;
        scratch.Textures.push_back(tex);
    }
    else
    {
        bind2DFallback("uOceanDetailNormalTex");
    }
    if (foamTextureReady)
    {
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId("uOceanFoamBubbleTex");
        tex.Texture = m_Feature.GetUserFoamTexture();
        tex.Sampler = m_Feature.GetRepeatSampler();
        tex.ArrayIndex = 0;
        scratch.Textures.push_back(tex);
    }
    else
    {
        bind2DFallback("uOceanFoamBubbleTex");
    }

    const auto panorama = cloudPanorama.IsValid() ? ctx.Frame->PhysicalTexture(cloudPanorama)
                                                   : Rendering::TextureHandle{};
    paramsAlloc.Ptr->CloudPanoramaMode = panorama.IsValid() ? 1u : 0u;
    {
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId("uOceanCloudPanoramaTex");
        tex.Texture = panorama.IsValid() ? panorama : m_RenderServices.Textures().GetDefaultBlackTexture();
        tex.Sampler = m_Feature.GetRepeatSampler();
        scratch.Textures.push_back(tex);
        if (panorama.IsValid())
            scratch.SampledRG.push_back(cloudPanorama);
    }

    // Planar reflection capture (set 2 binding 13): the mirrored opaque scene the
    // surface samples in place of the procedural sky dome. Bound only when ready;
    // the shader's PlanarReflectionAvailable flag (set above) gates the sample, so
    // the binder's default-slot fallback covers the unbound case.
    if (planarReflectionReady)
    {
        DrawBindings::TextureEntry tex{};
        tex.Name = HashStringId("uOceanReflectionTex");
        tex.Texture = planarReflection->ColorTexture;
        tex.Sampler = m_Feature.GetPlanarReflection().GetSampler();
        tex.ArrayIndex = 0;
        scratch.Textures.push_back(tex);
        collectRG([&] { return m_Feature.GetPlanarReflection().ImportForSampling(*ctx.Frame, viewId); });
    }
    else
    {
        bind2DFallback("uOceanReflectionTex");
    }

    // Image-based lighting: ocean uses an interned custom grid pipeline, so it
    // does not get recompiled through the ordinary per-draw world-pass variant
    // path. Bind the shared IBL resources directly under the same reflected names
    // as RenderServices so the ocean can match the active sky/environment.
    auto& ibl = m_RenderServices.EnsureFeature<Engine::Renderer::ImageBasedLightingFeature>();
    if (!ibl.IsInitialized())
        ibl.Initialize(device);
    if (ibl.IsInitialized())
    {
        if (auto* sky = m_RenderServices.GetFeature<Engine::Renderer::SkyRenderFeature>();
            sky && sky->HasActiveSettings())
        {
            ibl.SetIblIntensity(sky->GetSettings().iblIntensity);
            // Atmospheric sky captures already composite the cloud panorama. Gradient
            // and image captures leave it to the surface.
            if (panorama.IsValid() &&
                ibl.GetEnvironmentSourceIdentity().Kind == Engine::Renderer::EnvironmentSourceKind::Sky &&
                Engine::Renderer::ClassifySkyLighting(sky->GetSettings()) == Engine::Renderer::SkyLightingKind::Atmosphere)
                paramsAlloc.Ptr->CloudPanoramaMode = 2u;
        }
        if (auto* iblSource = ibl.GetEnvironmentSource(); !iblSource || iblSource->InputDigest() == 0)
            ibl.SetIblIntensity(0.0f);
        const auto envBuffer = ibl.UploadEnvData(device);
        const auto localProbesBuffer = ibl.UploadLocalProbesData(device);

        const auto cubeSampler = ibl.GetCubeSampler();
        const auto lutSampler = ibl.GetLutSampler();
        if (cubeSampler.IsValid())
        {
            if (const auto irradiance = ibl.GetIrradianceCube(); irradiance.IsValid())
            {
                DrawBindings::TextureEntry tex{};
                tex.Name = HashStringId("ge_irradianceCubeTex");
                tex.Texture = irradiance;
                tex.Sampler = cubeSampler;
                scratch.Textures.push_back(tex);
            }
            if (const auto prefilter = ibl.GetPrefilterCube(); prefilter.IsValid())
            {
                DrawBindings::TextureEntry tex{};
                tex.Name = HashStringId("ge_prefilterCubeTex");
                tex.Texture = prefilter;
                tex.Sampler = cubeSampler;
                scratch.Textures.push_back(tex);
            }
        }
        if (lutSampler.IsValid())
        {
            if (const auto brdfLut = ibl.GetBrdfLut(); brdfLut.IsValid())
            {
                DrawBindings::TextureEntry tex{};
                tex.Name = HashStringId("ge_brdfLUTTex");
                tex.Texture = brdfLut;
                tex.Sampler = lutSampler;
                scratch.Textures.push_back(tex);
            }
        }
        if (envBuffer.IsValid())
            scratch.Buffers.push_back({HashStringId("Env"), envBuffer, 0u, 0u});
        if (localProbesBuffer.IsValid())
            scratch.Buffers.push_back({HashStringId("LocalProbes"), localProbesBuffer, 0u, 0u});
    }

    // The per-view accumulated field is declared after the engine shadow pass.
    const auto shadowInfo = ctx.Frame->AllocUpload<OceanShadowSamplingGPU>();
    if (shadowInfo.Valid())
    {
        const bool ready =
            m_Feature.GetShadows().FillSampling(viewId, *ctx.Frame, *shadowInfo.Ptr);
        scratch.Buffers.push_back({HashStringId("OceanShadowInfo"), shadowInfo.Buffer, shadowInfo.Offset,
                                   sizeof(OceanShadowSamplingGPU)});
        if (ready)
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanShadowsTex");
            tex.Texture = m_Feature.GetShadows().GetTexture(viewId, *ctx.Frame);
            tex.Sampler = m_Feature.GetShadows().GetSampler();
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetShadows().ImportRG(*ctx.Frame, viewId); });
        }
        else
        {
            bindArrayFallback("uOceanShadowsTex");
        }
    }

    // Flow cascade (set 2 binding 8): the horizontal current the surface reads to
    // scroll its detail-normal UVs (the foam sim advects by it separately). Bound
    // only when ready + the toggle is on + a source is present; the shader's
    // FlowAvailable flag (set above) gates the sample, so the binder's default-slot
    // fallback covers the unbound case exactly like the other ocean sim textures.
    bool boundFlow = false;
    if (flowReady)
    {
        const auto flowTex = m_Feature.GetFlowTexture();
        if (flowTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanFlowTex");
            tex.Texture = flowTex;
            tex.Sampler = m_Feature.GetFlowSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetFlow().ImportRG(*ctx.Frame); });
            boundFlow = true;
        }
    }
    if (!boundFlow)
        bindArrayFallback("uOceanFlowTex");

    // Dynamic-wave cascade (set 2 binding 9): the interactive (height, velocity)
    // state the surface reads for the displacement add (vertex) + normal fold
    // (fragment). Bound only when the same frame scheduled the sim; the shader's
    // DynamicWavesAvailable flag (set above) gates the sample, so the binder's
    // default-slot fallback covers the unbound case.
    bool boundDynWaves = false;
    if (dynWavesReady)
    {
        const auto dynTex = m_Feature.GetDynWavesTexture(*ctx.Frame);
        if (dynTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanDynWavesTex");
            tex.Texture = dynTex;
            tex.Sampler = m_Feature.GetDynWavesSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetDynWaves().ImportWriteRG(*ctx.Frame); });
            boundDynWaves = true;
        }
    }
    if (!boundDynWaves)
        bindArrayFallback("uOceanDynWavesTex");

    // Wave-mask cascade (set 2 binding 16): local wave-weight/chop multipliers
    // baked from water-body wave overrides. Bound only when a source exists; the
    // shader's WaveMaskAvailable flag gates sampling and otherwise returns (1,1,0,0).
    bool boundWaveMask = false;
    if (waveMaskReady)
    {
        const auto maskTex = m_Feature.GetWaveMaskTexture();
        if (maskTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanWaveMaskTex");
            tex.Texture = maskTex;
            tex.Sampler = m_Feature.GetWaveMaskSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetWaveMask().ImportMaskRG(*ctx.Frame); });
            boundWaveMask = true;
        }
    }
    if (!boundWaveMask)
        bindArrayFallback("uOceanWaveMaskTex");

    // Clip cascade (set 2 binding 10): the surface clip state the surface reads to
    // discard fragments inside cut holes. Bound only when ready + the toggle is on +
    // a source is present; the shader's ClipAvailable flag (set above) gates the
    // sample, so the binder's default-slot fallback covers the unbound case exactly
    // like the other ocean sim textures.
    bool boundClip = false;
    if (clipReady)
    {
        const auto clipTex = m_Feature.GetClipTexture();
        if (clipTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanClipTex");
            tex.Texture = clipTex;
            tex.Sampler = m_Feature.GetClipSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetClip().ImportRG(*ctx.Frame); });
            boundClip = true;
        }
    }
    if (!boundClip)
        bindArrayFallback("uOceanClipTex");

    // Albedo cascade (set 2 binding 11): the surface paint the surface blends into
    // baseColor before lighting + under foam. Bound only when ready + the toggle is
    // on + a source is present; the shader's AlbedoAvailable flag (set above) gates
    // the sample, so the binder's default-slot fallback covers the unbound case.
    bool boundAlbedo = false;
    if (albedoReady)
    {
        const auto albedoTex = m_Feature.GetAlbedoTexture();
        if (albedoTex.IsValid())
        {
            DrawBindings::TextureEntry tex{};
            tex.Name = HashStringId("uOceanAlbedoTex");
            tex.Texture = albedoTex;
            tex.Sampler = m_Feature.GetAlbedoSampler();
            tex.ArrayIndex = 0;
            scratch.Textures.push_back(tex);
            collectRG([&] { return m_Feature.GetAlbedo().ImportRG(*ctx.Frame); });
            boundAlbedo = true;
        }
    }
    if (!boundAlbedo)
        bindArrayFallback("uOceanAlbedoTex");

    DrawBindings drawBindings{};
    drawBindings.Buffers = scratch.Buffers;
    drawBindings.Textures = scratch.Textures;

    outCommand = {};
    outCommand.InternedPipeline = oceanPipelineId;
    outCommand.DeferUntilPipelineReady = editorScene;
    outCommand.Material = material;
    outCommand.VertexFlags = Rendering::VertexAttributeFlags::None;
    outCommand.PassKeywords = passKeywords;
    outCommand.Geometry.AltGeom = {gridVB, gridIB, Rendering::IndexType::Uint32};
    outCommand.IndexCount = indexCount;
    outCommand.InstanceCount = 1;
    outCommand.FirstIndex = 0;
    outCommand.FirstInstance = 0;
    outCommand.VertexOffset = 0;
    outCommand.Bindings = drawBindings;
    if (device->GetCapabilities().prefersForwardShaderSpecialization)
    {
        scratch.SetDrawSpecialization(localFFTReady, dynWavesReady, materialBytes > 16u,
                                      panorama.IsValid());
        outCommand.Specialization = &scratch.DrawSpecialization;
    }
    if (outSampledCascades)
        *outSampledCascades = scratch.SampledRG;
    return true;
}

} // namespace GameEngine::Ocean
