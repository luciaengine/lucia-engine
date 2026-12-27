#include "Inspectors/VolumetricCloudsInspector.h"

#include "InspectorRegistry.h"

#include "Components/Rendering/PostProcessEffects/VolumetricClouds.h"
#include "Components/Rendering/PostProcessEffects/VolumetricCloudsPresets.h"
#include "Editor/Entities/EditorECSHelpers.h"

#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Mathematics/Interpolation.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>

namespace GameEngine
{

using Components::VolumetricCloudsPreset;
using Components::VolumetricCloudsQuality;

static constexpr EnumEntry<VolumetricCloudsPreset> kCloudPresets[] = {
    {VolumetricCloudsPreset::Custom, "Custom"},
    {VolumetricCloudsPreset::FairWeatherCumulus, "Fair Weather Cumulus"},
    {VolumetricCloudsPreset::Altocumulus, "Altocumulus (Mackerel)"},
    {VolumetricCloudsPreset::StratusOvercast, "Stratus Overcast"},
    {VolumetricCloudsPreset::Thunderhead, "Thunderhead"},
    {VolumetricCloudsPreset::CirrusVeil, "Cirrus Veil"},
    {VolumetricCloudsPreset::BrokenCeiling, "Broken Ceiling"},
};

static constexpr EnumEntry<VolumetricCloudsQuality> kCloudQualities[] = {
    {VolumetricCloudsQuality::Low, "Low"},
    {VolumetricCloudsQuality::Medium, "Medium"},
    {VolumetricCloudsQuality::High, "High"},
    {VolumetricCloudsQuality::Ultra, "Ultra"},
};

void RegisterVolumetricCloudsInspector()
{
    using namespace InspectorDrag;
    using Clouds = Components::VolumetricClouds;

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* clouds = ctx.World->GetComponent<Clouds>(ctx.Entity);
        if (!clouds)
        {
            InspectorUI::AddLine(ctx.Parent, "(VolumetricClouds missing)");
            return;
        }

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        auto* presetField = InspectorUI::AddEnumRow(ctx.Parent, "Preset", kCloudPresets, clouds->Preset,
            "Start from a named sky, then tune.");
        if (presetField)
        {
            presetField->SetOnValueChanged([w, e, n, undo](VolumetricCloudsPreset preset) {
                CommitComponentWithUndo<Clouds>(w, e, n, undo, "Change Clouds Preset",
                    [preset](Clouds& u) {
                        if (preset == VolumetricCloudsPreset::Custom)
                        {
                            u.Preset = VolumetricCloudsPreset::Custom;
                            return;
                        }
                        Components::ApplyVolumetricCloudsPreset(u, preset);
                    });
            });
        }

        auto* qualityField = InspectorUI::AddEnumRow(ctx.Parent, "Quality", kCloudQualities, clouds->Quality,
            "Raymarch step count, detail octave distance, local sun self-shadow range, and crepuscular shafts. Low targets handheld GPUs, Medium is balanced, and High or Ultra increase fidelity at higher GPU cost.");
        if (qualityField)
        {
            qualityField->SetOnValueChanged([w, e, n, undo](VolumetricCloudsQuality quality) {
                CommitComponentWithUndo<Clouds>(w, e, n, undo, "Change Clouds Quality",
                    [quality](Clouds& u) { u.Quality = quality; });
            });
        }

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Temporal Smoothing", clouds->HistoryWeight, w, e, n,
            undo, "Change Clouds Temporal Smoothing",
            [](Clouds& u, float v) { u.HistoryWeight = std::clamp(v, 0.0f, 0.98f); },
            0.85f, "Temporal accumulation and denoising strength (0 = raw per-frame march, 0.85 = balanced, up to 0.98 = smoother clouds with gentler motion clamping).", {}, 0.0f, 0.98f);

