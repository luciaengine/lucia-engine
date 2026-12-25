#include "GarmentClothPanel.h"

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

namespace GameEngine::GarmentCloth
{
namespace
{

static_assert(std::is_trivially_copyable_v<GarmentClothSettings>,
              "GarmentClothSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("garment-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

struct GarmentClothPanel::SettingsSnapshotState
{
    std::weak_ptr<GarmentClothSettings> Target;
    std::weak_ptr<bool> Alive;
    GarmentClothPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(GarmentClothSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(GarmentClothSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(GarmentClothSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(GarmentClothSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RebuildSimulationAndMetrics();
        if (kind == Editor::EditChangeKind::UndoRedo)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
        }
    }
};

GarmentClothPanel::GarmentClothPanel()
    : AssetBoundDockPanel("Garment Cloth", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<GarmentClothSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    m_Session.Rebuild(*m_Settings);
}

GarmentClothPanel::~GarmentClothPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void GarmentClothPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("GarmentClothScroll"_sid).Get(),
                       FindById<UIElement>("GarmentClothFields"_sid).Get());

    if (auto* stepButton = FindById<Button>("GarmentStepButton"_sid).Get())
    {
        stepButton->SetOnClick([this](UIEvent&) {
            m_Session.StepSimulation(1.0f / 60.0f);
            RefreshTelemetryLabels();
        });
    }

    if (auto* resetButton = FindById<Button>("GarmentResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            GarmentClothSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset Garment Cloth Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void GarmentClothPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void GarmentClothPanel::BeginEdit(const std::string& label)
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

void GarmentClothPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void GarmentClothPanel::ApplyImmediateEdit(const std::string& label, const GarmentClothSettings& nextSettings)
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
    RebuildSimulationAndMetrics();
}

void GarmentClothPanel::RebuildSimulationAndMetrics()
{
    m_Session.Rebuild(*m_Settings);
    RefreshTelemetryLabels();
}

void GarmentClothPanel::RefreshTelemetryLabels()
{
    const GarmentClothTelemetry& t = m_Session.GetTelemetry();

    if (auto* meshLabel = FindById<Label>("GarmentMetricsMesh"_sid).Get())
    {
        meshLabel->SetText("Mesh: " + std::to_string(t.RenderVertexCount) + " verts / " +
                           std::to_string(t.RenderTriangleCount) + " tris | Handles: " +
                           std::to_string(t.HandleCount) + " (" + std::to_string(t.ProxyTriangleCount) + " proxy tris)");
    }

    if (auto* patternLabel = FindById<Label>("GarmentMetricsPattern"_sid).Get())
    {
        patternLabel->SetText("Pattern: " + std::to_string(t.PatternTriangleCount) + " tris | Steiner: " +
                              std::to_string(t.PatternSteinerPoints) + " | MinAngle: " +
                              FormatFixed(t.PatternMinAngleDegrees, 1) + " deg | Inverted: " +
                              std::to_string(t.PatternInvertedTriangles));
    }

    if (auto* solverLabel = FindById<Label>("GarmentMetricsSolver"_sid).Get())
    {
        solverLabel->SetText("VBD: " + std::to_string(t.VbdColorBatches) + " color batches | " +
                             std::to_string(t.VbdIterations) + " iters | Energy: " +
                             FormatFixed(t.TotalEnergy, 3));
    }

    if (auto* contactLabel = FindById<Label>("GarmentMetricsContacts"_sid).Get())
    {
        contactLabel->SetText("Contacts: " + std::to_string(t.ActiveBarrierContacts) + " barriers | Hand Probes: " +
                              std::to_string(t.HandProbeAffectedHandles) + " pushed");
    }
}

void GarmentClothPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("GarmentClothFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildGarmentSection(*fields);
    BuildPatternSection(*fields);
    BuildSolverSection(*fields);
    BuildInteractionSection(*fields);
    RefreshTelemetryLabels();
}

void GarmentClothPanel::BuildGarmentSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Garment Rig");
    AddHintLine(body, "Skin-aware farthest-point sampling selects sparse simulation handles weighted by bone skinning and patch shape.");

    const std::vector<Dropdown::Option> presetOptions = {
        {"0", std::string(GarmentPresetLabel(GarmentPreset::PanelSkirt))},
        {"1", std::string(GarmentPresetLabel(GarmentPreset::TunicCape))},
        {"2", std::string(GarmentPresetLabel(GarmentPreset::FlowingBanner))},
        {"3", std::string(GarmentPresetLabel(GarmentPreset::TailoredSleeve))},
    };
    Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Garment Preset",
        presetOptions,
        static_cast<int>(m_Settings->Preset),
        "Select the garment geometry and sewing pattern preset.");
    if (presetDropdown)
    {
        presetDropdown->SetOnValueChanged([this](const std::string& value) {
            GarmentClothSettings next = *m_Settings;
            if (value == "0")
                next.Preset = GarmentPreset::PanelSkirt;
            else if (value == "1")
                next.Preset = GarmentPreset::TunicCape;
            else if (value == "2")
                next.Preset = GarmentPreset::FlowingBanner;
            else if (value == "3")
                next.Preset = GarmentPreset::TailoredSleeve;
            ApplyImmediateEdit("Change Garment Preset", next);
        });
    }

    auto onHandlePreview = [this](float value) {
        BeginEdit("Garment: Handle Count");
        const std::uint32_t count = static_cast<std::uint32_t>(std::clamp(value + 0.5f, 6.0f, 96.0f));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, count] { m_Settings->HandleCount = count; });
        else
            m_Settings->HandleCount = count;
    };
    auto onHandleCommit = [this](float value) {
        const std::uint32_t count = static_cast<std::uint32_t>(std::clamp(value + 0.5f, 6.0f, 96.0f));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, count] { m_Settings->HandleCount = count; });
        else
            m_Settings->HandleCount = count;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildSimulationAndMetrics();
    };
    auto handleRow = InspectorDrag::AddFloatSliderRow(
        &body, "Handle Count", static_cast<float>(m_Settings->HandleCount), 6.0f, 64.0f,
        onHandlePreview, onHandleCommit, "Target number of simulated proxy handles sampled over the garment mesh.");
    InspectorDrag::SetupLabelDragSlider(handleRow.Label, handleRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->HandleCount));
}

