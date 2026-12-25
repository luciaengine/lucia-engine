#include "HydrologyRiversPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::HydrologyRivers
{
namespace
{

static_assert(std::is_trivially_copyable_v<HydrologyPanelSettings>,
              "HydrologyPanelSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("hydrology-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

void HydrologyPanelSettings::Sanitize()
{
    if (!std::isfinite(AnnualRunoff))
        AnnualRunoff = 0.85f;
    if (!std::isfinite(AnnualEvaporation))
        AnnualEvaporation = 1.10f;
    if (!std::isfinite(StreamThresholdArea))
        StreamThresholdArea = 1800.0f;
    if (!std::isfinite(CarveDepth))
        CarveDepth = 6.0f;

    AnnualRunoff = std::clamp(AnnualRunoff, 0.05f, 4.0f);
    AnnualEvaporation = std::clamp(AnnualEvaporation, 0.05f, 5.0f);
    StreamThresholdArea = std::clamp(StreamThresholdArea, 200.0f, 8000.0f);
    MeanderIterations = std::min(MeanderIterations, 30u);
    CarveDepth = std::clamp(CarveDepth, 0.5f, 20.0f);
}

struct HydrologyRiversPanel::SettingsSnapshotState
{
    std::weak_ptr<HydrologyPanelSettings> Target;
    std::weak_ptr<bool> Alive;
    HydrologyRiversPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(HydrologyPanelSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(HydrologyPanelSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(HydrologyPanelSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(HydrologyPanelSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RunFullPipeline();
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
    }
};

HydrologyRiversPanel::HydrologyRiversPanel()
    : AssetBoundDockPanel("Hydrology & Rivers", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<HydrologyPanelSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    RunFullPipeline();
}

HydrologyRiversPanel::~HydrologyRiversPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

HydrologyParams HydrologyRiversPanel::BuildHydrologyParams() const
{
    HydrologyParams params;
    params.AnnualRunoff = m_Settings->AnnualRunoff;
    params.AnnualEvaporation = m_Settings->AnnualEvaporation;
    params.Sanitize();
    return params;
}

RiverParams HydrologyRiversPanel::BuildRiverParams() const
{
    RiverParams params;
    params.StreamThresholdArea = m_Settings->StreamThresholdArea;
    params.MeanderIterations = m_Settings->MeanderIterations;
    params.CarveDepth = m_Settings->CarveDepth;
    params.Profile = m_Settings->Profile;
    params.Sanitize();
    return params;
}

void HydrologyRiversPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("HydrologyScroll"_sid).Get(),
                       FindById<UIElement>("HydrologyFields"_sid).Get());

    if (auto* runButton = FindById<Button>("HydrologyRunButton"_sid).Get())
    {
        runButton->SetOnClick([this](UIEvent&) {
            RunFullPipeline();
        });
    }

    if (auto* migrateButton = FindById<Button>("HydrologyMigrateButton"_sid).Get())
    {
        migrateButton->SetOnClick([this](UIEvent&) {
            RunMeanderStep();
        });
    }

    if (auto* resetButton = FindById<Button>("HydrologyResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            HydrologyPanelSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset Hydrology Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void HydrologyRiversPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void HydrologyRiversPanel::BeginEdit(const std::string& label)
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

void HydrologyRiversPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void HydrologyRiversPanel::ApplyImmediateEdit(const std::string& label, const HydrologyPanelSettings& nextSettings)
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
    RunFullPipeline();
}

void HydrologyRiversPanel::RunFullPipeline()
{
    m_Settings->Sanitize();
    m_SourceTerrain = GenerateBasinPreset(m_Settings->Preset, 64u, 64u, 10.0f);
    m_LastHydrology = SolveHydrology(m_SourceTerrain, BuildHydrologyParams());
    const RiverParams riverParams = BuildRiverParams();
    m_LastNetwork = ExtractVectorRivers(m_LastHydrology, riverParams);
    if (riverParams.MeanderIterations > 0u)
        MigrateRiverMeanders(m_LastNetwork, riverParams);
    float carvedVolume = 0.0f;
    m_CarvedTerrain = CarveRiverValleys(m_SourceTerrain, m_LastNetwork, riverParams, &carvedVolume);
    m_LastNetwork.CarvedVolume = carvedVolume;
    RefreshTelemetry();
}

void HydrologyRiversPanel::RunMeanderStep()
{
    RiverParams riverParams = BuildRiverParams();
    if (riverParams.MeanderIterations == 0u)
        riverParams.MeanderIterations = 4u;
    MigrateRiverMeanders(m_LastNetwork, riverParams);
    float carvedVolume = 0.0f;
    m_CarvedTerrain = CarveRiverValleys(m_SourceTerrain, m_LastNetwork, riverParams, &carvedVolume);
    m_LastNetwork.CarvedVolume = carvedVolume;
    RefreshTelemetry();
}

void HydrologyRiversPanel::RefreshTelemetry()
{
    if (auto* lakesLabel = FindById<Label>("HydrologyMetricsLakes"_sid).Get())
    {
        const std::string lakesText = "Lakes: " +
            std::to_string(m_LastHydrology.SpillingLakeCount) + " spilling | " +
            std::to_string(m_LastHydrology.EndorheicLakeCount) + " endorheic | " +
            std::to_string(m_LastHydrology.DryBasinCount) + " dry";
        lakesLabel->SetText(lakesText);
    }

    if (auto* riversLabel = FindById<Label>("HydrologyMetricsRivers"_sid).Get())
    {
        const std::string riversText = "Rivers: " +
            std::to_string(m_LastNetwork.Rivers.size()) + " polylines | " +
            FormatFixed(m_LastNetwork.TotalLength, 1) + " m | Order " +
            std::to_string(m_LastNetwork.MaxStrahlerOrder);
        riversLabel->SetText(riversText);
    }

    if (auto* flowLabel = FindById<Label>("HydrologyMetricsFlow"_sid).Get())
    {
        const std::string flowText = "Max Discharge: " +
            FormatFixed(m_LastHydrology.MaxDischarge, 0) + " m3/yr | Carved: " +
            FormatFixed(m_LastNetwork.CarvedVolume, 0) + " m3";
        flowLabel->SetText(flowText);
    }
}

void HydrologyRiversPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("HydrologyFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildPresetSection(*fields);
    BuildHydrologySection(*fields);
    BuildRiverSection(*fields);
    RefreshTelemetry();
}

void HydrologyRiversPanel::BuildPresetSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Terrain Basin");

    const std::vector<Dropdown::Option> presetOptions = {
        {"0", std::string(BasinPresetLabel(BasinPreset::MountainValley))},
        {"1", std::string(BasinPresetLabel(BasinPreset::TwinLakes))},
        {"2", std::string(BasinPresetLabel(BasinPreset::AridPlateau))},
    };
    Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Basin Preset",
        presetOptions,
        static_cast<int>(m_Settings->Preset),
        "Select a synthetic 64x64 elevation basin for drainage and river simulation.");
    if (presetDropdown)
    {
        presetDropdown->SetOnValueChanged([this](const std::string& value) {
            HydrologyPanelSettings next = *m_Settings;
            if (value == "0")
                next.Preset = BasinPreset::MountainValley;
            else if (value == "1")
                next.Preset = BasinPreset::TwinLakes;
            else if (value == "2")
                next.Preset = BasinPreset::AridPlateau;
            ApplyImmediateEdit("Change Basin Preset", next);
        });
    }
}

void HydrologyRiversPanel::BuildHydrologySection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Drainage & Lake Balance");
    AddHintLine(body, "Priority-flood depression filling with cycle-free D8 routing and runoff-vs-evaporation balance.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Hydrology: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RunFullPipeline();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RunFullPipeline();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Runoff (m/yr)", m_Settings->AnnualRunoff, 0.05f, 4.0f,
              &m_Settings->AnnualRunoff, "Annual surface runoff generated per unit catchment area.");
    addSlider("Evaporation (m/yr)", m_Settings->AnnualEvaporation, 0.05f, 5.0f,
              &m_Settings->AnnualEvaporation, "Annual open-water evaporation over lake surfaces.");
}

void HydrologyRiversPanel::BuildRiverSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Vector Rivers & Carving");
    AddHintLine(body, "Strahler-ordered reaches with confined meander migration and monotonic valley carving.");

    auto addFloatSlider = [this, &body](const std::string& label,
                                        float current,
                                        float low,
                                        float high,
                                        float* memberPtr,
                                        const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Rivers: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RunFullPipeline();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RunFullPipeline();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addFloatSlider("Stream Threshold", m_Settings->StreamThresholdArea, 200.0f, 8000.0f,
                   &m_Settings->StreamThresholdArea, "Minimum upstream drainage area (m2) to initiate a river reach.");

    auto onMeanderPreview = [this](float value) {
        BeginEdit("Rivers: Meander Iterations");
        const std::uint32_t iters = static_cast<std::uint32_t>(std::clamp(static_cast<int>(value + 0.5f), 0, 30));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, iters] { m_Settings->MeanderIterations = iters; });
        else
        {
            m_Settings->MeanderIterations = iters;
            RunFullPipeline();
        }
    };
    auto onMeanderCommit = [this](float value) {
        const std::uint32_t iters = static_cast<std::uint32_t>(std::clamp(static_cast<int>(value + 0.5f), 0, 30));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, iters] { m_Settings->MeanderIterations = iters; });
        else
            m_Settings->MeanderIterations = iters;
        m_Settings->Sanitize();
        CommitEdit();
        RunFullPipeline();
    };
    auto meanderRow = InspectorDrag::AddFloatSliderRow(
        &body, "Meander Iterations", static_cast<float>(m_Settings->MeanderIterations), 0.0f, 30.0f,
        onMeanderPreview, onMeanderCommit, "Number of curvature-driven meander migration iterations.");
    InspectorDrag::SetupLabelDragSlider(meanderRow.Label, meanderRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->MeanderIterations));

    addFloatSlider("Carve Depth", m_Settings->CarveDepth, 0.5f, 20.0f,
                   &m_Settings->CarveDepth, "Base vertical incision depth (m) applied when carving valleys.");

    const std::vector<Dropdown::Option> profileOptions = {
        {"0", std::string(ValleyProfileLabel(ValleyProfile::VShaped))},
        {"1", std::string(ValleyProfileLabel(ValleyProfile::UShaped))},
        {"2", std::string(ValleyProfileLabel(ValleyProfile::Terraced))},
    };
    Dropdown* profileDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Valley Profile",
        profileOptions,
        static_cast<int>(m_Settings->Profile),
        "Cross-sectional valley shape carved along vector river reaches.");
    if (profileDropdown)
    {
        profileDropdown->SetOnValueChanged([this](const std::string& value) {
            HydrologyPanelSettings next = *m_Settings;
            if (value == "0")
                next.Profile = ValleyProfile::VShaped;
            else if (value == "1")
                next.Profile = ValleyProfile::UShaped;
            else if (value == "2")
                next.Profile = ValleyProfile::Terraced;
            ApplyImmediateEdit("Change Valley Profile", next);
        });
    }
}

} // namespace GameEngine::HydrologyRivers