        // Volume
        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Altitude (m)", clouds->Altitude, w, e, n,
            undo, "Change Clouds Altitude",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.Altitude = v; },
            900.0f, "World height of the underside of the layer", {}, -1000.0f, 20000.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Thickness (m)", clouds->Thickness, w, e, n,
            undo, "Change Clouds Thickness",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.Thickness = std::max(1.0f, v); },
            1400.0f, "Vertical depth of the layer", {}, 1.0f, 20000.0f);

        // Lighting bake
        AddComponentIntRowWithDrag<Clouds>(ctx.Parent, "Light Steps", clouds->NumStepsLight, w, e, n,
            undo, "Change Clouds Light Steps",
            [](Clouds& u, int v) { u.NumStepsLight = std::clamp(v, 1, 64); },
            8, "Samples along the sun ray when baking cloud self-shadowing")->SetRange(1, 64);

        // Base shape
        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Cloud Scale", clouds->CloudScale, w, e, n,
            undo, "Change Cloud Scale",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.CloudScale = std::max(0.01f, v); },
            0.18f, "Cloud size: lower = larger, fewer cloud forms", {}, 0.01f, 5.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Density Multiplier", clouds->DensityMultiplier, w, e, n,
            undo, "Change Clouds Density Multiplier",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.DensityMultiplier = std::max(0.0f, v); },
            1.0f, "Overall density scale; 0 disables the effect", {}, 0.0f, 10.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Density Offset", clouds->DensityOffset, w, e, n,
            undo, "Change Clouds Density Offset",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.DensityOffset = v; },
            -5.2f, "Coverage: more negative = fewer, more separated clouds", {}, -10.0f, 10.0f);

        // Detail
        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Detail Noise Scale", clouds->DetailNoiseScale, w, e, n,
            undo, "Change Clouds Detail Scale",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.DetailNoiseScale = std::max(0.01f, v); },
            10.0f, "Detail noise tiling relative to the shape noise", {}, 0.01f, 100.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Detail Noise Weight", clouds->DetailNoiseWeight, w, e, n,
            undo, "Change Clouds Detail Weight",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.DetailNoiseWeight = std::max(0.0f, v); },
            0.1f, "Strength of edge erosion by the detail noise", {}, 0.0f, 5.0f);

        // Lighting
        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "View Absorption", clouds->LightAbsorptionThroughCloud, w, e, n,
            undo, "Change Clouds View Absorption",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.LightAbsorptionThroughCloud = std::max(0.0f, v); },
            1.0f, "Extinction along the view ray (Beer's law)", {}, 0.0f, 5.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Sun Absorption", clouds->LightAbsorptionTowardSun, w, e, n,
            undo, "Change Clouds Sun Absorption",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.LightAbsorptionTowardSun = std::max(0.0f, v); },
            1.0f, "Extinction along the light march toward the sun", {}, 0.0f, 5.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Darkness Threshold", clouds->DarknessThreshold, w, e, n,
            undo, "Change Clouds Darkness Threshold",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.DarknessThreshold = Math::Clamp01(v); },
            0.2f, "Floor on shadowed cloud brightness", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Forward Scattering", clouds->ForwardScattering, w, e, n,
            undo, "Change Clouds Forward Scattering",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.ForwardScattering = Math::Clamp01(v); },
            0.83f, "Henyey-Greenstein forward lobe (silver lining toward the sun)", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Back Scattering", clouds->BackScattering, w, e, n,
            undo, "Change Clouds Back Scattering",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.BackScattering = Math::Clamp01(v); },
            0.3f, "Henyey-Greenstein backward lobe", {}, 0.0f, 1.0f);

        // Animation
        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Time Scale", clouds->TimeScale, w, e, n,
            undo, "Change Clouds Time Scale",
            [](Clouds& u, float v) { u.TimeScale = v; },
            1.0f, "Global animation speed (0 freezes the clouds)");

        AddComponentFloatRowWithDrag<Clouds>(ctx.Parent, "Base Speed", clouds->BaseSpeed, w, e, n,
            undo, "Change Clouds Base Speed",
            [](Clouds& u, float v) { u.Preset = VolumetricCloudsPreset::Custom; u.BaseSpeed = v; },
            0.25f, "Horizontal cloud advection speed multiplier");
    };

    InspectorRegistry::Get().RegisterComponentInspector<Clouds>(std::move(fn));
}

} // namespace GameEngine