void GarmentClothPanel::BuildPatternSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Sewing Pattern Triangulation");
    AddHintLine(body, "Splits intersecting dart segments into a planar graph and refines interior faces with constrained Delaunay triangulation.");

    auto onAnglePreview = [this](float value) {
        BeginEdit("Garment: Pattern Min Angle");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->PatternMinAngleDegrees = value; });
        else
            m_Settings->PatternMinAngleDegrees = value;
    };
    auto onAngleCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->PatternMinAngleDegrees = value; });
        else
            m_Settings->PatternMinAngleDegrees = value;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildSimulationAndMetrics();
    };
    auto angleRow = InspectorDrag::AddFloatSliderRow(
        &body, "Min Angle (deg)", m_Settings->PatternMinAngleDegrees, 5.0f, 32.0f,
        onAnglePreview, onAngleCommit, "Minimum interior triangle angle target for Ruppert refinement.");
    InspectorDrag::SetupLabelDragSlider(angleRow.Label, angleRow.Slider, nullptr, nullptr,
                                        m_Settings->PatternMinAngleDegrees);

    auto onAreaPreview = [this](float value) {
        BeginEdit("Garment: Pattern Max Area");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->PatternMaxArea = value; });
        else
            m_Settings->PatternMaxArea = value;
    };
    auto onAreaCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->PatternMaxArea = value; });
        else
            m_Settings->PatternMaxArea = value;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildSimulationAndMetrics();
    };
    auto areaRow = InspectorDrag::AddFloatSliderRow(
        &body, "Max Area", m_Settings->PatternMaxArea, 0.01f, 0.35f,
        onAreaPreview, onAreaCommit, "Maximum interior triangle area threshold for pattern subdivision.");
    InspectorDrag::SetupLabelDragSlider(areaRow.Label, areaRow.Slider, nullptr, nullptr,
                                        m_Settings->PatternMaxArea);

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Include Dart Seams", "Insert intersecting internal seam segments into the sewing pattern.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->IncludeDartSeams))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                GarmentClothSettings next = *m_Settings;
                next.IncludeDartSeams = enabled;
                ApplyImmediateEdit("Toggle Pattern Dart Seams", next);
            });
        }
    }

    auto actionRow = std::make_unique<UIElement>();
    actionRow->AddClass("garment-action-row");
    auto retriangulate = std::make_unique<Button>();
    retriangulate->AddClass("small");
    retriangulate->AddClass("secondary");
    retriangulate->SetText("Retriangulate Pattern");
    retriangulate->SetOnClick([this](UIEvent&) {
        RebuildSimulationAndMetrics();
    });
    actionRow->AddChild(std::move(retriangulate));
    body.AddChild(std::move(actionRow));
}

