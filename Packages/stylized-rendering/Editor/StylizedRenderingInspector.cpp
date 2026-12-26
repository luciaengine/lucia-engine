#include "StylizedRenderingInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "StylizedRendering.h"
#include "StylizedRenderingComponent.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Toggle.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::StylizedRendering
{
namespace
{

using Comp = Components::StylizedRendering;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "StylizedRendering/" + std::string(key);
    bool& expanded = SectionExpandedState(fullKey, expandedByDefault);

    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
    parent->AddChild(std::move(section));
    return raw;
}

StylizedSettings ToStylizedSettings(const Comp& comp)
{
    StylizedSettings s;
    s.Mode = static_cast<StylizedMode>(comp.Mode);
    s.Contour.ScaleFactor = comp.ContourScaleFactor;
    s.Contour.ColorThreshold = comp.ContourColorThreshold;
    s.Contour.DominanceRatio = comp.ContourDominanceRatio;
    s.Contour.EdgeBlendWidth = comp.ContourEdgeBlendWidth;
    s.Downsample.ScaleFactor = comp.DownsampleScaleFactor;
    s.Downsample.ContrastStrength = comp.DownsampleContrastStrength;
    s.Downsample.MaxGain = comp.DownsampleMaxGain;
    s.Downsample.NoiseFloor = comp.DownsampleNoiseFloor;
    s.Downsample.ClampToUnit = comp.DownsampleClampToUnit;
    s.Upscale.ScaleFactor = comp.UpscaleScaleFactor;
    s.Upscale.EdgeSensitivity = comp.UpscaleEdgeSensitivity;
    s.Upscale.DirectionalStretch = comp.UpscaleDirectionalStretch;
    s.Upscale.Sharpness = comp.UpscaleSharpness;
    s.Upscale.EnableSharpening = comp.UpscaleEnableSharpening;
    s.Toon.Bands = comp.ToonBands;
    s.Toon.Softness = comp.ToonSoftness;
    s.Toon.ShadowTint = ColorLinear(comp.ToonShadowTint[0], comp.ToonShadowTint[1],
                                    comp.ToonShadowTint[2], comp.ToonShadowTint[3]);
    s.Toon.HighlightTint = ColorLinear(comp.ToonHighlightTint[0], comp.ToonHighlightTint[1],
                                       comp.ToonHighlightTint[2], comp.ToonHighlightTint[3]);
    s.Toon.RimThreshold = comp.ToonRimThreshold;
    s.Toon.RimStrength = comp.ToonRimStrength;
    s.Palette.Preset = static_cast<RetroPalettePreset>(comp.PalettePreset);
    s.Palette.DitherStrength = comp.PaletteDitherStrength;
    s.Palette.PreserveAlpha = comp.PalettePreserveAlpha;
    s.Sanitize();
    return s;
}

std::uint32_t PackSrgbArgb(const ColorLinear& linear)
{
    const ColorSRGB srgb = SanitizeColor(linear).ToSRGB();
    const auto toByte = [](float channel) -> std::uint32_t {
        return static_cast<std::uint32_t>(std::clamp(channel, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return (toByte(srgb.a) << 24u) |
           (toByte(srgb.r) << 16u) |
           (toByte(srgb.g) << 8u) |
           toByte(srgb.b);
}

struct StylizedRenderingEdit
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

    static bool Capture(const StylizedRenderingEdit& target, Snapshot& outBytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        const auto* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const StylizedRenderingEdit& target, const Snapshot& bytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        if (bytes.size() != sizeof(Comp))
            return false;
        Comp value{};
        std::memcpy(&value, bytes.data(), sizeof(Comp));
        auto* dst = target.World->GetComponentForWrite<Comp>(target.Entity);
        if (!dst)
            return false;
        std::memcpy(dst, &value, sizeof(Comp));
        return true;
    }

    static void Notify(const StylizedRenderingEdit& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications && target.World && target.Entity.IsValid())
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

template <typename MutateFn>
void CommitDiscreteEdit(const InspectorContext& ctx,
                        const std::string& label,
                        MutateFn&& mutate,
                        bool refreshInspector = false)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    Comp updated{};
    std::memcpy(&updated, existing, sizeof(Comp));
    mutate(updated);

    StylizedRenderingEdit target{world, ctx.Entity, ctx.ChangeNotifications};
    if (ctx.Undo)
    {
        Snapshot before;
        if (!StylizedRenderingEdit::Capture(target, before))
            return;
        Snapshot after(sizeof(Comp));
        std::memcpy(after.data(), &updated, sizeof(Comp));
        if (before == after)
            return;
        ctx.Undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target, StylizedRenderingEdit::Capture, StylizedRenderingEdit::Restore, StylizedRenderingEdit::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        auto* dst = world->GetComponentForWrite<Comp>(ctx.Entity);
        if (!dst)
            return;
        std::memcpy(dst, &updated, sizeof(Comp));
        StylizedRenderingEdit::Notify(target, Editor::EditChangeKind::Commit);
    }

    if (refreshInspector && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

template <typename SetterFn>
void AddSlider(UIElement* parent,
               const InspectorContext& ctx,
               const std::string& label,
               float initial,
               float minValue,
               float maxValue,
               float defaultValue,
               SetterFn setter,
               const char* tooltip = nullptr)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit)
    {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        StylizedRenderingEdit target{world, ctx.Entity, ctx.ChangeNotifications};

        auto writeValue = [world, entity = ctx.Entity, setter, value]()
        {
            if (auto* comp = world->GetComponentForWrite<Comp>(entity))
                setter(*comp, value);
        };

        if (!ctx.Undo)
        {
            writeValue();
            StylizedRenderingEdit::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
                History::SnapshotTarget(target, StylizedRenderingEdit::Capture, StylizedRenderingEdit::Restore, StylizedRenderingEdit::Notify));
        }
        if (!*edit)
        {
            writeValue();
            return;
        }
        if (commit)
        {
            writeValue();
            edit->Commit();
        }
        else
        {
            edit->Preview(writeValue);
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        parent,
        label,
        initial,
        minValue,
        maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

void BuildPreviewMetricsReadout(UIElement* parent, const Comp& comp)
{
    Foldout* section = AddSection(parent, "preview", "Preview Metrics (32x32 Swatch)", true);
    if (!section)
        return;
    UIElement* body = section->GetContentContainer();
    if (!body)
        return;

    const StylizedSettings settings = ToStylizedSettings(comp);
    const ImageBuffer swatch = MakePreviewSwatch(32, 32);
    const ImageBuffer output = ProcessImage(swatch, settings);
    const ProcessingMetrics metrics = ComputeMetrics(swatch, output, settings);

    std::string modeText = std::string(StylizedModeLabel(settings.Mode));
    if (metrics.PaletteEntries > 0)
        modeText += " (" + std::to_string(metrics.PaletteEntries) + " colors)";
    InspectorUI::AddReadoutRow(body, "Active Mode", nullptr, modeText, nullptr);
    InspectorUI::AddReadoutRow(body, "Dimensions", nullptr,
                               std::to_string(metrics.InputWidth) + "x" + std::to_string(metrics.InputHeight) +
                               " -> " + std::to_string(metrics.OutputWidth) + "x" + std::to_string(metrics.OutputHeight),
                               nullptr);
    InspectorUI::AddReadoutRow(body, "Local Contrast", nullptr,
                               FormatFixed(metrics.InputLocalContrast, 3) + " -> " +
                               FormatFixed(metrics.OutputLocalContrast, 3),
                               nullptr);
}

} // namespace

void BuildStylizedRenderingInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    const Comp snapshot = *comp;

    const std::vector<Dropdown::Option> modeOptions = {
        {"0", std::string(StylizedModeLabel(StylizedMode::ContourPixelArt))},
        {"1", std::string(StylizedModeLabel(StylizedMode::PerceptualDownsample))},
        {"2", std::string(StylizedModeLabel(StylizedMode::GradientUpscale))},
        {"3", std::string(StylizedModeLabel(StylizedMode::ToonQuantize))},
        {"4", std::string(StylizedModeLabel(StylizedMode::RetroPalette))},
    };
    Dropdown* modeDropdown = InspectorUI::AddDropdownRow(
        ctx.Parent,
        "Mode",
        modeOptions,
        static_cast<int>(snapshot.Mode),
        "Select which stylized rendering stage evaluates on this entity.");
    if (modeDropdown)
    {
        modeDropdown->SetOnValueChanged([ctx](const std::string& val) {
            Components::StylizedRenderingMode mode = Components::StylizedRenderingMode::ContourPixelArt;
            if (val == "1")
                mode = Components::StylizedRenderingMode::PerceptualDownsample;
            else if (val == "2")
                mode = Components::StylizedRenderingMode::GradientUpscale;
            else if (val == "3")
                mode = Components::StylizedRenderingMode::ToonQuantize;
            else if (val == "4")
                mode = Components::StylizedRenderingMode::RetroPalette;
            CommitDiscreteEdit(ctx, "Change Stylized Mode",
                               [mode](Comp& c) { c.Mode = mode; },
                               /*refreshInspector=*/true);
        });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "contour", "Contour Pixel-Art Scaler",
                                  snapshot.Mode == Components::StylizedRenderingMode::ContourPixelArt))
    {
        UIElement* body = sec->GetContentContainer();
        AddSlider(body, ctx, "Scale Factor", snapshot.ContourScaleFactor, 1.0f, 6.0f, 3.0f,
                  [](Comp& c, float v) { c.ContourScaleFactor = v; },
                  "Free-scale multiplier for pixel-art contour reconstruction.");
        AddSlider(body, ctx, "Color Threshold", snapshot.ContourColorThreshold, 0.0f, 0.5f, 0.08f,
                  [](Comp& c, float v) { c.ContourColorThreshold = v; },
                  "Perceptual color distance threshold for corner classification.");
        AddSlider(body, ctx, "Dominance Ratio", snapshot.ContourDominanceRatio, 0.5f, 1.25f, 0.98f,
                  [](Comp& c, float v) { c.ContourDominanceRatio = v; },
                  "Diagonal dominance required to trigger contour beveling.");
        AddSlider(body, ctx, "Edge Blend", snapshot.ContourEdgeBlendWidth, 0.0f, 0.75f, 0.25f,
                  [](Comp& c, float v) { c.ContourEdgeBlendWidth = v; },
                  "Transition width along detected diagonal contours.");
    }

    if (Foldout* sec = AddSection(ctx.Parent, "downsample", "Perceptual Downsampling",
                                  snapshot.Mode == Components::StylizedRenderingMode::PerceptualDownsample))
    {
        UIElement* body = sec->GetContentContainer();
        AddSlider(body, ctx, "Scale Factor", snapshot.DownsampleScaleFactor, 0.25f, 1.0f, 0.5f,
                  [](Comp& c, float v) { c.DownsampleScaleFactor = v; },
                  "Downsampling resolution ratio.");
        AddSlider(body, ctx, "Contrast Gain", snapshot.DownsampleContrastStrength, 0.0f, 2.0f, 1.0f,
                  [](Comp& c, float v) { c.DownsampleContrastStrength = v; },
                  "Strength of local contrast variance restoration.");
        AddSlider(body, ctx, "Max Gain", snapshot.DownsampleMaxGain, 1.0f, 5.0f, 2.5f,
                  [](Comp& c, float v) { c.DownsampleMaxGain = v; },
                  "Upper bound on adaptive gain restoration.");
        AddSlider(body, ctx, "Noise Floor", snapshot.DownsampleNoiseFloor, 0.0f, 0.2f, 0.015f,
                  [](Comp& c, float v) { c.DownsampleNoiseFloor = v; },
                  "Minimum local variance required before boosting contrast.");
        if (UIElement* row = InspectorUI::AddRow(body))
        {
            InspectorUI::AddLabel(row, "Clamp to Unit", "Clamp output channels to [0, 1].");
            if (Toggle* t = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), snapshot.DownsampleClampToUnit))
            {
                t->SetOnValueChanged([ctx](bool enabled) {
                    CommitDiscreteEdit(ctx, "Toggle Downsample Clamp",
                                       [enabled](Comp& c) { c.DownsampleClampToUnit = enabled; });
                });
            }
        }
    }

    if (Foldout* sec = AddSection(ctx.Parent, "upscale", "Gradient-Steered Upscaling",
                                  snapshot.Mode == Components::StylizedRenderingMode::GradientUpscale))
    {
        UIElement* body = sec->GetContentContainer();
        AddSlider(body, ctx, "Scale Factor", snapshot.UpscaleScaleFactor, 1.0f, 4.0f, 2.0f,
                  [](Comp& c, float v) { c.UpscaleScaleFactor = v; },
                  "Spatial upscaling magnification factor.");
        AddSlider(body, ctx, "Edge Sensitivity", snapshot.UpscaleEdgeSensitivity, 0.0f, 12.0f, 4.0f,
                  [](Comp& c, float v) { c.UpscaleEdgeSensitivity = v; },
                  "Gradient magnitude sensitivity for tangent steering.");
        AddSlider(body, ctx, "Edge Stretch", snapshot.UpscaleDirectionalStretch, 1.0f, 2.5f, 1.5f,
                  [](Comp& c, float v) { c.UpscaleDirectionalStretch = v; },
                  "Anisotropic kernel stretch along detected edges.");
        AddSlider(body, ctx, "Sharpness", snapshot.UpscaleSharpness, 0.0f, 1.0f, 0.65f,
                  [](Comp& c, float v) { c.UpscaleSharpness = v; },
                  "Strength of the contrast-limited 5-sample sharpening cross.");
        if (UIElement* row = InspectorUI::AddRow(body))
        {
            InspectorUI::AddLabel(row, "Enable Sharpening", "Toggle the 5-sample contrast-limited sharpening pass.");
            if (Toggle* t = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), snapshot.UpscaleEnableSharpening))
            {
                t->SetOnValueChanged([ctx](bool enabled) {
                    CommitDiscreteEdit(ctx, "Toggle Stylized Sharpening",
                                       [enabled](Comp& c) { c.UpscaleEnableSharpening = enabled; });
                });
            }
        }
    }

    if (Foldout* sec = AddSection(ctx.Parent, "toon", "Toon / Cel Ramp",
                                  snapshot.Mode == Components::StylizedRenderingMode::ToonQuantize))
    {
        UIElement* body = sec->GetContentContainer();
        AddSlider(body, ctx, "Bands", static_cast<float>(snapshot.ToonBands), 1.0f, 12.0f, 4.0f,
                  [](Comp& c, float v) { c.ToonBands = std::clamp(static_cast<int>(v + 0.5f), 1, 16); },
                  "Number of quantized shading bands.");
        AddSlider(body, ctx, "Softness", snapshot.ToonSoftness, 0.0f, 1.0f, 0.08f,
                  [](Comp& c, float v) { c.ToonSoftness = v; },
                  "Width of smooth transition between adjacent cel bands.");
        AddSlider(body, ctx, "Rim Threshold", snapshot.ToonRimThreshold, 0.0f, 1.0f, 0.65f,
                  [](Comp& c, float v) { c.ToonRimThreshold = v; },
                  "Luminance threshold where highlight rim boost begins.");
        AddSlider(body, ctx, "Rim Strength", snapshot.ToonRimStrength, 0.0f, 1.5f, 0.0f,
                  [](Comp& c, float v) { c.ToonRimStrength = v; },
                  "Intensity of highlight rim boost.");
    }

    if (Foldout* sec = AddSection(ctx.Parent, "palette", "Retro Palette Quantization",
                                  snapshot.Mode == Components::StylizedRenderingMode::RetroPalette))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> presetOptions = {
            {"0", std::string(PalettePresetLabel(RetroPalettePreset::AmberMonochrome))},
            {"1", std::string(PalettePresetLabel(RetroPalettePreset::PhosphorGreen))},
            {"2", std::string(PalettePresetLabel(RetroPalettePreset::SixteenColorClassic))},
            {"3", std::string(PalettePresetLabel(RetroPalettePreset::WarmSunset))},
            {"4", std::string(PalettePresetLabel(RetroPalettePreset::CoolNordic))},
            {"5", std::string(PalettePresetLabel(RetroPalettePreset::PastelStudio))},
        };
        Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
            body,
            "Palette",
            presetOptions,
            static_cast<int>(snapshot.PalettePreset),
            "Built-in quantized color palette for stylized retro output.");
        if (presetDropdown)
        {
            presetDropdown->SetOnValueChanged([ctx](const std::string& val) {
                Components::StylizedPalettePreset preset = Components::StylizedPalettePreset::SixteenColorClassic;
                if (val == "0")
                    preset = Components::StylizedPalettePreset::AmberMonochrome;
                else if (val == "1")
                    preset = Components::StylizedPalettePreset::PhosphorGreen;
                else if (val == "3")
                    preset = Components::StylizedPalettePreset::WarmSunset;
                else if (val == "4")
                    preset = Components::StylizedPalettePreset::CoolNordic;
                else if (val == "5")
                    preset = Components::StylizedPalettePreset::PastelStudio;
                CommitDiscreteEdit(ctx, "Change Retro Palette",
                                   [preset](Comp& c) { c.PalettePreset = preset; },
                                   /*refreshInspector=*/true);
            });
        }

        AddSlider(body, ctx, "Dither Strength", snapshot.PaletteDitherStrength, 0.0f, 1.0f, 0.25f,
                  [](Comp& c, float v) { c.PaletteDitherStrength = v; },
                  "Ordered 4x4 Bayer dithering intensity.");

        if (UIElement* row = InspectorUI::AddRow(body))
        {
            InspectorUI::AddLabel(row, "Preserve Alpha", "Preserve source alpha channel during palette quantization.");
            if (Toggle* t = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), snapshot.PalettePreserveAlpha))
            {
                t->SetOnValueChanged([ctx](bool enabled) {
                    CommitDiscreteEdit(ctx, "Toggle Preserve Alpha",
                                       [enabled](Comp& c) { c.PalettePreserveAlpha = enabled; });
                });
            }
        }

        auto strip = std::make_unique<UIElement>();
        strip->Style()
            .Set(Style::FlexDir, FlexDirection::Row)
            .Set(Style::Gap, StyleLength::Px(2.0f))
            .Set(Style::Height, StyleLength::Px(14.0f))
            .Set(Style::MarginTop, StyleLength::Px(4.0f));
        const std::vector<ColorLinear> colors = BuildBuiltInPalette(static_cast<RetroPalettePreset>(snapshot.PalettePreset));
        for (const ColorLinear& entry : colors)
        {
            auto chip = std::make_unique<UIElement>();
            chip->Style()
                .Set(Style::FlexGrow, 1.0f)
                .Set(Style::BackgroundColor, PackSrgbArgb(entry));
            strip->AddChild(std::move(chip));
        }
        body->AddChild(std::move(strip));
    }

    InspectorUI::AddActionButton(
        ctx.Parent,
        "stylized-rendering-reset-row",
        "Reset Defaults",
        [ctx]
        {
            CommitDiscreteEdit(
                ctx,
                "Reset Stylized Rendering Defaults",
                [](Comp& c) { c = Comp{}; },
                /*refreshInspector=*/true);
        },
        "Restore all Stylized Rendering settings on this entity to defaults.");

    BuildPreviewMetricsReadout(ctx.Parent, snapshot);
}

} // namespace GameEngine::StylizedRendering
