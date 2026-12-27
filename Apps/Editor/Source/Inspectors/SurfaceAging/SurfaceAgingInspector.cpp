#include "Inspectors/SurfaceAging/SurfaceAgingInspector.h"

#include "Components/Rendering/SurfaceAging.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorColorSwatchRow.h"
#include "Inspectors/InspectorComponent/InspectorColorPickerEdit.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Mathematics/Interpolation.h"
#include "SurfaceAging/SurfaceAgingApi.h"
#include "SurfaceAging/SurfaceAgingPresets.h"
#include "UI/Controls/Button.h"

#include <limits>
#include <algorithm>
#include <string>

namespace GameEngine
{
namespace
{

using AgingComponent = Components::SurfaceAging;
using Components::SurfaceAgingBrushMask;
using Components::SurfaceAgingDebugView;
using Components::SurfaceAgingPreset;
using Components::SurfaceCurvatureMode;
using Components::SurfaceHeightMaskMode;
using Components::SurfaceMossSpecies;
using Components::SurfaceOrientationTarget;

constexpr EnumEntry<SurfaceAgingPreset> kPresets[] = {
    {SurfaceAgingPreset::Custom, "Custom"},
    {SurfaceAgingPreset::WeatheredPaintedMetal, "Weathered Painted Metal"},
    {SurfaceAgingPreset::AgedConcreteMoss, "Aged Concrete & Moss"},
    {SurfaceAgingPreset::AbandonedPlaster, "Abandoned Plaster Wall"},
    {SurfaceAgingPreset::MuddyTerrainDebris, "Muddy Terrain & Debris"},
    {SurfaceAgingPreset::SunBakedWood, "Sun-Baked Rustic Wood"},
    {SurfaceAgingPreset::SubtleEdgeWear, "Subtle Edge Wear"},
};

constexpr EnumEntry<SurfaceAgingDebugView> kDebugViews[] = {
    {SurfaceAgingDebugView::Final, "Final"},
    {SurfaceAgingDebugView::EdgeWear, "Edge Wear"},
    {SurfaceAgingDebugView::WearTear, "Wear & Tear"},
    {SurfaceAgingDebugView::Cavities, "Cavities"},
    {SurfaceAgingDebugView::Dirt, "Dirt"},
    {SurfaceAgingDebugView::DecayingPaint, "Decaying Paint"},
    {SurfaceAgingDebugView::PaintPeelEdges, "Paint Peel Edges"},
    {SurfaceAgingDebugView::Moss, "Moss"},
    {SurfaceAgingDebugView::Curvature, "Curvature"},
    {SurfaceAgingDebugView::OrientationTopSide, "Orientation (Top / Side)"},
    {SurfaceAgingDebugView::Height, "Height Mask"},
    {SurfaceAgingDebugView::LocalBrushMask, "Local Brush Mask"},
};

constexpr EnumEntry<SurfaceCurvatureMode> kCurvatureModes[] = {
    {SurfaceCurvatureMode::Convex, "Convex (Edges / Ridges)"},
    {SurfaceCurvatureMode::Concave, "Concave (Cavities / Valleys)"},
    {SurfaceCurvatureMode::Absolute, "Absolute"},
    {SurfaceCurvatureMode::SignedBand, "Signed Band"},
};

constexpr EnumEntry<SurfaceOrientationTarget> kOrientationTargets[] = {
    {SurfaceOrientationTarget::All, "All Surfaces"},
    {SurfaceOrientationTarget::Top, "Top Facing"},
    {SurfaceOrientationTarget::Side, "Side / Vertical"},
    {SurfaceOrientationTarget::Underside, "Underside / Overhang"},
    {SurfaceOrientationTarget::CustomSlope, "Custom Slope"},
};

constexpr EnumEntry<SurfaceHeightMaskMode> kHeightModes[] = {
    {SurfaceHeightMaskMode::Off, "Off"},
    {SurfaceHeightMaskMode::ObjectLocal, "Object Local (0-1)"},
    {SurfaceHeightMaskMode::WorldSpace, "World Elevation (m)"},
    {SurfaceHeightMaskMode::GroundProximity, "Ground Proximity (m)"},
};

constexpr EnumEntry<SurfaceMossSpecies> kMossSpecies[] = {
    {SurfaceMossSpecies::Cushion, "Cushion"},
    {SurfaceMossSpecies::Feather, "Feather"},
    {SurfaceMossSpecies::Gold, "Gold"},
    {SurfaceMossSpecies::Silver, "Silver"},
    {SurfaceMossSpecies::Star, "Star"},
    {SurfaceMossSpecies::Mixed, "Mixed Species"},
};

void AddColorRow(const InspectorContext& ctx, const std::string& label, const char* tooltip,
                 const ColorLinear& current,
                 ColorLinear (*getter)(const AgingComponent&),
                 void (*writer)(AgingComponent&, std::uint32_t, float))
{
    const auto initialState = InspectorUI::HdrColorToPickerState(current, 1.0f);
    const auto row = InspectorUI::AddColorSwatchRow(
        ctx.Parent, label, tooltip, initialState.Argb,
        InspectorUI::FormatColorRgb(current.r, current.g, current.b));
    if (!row.Swatch || !ctx.OpenColorPickerWindow)
        return;

    auto swatchRef = UIElement::MakeWeakRef(row.Swatch);
    auto valueRef = UIElement::MakeWeakRef(row.Value);
    auto openPicker = [ctx, label, getter, writer, swatchRef, valueRef](UIEvent& ev)
    {
        if (ev.Button != 0)
            return;
        ev.Stop();
        const auto* comp = ctx.World ? ctx.World->GetComponent<AgingComponent>(ctx.Entity) : nullptr;
        if (!comp || !ctx.OpenColorPickerWindow)
            return;
        const auto state = InspectorUI::HdrColorToPickerState(getter(*comp), 1.0f);
        auto refresh = [ctx, getter, swatchRef, valueRef]()
        {
            const auto* c = ctx.World ? ctx.World->GetComponent<AgingComponent>(ctx.Entity) : nullptr;
            if (!c)
                return;
            const ColorLinear cur = getter(*c);
            if (auto* sw = swatchRef.Get())
                InspectorUI::StyleColorSwatch(sw, InspectorUI::HdrColorToPickerState(cur, 1.0f).Argb);
            if (auto* vl = dynamic_cast<Label*>(valueRef.Get()))
                vl->SetText(InspectorUI::FormatColorRgb(cur.r, cur.g, cur.b));
        };
        auto binding = InspectorUI::InspectorColorPickerEdit::ForComponent<AgingComponent>(
            ctx, "Change " + label, writer, std::move(refresh));
        ctx.OpenColorPickerWindow(state.Argb, state.Intensity,
                                  InspectorUI::InspectorColorPickerEdit::Bind(std::move(binding)));
    };
    row.Swatch->RegisterEventHandler(kEventMouseDown, openPicker);
    if (row.Value)
        row.Value->RegisterEventHandler(kEventMouseDown, openPicker);
}

ColorLinear UnpackLinearRgb(std::uint32_t argb, float intensity)
{
    const ColorLinear c = InspectorUI::PickerStateToHdrColor(argb, intensity, 1.0f);
    return ColorLinear(c.r, c.g, c.b, 1.0f);
}

} // namespace

void RegisterSurfaceAgingInspector()
{
    {
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Surface Aging";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "inspector-section-icon-surface-aging";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<AgingComponent>(), std::move(traits));
    }
    {
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Surface Aging Override";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "inspector-section-icon-surface-aging-override";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::SurfaceAgingOverride>(), std::move(traits));
    }

    using namespace InspectorDrag;

    InspectorRegistry::Get().RegisterComponentInspector<AgingComponent>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;

            const auto* aging = ctx.World->GetComponent<AgingComponent>(ctx.Entity);
            if (!aging)
            {
                InspectorUI::AddLine(ctx.Parent, "(SurfaceAging missing)");
                return;
            }

            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
            Editor::UndoRedoService* undo = ctx.Undo;

            // --- Overview & Presets ---
            AddToggleRow(ctx.Parent, "Enabled", aging->Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Surface Aging",
                        [v](AgingComponent& u) { u.Enabled = v; });
                },
                "Enable or disable non-destructive procedural surface aging without modifying source assets.");

            auto* presetField = InspectorUI::AddEnumRow(ctx.Parent, "Preset", kPresets, aging->Preset,
                "Applies a curated multi-layer aging configuration (undoable).");
            presetField->SetOnValueChanged([w, e, n, undo](SurfaceAgingPreset p)
            {
                CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Apply Surface Aging Preset",
                    [p](AgingComponent& u)
                    {
                        if (p == SurfaceAgingPreset::Custom)
                            u.Preset = p;
                        else
                            ::GameEngine::SurfaceAging::ApplySurfaceAgingPreset(u, p);
                    });
            });

            auto* debugField = InspectorUI::AddEnumRow(ctx.Parent, "Debug View", kDebugViews, aging->DebugView,
                "Inspect individual procedural masks, curvature, top/side orientation, height, or local paint mask.");
            debugField->SetOnValueChanged([w, e, n, undo](SurfaceAgingDebugView v)
            {
                CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Change Surface Aging Debug View",
                    [v](AgingComponent& u) { u.DebugView = v; });
            });

            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Global Intensity", aging->GlobalIntensity,
                w, e, n, undo, "Change Surface Aging Intensity",
                [](AgingComponent& u, float v) { u.GlobalIntensity = std::clamp(v, 0.0f, 2.0f); },
                1.0f, "Master strength multiplier across all aging layers.", {}, 0.0f, 2.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "PBR Relief Strength", aging->PbrReliefStrength,
                w, e, n, undo, "Change Surface Aging Relief",
                [](AgingComponent& u, float v) { u.PbrReliefStrength = std::clamp(v, 0.0f, 2.0f); },
                1.0f, "Normal perturbation and parallax height relief intensity.", {}, 0.0f, 2.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Detail Scale", aging->DetailScale,
                w, e, n, undo, "Change Surface Aging Scale",
                [](AgingComponent& u, float v) { u.DetailScale = std::clamp(v, 0.1f, 16.0f); },
                1.0f, "World-space frequency scale for procedural noise and flaking.", {}, 0.1f, 16.0f);
            AddComponentIntRowWithDrag<AgingComponent>(ctx.Parent, "Seed", static_cast<int>(aging->Seed),
                w, e, n, undo, "Change Surface Aging Seed",
                [](AgingComponent& u, int v) { u.Seed = static_cast<uint32>(std::max(0, v)); },
                1337, "Deterministic random seed for noise, 3D peels, moss tufts, and micro-scatter.")->SetRange(0, std::numeric_limits<int>::max());

            const auto stats = ::GameEngine::SurfaceAging::GetEntityAgingStats(*w, e);
            const auto* brushMask = w->GetComponent<SurfaceAgingBrushMask>(e);
            const uint32 strokes = brushMask ? brushMask->StrokeCount : 0u;
            InspectorUI::AddLine(ctx.Parent,
                "Generated 3D: " + std::to_string(stats.PeelFlakeCount) + " peels, " +
                std::to_string(stats.MossTuftCount) + " moss tufts, " +
                std::to_string(stats.MicroScatterCount) + " micro-details (" +
                std::to_string(strokes) + " brush strokes)");

            if (strokes > 0u)
            {
                InspectorUI::AddActionRowButtons(ctx.Parent, "inspector-action-row",
                    {InspectorUI::ActionButtonSpec{
                        "Clear Local Brush Mask",
                        "Removes all non-destructive local brush strokes on this entity.",
                        [w, e, n, undo]()
                        {
                            CommitComponentWithUndo<SurfaceAgingBrushMask>(w, e, n, undo, "Clear Surface Aging Brush Mask",
                                [](SurfaceAgingBrushMask& m)
                                {
                                    m.StrokeCount = 0u;
                                    ++m.Revision;
                                });
                        }}});
            }

            // --- Unified Curvature Mask ---
            InspectorUI::AddTextBlock(ctx.Parent, "Curvature Mask (Meshes & Terrain)", "inspector-section-subheader");
            auto* curvMode = InspectorUI::AddEnumRow(ctx.Parent, "Mode", kCurvatureModes, aging->Curvature.Mode,
                "Selects convex edges/ridges, concave crevices/valleys, absolute curvature, or a signed band.");
            curvMode->SetOnValueChanged([w, e, n, undo](SurfaceCurvatureMode v)
            {
                CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Change Curvature Mode",
                    [v](AgingComponent& u) { u.Curvature.Mode = v; });
            });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Sampling Radius (m)", aging->Curvature.RadiusMeters,
                w, e, n, undo, "Change Curvature Radius",
                [](AgingComponent& u, float v) { u.Curvature.RadiusMeters = std::clamp(v, 0.01f, 16.0f); },
                0.25f, "Multi-scale neighborhood sampling radius in meters.", {}, 0.01f, 16.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Threshold", aging->Curvature.Threshold,
                w, e, n, undo, "Change Curvature Threshold",
                [](AgingComponent& u, float v) { u.Curvature.Threshold = Math::Clamp01(v); },
                0.15f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Falloff", aging->Curvature.Falloff,
                w, e, n, undo, "Change Curvature Falloff",
                [](AgingComponent& u, float v) { u.Curvature.Falloff = std::clamp(v, 0.01f, 1.0f); },
                0.25f, nullptr, {}, 0.01f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Signed Band Min", aging->Curvature.BandMin,
                w, e, n, undo, "Change Curvature Band Min",
                [](AgingComponent& u, float v) { u.Curvature.BandMin = std::clamp(v, -1.0f, 1.0f); },
                -0.35f, nullptr, {}, -1.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Signed Band Max", aging->Curvature.BandMax,
                w, e, n, undo, "Change Curvature Band Max",
                [](AgingComponent& u, float v) { u.Curvature.BandMax = std::clamp(v, -1.0f, 1.0f); },
                0.35f, nullptr, {}, -1.0f, 1.0f);

            // --- Unified Orientation Mask (Top vs Side vs Underside) ---
            InspectorUI::AddTextBlock(ctx.Parent, "Orientation Mask (Top / Side / Underside)", "inspector-section-subheader");
            auto* orientTarget = InspectorUI::AddEnumRow(ctx.Parent, "Target", kOrientationTargets, aging->Orientation.Target,
                "Restricts orientation-aware layers to Top, Side, Underside, or a custom slope band.");
            orientTarget->SetOnValueChanged([w, e, n, undo](SurfaceOrientationTarget v)
            {
                CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Change Orientation Target",
                    [v](AgingComponent& u) { u.Orientation.Target = v; });
            });
            AddToggleRow(ctx.Parent, "World-Space Up", aging->Orientation.UseWorldSpaceUp,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle World-Space Up",
                        [v](AgingComponent& u) { u.Orientation.UseWorldSpaceUp = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Top Angle (deg)", aging->Orientation.TopAngleDeg,
                w, e, n, undo, "Change Top Angle",
                [](AgingComponent& u, float v) { u.Orientation.TopAngleDeg = std::clamp(v, 5.0f, 85.0f); },
                42.0f, nullptr, {}, 5.0f, 85.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Side Angle (deg)", aging->Orientation.SideAngleDeg,
                w, e, n, undo, "Change Side Angle",
                [](AgingComponent& u, float v) { u.Orientation.SideAngleDeg = std::clamp(v, 5.0f, 85.0f); },
                35.0f, nullptr, {}, 5.0f, 85.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Contrast", aging->Orientation.Contrast,
                w, e, n, undo, "Change Orientation Contrast",
                [](AgingComponent& u, float v) { u.Orientation.Contrast = std::clamp(v, 0.01f, 1.0f); },
                0.35f, nullptr, {}, 0.01f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Noise Breakup", aging->Orientation.NoiseBreakup,
                w, e, n, undo, "Change Orientation Noise",
                [](AgingComponent& u, float v) { u.Orientation.NoiseBreakup = Math::Clamp01(v); },
                0.25f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Top Strength", aging->Orientation.TopStrength,
                w, e, n, undo, "Change Top Strength",
                [](AgingComponent& u, float v) { u.Orientation.TopStrength = Math::Clamp01(v); },
                1.0f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Side Strength", aging->Orientation.SideStrength,
                w, e, n, undo, "Change Side Strength",
                [](AgingComponent& u, float v) { u.Orientation.SideStrength = Math::Clamp01(v); },
                1.0f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Underside Strength", aging->Orientation.UndersideStrength,
                w, e, n, undo, "Change Underside Strength",
                [](AgingComponent& u, float v) { u.Orientation.UndersideStrength = Math::Clamp01(v); },
                0.35f, nullptr, {}, 0.0f, 1.0f);

            // --- Unified Height Mask ---
            InspectorUI::AddTextBlock(ctx.Parent, "Height Mask", "inspector-section-subheader");
            auto* heightMode = InspectorUI::AddEnumRow(ctx.Parent, "Mode", kHeightModes, aging->Height.Mode,
                "Object Local (0..1), World Elevation (m), or Ground Proximity distance above contact plane.");
            heightMode->SetOnValueChanged([w, e, n, undo](SurfaceHeightMaskMode v)
            {
                CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Change Height Mask Mode",
                    [v](AgingComponent& u) { u.Height.Mode = v; });
            });
            AddToggleRow(ctx.Parent, "Invert Height Mask", aging->Height.Invert,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Invert Height Mask",
                        [v](AgingComponent& u) { u.Height.Invert = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Min Height", aging->Height.MinHeight,
                w, e, n, undo, "Change Min Height",
                [](AgingComponent& u, float v) { u.Height.MinHeight = v; }, 0.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Max Height", aging->Height.MaxHeight,
                w, e, n, undo, "Change Max Height",
                [](AgingComponent& u, float v) { u.Height.MaxHeight = v; }, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Falloff", aging->Height.Falloff,
                w, e, n, undo, "Change Height Falloff",
                [](AgingComponent& u, float v) { u.Height.Falloff = std::max(0.001f, v); }, 0.15f, nullptr, {}, 0.001f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Noise Breakup", aging->Height.NoiseBreakup,
                w, e, n, undo, "Change Height Noise",
                [](AgingComponent& u, float v) { u.Height.NoiseBreakup = Math::Clamp01(v); },
                0.2f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Ground Height (m)", aging->Height.GroundHeight,
                w, e, n, undo, "Change Ground Height",
                [](AgingComponent& u, float v) { u.Height.GroundHeight = v; }, 0.0f);

            // --- Layer 1: Edge Wear ---
            InspectorUI::AddTextBlock(ctx.Parent, "1. Edge Wear", "inspector-section-subheader");
            AddToggleRow(ctx.Parent, "Enable Edge Wear", aging->EdgeWear.Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Edge Wear",
                        [v](AgingComponent& u) { u.EdgeWear.Enabled = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Intensity", aging->EdgeWear.Intensity,
                w, e, n, undo, "Change Edge Wear Intensity",
                [](AgingComponent& u, float v) { u.EdgeWear.Intensity = Math::Clamp01(v); }, 0.65f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Curvature Threshold", aging->EdgeWear.CurvatureThreshold,
                w, e, n, undo, "Change Edge Wear Threshold",
                [](AgingComponent& u, float v) { u.EdgeWear.CurvatureThreshold = Math::Clamp01(v); }, 0.18f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Chipping Scale", aging->EdgeWear.ChippingScale,
                w, e, n, undo, "Change Edge Chipping Scale",
                [](AgingComponent& u, float v) { u.EdgeWear.ChippingScale = std::clamp(v, 0.25f, 64.0f); }, 6.0f, nullptr, {}, 0.25f, 64.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Breakup Noise", aging->EdgeWear.BreakupNoise,
                w, e, n, undo, "Change Edge Breakup Noise",
                [](AgingComponent& u, float v) { u.EdgeWear.BreakupNoise = Math::Clamp01(v); }, 0.45f, nullptr, {}, 0.0f, 1.0f);
            AddColorRow(ctx, "Exposed Color", "Exposed edge substrate albedo.", aging->EdgeWear.ExposedColor,
                [](const AgingComponent& u) { return u.EdgeWear.ExposedColor; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.EdgeWear.ExposedColor = UnpackLinearRgb(argb, i); });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Roughness", aging->EdgeWear.Roughness,
                w, e, n, undo, "Change Edge Wear Roughness",
                [](AgingComponent& u, float v) { u.EdgeWear.Roughness = std::clamp(v, 0.04f, 1.0f); }, 0.28f, nullptr, {}, 0.04f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Metallic", aging->EdgeWear.Metallic,
                w, e, n, undo, "Change Edge Wear Metallic",
                [](AgingComponent& u, float v) { u.EdgeWear.Metallic = Math::Clamp01(v); }, 0.78f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Normal Strength", aging->EdgeWear.NormalStrength,
                w, e, n, undo, "Change Edge Normal Strength",
                [](AgingComponent& u, float v) { u.EdgeWear.NormalStrength = std::clamp(v, 0.0f, 2.0f); }, 0.55f, nullptr, {}, 0.0f, 2.0f);

            // --- Layer 2: General Wear & Tear ---
            InspectorUI::AddTextBlock(ctx.Parent, "2. Wear & Tear", "inspector-section-subheader");
            AddToggleRow(ctx.Parent, "Enable Wear & Tear", aging->WearTear.Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Wear & Tear",
                        [v](AgingComponent& u) { u.WearTear.Enabled = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Intensity", aging->WearTear.Intensity,
                w, e, n, undo, "Change Wear & Tear Intensity",
                [](AgingComponent& u, float v) { u.WearTear.Intensity = Math::Clamp01(v); }, 0.45f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Scratch Density", aging->WearTear.ScratchDensity,
                w, e, n, undo, "Change Scratch Density",
                [](AgingComponent& u, float v) { u.WearTear.ScratchDensity = Math::Clamp01(v); }, 0.55f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Scratch Length", aging->WearTear.ScratchLength,
                w, e, n, undo, "Change Scratch Length",
                [](AgingComponent& u, float v) { u.WearTear.ScratchLength = std::clamp(v, 0.05f, 2.0f); }, 0.35f, nullptr, {}, 0.05f, 2.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Scuff Intensity", aging->WearTear.ScuffIntensity,
                w, e, n, undo, "Change Scuff Intensity",
                [](AgingComponent& u, float v) { u.WearTear.ScuffIntensity = Math::Clamp01(v); }, 0.45f, nullptr, {}, 0.0f, 1.0f);
            AddColorRow(ctx, "Abrasion Color", "Scratch and scuff tint.", aging->WearTear.Color,
                [](const AgingComponent& u) { return u.WearTear.Color; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.WearTear.Color = UnpackLinearRgb(argb, i); });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Roughness Shift", aging->WearTear.RoughnessShift,
                w, e, n, undo, "Change Scratch Roughness Shift",
                [](AgingComponent& u, float v) { u.WearTear.RoughnessShift = std::clamp(v, -0.5f, 0.5f); }, 0.22f, nullptr, {}, -0.5f, 0.5f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Normal Strength", aging->WearTear.NormalStrength,
                w, e, n, undo, "Change Scratch Normal Strength",
                [](AgingComponent& u, float v) { u.WearTear.NormalStrength = std::clamp(v, 0.0f, 2.0f); }, 0.50f, nullptr, {}, 0.0f, 2.0f);

            // --- Layer 3: Cavities ---
            InspectorUI::AddTextBlock(ctx.Parent, "3. Cavities", "inspector-section-subheader");
            AddToggleRow(ctx.Parent, "Enable Cavities", aging->Cavities.Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Cavities",
                        [v](AgingComponent& u) { u.Cavities.Enabled = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Intensity", aging->Cavities.Intensity,
                w, e, n, undo, "Change Cavity Intensity",
                [](AgingComponent& u, float v) { u.Cavities.Intensity = Math::Clamp01(v); }, 0.60f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Depth Threshold", aging->Cavities.DepthThreshold,
                w, e, n, undo, "Change Cavity Threshold",
                [](AgingComponent& u, float v) { u.Cavities.DepthThreshold = Math::Clamp01(v); }, 0.12f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Pitting Strength", aging->Cavities.PittingStrength,
                w, e, n, undo, "Change Cavity Pitting",
                [](AgingComponent& u, float v) { u.Cavities.PittingStrength = Math::Clamp01(v); }, 0.35f, nullptr, {}, 0.0f, 1.0f);
            AddColorRow(ctx, "Crevice Grime Color", "Recessed cavity grime color.", aging->Cavities.Color,
                [](const AgingComponent& u) { return u.Cavities.Color; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.Cavities.Color = UnpackLinearRgb(argb, i); });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "AO Darkening", aging->Cavities.AoDarken,
                w, e, n, undo, "Change Cavity AO",
                [](AgingComponent& u, float v) { u.Cavities.AoDarken = Math::Clamp01(v); }, 0.72f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Roughness", aging->Cavities.Roughness,
                w, e, n, undo, "Change Cavity Roughness",
                [](AgingComponent& u, float v) { u.Cavities.Roughness = std::clamp(v, 0.04f, 1.0f); }, 0.90f, nullptr, {}, 0.04f, 1.0f);

            // --- Layer 4: Dirt ---
            InspectorUI::AddTextBlock(ctx.Parent, "4. Dirt (Top Dust & Side Streaks)", "inspector-section-subheader");
            AddToggleRow(ctx.Parent, "Enable Dirt", aging->Dirt.Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Dirt",
                        [v](AgingComponent& u) { u.Dirt.Enabled = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Intensity", aging->Dirt.Intensity,
                w, e, n, undo, "Change Dirt Intensity",
                [](AgingComponent& u, float v) { u.Dirt.Intensity = Math::Clamp01(v); }, 0.55f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Ground Splash", aging->Dirt.GroundSplashStrength,
                w, e, n, undo, "Change Ground Splash",
                [](AgingComponent& u, float v) { u.Dirt.GroundSplashStrength = Math::Clamp01(v); }, 0.65f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Ground Fade Height (m)", aging->Dirt.GroundFadeHeight,
                w, e, n, undo, "Change Ground Fade Height",
                [](AgingComponent& u, float v) { u.Dirt.GroundFadeHeight = std::clamp(v, 0.05f, 20.0f); }, 0.85f, nullptr, {}, 0.05f, 20.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Top Dust Strength", aging->Dirt.TopDustStrength,
                w, e, n, undo, "Change Top Dust Strength",
                [](AgingComponent& u, float v) { u.Dirt.TopDustStrength = Math::Clamp01(v); }, 0.60f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Side Streak Strength", aging->Dirt.SideStreakStrength,
                w, e, n, undo, "Change Side Streak Strength",
                [](AgingComponent& u, float v) { u.Dirt.SideStreakStrength = Math::Clamp01(v); }, 0.50f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Streak Length", aging->Dirt.StreakLength,
                w, e, n, undo, "Change Streak Length",
                [](AgingComponent& u, float v) { u.Dirt.StreakLength = std::clamp(v, 0.2f, 8.0f); }, 1.6f, nullptr, {}, 0.2f, 8.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Crevice Fill", aging->Dirt.CreviceFill,
                w, e, n, undo, "Change Dirt Crevice Fill",
                [](AgingComponent& u, float v) { u.Dirt.CreviceFill = Math::Clamp01(v); }, 0.55f, nullptr, {}, 0.0f, 1.0f);
            AddColorRow(ctx, "Top Dust Color", "Color of settled dust on upward-facing surfaces.", aging->Dirt.TopDustColor,
                [](const AgingComponent& u) { return u.Dirt.TopDustColor; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.Dirt.TopDustColor = UnpackLinearRgb(argb, i); });
            AddColorRow(ctx, "Side Mud Color", "Color of vertical drips and ground splash.", aging->Dirt.SideMudColor,
                [](const AgingComponent& u) { return u.Dirt.SideMudColor; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.Dirt.SideMudColor = UnpackLinearRgb(argb, i); });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Roughness", aging->Dirt.Roughness,
                w, e, n, undo, "Change Dirt Roughness",
                [](AgingComponent& u, float v) { u.Dirt.Roughness = std::clamp(v, 0.04f, 1.0f); }, 0.88f, nullptr, {}, 0.04f, 1.0f);

            // --- Layer 5: Decaying Paint & 3D Curled Peels ---
            InspectorUI::AddTextBlock(ctx.Parent, "5. Decaying Paint & 3D Peels", "inspector-section-subheader");
            AddToggleRow(ctx.Parent, "Enable Decaying Paint", aging->DecayingPaint.Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Decaying Paint",
                        [v](AgingComponent& u) { u.DecayingPaint.Enabled = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Paint Coverage", aging->DecayingPaint.Coverage,
                w, e, n, undo, "Change Paint Coverage",
                [](AgingComponent& u, float v) { u.DecayingPaint.Coverage = Math::Clamp01(v); }, 0.85f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Decay Amount", aging->DecayingPaint.DecayAmount,
                w, e, n, undo, "Change Paint Decay",
                [](AgingComponent& u, float v) { u.DecayingPaint.DecayAmount = Math::Clamp01(v); }, 0.48f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Blister Strength", aging->DecayingPaint.BlisterStrength,
                w, e, n, undo, "Change Blister Strength",
                [](AgingComponent& u, float v) { u.DecayingPaint.BlisterStrength = Math::Clamp01(v); }, 0.45f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Crack Scale", aging->DecayingPaint.CrackScale,
                w, e, n, undo, "Change Crack Scale",
                [](AgingComponent& u, float v) { u.DecayingPaint.CrackScale = std::clamp(v, 0.25f, 32.0f); }, 4.5f, nullptr, {}, 0.25f, 32.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Flake Scale", aging->DecayingPaint.FlakeScale,
                w, e, n, undo, "Change Flake Scale",
                [](AgingComponent& u, float v) { u.DecayingPaint.FlakeScale = std::clamp(v, 0.25f, 32.0f); }, 6.0f, nullptr, {}, 0.25f, 32.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Edge Curl Relief", aging->DecayingPaint.EdgeCurlRelief,
                w, e, n, undo, "Change Edge Curl Relief",
                [](AgingComponent& u, float v) { u.DecayingPaint.EdgeCurlRelief = std::clamp(v, 0.0f, 2.0f); }, 0.75f, nullptr, {}, 0.0f, 2.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Parallax Depth", aging->DecayingPaint.ParallaxDepth,
                w, e, n, undo, "Change Paint Parallax",
                [](AgingComponent& u, float v) { u.DecayingPaint.ParallaxDepth = std::clamp(v, 0.0f, 0.1f); }, 0.025f, nullptr, {}, 0.0f, 0.1f);
            AddColorRow(ctx, "Paint Color", "Outer decaying paint coat color.", aging->DecayingPaint.PaintColor,
                [](const AgingComponent& u) { return u.DecayingPaint.PaintColor; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.DecayingPaint.PaintColor = UnpackLinearRgb(argb, i); });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Paint Roughness", aging->DecayingPaint.PaintRoughness,
                w, e, n, undo, "Change Paint Roughness",
                [](AgingComponent& u, float v) { u.DecayingPaint.PaintRoughness = std::clamp(v, 0.04f, 1.0f); }, 0.46f, nullptr, {}, 0.04f, 1.0f);
            AddColorRow(ctx, "Substrate Color", "Exposed material color under flaked paint.", aging->DecayingPaint.SubstrateColor,
                [](const AgingComponent& u) { return u.DecayingPaint.SubstrateColor; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.DecayingPaint.SubstrateColor = UnpackLinearRgb(argb, i); });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Substrate Roughness", aging->DecayingPaint.SubstrateRoughness,
                w, e, n, undo, "Change Substrate Roughness",
                [](AgingComponent& u, float v) { u.DecayingPaint.SubstrateRoughness = std::clamp(v, 0.04f, 1.0f); }, 0.78f, nullptr, {}, 0.04f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Substrate Metallic", aging->DecayingPaint.SubstrateMetallic,
                w, e, n, undo, "Change Substrate Metallic",
                [](AgingComponent& u, float v) { u.DecayingPaint.SubstrateMetallic = Math::Clamp01(v); }, 0.35f, nullptr, {}, 0.0f, 1.0f);
            AddColorRow(ctx, "Primer / Underside Color", "Backface color shown inside curled 3D paint flakes.", aging->DecayingPaint.PrimerColor,
                [](const AgingComponent& u) { return u.DecayingPaint.PrimerColor; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.DecayingPaint.PrimerColor = UnpackLinearRgb(argb, i); });

            AddToggleRow(ctx.Parent, "Generate 3D Peel Flakes", aging->DecayingPaint.Generate3DPeels,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle 3D Paint Peels",
                        [v](AgingComponent& u) { u.DecayingPaint.Generate3DPeels = v; });
                },
                "Generate thin double-sided curled 3D paint chips along peeling edges that cast & receive shadows.");
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "3D Peel Density", aging->DecayingPaint.PeelDensity,
                w, e, n, undo, "Change 3D Peel Density",
                [](AgingComponent& u, float v) { u.DecayingPaint.PeelDensity = Math::Clamp01(v); }, 0.65f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "3D Peel Scale (m)", aging->DecayingPaint.PeelScale,
                w, e, n, undo, "Change 3D Peel Scale",
                [](AgingComponent& u, float v) { u.DecayingPaint.PeelScale = std::clamp(v, 0.005f, 0.5f); }, 0.055f, nullptr, {}, 0.005f, 0.5f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "3D Curl Angle (deg)", aging->DecayingPaint.PeelCurlAngleDeg,
                w, e, n, undo, "Change 3D Peel Curl",
                [](AgingComponent& u, float v) { u.DecayingPaint.PeelCurlAngleDeg = std::clamp(v, 10.0f, 165.0f); }, 68.0f, nullptr, {}, 10.0f, 165.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "3D Lift Height (m)", aging->DecayingPaint.PeelLiftMeters,
                w, e, n, undo, "Change 3D Peel Lift",
                [](AgingComponent& u, float v) { u.DecayingPaint.PeelLiftMeters = std::clamp(v, 0.001f, 0.15f); }, 0.014f, nullptr, {}, 0.001f, 0.15f);
            AddComponentIntRowWithDrag<AgingComponent>(ctx.Parent, "Max 3D Flakes", static_cast<int>(aging->DecayingPaint.PeelMaxFlakes),
                w, e, n, undo, "Change Max 3D Flakes",
                [](AgingComponent& u, int v) { u.DecayingPaint.PeelMaxFlakes = static_cast<uint32>(std::clamp(v, 0, 2000)); }, 240)->SetRange(0, 2000);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Fade Start (m)", aging->DecayingPaint.PeelFadeStartMeters,
                w, e, n, undo, "Change Peel Fade Start",
                [](AgingComponent& u, float v) { u.DecayingPaint.PeelFadeStartMeters = std::clamp(v, 1.0f, 200.0f); }, 18.0f, nullptr, {}, 1.0f, 200.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Fade End (m)", aging->DecayingPaint.PeelFadeEndMeters,
                w, e, n, undo, "Change Peel Fade End",
                [](AgingComponent& u, float v) { u.DecayingPaint.PeelFadeEndMeters = std::clamp(v, 2.0f, 400.0f); }, 35.0f, nullptr, {}, 2.0f, 400.0f);

            // --- Layer 6: Procedural Moss ---
            InspectorUI::AddTextBlock(ctx.Parent, "6. Procedural Moss", "inspector-section-subheader");
            AddToggleRow(ctx.Parent, "Enable Moss", aging->Moss.Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Procedural Moss",
                        [v](AgingComponent& u) { u.Moss.Enabled = v; });
                });
            auto* mossSpecies = InspectorUI::AddEnumRow(ctx.Parent, "Species", kMossSpecies, aging->Moss.Species,
                "Bundled Lucia moss species for surface blending and 3D tuft placement.");
            mossSpecies->SetOnValueChanged([w, e, n, undo](SurfaceMossSpecies v)
            {
                CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Change Moss Species",
                    [v](AgingComponent& u) { u.Moss.Species = v; });
            });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Intensity", aging->Moss.Intensity,
                w, e, n, undo, "Change Moss Intensity",
                [](AgingComponent& u, float v) { u.Moss.Intensity = Math::Clamp01(v); }, 0.55f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Top Bias", aging->Moss.TopBias,
                w, e, n, undo, "Change Moss Top Bias",
                [](AgingComponent& u, float v) { u.Moss.TopBias = Math::Clamp01(v); }, 0.78f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Cavity Bias", aging->Moss.CavityBias,
                w, e, n, undo, "Change Moss Cavity Bias",
                [](AgingComponent& u, float v) { u.Moss.CavityBias = Math::Clamp01(v); }, 0.55f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Curvature Bias", aging->Moss.CurvatureBias,
                w, e, n, undo, "Change Moss Curvature Bias",
                [](AgingComponent& u, float v) { u.Moss.CurvatureBias = Math::Clamp01(v); }, 0.35f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Moisture / Height Bias", aging->Moss.HeightMoistureBias,
                w, e, n, undo, "Change Moss Moisture Bias",
                [](AgingComponent& u, float v) { u.Moss.HeightMoistureBias = Math::Clamp01(v); }, 0.45f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Shade / North Bias", aging->Moss.ShadeBias,
                w, e, n, undo, "Change Moss Shade Bias",
                [](AgingComponent& u, float v) { u.Moss.ShadeBias = Math::Clamp01(v); }, 0.35f, nullptr, {}, 0.0f, 1.0f);
            AddColorRow(ctx, "Moss Tint", "Surface and tuft moss color tint.", aging->Moss.ColorTint,
                [](const AgingComponent& u) { return u.Moss.ColorTint; },
                [](AgingComponent& u, std::uint32_t argb, float i) { u.Moss.ColorTint = UnpackLinearRgb(argb, i); });
            AddToggleRow(ctx.Parent, "Spawn 3D Moss Tufts", aging->Moss.Spawn3DTufts,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle 3D Moss Tufts",
                        [v](AgingComponent& u) { u.Moss.Spawn3DTufts = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Tuft Density", aging->Moss.TuftDensity,
                w, e, n, undo, "Change Moss Tuft Density",
                [](AgingComponent& u, float v) { u.Moss.TuftDensity = Math::Clamp01(v); }, 0.50f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Tuft Scale (m)", aging->Moss.TuftScale,
                w, e, n, undo, "Change Moss Tuft Scale",
                [](AgingComponent& u, float v) { u.Moss.TuftScale = std::clamp(v, 0.01f, 1.0f); }, 0.12f, nullptr, {}, 0.01f, 1.0f);
            AddComponentIntRowWithDrag<AgingComponent>(ctx.Parent, "Max Tufts", static_cast<int>(aging->Moss.MaxTufts),
                w, e, n, undo, "Change Max Moss Tufts",
                [](AgingComponent& u, int v) { u.Moss.MaxTufts = static_cast<uint32>(std::clamp(v, 0, 1000)); }, 160)->SetRange(0, 1000);

            // --- Layer 7: Automated Micro-Scatter ---
            InspectorUI::AddTextBlock(ctx.Parent, "7. Automated Micro-Scatter", "inspector-section-subheader");
            AddToggleRow(ctx.Parent, "Enable Micro-Scatter", aging->MicroScatter.Enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Toggle Micro-Scatter",
                        [v](AgingComponent& u) { u.MicroScatter.Enabled = v; });
                });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Density", aging->MicroScatter.Density,
                w, e, n, undo, "Change Micro-Scatter Density",
                [](AgingComponent& u, float v) { u.MicroScatter.Density = Math::Clamp01(v); }, 0.50f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Scale Min (m)", aging->MicroScatter.ScaleMin,
                w, e, n, undo, "Change Micro-Scatter Scale Min",
                [](AgingComponent& u, float v) { u.MicroScatter.ScaleMin = std::clamp(v, 0.002f, 0.25f); }, 0.008f, nullptr, {}, 0.002f, 0.25f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Scale Max (m)", aging->MicroScatter.ScaleMax,
                w, e, n, undo, "Change Micro-Scatter Scale Max",
                [](AgingComponent& u, float v) { u.MicroScatter.ScaleMax = std::clamp(v, 0.003f, 0.5f); }, 0.028f, nullptr, {}, 0.003f, 0.5f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Dirt Clump Weight", aging->MicroScatter.DirtClumpWeight,
                w, e, n, undo, "Change Dirt Clump Weight",
                [](AgingComponent& u, float v) { u.MicroScatter.DirtClumpWeight = Math::Clamp01(v); }, 0.70f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Debris Chip Weight", aging->MicroScatter.DebrisChipWeight,
                w, e, n, undo, "Change Debris Chip Weight",
                [](AgingComponent& u, float v) { u.MicroScatter.DebrisChipWeight = Math::Clamp01(v); }, 0.65f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Fallen Flake Weight", aging->MicroScatter.FallenFlakeWeight,
                w, e, n, undo, "Change Fallen Flake Weight",
                [](AgingComponent& u, float v) { u.MicroScatter.FallenFlakeWeight = Math::Clamp01(v); }, 0.80f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Pebble Weight", aging->MicroScatter.PebbleWeight,
                w, e, n, undo, "Change Pebble Weight",
                [](AgingComponent& u, float v) { u.MicroScatter.PebbleWeight = Math::Clamp01(v); }, 0.55f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Surface Speck Weight", aging->MicroScatter.SpeckWeight,
                w, e, n, undo, "Change Surface Speck Weight",
                [](AgingComponent& u, float v) { u.MicroScatter.SpeckWeight = Math::Clamp01(v); }, 0.60f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Cavity Filter", aging->MicroScatter.CavityWeight,
                w, e, n, undo, "Change Scatter Cavity Filter",
                [](AgingComponent& u, float v) { u.MicroScatter.CavityWeight = Math::Clamp01(v); }, 0.75f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Top Ledge Filter", aging->MicroScatter.TopLedgeWeight,
                w, e, n, undo, "Change Scatter Top Ledge Filter",
                [](AgingComponent& u, float v) { u.MicroScatter.TopLedgeWeight = Math::Clamp01(v); }, 0.80f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Ground Base Filter", aging->MicroScatter.GroundBaseWeight,
                w, e, n, undo, "Change Scatter Ground Filter",
                [](AgingComponent& u, float v) { u.MicroScatter.GroundBaseWeight = Math::Clamp01(v); }, 0.70f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Below Peels Filter", aging->MicroScatter.BelowPeelWeight,
                w, e, n, undo, "Change Scatter Below Peels Filter",
                [](AgingComponent& u, float v) { u.MicroScatter.BelowPeelWeight = Math::Clamp01(v); }, 0.85f, nullptr, {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Curvature Filter", aging->MicroScatter.CurvatureWeight,
                w, e, n, undo, "Change Scatter Curvature Filter",
                [](AgingComponent& u, float v) { u.MicroScatter.CurvatureWeight = Math::Clamp01(v); }, 0.45f, nullptr, {}, 0.0f, 1.0f);
            auto* scatterCurvMode = InspectorUI::AddEnumRow(ctx.Parent, "Scatter Curvature Mode", kCurvatureModes,
                aging->MicroScatter.CurvatureMode);
            scatterCurvMode->SetOnValueChanged([w, e, n, undo](SurfaceCurvatureMode v)
            {
                CommitComponentWithUndo<AgingComponent>(w, e, n, undo, "Change Scatter Curvature Mode",
                    [v](AgingComponent& u) { u.MicroScatter.CurvatureMode = v; });
            });
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Max Slope (deg)", aging->MicroScatter.MaxSlopeDeg,
                w, e, n, undo, "Change Scatter Max Slope",
                [](AgingComponent& u, float v) { u.MicroScatter.MaxSlopeDeg = std::clamp(v, 0.0f, 180.0f); }, 52.0f, nullptr, {}, 0.0f, 180.0f);
            AddComponentIntRowWithDrag<AgingComponent>(ctx.Parent, "Max Instances", static_cast<int>(aging->MicroScatter.MaxInstances),
                w, e, n, undo, "Change Micro-Scatter Max Instances",
                [](AgingComponent& u, int v) { u.MicroScatter.MaxInstances = static_cast<uint32>(std::clamp(v, 0, 2000)); }, 220)->SetRange(0, 2000);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "LOD Fade Start (m)", aging->MicroScatter.LodFadeStartMeters,
                w, e, n, undo, "Change Scatter Fade Start",
                [](AgingComponent& u, float v) { u.MicroScatter.LodFadeStartMeters = std::clamp(v, 1.0f, 200.0f); }, 14.0f, nullptr, {}, 1.0f, 200.0f);
            AddComponentFloatRowWithDrag<AgingComponent>(ctx.Parent, "Cull Distance (m)", aging->MicroScatter.CullDistanceMeters,
                w, e, n, undo, "Change Scatter Cull Distance",
                [](AgingComponent& u, float v) { u.MicroScatter.CullDistanceMeters = std::clamp(v, 2.0f, 400.0f); }, 30.0f, nullptr, {}, 2.0f, 400.0f);
        });
}

} // namespace GameEngine