void GarmentClothPanel::BuildSolverSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "VBD Solver & Offset Contact");
    AddHintLine(body, "Implicit-Euler Vertex Block Descent with graph-colored batches, lagged Rayleigh damping, and C2 barrier repulsion.");

    auto onIterPreview = [this](float value) {
        BeginEdit("Garment: VBD Iterations");
        const std::uint32_t iters = static_cast<std::uint32_t>(std::clamp(value + 0.5f, 1.0f, 32.0f));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, iters] { m_Settings->VbdIterations = iters; });
        else
            m_Settings->VbdIterations = iters;
    };
    auto onIterCommit = [this](float value) {
        const std::uint32_t iters = static_cast<std::uint32_t>(std::clamp(value + 0.5f, 1.0f, 32.0f));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, iters] { m_Settings->VbdIterations = iters; });
        else
            m_Settings->VbdIterations = iters;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildSimulationAndMetrics();
    };
    auto iterRow = InspectorDrag::AddFloatSliderRow(
        &body, "VBD Iterations", static_cast<float>(m_Settings->VbdIterations), 1.0f, 24.0f,
        onIterPreview, onIterCommit, "Number of conflict-free graph-colored block descent sweeps per substep.");
    InspectorDrag::SetupLabelDragSlider(iterRow.Label, iterRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->VbdIterations));

    auto onStiffPreview = [this](float value) {
        BeginEdit("Garment: Stiffness");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->StretchStiffness = value; });
        else
            m_Settings->StretchStiffness = value;
    };
    auto onStiffCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->StretchStiffness = value; });
        else
            m_Settings->StretchStiffness = value;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildSimulationAndMetrics();
    };
    auto stiffRow = InspectorDrag::AddFloatSliderRow(
        &body, "Stiffness", m_Settings->StretchStiffness, 50.0f, 2500.0f,
        onStiffPreview, onStiffCommit, "Primary membrane stretch stiffness for the proxy handle net.");
    InspectorDrag::SetupLabelDragSlider(stiffRow.Label, stiffRow.Slider, nullptr, nullptr,
                                        m_Settings->StretchStiffness);

    auto onRadiusPreview = [this](float value) {
        BeginEdit("Garment: Contact Radius");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->ContactRadius = value; });
        else
            m_Settings->ContactRadius = value;
    };
    auto onRadiusCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->ContactRadius = value; });
        else
            m_Settings->ContactRadius = value;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildSimulationAndMetrics();
    };
    auto radiusRow = InspectorDrag::AddFloatSliderRow(
        &body, "Contact Radius", m_Settings->ContactRadius, 0.005f, 0.12f,
        onRadiusPreview, onRadiusCommit, "Offset geometric contact barrier activation radius r.");
    InspectorDrag::SetupLabelDragSlider(radiusRow.Label, radiusRow.Slider, nullptr, nullptr,
                                        m_Settings->ContactRadius);
}

void GarmentClothPanel::BuildInteractionSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Hand-Cloth Interaction Probes");
    AddHintLine(body, "Skeleton-driven probes push nearby cloth handles strictly toward the body along the inverted outward normal.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Enable Hand Probe", "Toggle skeleton-driven hand-cloth probe deflection.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->EnableHandProbe))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                GarmentClothSettings next = *m_Settings;
                next.EnableHandProbe = enabled;
                ApplyImmediateEdit("Toggle Hand Cloth Probe", next);
            });
        }
    }

    auto onStrengthPreview = [this](float value) {
        BeginEdit("Garment: Probe Strength");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->HandProbeStrength = value; });
        else
            m_Settings->HandProbeStrength = value;
    };
    auto onStrengthCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->HandProbeStrength = value; });
        else
            m_Settings->HandProbeStrength = value;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildSimulationAndMetrics();
    };
    auto strengthRow = InspectorDrag::AddFloatSliderRow(
        &body, "Probe Strength", m_Settings->HandProbeStrength, 0.0f, 1.5f,
        onStrengthPreview, onStrengthCommit, "Strength of inward-only push applied by active hand probes.");
    InspectorDrag::SetupLabelDragSlider(strengthRow.Label, strengthRow.Slider, nullptr, nullptr,
                                        m_Settings->HandProbeStrength);
}

} // namespace GameEngine::GarmentCloth
