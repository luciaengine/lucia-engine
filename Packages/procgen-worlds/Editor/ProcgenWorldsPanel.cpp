#include "ProcgenWorldsPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>

namespace GameEngine::ProcgenWorlds
{
namespace
{

static_assert(std::is_trivially_copyable_v<ProcgenWorldsSettings>,
              "ProcgenWorldsSettings snapshots rely on trivial byte-copying for undo/redo.");

std::uint32_t PackSrgbArgb(const ColorLinear& linear)
{
    const ColorSRGB srgb = linear.ToSRGB();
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
    label->AddClass("procgen-worlds-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

struct ProcgenWorldsPanel::SettingsSnapshotState
{
    std::weak_ptr<ProcgenWorldsSettings> Target;
    std::weak_ptr<bool> Alive;
    ProcgenWorldsPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(ProcgenWorldsSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(ProcgenWorldsSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(ProcgenWorldsSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(ProcgenWorldsSettings));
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

ProcgenWorldsPanel::ProcgenWorldsPanel()
    : AssetBoundDockPanel("Procgen Worlds", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<ProcgenWorldsSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
}

ProcgenWorldsPanel::~ProcgenWorldsPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void ProcgenWorldsPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("ProcgenWorldsScroll"_sid).Get(),
                       FindById<UIElement>("ProcgenWorldsFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("ProcgenWorldsResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            ProcgenWorldsSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset Procgen Worlds Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void ProcgenWorldsPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void ProcgenWorldsPanel::BeginEdit(const std::string& label)
{
    if (!m_Undo || m_ActiveEdit)
        return;
    SettingsSnapshotState state{m_Settings, m_Alive, this};
    Editor::UndoRedoService::SnapshotTarget target(
        state,
        &SettingsSnapshotState::Capture,
        &SettingsSnapshotState::Apply,
        &SettingsSnapshotState::Notify);
    m_ActiveEdit = m_Undo->BeginInteractiveEdit(label, std::move(target));
}

void ProcgenWorldsPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void ProcgenWorldsPanel::ApplyImmediateEdit(const std::string& label, const ProcgenWorldsSettings& nextSettings)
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

void ProcgenWorldsPanel::RefreshMetrics()
{
    m_LastMetrics = EvaluatePreviewMetrics(*m_Settings);

    if (auto* worldLabel = FindById<Label>("ProcgenWorldsMetricsWorld"_sid).Get())
    {
        const std::string text = "World Map: " +
            FormatFixed(m_LastMetrics.WorldOceanFraction * 100.0f, 1) + "% ocean | " +
            std::to_string(m_LastMetrics.WorldBiomeCount) + " biomes | " +
            std::to_string(m_LastMetrics.WorldRegionCount) + " regions | " +
            std::to_string(m_LastMetrics.WorldRiverCount) + " rivers";
        worldLabel->SetText(text);
    }

    if (auto* planetLabel = FindById<Label>("ProcgenWorldsMetricsPlanet"_sid).Get())
    {
        const std::string text = "Planet: " +
            std::to_string(m_LastMetrics.PlanetVertexCount) + " verts | " +
            FormatFixed(m_LastMetrics.PlanetOceanFraction * 100.0f, 1) + "% ocean | " +
            FormatFixed(m_LastMetrics.PlanetIceCapFraction * 100.0f, 1) + "% ice | seam " +
            FormatFixed(m_LastMetrics.PlanetSeamDelta, 4);
        planetLabel->SetText(text);
    }

    if (auto* borderLabel = FindById<Label>("ProcgenWorldsMetricsBorder"_sid).Get())
    {
        const std::string text = "Border SDF: " +
            std::to_string(m_LastMetrics.BorderSeedCount) + " seeds | " +
            std::to_string(m_LastMetrics.BorderFloodPasses) + " JFA passes | max err " +
            FormatFixed(m_LastMetrics.BorderMaxErrorVsBruteForce, 3);
        borderLabel->SetText(text);
    }

    if (auto* labelsLabel = FindById<Label>("ProcgenWorldsMetricsLabels"_sid).Get())
    {
        const std::string text = "Labels: " +
            std::to_string(m_LastMetrics.LabelValidCount) + " valid | " +
            std::to_string(m_LastMetrics.LabelOverlapCount) + " overlaps | avg scale " +
            FormatFixed(m_LastMetrics.LabelAverageFontScale, 2);
        labelsLabel->SetText(text);
    }
}

void ProcgenWorldsPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("ProcgenWorldsFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildWorldMapSection(*fields);
    BuildPlanetSection(*fields);
    BuildBorderSection(*fields);
    BuildLabelSection(*fields);
    RefreshMetrics();
}

void ProcgenWorldsPanel::AddFloatSlider(UIElement& body,
                                        const std::string& label,
                                        float current,
                                        float low,
                                        float high,
                                        float* memberPtr,
                                        const char* tooltip)
{
    auto onPreview = [this, label, memberPtr](float value) {
        BeginEdit("Procgen Worlds: " + label);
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
}

void ProcgenWorldsPanel::AddIntSlider(UIElement& body,
                                      const std::string& label,
                                      int current,
                                      int low,
                                      int high,
                                      int* memberPtr,
                                      const char* tooltip)
{
    auto onPreview = [this, label, low, high, memberPtr](float value) {
        BeginEdit("Procgen Worlds: " + label);
        const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
        else
        {
            *memberPtr = rounded;
            RefreshMetrics();
        }
    };
    auto onCommit = [this, low, high, memberPtr](float value) {
        const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
        else
            *memberPtr = rounded;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto row = InspectorDrag::AddFloatSliderRow(
        &body, label, static_cast<float>(current), static_cast<float>(low), static_cast<float>(high),
        onPreview, onCommit, tooltip);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(current));
}

void ProcgenWorldsPanel::AddUIntSlider(UIElement& body,
                                       const std::string& label,
                                       std::uint32_t current,
                                       std::uint32_t low,
                                       std::uint32_t high,
                                       std::uint32_t* memberPtr,
                                       const char* tooltip)
{
    auto onPreview = [this, label, low, high, memberPtr](float value) {
        BeginEdit("Procgen Worlds: " + label);
        const float clamped = std::clamp(value, static_cast<float>(low), static_cast<float>(high));
        const auto rounded = static_cast<std::uint32_t>(clamped + 0.5f);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
        else
        {
            *memberPtr = rounded;
            RefreshMetrics();
        }
    };
    auto onCommit = [this, low, high, memberPtr](float value) {
        const float clamped = std::clamp(value, static_cast<float>(low), static_cast<float>(high));
        const auto rounded = static_cast<std::uint32_t>(clamped + 0.5f);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
        else
            *memberPtr = rounded;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto row = InspectorDrag::AddFloatSliderRow(
        &body, label, static_cast<float>(current), static_cast<float>(low), static_cast<float>(high),
        onPreview, onCommit, tooltip);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(current));
}

void ProcgenWorldsPanel::BuildWorldMapSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "World Map Generation");
    AddHintLine(body, "Seeded fBM continents with radial falloff, climate biomes, Voronoi regions, and downhill rivers.");

    AddUIntSlider(body, "Seed", m_Settings->WorldMap.Seed, 1u, 9999u,
                  &m_Settings->WorldMap.Seed, "Deterministic world map noise and Voronoi seed.");
    AddUIntSlider(body, "Regions", m_Settings->WorldMap.RegionCount, 2u, 48u,
                  &m_Settings->WorldMap.RegionCount, "Number of Voronoi political regions.");
    AddUIntSlider(body, "Rivers", m_Settings->WorldMap.RiverCount, 0u, 24u,
                  &m_Settings->WorldMap.RiverCount, "Maximum downhill river paths traced from high peaks.");
    AddIntSlider(body, "Octaves", m_Settings->WorldMap.Octaves, 1, 8,
                 &m_Settings->WorldMap.Octaves, "Multi-octave fBM detail layers.");
    AddFloatSlider(body, "Noise Frequency", m_Settings->WorldMap.NoiseFrequency, 0.8f, 6.0f,
                   &m_Settings->WorldMap.NoiseFrequency, "Continental elevation noise frequency.");
    AddFloatSlider(body, "Radial Falloff", m_Settings->WorldMap.RadialFalloff, 0.0f, 1.3f,
                   &m_Settings->WorldMap.RadialFalloff, "Edge ocean falloff strength.");
    AddFloatSlider(body, "Sea Level", m_Settings->WorldMap.SeaLevel, 0.10f, 0.80f,
                   &m_Settings->WorldMap.SeaLevel, "Normalized elevation threshold separating ocean and land.");

    // Biome legend swatch strip.
    auto strip = std::make_unique<UIElement>();
    strip->AddClass("procgen-worlds-biome-strip");
    constexpr std::array<WorldBiome, 8> kBiomes = {
        WorldBiome::Ocean,
        WorldBiome::Coast,
        WorldBiome::Tundra,
        WorldBiome::Taiga,
        WorldBiome::Temperate,
        WorldBiome::Desert,
        WorldBiome::Rainforest,
        WorldBiome::Alpine
    };
    for (WorldBiome biome : kBiomes)
    {
        auto chip = std::make_unique<UIElement>();
        chip->AddClass("procgen-worlds-biome-swatch");
        chip->Style().Set(Style::BackgroundColor, PackSrgbArgb(WorldBiomeColor(biome)));
        chip->SetTooltip(std::string(WorldBiomeLabel(biome)));
        strip->AddChild(std::move(chip));
    }
    body.AddChild(std::move(strip));
}

void ProcgenWorldsPanel::BuildPlanetSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Procedural Planets");
    AddHintLine(body, "Seamless 3D spherical noise over a subdivided icosphere with zero polar seam distortion.");

    AddUIntSlider(body, "Seed", m_Settings->Planet.Seed, 1u, 9999u,
                  &m_Settings->Planet.Seed, "Deterministic 3D spherical noise seed.");
    AddIntSlider(body, "Subdivisions", m_Settings->Planet.Subdivisions, 0, 4,
                 &m_Settings->Planet.Subdivisions, "Icosphere subdivision level (3 = 642 vertices).");
    AddFloatSlider(body, "Noise Frequency", m_Settings->Planet.NoiseFrequency, 0.8f, 6.0f,
                   &m_Settings->Planet.NoiseFrequency, "3D spherical elevation noise frequency.");
    AddFloatSlider(body, "Target Ocean", m_Settings->Planet.TargetOceanFraction, 0.10f, 0.90f,
                   &m_Settings->Planet.TargetOceanFraction, "Desired fraction of planet surface below sea level.");
    AddFloatSlider(body, "Polar Ice Lat", m_Settings->Planet.PolarIceLatitude, 0.45f, 0.96f,
                   &m_Settings->Planet.PolarIceLatitude, "Absolute latitude threshold for polar ice caps.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Solve Sea Level", "Automatically solve sea level to match Target Ocean.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row),
                                                    m_Settings->Planet.SolveSeaLevelForOceanFraction))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                ProcgenWorldsSettings next = *m_Settings;
                next.Planet.SolveSeaLevelForOceanFraction = enabled;
                ApplyImmediateEdit("Toggle Planet Sea-Level Solver", next);
            });
        }
    }
}

void ProcgenWorldsPanel::BuildBorderSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Map Border Rendering (JFA SDF)");
    AddHintLine(body, "Jump Flood Algorithm seeds territory edges and propagates nearest distances in O(log N) passes.");

