#include "Inspectors/PostProcessEffects/PostProcessAdvancedEffectInspectors.h"

#include "Core/Engine.h"
#include "Engine/Rendering/RenderServices.h"
#include "InspectorRegistry.h"

#include "Components/Rendering/PostProcessEffects/MotionBlurEffect.h"
#include "Components/Rendering/PostProcessEffects/PathTracingEffect.h"
#include "Editor/Entities/EditorECSHelpers.h"

#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>

namespace GameEngine
{

void RegisterMotionBlurEffectInspector()
{
    using namespace InspectorDrag;
    using MB = Components::MotionBlurEffect;

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* effect = ctx.World->GetComponent<MB>(ctx.Entity);
        if (!effect)
            return;

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Intensity", effect->Intensity, w, e, n, undo,
            "Change Motion Blur Intensity",
            [](MB& m, float v) { m.Intensity = std::clamp(v, 0.0f, MB::kIntensityMax); },
            1.0f,
            "Shutter exposure scale (0 = off, 1 = default camera/object motion streak).",
            {}, 0.0f, MB::kIntensityMax);

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Max Velocity", effect->MaxVelocityPixels, w, e, n, undo,
            "Change Motion Blur Max Velocity",
            [](MB& m, float v) { m.MaxVelocityPixels = std::clamp(v, 0.0f, MB::kMaxVelocityMax); },
            32.0f,
            "Maximum blur length per frame in pixels.",
            {}, 0.0f, MB::kMaxVelocityMax);

        AddComponentIntRowWithDrag<MB>(ctx.Parent, "Samples", effect->SampleCount, w, e, n, undo,
            "Change Motion Blur Samples",
            [](MB& m, int v) { m.SampleCount = std::clamp(v, MB::kSampleCountMin, MB::kSampleCountMax); },
            12,
            "Number of velocity gather taps per pixel (4..32).")->SetRange(MB::kSampleCountMin, MB::kSampleCountMax);

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Velocity Threshold", effect->VelocityThreshold, w, e, n, undo,
            "Change Motion Blur Velocity Threshold",
            [](MB& m, float v) { m.VelocityThreshold = std::clamp(v, 0.0f, MB::kVelocityThresholdMax); },
            0.5f,
            "Minimum pixel speed below which pixels stay unblurred.",
            {}, 0.0f, MB::kVelocityThresholdMax);

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Depth Weight", effect->DepthWeight, w, e, n, undo,
            "Change Motion Blur Depth Weight",
            [](MB& m, float v) { m.DepthWeight = Math::Clamp01(v); },
            1.0f,
            "Bilateral depth weighting strength to keep foreground silhouettes crisp over background blur.",
            {}, 0.0f, 1.0f);
    };

    InspectorRegistry::Get().RegisterComponentInspector<MB>(std::move(fn));
}

