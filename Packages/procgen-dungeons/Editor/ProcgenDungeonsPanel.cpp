#include "ProcgenDungeonsPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::ProcgenDungeons
{
namespace
{

static_assert(std::is_trivially_copyable_v<ProcgenDungeonsSettings>,
              "ProcgenDungeonsSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("procgen-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

struct ProcgenDungeonsPanel::SettingsSnapshotState
{
    std::weak_ptr<ProcgenDungeonsSettings> Target;
    std::weak_ptr<bool> Alive;
    ProcgenDungeonsPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(ProcgenDungeonsSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(ProcgenDungeonsSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(ProcgenDungeonsSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(ProcgenDungeonsSettings));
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

ProcgenDungeonsPanel::ProcgenDungeonsPanel()
    : AssetBoundDockPanel("Procgen Dungeons", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<ProcgenDungeonsSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
}

ProcgenDungeonsPanel::~ProcgenDungeonsPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void ProcgenDungeonsPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("ProcgenScroll"_sid).Get(),
                       FindById<UIElement>("ProcgenFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("ProcgenResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            ProcgenDungeonsSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset Procgen Dungeons Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void ProcgenDungeonsPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void ProcgenDungeonsPanel::BeginEdit(const std::string& label)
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

void ProcgenDungeonsPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void ProcgenDungeonsPanel::ApplyImmediateEdit(const std::string& label,
                                              const ProcgenDungeonsSettings& nextSettings)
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

void ProcgenDungeonsPanel::RefreshMetrics()
{
    m_LastTelemetry = EvaluateProcgenSuite(*m_Settings);

    if (auto* dungeonLabel = FindById<Label>("ProcgenMetricsDungeon"_sid).Get())
    {
        dungeonLabel->SetText(
            "Dungeon (" + std::string(DungeonModeLabel(m_Settings->Mode)) + "): " +
            std::to_string(m_LastTelemetry.RoomCount) + " rooms, " +
            std::to_string(m_LastTelemetry.EdgeCount) + " edges (" +
            std::to_string(m_LastTelemetry.LoopEdgeCount) + " loops)");
    }

    if (auto* solversLabel = FindById<Label>("ProcgenMetricsSolvers"_sid).Get())
    {
        solversLabel->SetText(
            "WFC: " + std::string(m_LastTelemetry.WfcSucceeded ? "Solved" : "Failed") +
            " (" + std::to_string(m_LastTelemetry.WfcBacktracks) + " bt, " +
            std::to_string(m_LastTelemetry.WfcRestarts) + " restarts) | Markov: " +
            std::to_string(m_LastTelemetry.MarkovIterations) + " iters" +
            (m_LastTelemetry.MarkovConverged ? " (converged)" : ""));
    }

    if (auto* layoutLabel = FindById<Label>("ProcgenMetricsLayout"_sid).Get())
    {
        layoutLabel->SetText(
            "Chains: " + std::to_string(m_LastTelemetry.ChainCount) +
            (m_LastTelemetry.ChainsValid ? " ok" : " invalid") +
            " | Door Offsets: " + std::to_string(m_LastTelemetry.ConfigSpaceOffsetCount) +
            " (" + std::to_string(m_LastTelemetry.ConfigSpaceSegmentCount) + " segs)" +
            " | Rects: " + std::to_string(m_LastTelemetry.PartitionRectangleCount) +
            "/" + std::to_string(m_LastTelemetry.PartitionTheoreticalMin));
    }

    if (auto* summaryLabel = FindById<Label>("ProcgenMetricsSummary"_sid).Get())
    {
        const float percent =
            (m_LastTelemetry.WalkableCells > 0)
                ? (100.0f * static_cast<float>(m_LastTelemetry.ReachableCells) /
                   static_cast<float>(m_LastTelemetry.WalkableCells))
                : 0.0f;
        summaryLabel->SetText(
            "Reachability: " + std::to_string(m_LastTelemetry.ReachableCells) + "/" +
            std::to_string(m_LastTelemetry.WalkableCells) + " (" +
            FormatFixed(percent, 1) + "%)" +
            (m_LastTelemetry.FullyReachable ? " - Connected" : " - Disconnected"));
    }

    if (auto* previewLabel = FindById<Label>("ProcgenAsciiPreview"_sid).Get())
        previewLabel->SetText(m_LastTelemetry.DungeonAsciiPreview);
}

void ProcgenDungeonsPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("ProcgenFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildDungeonSection(*fields);
    BuildSolverSection(*fields);
    BuildPreviewSection(*fields);
    RefreshMetrics();
}

void ProcgenDungeonsPanel::BuildDungeonSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Dungeon Generator");
    AddHintLine(body, "Clean-room BSP rooms, Poisson + Delaunay/MST + A* corridors, and cellular-automata caverns with guaranteed connectivity.");

    const std::vector<Dropdown::Option> modeOptions = {
        {"0", std::string(DungeonModeLabel(DungeonMode::BspRooms))},
        {"1", std::string(DungeonModeLabel(DungeonMode::PoissonRooms))},
        {"2", std::string(DungeonModeLabel(DungeonMode::CellularCavern))},
    };
    if (Dropdown* modeDropdown = InspectorUI::AddDropdownRow(
            &body,
            "Generator Mode",
            modeOptions,
            static_cast<int>(m_Settings->Mode),
            "Select which connected dungeon algorithm to evaluate."))
    {
        modeDropdown->SetOnValueChanged([this](const std::string& value) {
            ProcgenDungeonsSettings next = *m_Settings;
            if (value == "0")
                next.Mode = DungeonMode::BspRooms;
            else if (value == "1")
                next.Mode = DungeonMode::PoissonRooms;
            else if (value == "2")
                next.Mode = DungeonMode::CellularCavern;
            ApplyImmediateEdit("Change Dungeon Mode", next);
        });
    }

    auto addIntSlider = [this, &body](const std::string& label,
                                      int current,
                                      int low,
                                      int high,
                                      int* memberPtr,
                                      const char* tooltip) {
        auto onPreview = [this, label, memberPtr, low, high](float value) {
            BeginEdit("Procgen: " + label);
            const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
            else
            {
                *memberPtr = rounded;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr, low, high](float value) {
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
    };

    addIntSlider("Seed", m_Settings->Seed, 1, 9999, &m_Settings->Seed,
                 "Deterministic RNG seed shared across the layout solvers.");
    addIntSlider("Target Rooms", m_Settings->TargetRooms, 3, 24, &m_Settings->TargetRooms,
                 "Desired room count for BSP and Poisson generation modes.");
    addIntSlider("Cavern Iterations", m_Settings->CavernIterations, 1, 8, &m_Settings->CavernIterations,
                 "Cellular automata smoothing passes for cavern mode.");

    auto onLoopPreview = [this](float value) {
        BeginEdit("Procgen: Loop Edge Ratio");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->LoopEdgeRatio = value; });
        else
        {
            m_Settings->LoopEdgeRatio = value;
            RefreshMetrics();
        }
    };
    auto onLoopCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->LoopEdgeRatio = value; });
        else
            m_Settings->LoopEdgeRatio = value;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto loopRow = InspectorDrag::AddFloatSliderRow(
        &body, "Loop Ratio", m_Settings->LoopEdgeRatio, 0.0f, 1.0f,
        onLoopPreview, onLoopCommit, "Fraction of extra Delaunay edges restored as dungeon loops.");
    InspectorDrag::SetupLabelDragSlider(loopRow.Label, loopRow.Slider, nullptr, nullptr, m_Settings->LoopEdgeRatio);

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Mark Doors", "Place door tiles where corridors enter room chambers.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->MarkDoors))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                ProcgenDungeonsSettings next = *m_Settings;
                next.MarkDoors = enabled;
                ApplyImmediateEdit("Toggle Dungeon Doors", next);
            });
        }
    }
}

