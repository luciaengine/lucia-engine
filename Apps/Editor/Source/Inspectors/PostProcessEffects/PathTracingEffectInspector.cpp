#include "Inspectors/PostProcessEffects/PathTracingEffectInspector.h"

#include "InspectorRegistry.h"
#include "Core/Engine.h"
#include "Engine/Rendering/RenderServices.h"

#include "Components/Rendering/PostProcessEffects/PathTracingEffect.h"
#include "Editor/Entities/EditorECSHelpers.h"

#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "UI/Controls/Button.h"

#include <algorithm>

namespace GameEngine
{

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

        // Enabled is the section header's dot (KeepsOwnEnabledField); expose all tuning parameters here.
        AddComponentIntRowWithDrag<PT>(ctx.Parent, "Max Bounces", effect->MaxBounces, w, e, n, undo,
            "Change Path Tracing Max Bounces",
            [](PT& p, int v) { p.MaxBounces = std::clamp(v, PT::kMaxBouncesMin, PT::kMaxBouncesMax); },
            4,
            "Maximum ray-traced bounce depth per pixel (1..12).");

        AddComponentIntRowWithDrag<PT>(ctx.Parent, "Samples / Pixel", effect->SamplesPerPixel, w, e, n, undo,
            "Change Path Tracing Samples / Pixel",
            [](PT& p, int v) { p.SamplesPerPixel = std::clamp(v, PT::kSamplesPerPixelMin, PT::kSamplesPerPixelMax); },
            1,
            "Hardware ray-traced paths launched per pixel each frame (1..16).");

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
            "Number of A-Trous wavelet filter iterations (1..5).");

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

        UIElement* actionCell = InspectorUI::AddActionRow(ctx.Parent, "pt-reset-accum-row");
        auto resetBtn = std::make_unique<Button>();
        resetBtn->AddClass("small");
        resetBtn->AddClass("secondary");
        resetBtn->SetText("Reset Accumulation");
        resetBtn->SetTooltip("Clear accumulated native path-tracer samples and restart convergence.");
        resetBtn->SetOnClick([](UIEvent&)
        {
            if (auto* rs = EngineCore::GetInstance().GetRenderServices())
                rs->ResetPathTracingAccumulation();
        });
        actionCell->AddChild(std::move(resetBtn));
    };

    InspectorRegistry::Get().RegisterComponentInspector<PT>(std::move(fn));
}

} // namespace GameEngine