void RegisterPathTracingEffectInspector()
{
    using namespace InspectorDrag;
    using PT = Components::PathTracingEffect;

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* effect = ctx.World->GetComponent<PT>(ctx.Entity);
        if (!effect)
            return;

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        // Enabled is the section header's dot (KeepsOwnEnabledField); expose presets and tuning parameters here.
        auto makePresetAction = [&](const char* label, const char* tooltip, std::function<void(PT&)> applyFn)
        {
            return InspectorUI::ActionButtonSpec{
                label,
                tooltip,
                [w, e, n, undo, label, applyFn = std::move(applyFn)]()
                {
                    CommitComponentWithUndo<PT>(
                        w, e, n, undo, std::string("Apply Path Tracing ") + label + " Preset",
                        [&applyFn](PT& p) { applyFn(p); });
                }};
        };
        std::vector<InspectorUI::ActionButtonSpec> presetButtons;
        presetButtons.push_back(makePresetAction(
            "Performance",
            "Configure real-time 1-SPP path tracing with temporal upscaling, checkerboard half-rate, ReSTIR GI, and radiance cache for maximum frame rate.",
            [](PT& p) {
                p.MaxBounces = 2;
                p.SamplesPerPixel = 1;
                p.RadianceCache = true;
                p.RestirGi = true;
                p.CheckerboardTracing = true;
                p.HybridGBufferPrimary = true;
                p.WavefrontSorting = true;
                p.InternalResolutionScale = 0.65f;
                p.TemporalUpscale = true;
                p.AdaptiveResolution = true;
                p.InteractiveResolutionScale = 0.55f;
                p.Denoise = true;
                p.DenoiseStrength = 1.15f;
                p.DenoiseIterations = 3;
            }));
        presetButtons.push_back(makePresetAction(
            "Balanced",
            "Configure 75% temporal upscaled path tracing with full-rate 1-SPP, ReSTIR GI, radiance cache, and adaptive motion scaling.",
            [](PT& p) {
                p.MaxBounces = 4;
                p.SamplesPerPixel = 1;
                p.RadianceCache = true;
                p.RestirGi = true;
                p.CheckerboardTracing = false;
                p.HybridGBufferPrimary = true;
                p.WavefrontSorting = true;
                p.InternalResolutionScale = 0.75f;
                p.TemporalUpscale = true;
                p.AdaptiveResolution = true;
                p.InteractiveResolutionScale = 0.65f;
                p.Denoise = true;
                p.DenoiseStrength = 1.0f;
                p.DenoiseIterations = 3;
            }));
        presetButtons.push_back(makePresetAction(
            "High Quality",
            "Configure full-resolution 2-SPP path tracing with 6 bounces, ReSTIR GI, and radiance cache.",
            [](PT& p) {
                p.MaxBounces = 6;
                p.SamplesPerPixel = 2;
                p.RadianceCache = true;
                p.RestirGi = true;
                p.CheckerboardTracing = false;
                p.HybridGBufferPrimary = true;
                p.WavefrontSorting = true;
                p.InternalResolutionScale = 1.0f;
                p.TemporalUpscale = false;
                p.AdaptiveResolution = false;
                p.InteractiveResolutionScale = 1.0f;
                p.Denoise = true;
                p.DenoiseStrength = 0.85f;
                p.DenoiseIterations = 3;
            }));
        InspectorUI::AddActionRowButtons(ctx.Parent, "pt-presets-row", std::move(presetButtons));

        AddComponentIntRowWithDrag<PT>(ctx.Parent, "Max Bounces", effect->MaxBounces, w, e, n, undo,
            "Change Path Tracing Max Bounces",
            [](PT& p, int v) { p.MaxBounces = std::clamp(v, PT::kMaxBouncesMin, PT::kMaxBouncesMax); },
            4,
            "Maximum ray-traced bounce depth per pixel (1..12).")->SetRange(PT::kMaxBouncesMin, PT::kMaxBouncesMax);

        AddComponentIntRowWithDrag<PT>(ctx.Parent, "Samples / Pixel", effect->SamplesPerPixel, w, e, n, undo,
            "Change Path Tracing Samples / Pixel",
            [](PT& p, int v) { p.SamplesPerPixel = std::clamp(v, PT::kSamplesPerPixelMin, PT::kSamplesPerPixelMax); },
            1,
            "Hardware ray-traced paths launched per pixel each frame (1..16).")->SetRange(PT::kSamplesPerPixelMin, PT::kSamplesPerPixelMax);

        AddToggleRow(ctx.Parent, "Accumulate", effect->Accumulate,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Accumulation",
                    [v](PT& p) { p.Accumulate = v; });
            },
            "Progressively converge samples while the camera and scene remain static.");

        AddToggleRow(ctx.Parent, "Denoiser", effect->Denoise,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Denoiser",
                    [v](PT& p) { p.Denoise = v; });
            },
            "Edge-avoiding A-Trous wavelet denoiser guided by normals, depth, and albedo.");

        AddComponentFloatRowWithDrag<PT>(ctx.Parent, "Denoise Strength", effect->DenoiseStrength, w, e, n, undo,
            "Change Path Tracing Denoise Strength",
            [](PT& p, float v) { p.DenoiseStrength = std::clamp(v, 0.0f, PT::kDenoiseStrengthMax); },
            1.0f,
            "Luminance edge-stopping relaxation scale (0 = off, 1 = balanced, 2 = smooth).",
            {}, 0.0f, PT::kDenoiseStrengthMax);

        AddComponentIntRowWithDrag<PT>(ctx.Parent, "Denoise Passes", effect->DenoiseIterations, w, e, n, undo,
            "Change Path Tracing Denoise Passes",
            [](PT& p, int v) { p.DenoiseIterations = std::clamp(v, PT::kDenoiseIterationsMin, PT::kDenoiseIterationsMax); },
            3,
            "Number of A-Trous wavelet filter iterations (1..5).")->SetRange(PT::kDenoiseIterationsMin, PT::kDenoiseIterationsMax);

        AddComponentFloatRowWithDrag<PT>(ctx.Parent, "Sky Intensity", effect->SkyIntensity, w, e, n, undo,
            "Change Path Tracing Sky Intensity",
            [](PT& p, float v) { p.SkyIntensity = std::clamp(v, 0.05f, PT::kSkyIntensityMax); },
            1.0f,
            "Secondary-bounce environment sky radiance scale.",
            {}, 0.05f, PT::kSkyIntensityMax);

        AddComponentFloatRowWithDrag<PT>(ctx.Parent, "Radiance Clamp", effect->RadianceClamp, w, e, n, undo,
            "Change Path Tracing Radiance Clamp",
            [](PT& p, float v) { p.RadianceClamp = std::clamp(v, 1.0f, PT::kRadianceClampMax); },
            32.0f,
            "Per-sample indirect firefly ceiling.",
            {}, 1.0f, PT::kRadianceClampMax);

        AddToggleRow(ctx.Parent, "Adaptive Resolution", effect->AdaptiveResolution,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Adaptive Resolution",
                    [v](PT& p) { p.AdaptiveResolution = v; });
            },
            "Scale down path-traced internal resolution while orbiting or moving objects, snapping back to 100% when idle.");

        AddComponentFloatRowWithDrag<PT>(ctx.Parent, "Interactive Scale", effect->InteractiveResolutionScale, w, e, n, undo,
            "Change Path Tracing Interactive Resolution Scale",
            [](PT& p, float v) { p.InteractiveResolutionScale = std::clamp(v, PT::kInteractiveScaleMin, PT::kInteractiveScaleMax); },
            0.65f,
            "Internal path-tracing resolution scale while camera or objects move (0.5..1.0).",
            {}, PT::kInteractiveScaleMin, PT::kInteractiveScaleMax);

        AddComponentFloatRowWithDrag<PT>(ctx.Parent, "Internal Scale", effect->InternalResolutionScale, w, e, n, undo,
            "Change Path Tracing Internal Resolution Scale",
            [](PT& p, float v) { p.InternalResolutionScale = std::clamp(v, PT::kInternalScaleMin, PT::kInternalScaleMax); },
            1.0f,
            "Always-on internal tracing scale (0.5..1.0); pairs with TSR/MetalFX temporal upscaling.",
            {}, PT::kInternalScaleMin, PT::kInternalScaleMax);

        AddToggleRow(ctx.Parent, "Temporal Upscale (TSR)", effect->TemporalUpscale,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Temporal Upscale",
                    [v](PT& p) { p.TemporalUpscale = v; });
            },
            "Upscale sub-resolution path-traced frames with Temporal Super-Resolution and reactive anti-ghosting.");

        AddToggleRow(ctx.Parent, "Radiance Cache", effect->RadianceCache,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Radiance Cache",
                    [v](PT& p) { p.RadianceCache = v; });
            },
            "World-space spatial hash radiance cache to terminate multi-bounce diffuse transport quickly.");

        AddToggleRow(ctx.Parent, "ReSTIR GI", effect->RestirGi,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing ReSTIR GI",
                    [v](PT& p) { p.RestirGi = v; });
            },
            "Spatiotemporal reservoir resampling for cleaner bounce-1 indirect diffuse illumination at 1 SPP.");

        AddToggleRow(ctx.Parent, "Checkerboard Tracing", effect->CheckerboardTracing,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Checkerboard Tracing",
                    [v](PT& p) { p.CheckerboardTracing = v; });
            },
            "Trace half the pixels per frame in a temporal checkerboard and fill neighbors for higher frame rates.");

        AddToggleRow(ctx.Parent, "Hybrid G-Buffer Primary", effect->HybridGBufferPrimary,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Hybrid G-Buffer Primary",
                    [v](PT& p) { p.HybridGBufferPrimary = v; });
            },
            "Use raster depth and motion vectors to skip sky primary rays, tighten primary trace intervals, and reproject movers.");

        AddToggleRow(ctx.Parent, "Reuse Raster Albedo", effect->RasterAlbedoReuse,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Raster Albedo Reuse",
                    [v](PT& p) { p.RasterAlbedoReuse = v; });
            },
            "Cache raster colors for stable matte surfaces during camera motion. Requires Hybrid G-Buffer Primary "
            "and wavefront tracing at one sample per pixel. Uses extra render targets.");

        AddToggleRow(ctx.Parent, "Wavefront Ray Sorting", effect->WavefrontSorting,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<PT>(w, e, n, undo, "Toggle Path Tracing Wavefront Sorting",
                    [v](PT& p) { p.WavefrontSorting = v; });
            },
            "Split secondary bounces into compacted diffuse, glossy, and delta/transmission queues to cut VGPR pressure and divergence on RDNA 2 / mobile GPUs.");

        InspectorUI::AddActionButton(ctx.Parent, "pt-reset-accum-row", "Reset Accumulation",
            []()
            {
                if (auto* rs = EngineCore::GetInstance().GetRenderServices())
                    rs->ResetPathTracingAccumulation();
            },
            "Clear accumulated native path-tracer samples and restart convergence.");
    };

    InspectorRegistry::Get().RegisterComponentInspector<PT>(std::move(fn));
}

} // namespace GameEngine
