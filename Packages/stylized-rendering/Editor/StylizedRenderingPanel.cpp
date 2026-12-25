#include "StylizedRenderingPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UI/StyleProperties.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::StylizedRendering
{
namespace
{

static_assert(std::is_trivially_copyable_v<StylizedSettings>,
              "StylizedSettings snapshots rely on trivial byte-copying for undo/redo.");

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

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

UIElement& AddSection(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void AddHintLine(UIElement& parent, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("stylized-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

struct StylizedRenderingPanel::SettingsSnapshotState
{
    std::weak_ptr<StylizedSettings> Target;
    std::weak_ptr<bool> Alive;
    StylizedRenderingPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(StylizedSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(StylizedSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(StylizedSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(StylizedSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RefreshMetrics();
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
    }
};

StylizedRenderingPanel::StylizedRenderingPanel()
    : AssetBoundDockPanel("Stylized Rendering", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<StylizedSettings>()),
      m_Alive(std::make_shared<bool>(true)),
      m_PreviewSwatch(MakePreviewSwatch(32, 32))
{
    m_Settings->Sanitize();
}

StylizedRenderingPanel::~StylizedRenderingPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void StylizedRenderingPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("StylizedScroll"_sid).Get(),
                       FindById<UIElement>("StylizedFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("StylizedResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            StylizedSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset Stylized Rendering Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void StylizedRenderingPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void StylizedRenderingPanel::BeginEdit(const std::string& label)
{
    if (!m_Undo)
        return;
    if (m_ActiveEdit)
        return;
    SettingsSnapshotState state{m_Settings, m_Alive, this};
    Editor::UndoRedoService::SnapshotTarget target(
        state,
        &SettingsSnapshotState::Capture,
        &SettingsSnapshotState::Apply,
        &SettingsSnapshotState::Notify);
    m_ActiveEdit = m_Undo->BeginInteractiveEdit(label, std::move(target));
}

void StylizedRenderingPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void StylizedRenderingPanel::ApplyImmediateEdit(const std::string& label, const StylizedSettings& nextSettings)
{
    if (*m_Settings == nextSettings)
        return;
    if (m_Undo)
    {
        SettingsSnapshotState state{m_Settings, m_Alive, this};
        Editor::UndoRedoService::SnapshotTarget target(
            state,
            &SettingsSnapshotState::Capture,
            &SettingsSnapshotState::Apply,
            &SettingsSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([this, &nextSettings] {
            *m_Settings = nextSettings;
            m_Settings->Sanitize();
        });
        edit.Commit();
    }
    else
    {
        *m_Settings = nextSettings;
        m_Settings->Sanitize();
    }
    RefreshMetrics();
}

void StylizedRenderingPanel::RefreshMetrics()
{
    const ImageBuffer output = ProcessImage(m_PreviewSwatch, *m_Settings);
    m_LastMetrics = ComputeMetrics(m_PreviewSwatch, output, *m_Settings);

    if (auto* dimsLabel = FindById<Label>("StylizedMetricsDimensions"_sid).Get())
    {
        const std::string dimsText = "Swatch: " +
            std::to_string(m_LastMetrics.InputWidth) + "x" + std::to_string(m_LastMetrics.InputHeight) +
            " -> " +
            std::to_string(m_LastMetrics.OutputWidth) + "x" + std::to_string(m_LastMetrics.OutputHeight);
        dimsLabel->SetText(dimsText);
    }

    if (auto* contrastLabel = FindById<Label>("StylizedMetricsContrast"_sid).Get())
    {
        const std::string contrastText = "Local Contrast: " +
            FormatFixed(m_LastMetrics.InputLocalContrast, 3) +
            " -> " +
            FormatFixed(m_LastMetrics.OutputLocalContrast, 3);
        contrastLabel->SetText(contrastText);
    }

    if (auto* summaryLabel = FindById<Label>("StylizedMetricsSummary"_sid).Get())
    {
        std::string summary = "Mode: " + std::string(StylizedModeLabel(m_Settings->Mode));
        if (m_LastMetrics.PaletteEntries > 0)
            summary += " (" + std::to_string(m_LastMetrics.PaletteEntries) + " colors)";
        summaryLabel->SetText(summary);
    }
}

void StylizedRenderingPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("StylizedFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildModeSection(*fields);
    BuildContourSection(*fields);
    BuildDownsampleSection(*fields);
    BuildUpscaleSection(*fields);
    BuildToonSection(*fields);
    BuildPaletteSection(*fields);
    RefreshMetrics();
}

void StylizedRenderingPanel::BuildModeSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Active Pipeline");

    const std::vector<Dropdown::Option> modeOptions = {
        {"0", std::string(StylizedModeLabel(StylizedMode::ContourPixelArt))},
        {"1", std::string(StylizedModeLabel(StylizedMode::PerceptualDownsample))},
        {"2", std::string(StylizedModeLabel(StylizedMode::GradientUpscale))},
        {"3", std::string(StylizedModeLabel(StylizedMode::ToonQuantize))},
        {"4", std::string(StylizedModeLabel(StylizedMode::RetroPalette))},
    };
    const int selected = static_cast<int>(m_Settings->Mode);
    Dropdown* modeDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Mode",
        modeOptions,
        selected,
        "Select which stylized rendering stage evaluates on the preview swatch.");
    if (modeDropdown)
    {
        modeDropdown->SetOnValueChanged([this](const std::string& value) {
            StylizedSettings next = *m_Settings;
            if (value == "0")
                next.Mode = StylizedMode::ContourPixelArt;
            else if (value == "1")
                next.Mode = StylizedMode::PerceptualDownsample;
            else if (value == "2")
                next.Mode = StylizedMode::GradientUpscale;
            else if (value == "3")
                next.Mode = StylizedMode::ToonQuantize;
            else if (value == "4")
                next.Mode = StylizedMode::RetroPalette;
            ApplyImmediateEdit("Change Stylized Mode", next);
        });
    }
}

void StylizedRenderingPanel::BuildContourSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Contour Pixel-Art Scaler");
    AddHintLine(body, "Classifies 4 corners per texel and blends diagonal contours without blurring flat regions.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Stylized: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Scale Factor", m_Settings->Contour.ScaleFactor, 1.0f, 6.0f,
              &m_Settings->Contour.ScaleFactor, "Free-scale multiplier for pixel-art contour reconstruction.");
    addSlider("Color Threshold", m_Settings->Contour.ColorThreshold, 0.0f, 0.5f,
              &m_Settings->Contour.ColorThreshold, "Perceptual color distance threshold for corner classification.");
    addSlider("Dominance Ratio", m_Settings->Contour.DominanceRatio, 0.5f, 1.25f,
              &m_Settings->Contour.DominanceRatio, "Diagonal dominance required to trigger contour beveling.");
    addSlider("Edge Blend", m_Settings->Contour.EdgeBlendWidth, 0.0f, 0.75f,
              &m_Settings->Contour.EdgeBlendWidth, "Transition width along detected diagonal contours.");
}

void StylizedRenderingPanel::BuildDownsampleSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Perceptual Downsampling");
    AddHintLine(body, "Tracks local second luminance moments and restores lost detail contrast smoothly.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Stylized: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Scale Factor", m_Settings->Downsample.ScaleFactor, 0.25f, 1.0f,
              &m_Settings->Downsample.ScaleFactor, "Downsampling resolution ratio.");
    addSlider("Contrast Gain", m_Settings->Downsample.ContrastStrength, 0.0f, 2.0f,
              &m_Settings->Downsample.ContrastStrength, "Strength of local contrast variance restoration.");
    addSlider("Max Gain", m_Settings->Downsample.MaxGain, 1.0f, 5.0f,
              &m_Settings->Downsample.MaxGain, "Upper bound on adaptive gain restoration.");
    addSlider("Noise Floor", m_Settings->Downsample.NoiseFloor, 0.0f, 0.2f,
              &m_Settings->Downsample.NoiseFloor, "Minimum local variance required before boosting contrast.");
}

void StylizedRenderingPanel::BuildUpscaleSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Gradient-Steered Upscaling");
    AddHintLine(body, "12-tap edge-aligned filter followed by a contrast-limited 5-sample sharpening cross.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Stylized: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Scale Factor", m_Settings->Upscale.ScaleFactor, 1.0f, 4.0f,
              &m_Settings->Upscale.ScaleFactor, "Spatial upscaling magnification factor.");
    addSlider("Edge Sensitivity", m_Settings->Upscale.EdgeSensitivity, 0.0f, 12.0f,
              &m_Settings->Upscale.EdgeSensitivity, "Gradient magnitude sensitivity for tangent steering.");
    addSlider("Edge Stretch", m_Settings->Upscale.DirectionalStretch, 1.0f, 2.5f,
              &m_Settings->Upscale.DirectionalStretch, "Anisotropic kernel stretch along detected edges.");
    addSlider("Sharpness", m_Settings->Upscale.Sharpness, 0.0f, 1.0f,
              &m_Settings->Upscale.Sharpness, "Strength of the contrast-limited 5-sample sharpening cross.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Enable Sharpening", "Toggle the 5-sample contrast-limited sharpening pass.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->Upscale.EnableSharpening))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                StylizedSettings next = *m_Settings;
                next.Upscale.EnableSharpening = enabled;
                ApplyImmediateEdit("Toggle Stylized Sharpening", next);
            });
        }
    }
}

void StylizedRenderingPanel::BuildToonSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Toon / Cel Ramp");
    AddHintLine(body, "Quantizes surface luminance into stepped bands with optional soft blending and rim boost.");

    auto onBandsPreview = [this](float value) {
        BeginEdit("Stylized: Cel Bands");
        const int bands = std::clamp(static_cast<int>(value + 0.5f), 1, 16);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, bands] { m_Settings->Toon.Bands = bands; });
        else
        {
            m_Settings->Toon.Bands = bands;
            RefreshMetrics();
        }
    };
    auto onBandsCommit = [this](float value) {
        const int bands = std::clamp(static_cast<int>(value + 0.5f), 1, 16);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, bands] { m_Settings->Toon.Bands = bands; });
        else
            m_Settings->Toon.Bands = bands;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto bandRow = InspectorDrag::AddFloatSliderRow(
        &body, "Bands", static_cast<float>(m_Settings->Toon.Bands), 1.0f, 12.0f,
        onBandsPreview, onBandsCommit, "Number of quantized shading bands.");
    InspectorDrag::SetupLabelDragSlider(bandRow.Label, bandRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->Toon.Bands));

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Stylized: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Softness", m_Settings->Toon.Softness, 0.0f, 1.0f,
              &m_Settings->Toon.Softness, "Width of smooth transition between adjacent cel bands.");
    addSlider("Rim Threshold", m_Settings->Toon.RimThreshold, 0.0f, 1.0f,
              &m_Settings->Toon.RimThreshold, "Luminance threshold where highlight rim boost begins.");
    addSlider("Rim Strength", m_Settings->Toon.RimStrength, 0.0f, 1.5f,
              &m_Settings->Toon.RimStrength, "Intensity of highlight rim boost.");
}