void ProcgenDungeonsPanel::BuildSolverSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Constraint & Layout Solvers");
    AddHintLine(body, "Wave function collapse, Markov rewrite iterations, graph chain decomposition, door configuration spaces, and minimum rectilinear polygon cuts.");

    auto addIntSlider = [this, &body](const std::string& label,
                                      int current,
                                      int low,
                                      int high,
                                      int* memberPtr,
                                      const char* tooltip) {
        auto onPreview = [this, label, memberPtr, low, high](float value) {
            BeginEdit("Procgen: " + label);
            const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
            else
            {
                *memberPtr = rounded;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr, low, high](float value) {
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
    };

    addIntSlider("WFC Width", m_Settings->WfcWidth, 4, 20, &m_Settings->WfcWidth,
                 "Width of the wave function collapse sample grid.");
    addIntSlider("WFC Height", m_Settings->WfcHeight, 4, 16, &m_Settings->WfcHeight,
                 "Height of the wave function collapse sample grid.");
    addIntSlider("Markov Iterations", m_Settings->MarkovIterations, 4, 256, &m_Settings->MarkovIterations,
                 "Maximum rewrite steps for the ordered Markov rule program.");
    addIntSlider("Max Chain Size", m_Settings->MaxChainSize, 2, 8, &m_Settings->MaxChainSize,
                 "Preferred upper bound on edges per cycle or tree chain.");
}

void ProcgenDungeonsPanel::BuildPreviewSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "ASCII Map Preview");
    AddHintLine(body, "Legend: # wall, . room floor, , corridor, + door, S start, E farthest goal.");

    auto preview = std::make_unique<Label>();
    preview->SetId("ProcgenAsciiPreview");
    preview->AddClass("procgen-ascii-preview");
    preview->SetText(m_LastTelemetry.DungeonAsciiPreview);
    body.AddChild(std::move(preview));
}

} // namespace GameEngine::ProcgenDungeons