    AddFloatSlider(body, "Outline Width", m_Settings->BorderSdf.OutlineWidth, 0.25f, 8.0f,
                   &m_Settings->BorderSdf.OutlineWidth, "Border outline thickness in texels.");
    AddFloatSlider(body, "Feather Width", m_Settings->BorderSdf.FeatherWidth, 0.0f, 4.0f,
                   &m_Settings->BorderSdf.FeatherWidth, "Smooth antialiasing edge width in texels.");
    AddFloatSlider(body, "Max Distance", m_Settings->BorderSdf.MaxDistance, 4.0f, 64.0f,
                   &m_Settings->BorderSdf.MaxDistance, "Clamped Euclidean SDF radius.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "JFA+1 Refinement", "Add one extra step=1 pass for near-exact Euclidean distance.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row),
                                                    m_Settings->BorderSdf.IncludeRefinementPass))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                ProcgenWorldsSettings next = *m_Settings;
                next.BorderSdf.IncludeRefinementPass = enabled;
                ApplyImmediateEdit("Toggle JFA Refinement Pass", next);
            });
        }
    }
}

void ProcgenWorldsPanel::BuildLabelSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Map Label Placement");
    AddHintLine(body, "Finds each territory's pole of inaccessibility, thick axis, and border-safe curved spline baseline.");

    AddFloatSlider(body, "Border Margin", m_Settings->Labels.MinBorderMargin, 0.0f, 6.0f,
                   &m_Settings->Labels.MinBorderMargin, "Preferred minimum texel clearance from territory borders.");
    AddFloatSlider(body, "Max Curvature", m_Settings->Labels.MaxCurvature, 0.0f, 0.40f,
                   &m_Settings->Labels.MaxCurvature, "Maximum quadratic spline bow relative to baseline length.");
    AddFloatSlider(body, "Min Font Scale", m_Settings->Labels.MinFontScale, 0.20f, 1.0f,
                   &m_Settings->Labels.MinFontScale, "Smallest font scale allowed while fitting inside a territory.");
    AddFloatSlider(body, "Collision Pad", m_Settings->Labels.CollisionPadding, 0.0f, 4.0f,
                   &m_Settings->Labels.CollisionPadding, "Extra padding between neighboring label baselines.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Curved Baselines", "Allow gentle quadratic spline bowing inside curved territories.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row),
                                                    m_Settings->Labels.AllowCurvedBaselines))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                ProcgenWorldsSettings next = *m_Settings;
                next.Labels.AllowCurvedBaselines = enabled;
                ApplyImmediateEdit("Toggle Curved Label Baselines", next);
            });
        }
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Avoid Overlaps", "Resolve neighboring label collisions by shifting or scaling down.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row),
                                                    m_Settings->Labels.AvoidOverlaps))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                ProcgenWorldsSettings next = *m_Settings;
                next.Labels.AvoidOverlaps = enabled;
                ApplyImmediateEdit("Toggle Label Overlap Avoidance", next);
            });
        }
    }
}

} // namespace GameEngine::ProcgenWorlds