void StylizedRenderingPanel::BuildPaletteSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Retro Palette Quantization");

    const std::vector<Dropdown::Option> presetOptions = {
        {"0", std::string(PalettePresetLabel(RetroPalettePreset::AmberMonochrome))},
        {"1", std::string(PalettePresetLabel(RetroPalettePreset::PhosphorGreen))},
        {"2", std::string(PalettePresetLabel(RetroPalettePreset::SixteenColorClassic))},
        {"3", std::string(PalettePresetLabel(RetroPalettePreset::WarmSunset))},
        {"4", std::string(PalettePresetLabel(RetroPalettePreset::CoolNordic))},
        {"5", std::string(PalettePresetLabel(RetroPalettePreset::PastelStudio))},
    };
    Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Palette",
        presetOptions,
        static_cast<int>(m_Settings->Palette.Preset),
        "Built-in quantized color palette for stylized retro output.");
    if (presetDropdown)
    {
        presetDropdown->SetOnValueChanged([this](const std::string& value) {
            StylizedSettings next = *m_Settings;
            if (value == "0")
                next.Palette.Preset = RetroPalettePreset::AmberMonochrome;
            else if (value == "1")
                next.Palette.Preset = RetroPalettePreset::PhosphorGreen;
            else if (value == "2")
                next.Palette.Preset = RetroPalettePreset::SixteenColorClassic;
            else if (value == "3")
                next.Palette.Preset = RetroPalettePreset::WarmSunset;
            else if (value == "4")
                next.Palette.Preset = RetroPalettePreset::CoolNordic;
            else if (value == "5")
                next.Palette.Preset = RetroPalettePreset::PastelStudio;
            ApplyImmediateEdit("Change Retro Palette", next);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    auto onDitherPreview = [this](float value) {
        BeginEdit("Stylized: Ordered Dither");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->Palette.DitherStrength = value; });
        else
        {
            m_Settings->Palette.DitherStrength = value;
            RefreshMetrics();
        }
    };
    auto onDitherCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->Palette.DitherStrength = value; });
        else
            m_Settings->Palette.DitherStrength = value;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto ditherRow = InspectorDrag::AddFloatSliderRow(
        &body, "Dither Strength", m_Settings->Palette.DitherStrength, 0.0f, 1.0f,
        onDitherPreview, onDitherCommit, "Ordered 4x4 Bayer dithering intensity.");
    InspectorDrag::SetupLabelDragSlider(ditherRow.Label, ditherRow.Slider, nullptr, nullptr,
                                        m_Settings->Palette.DitherStrength);

    // Live color swatch strip generated from the active built-in palette entries.
    auto strip = std::make_unique<UIElement>();
    strip->AddClass("stylized-palette-strip");
    const std::vector<ColorLinear> colors = BuildBuiltInPalette(m_Settings->Palette.Preset);
    for (const ColorLinear& entry : colors)
    {
        auto chip = std::make_unique<UIElement>();
        chip->AddClass("stylized-palette-swatch");
        chip->Style().Set(Style::BackgroundColor, PackSrgbArgb(entry));
        strip->AddChild(std::move(chip));
    }
    body.AddChild(std::move(strip));
}

} // namespace GameEngine::StylizedRendering
