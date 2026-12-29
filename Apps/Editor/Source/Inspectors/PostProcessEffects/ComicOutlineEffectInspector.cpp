#include "Inspectors/PostProcessEffects/ComicOutlineEffectInspector.h"

#include "InspectorRegistry.h"

#include "Components/Rendering/PostProcessEffects/ComicOutlineEffect.h"
#include "Editor/Entities/EditorECSHelpers.h"

#include "Inspectors/InspectorComponent/InspectorComponentColorRow.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Inspectors/RenderLayers/RenderLayersRow.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>

namespace GameEngine
{

namespace
{
using CO = Components::ComicOutlineEffect;
using BlendMode = Components::ComicOutlineBlendMode;
using Preset = Components::ComicOutlinePreset;

constexpr EnumEntry<Preset> kPresets[] = {
    {Preset::Custom, "Custom"},
    {Preset::ComicPencil, "Comic Pencil"},
    {Preset::IllustratedInk, "Illustrated Ink"},
    {Preset::CleanCel, "Clean Cel"},
    {Preset::Shadeland, "Shadeland"},
};

constexpr EnumEntry<BlendMode> kBlendModes[] = {
    {BlendMode::Alpha, "Alpha"},
    {BlendMode::Multiply, "Multiply"},
};

using AnchorSpace = Components::ComicOutlineAnchorSpace;

constexpr EnumEntry<AnchorSpace> kAnchorSpaces[] = {
    {AnchorSpace::Object, "Object (Sticky)"},
    {AnchorSpace::World, "World"},
};

using GapPattern = Components::ComicOutlineGapPattern;

constexpr EnumEntry<GapPattern> kGapPatterns[] = {
    {GapPattern::Organic, "Organic"},
    {GapPattern::StrokeGap, "Stroke - Gap"},
    {GapPattern::StrokeDotGap, "Stroke - Gap - Dot"},
    {GapPattern::GapStrokeDot, "Gap - Stroke - Dot"},
    {GapPattern::StrokeDoubleDot, "Stroke - Double Dot"},
    {GapPattern::Custom, "Custom"},
};

std::string DecodePatternTokens(int32 packed)
{
    std::string out;
    const uint32_t code = static_cast<uint32_t>(std::max(packed, 0)) & 0xFFFFu;
    for (int i = 0; i < 8; ++i)
    {
        const uint32_t tok = (code >> static_cast<uint32_t>(i * 2)) & 3u;
        if (tok == 0u)
            continue;
        if (!out.empty())
            out.push_back(' ');
        if (tok == 1u)
            out.push_back('S');
        else if (tok == 2u)
            out.push_back('D');
        else
            out.push_back('G');
    }
    return out.empty() ? std::string("S G D G") : out;
}

int32 EncodePatternTokens(std::string_view text, int32 fallback)
{
    uint32_t code = 0u;
    int slot = 0;
    size_t i = 0;
    while (i < text.size() && slot < 8)
    {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (std::isspace(c) || c == ',' || c == ';')
        {
            ++i;
            continue;
        }
        uint32_t tok = 0u;
        if (c == '-')
        {
            tok = 1u;
            ++i;
        }
        else if (c == '.')
        {
            tok = 2u;
            ++i;
        }
        else if (c == '_')
        {
            tok = 3u;
            ++i;
        }
        else
        {
            size_t end = i;
            while (end < text.size())
            {
                const unsigned char e = static_cast<unsigned char>(text[end]);
                if (std::isspace(e) || e == ',' || e == ';' || e == '-' || e == '.' || e == '_')
                    break;
                ++end;
            }
            std::string word;
            word.reserve(end - i);
            for (size_t k = i; k < end; ++k)
                word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(text[k]))));
            if (word == "s" || word == "stroke" || word == "dash")
                tok = 1u;
            else if (word == "d" || word == "dot")
                tok = 2u;
            else if (word == "g" || word == "gap" || word == "space")
                tok = 3u;
            i = end;
        }
        if (tok != 0u)
        {
            code |= (tok << static_cast<uint32_t>(slot * 2));
            ++slot;
        }
    }
    return slot > 0 ? static_cast<int32>(code) : fallback;
}
} // namespace

void RegisterComicOutlineEffectInspector()
{
    using namespace InspectorDrag;

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* effect = ctx.World->GetComponent<CO>(ctx.Entity);
        if (!effect)
            return;

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        constexpr CO kDefaults{};
        auto* presetField = InspectorUI::AddEnumRow(ctx.Parent, "Preset", kPresets, effect->Preset,
            "Quick style preset for ink outlines, hatching, and atmospheric tinting.");
        presetField->SetOnValueChanged([w, e, n, undo](Preset preset) {
            CommitComponentWithUndo<CO>(w, e, n, undo, "Change Comic Outline Preset",
                [preset](CO& u) { Components::ApplyComicOutlinePreset(u, preset); });
        });

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Intensity", effect->Intensity, w, e, n, undo,
            "Change Comic Outline Intensity",
            [](CO& u, float v) { u.Intensity = Math::Clamp01(v); },
            kDefaults.Intensity, "Overall ink outline strength (0 = off)", {}, 0.0f, 1.0f);

        if (effect->Preset == Preset::Shadeland)
        {
            const auto addPaint = [&](const char* label, float CO::*field, const char* tooltip) {
                AddComponentFloatSliderRow<CO>(ctx.Parent, label, effect->*field, 0.0f, 2.0f, w, e, n, undo,
                    std::string("Change Shadeland ") + label,
                    [field](CO& u, float v) { u.*field = std::clamp(v, 0.0f, 2.0f); },
                    tooltip);
            };
            addPaint("Ink Lines", &CO::InkLines, "Ink on island silhouettes and surfaces");
            addPaint("Brush Wash", &CO::BrushWash, "Pigment on terrain, props and water");
            addPaint("Paper Grain", &CO::PaperGrain, "Warm paper texture in the final image");
            return;
        }

        InspectorUI::ComponentColorBinding<CO> color;
        color.World = w;
        color.Entity = e;
        color.Notifications = n;
        color.Undo = undo;
        color.OpenPicker = ctx.OpenColorPickerWindow;
        color.Color = &CO::Color;
        color.ChangeLabel = "Change Comic Outline Color";
        InspectorUI::AddComponentColorRow<CO>(ctx.Parent, "Ink Color",
            "Ink color and alpha multiplier.", std::move(color));

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Surface Tint", effect->SurfaceTint, w, e, n, undo,
            "Change Comic Outline Surface Tint",
            [](CO& u, float v) { u.SurfaceTint = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.SurfaceTint, "Blends ink color toward a darkened hue derived from the underlying surface", {}, 0.0f, 1.0f);

        auto* blendField = InspectorUI::AddEnumRow(ctx.Parent, "Blend Mode", kBlendModes, effect->BlendMode,
            "How ink strokes composite over the scene color.");
        blendField->SetOnValueChanged([w, e, n, undo](BlendMode v) {
            CommitComponentWithUndo<CO>(w, e, n, undo, "Change Comic Outline Blend Mode",
                [v](CO& u) { u.BlendMode = v; u.Preset = Preset::Custom; });
        });

        auto* anchorField = InspectorUI::AddEnumRow(ctx.Parent, "Anchor Space", kAnchorSpaces, effect->AnchorSpace,
            "Object anchors hatching and stroke modulation rigidly to moving geometry; World locks them to world space.");
        anchorField->SetOnValueChanged([w, e, n, undo](AnchorSpace v) {
            CommitComponentWithUndo<CO>(w, e, n, undo, "Change Comic Outline Anchor Space",
                [v](CO& u) { u.AnchorSpace = v; });
        });

        AddComponentRenderLayersRow<CO>(ctx.Parent, "Outline Layers", &CO::OutlineLayers, w, e, n, undo,
            "Change Comic Outline Layers",
            "Render layers eligible for ink outlines.",
            "No layers receive ink outlines.");

        AddComponentRenderLayersRow<CO>(ctx.Parent, "Hatch Layers", &CO::HatchLayers, w, e, n, undo,
            "Change Comic Outline Hatch Layers",
            "Render layers eligible for pencil hatching and shadow stippling.",
            "No layers receive pencil hatching.");

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Min Width", effect->MinWidth, w, e, n, undo,
            "Change Comic Outline Min Width",
            [](CO& u, float v) { u.MinWidth = std::clamp(v, 0.25f, 6.0f); u.Preset = Preset::Custom; },
            kDefaults.MinWidth, "Minimum stroke width in pixels (below 1.0 draws fine hairlines)", {}, 0.25f, 6.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Max Width", effect->MaxWidth, w, e, n, undo,
            "Change Comic Outline Max Width",
            [](CO& u, float v) { u.MaxWidth = std::clamp(v, 0.25f, 6.0f); u.Preset = Preset::Custom; },
            kDefaults.MaxWidth, "Maximum stroke width in pixels for outer silhouettes", {}, 0.25f, 6.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Width Variation", effect->WidthVariation, w, e, n, undo,
            "Change Comic Outline Width Variation",
            [](CO& u, float v) { u.WidthVariation = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.WidthVariation, "World-anchored nib pressure variation between min and max width", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Depth Sensitivity", effect->DepthSensitivity, w, e, n, undo,
            "Change Comic Outline Depth Sensitivity",
            [](CO& u, float v) { u.DepthSensitivity = std::clamp(v, 0.0f, 10.0f); u.Preset = Preset::Custom; },
            kDefaults.DepthSensitivity, "Sensitivity to foreground depth silhouettes", {}, 0.0f, 10.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Normal Sensitivity", effect->NormalSensitivity, w, e, n, undo,
            "Change Comic Outline Normal Sensitivity",
            [](CO& u, float v) { u.NormalSensitivity = std::clamp(v, 0.0f, 10.0f); u.Preset = Preset::Custom; },
            kDefaults.NormalSensitivity, "Sensitivity to surface normal creases", {}, 0.0f, 10.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Object ID Sensitivity", effect->ObjectIdSensitivity, w, e, n, undo,
            "Change Comic Outline Object ID Sensitivity",
            [](CO& u, float v) { u.ObjectIdSensitivity = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.ObjectIdSensitivity, "Strength of per-object silhouette and contact boundaries from the anchor pass", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Color Sensitivity", effect->ColorSensitivity, w, e, n, undo,
            "Change Comic Outline Color Sensitivity",
            [](CO& u, float v) { u.ColorSensitivity = std::clamp(v, 0.0f, 5.0f); u.Preset = Preset::Custom; },
            kDefaults.ColorSensitivity, "Shadow-invariant chromaticity edge contribution for material and surface color boundaries", {}, 0.0f, 5.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Luma Sensitivity", effect->LumaSensitivity, w, e, n, undo,
            "Change Comic Outline Luma Sensitivity",
            [](CO& u, float v) { u.LumaSensitivity = std::clamp(v, 0.0f, 5.0f); u.Preset = Preset::Custom; },
            kDefaults.LumaSensitivity, "Optional luminance contrast edge contribution", {}, 0.0f, 5.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Gap Amount", effect->GapAmount, w, e, n, undo,
            "Change Comic Outline Gap Amount",
            [](CO& u, float v) { u.GapAmount = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.GapAmount, "Breakup amount for hand-inked gaps (0 = solid lines)", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Gap Scale", effect->GapScale, w, e, n, undo,
            "Change Comic Outline Gap Scale",
            [](CO& u, float v) { u.GapScale = std::clamp(v, 0.05f, 16.0f); u.Preset = Preset::Custom; },
            kDefaults.GapScale, "World-space frequency of ink gaps and variation (cycles per meter)", {}, 0.05f, 16.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Gap Softness", effect->GapSoftness, w, e, n, undo,
            "Change Comic Outline Gap Softness",
            [](CO& u, float v) { u.GapSoftness = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.GapSoftness, "Transition softness at the ends of ink dashes", {}, 0.0f, 1.0f);

        auto* patternField = InspectorUI::AddEnumRow(ctx.Parent, "Gap Pattern", kGapPatterns, effect->GapPattern,
            "Organic noise breakup, rhythmic stroke/dot/gap preset, or custom sequence.");
        patternField->SetOnValueChanged([w, e, n, undo](GapPattern v) {
            CommitComponentWithUndo<CO>(w, e, n, undo, "Change Comic Outline Gap Pattern",
                [v](CO& u) { u.GapPattern = v; u.Preset = Preset::Custom; });
        });

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Gap Spacing Random", effect->GapSpacingRandomness, w, e, n, undo,
            "Change Comic Outline Gap Spacing Random",
            [](CO& u, float v) { u.GapSpacingRandomness = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.GapSpacingRandomness, "Randomizes spacing between gaps and stroke lengths in world space", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Gap Width Random", effect->GapWidthRandomness, w, e, n, undo,
            "Change Comic Outline Gap Width Random",
            [](CO& u, float v) { u.GapWidthRandomness = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.GapWidthRandomness, "Randomizes individual gap widths along the stroke", {}, 0.0f, 1.0f);

        auto* customPatternField = InspectorUI::AddTextRow(
            ctx.Parent, "Custom Pattern", DecodePatternTokens(effect->GapCustomPattern),
            "Up to 8 tokens: S (stroke), D (dot), G (gap) - e.g. S G D G or G S G D.");
        if (customPatternField)
        {
            auto customPatternRef = UIElement::MakeWeakRef(customPatternField);
            customPatternField->SetOnCommit([customPatternRef, w, e, n, undo]() {
                if (!w || !w->IsValid(e))
                    return;
                auto* field = customPatternRef.Get();
                if (!field)
                    return;
                if (auto* current = w->GetComponent<CO>(e))
                {
                    const int32 encoded = EncodePatternTokens(field->GetValue(), current->GapCustomPattern);
                    field->SetValue(DecodePatternTokens(encoded));
                    CommitComponentWithUndo<CO>(w, e, n, undo, "Change Comic Outline Custom Pattern",
                        [encoded](CO& u) { u.GapCustomPattern = encoded; u.Preset = Preset::Custom; });
                }
            });
        }

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Line Smoothing", effect->LineSmoothing, w, e, n, undo,
            "Change Comic Outline Line Smoothing",
            [](CO& u, float v) { u.LineSmoothing = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.LineSmoothing, "Blends isotropic 3x3 Scharr edge detection for smoother diagonal and curved outlines", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Irregularity", effect->Irregularity, w, e, n, undo,
            "Change Comic Outline Irregularity",
            [](CO& u, float v) { u.Irregularity = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.Irregularity, "World-anchored edge wobble along the ink stroke", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Silhouette Priority", effect->SilhouettePriority, w, e, n, undo,
            "Change Comic Outline Silhouette Priority",
            [](CO& u, float v) { u.SilhouettePriority = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.SilhouettePriority, "Favors bolder, more continuous ink on outer silhouettes", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Crease Opacity", effect->CreaseOpacity, w, e, n, undo,
            "Change Comic Outline Crease Opacity",
            [](CO& u, float v) { u.CreaseOpacity = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.CreaseOpacity, "Opacity multiplier for interior normal and color creases relative to outer silhouettes", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Shadow Weight", effect->ShadowWeight, w, e, n, undo,
            "Change Comic Outline Shadow Weight",
            [](CO& u, float v) { u.ShadowWeight = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.ShadowWeight, "Thickens ink strokes along darker shadow-side edges", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Fade Start (m)", effect->DistanceFadeStart, w, e, n, undo,
            "Change Comic Outline Fade Start",
            [](CO& u, float v) { u.DistanceFadeStart = std::clamp(v, 0.0f, 2000.0f); u.Preset = Preset::Custom; },
            kDefaults.DistanceFadeStart, "View distance in meters where outlines start tapering and fading", {}, 0.0f, 2000.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Fade End (m)", effect->DistanceFadeEnd, w, e, n, undo,
            "Change Comic Outline Fade End",
            [](CO& u, float v) { u.DistanceFadeEnd = std::clamp(v, 1.0f, 5000.0f); u.Preset = Preset::Custom; },
            kDefaults.DistanceFadeEnd, "View distance in meters where distance thinning and fading reach full strength", {}, 1.0f, 5000.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Distance Thinning", effect->DistanceThinning, w, e, n, undo,
            "Change Comic Outline Distance Thinning",
            [](CO& u, float v) { u.DistanceThinning = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.DistanceThinning, "How strongly distant outlines thin toward Min Width between Fade Start and Fade End", {}, 0.0f, 1.0f);

        AddToggleRow(ctx.Parent, "Distance Fade", effect->DistanceFadeEnabled,
            [w, e, n, undo](bool v) {
                CommitComponentWithUndo<CO>(w, e, n, undo, "Change Comic Outline Distance Fade",
                    [v](CO& u) { u.DistanceFadeEnabled = v; u.Preset = Preset::Custom; });
            },
            "Enable opacity attenuation for distant outlines between Fade Start and Fade End.");

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Distance Min Opacity", effect->DistanceMinOpacity, w, e, n, undo,
            "Change Comic Outline Distance Min Opacity",
            [](CO& u, float v) { u.DistanceMinOpacity = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.DistanceMinOpacity, "Minimum outline opacity retained past Fade End when Distance Fade is enabled", {}, 0.0f, 1.0f);

        InspectorUI::ComponentColorBinding<CO> distColor;
        distColor.World = w;
        distColor.Entity = e;
        distColor.Notifications = n;
        distColor.Undo = undo;
        distColor.OpenPicker = ctx.OpenColorPickerWindow;
        distColor.Color = &CO::DistanceColor;
        distColor.ChangeLabel = "Change Comic Outline Distance Color";
        InspectorUI::AddComponentColorRow<CO>(ctx.Parent, "Distance Color",
            "Atmospheric ink tint blended in over distance between Fade Start and Fade End.", std::move(distColor));

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Distance Color Blend", effect->DistanceColorBlend, w, e, n, undo,
            "Change Comic Outline Distance Color Blend",
            [](CO& u, float v) { u.DistanceColorBlend = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.DistanceColorBlend, "Strength of atmospheric ink color shift over distance", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Pencil Grain", effect->PencilGrain, w, e, n, undo,
            "Change Comic Outline Pencil Grain",
            [](CO& u, float v) { u.PencilGrain = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.PencilGrain, "Dry-nib graphite tooth grain along outlines", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Hatch Intensity", effect->HatchIntensity, w, e, n, undo,
            "Change Comic Outline Hatch Intensity",
            [](CO& u, float v) { u.HatchIntensity = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.HatchIntensity, "Strength of world-anchored contour hatching in shadow roll-offs", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Hatch Density", effect->HatchDensity, w, e, n, undo,
            "Change Comic Outline Hatch Density",
            [](CO& u, float v) { u.HatchDensity = std::clamp(v, 1.0f, 32.0f); u.Preset = Preset::Custom; },
            kDefaults.HatchDensity, "World-space frequency of contour hatch strokes (lines per meter)", {}, 1.0f, 32.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Hatch Shadow Threshold", effect->HatchShadowThreshold, w, e, n, undo,
            "Change Comic Outline Hatch Shadow Threshold",
            [](CO& u, float v) { u.HatchShadowThreshold = std::clamp(v, 0.05f, 0.95f); u.Preset = Preset::Custom; },
            kDefaults.HatchShadowThreshold, "Luminance below which primary hatching and terminator stippling appear", {}, 0.05f, 0.95f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Hatch Cross Threshold", effect->HatchCrossThreshold, w, e, n, undo,
            "Change Comic Outline Hatch Cross Threshold",
            [](CO& u, float v) { u.HatchCrossThreshold = std::clamp(v, 0.0f, 0.85f); u.Preset = Preset::Custom; },
            kDefaults.HatchCrossThreshold, "Luminance below which secondary cross-hatching enters core shadows", {}, 0.0f, 0.85f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Hatch Angle", effect->HatchAngle, w, e, n, undo,
            "Change Comic Outline Hatch Angle",
            [](CO& u, float v) { u.HatchAngle = std::clamp(v, -90.0f, 90.0f); u.Preset = Preset::Custom; },
            kDefaults.HatchAngle, "Primary hatch stroke orientation in degrees", {}, -90.0f, 90.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Hatch Breakup", effect->HatchBreakup, w, e, n, undo,
            "Change Comic Outline Hatch Breakup",
            [](CO& u, float v) { u.HatchBreakup = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.HatchBreakup, "Breaks hatch lines into short pencil ticks and feathered terminator dots", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Hatch Flat Suppress", effect->HatchFlatSuppress, w, e, n, undo,
            "Change Comic Outline Hatch Flat Suppress",
            [](CO& u, float v) { u.HatchFlatSuppress = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.HatchFlatSuppress, "Suppresses hatching on flat upward-facing surfaces so ground shadows stay clean", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<CO>(ctx.Parent, "Paper Grain", effect->PaperGrain, w, e, n, undo,
            "Change Comic Outline Paper Grain",
            [](CO& u, float v) { u.PaperGrain = Math::Clamp01(v); u.Preset = Preset::Custom; },
            kDefaults.PaperGrain, "Subtle fine paper fiber tooth overlay", {}, 0.0f, 1.0f);
    };

    InspectorRegistry::Get().RegisterComponentInspector<CO>(std::move(fn));
}

} // namespace GameEngine
