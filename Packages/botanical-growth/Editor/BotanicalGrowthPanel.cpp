#include "BotanicalGrowthPanel.h"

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

namespace GameEngine::BotanicalGrowth
{
namespace
{

static_assert(std::is_trivially_copyable_v<BotanicalSettings>,
              "BotanicalSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("botanical-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

struct BotanicalGrowthPanel::SettingsSnapshotState
{
    std::weak_ptr<BotanicalSettings> Target;
    std::weak_ptr<bool> Alive;
    BotanicalGrowthPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(BotanicalSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(BotanicalSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(BotanicalSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(BotanicalSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RefreshMetrics();
        if (kind == Editor::EditChangeKind::UndoRedo)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
        }
    }
};

BotanicalGrowthPanel::BotanicalGrowthPanel()
    : AssetBoundDockPanel("Botanical Growth", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<BotanicalSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
}

BotanicalGrowthPanel::~BotanicalGrowthPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void BotanicalGrowthPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("BotanicalScroll"_sid).Get(),
                       FindById<UIElement>("BotanicalFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("BotanicalResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            BotanicalSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset Botanical Growth Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void BotanicalGrowthPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void BotanicalGrowthPanel::BeginEdit(const std::string& label)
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

void BotanicalGrowthPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void BotanicalGrowthPanel::ApplyImmediateEdit(const std::string& label, const BotanicalSettings& nextSettings)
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

void BotanicalGrowthPanel::AddFloatSlider(UIElement& body,
                                          const std::string& label,
                                          float current,
                                          float low,
                                          float high,
                                          float* memberPtr,
                                          const char* tooltip)
{
    auto onPreview = [this, label, memberPtr](float value) {
        BeginEdit("Botanical: " + label);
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

void BotanicalGrowthPanel::RefreshMetrics()
{
    m_LastMetrics = EvaluateStageMetrics(*m_Settings);

    if (auto* primary = FindById<Label>("BotanicalMetricsPrimary"_sid).Get())
    {
        primary->SetText("Stage: " + std::string(BotanicalStageLabel(m_LastMetrics.Stage)));
    }

    if (auto* secondary = FindById<Label>("BotanicalMetricsSecondary"_sid).Get())
    {
        const std::string text = "Elements: " + std::to_string(m_LastMetrics.VertexCount) +
            " | Tris/Segs: " + std::to_string(m_LastMetrics.TriangleCount);
        secondary->SetText(text);
    }

    if (auto* summary = FindById<Label>("BotanicalMetricsSummary"_sid).Get())
    {
        std::string text;
        switch (m_LastMetrics.Stage)
        {
        case BotanicalStage::GrowthAnimation:
            text = "Max Geodesic: " + FormatFixed(m_LastMetrics.PrimaryValue, 3) +
                " | Mean Reveal: " + FormatFixed(m_LastMetrics.SecondaryValue, 3);
            break;
        case BotanicalStage::MorphRig:
            text = "Max Detach: " + FormatFixed(m_LastMetrics.PrimaryValue, 4) +
                (m_LastMetrics.Valid ? " (Causal OK)" : " (Invalid)");
            break;
        case BotanicalStage::TrellisGrowth:
            text = "Distance: " + FormatFixed(m_LastMetrics.PrimaryValue, 3) +
                " -> " + FormatFixed(m_LastMetrics.SecondaryValue, 3);
            break;
        case BotanicalStage::BranchCollar:
            text = "Topology Issues: " + FormatFixed(m_LastMetrics.PrimaryValue, 0) +
                " | Min Align: " + FormatFixed(m_LastMetrics.SecondaryValue, 3);
            break;
        case BotanicalStage::BarkSculpt:
            text = "Radius: " + FormatFixed(m_LastMetrics.PrimaryValue, 3) +
                " -> Max " + FormatFixed(m_LastMetrics.SecondaryValue, 3);
            break;
        case BotanicalStage::DifferentialGrowth:
            text = "Area: " + FormatFixed(m_LastMetrics.PrimaryValue, 3) +
                " -> " + FormatFixed(m_LastMetrics.SecondaryValue, 3);
            break;
        }
        summary->SetText(text);
    }
}

void BotanicalGrowthPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("BotanicalFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildStageSection(*fields);
    BuildGrowthAnimationSection(*fields);
    BuildMorphRigSection(*fields);
    BuildTrellisSection(*fields);
    BuildBranchCollarSection(*fields);
    BuildBarkSculptSection(*fields);
    BuildDifferentialGrowthSection(*fields);
    RefreshMetrics();
}

void BotanicalGrowthPanel::BuildStageSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Active Stage");

    const std::vector<Dropdown::Option> stageOptions = {
        {"0", std::string(BotanicalStageLabel(BotanicalStage::GrowthAnimation))},
        {"1", std::string(BotanicalStageLabel(BotanicalStage::MorphRig))},
        {"2", std::string(BotanicalStageLabel(BotanicalStage::TrellisGrowth))},
        {"3", std::string(BotanicalStageLabel(BotanicalStage::BranchCollar))},
        {"4", std::string(BotanicalStageLabel(BotanicalStage::BarkSculpt))},
        {"5", std::string(BotanicalStageLabel(BotanicalStage::DifferentialGrowth))},
    };
    Dropdown* dropdown = InspectorUI::AddDropdownRow(
        &body,
        "Stage",
        stageOptions,
        static_cast<int>(m_Settings->Stage),
        "Select which botanical growth generator drives the live summary metrics.");
    if (dropdown)
    {
        dropdown->SetOnValueChanged([this](const std::string& value) {
            BotanicalSettings next = *m_Settings;
            if (value == "0")
                next.Stage = BotanicalStage::GrowthAnimation;
            else if (value == "1")
                next.Stage = BotanicalStage::MorphRig;
            else if (value == "2")
                next.Stage = BotanicalStage::TrellisGrowth;
            else if (value == "3")
                next.Stage = BotanicalStage::BranchCollar;
            else if (value == "4")
                next.Stage = BotanicalStage::BarkSculpt;
            else if (value == "5")
                next.Stage = BotanicalStage::DifferentialGrowth;
            ApplyImmediateEdit("Change Botanical Stage", next);
        });
    }
}

void BotanicalGrowthPanel::BuildGrowthAnimationSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Plant Growth Animation");
    AddHintLine(body, "Assigns normalized [0, 1] vertex birth times from support hierarchy and geodesic surface distance.");

    AddFloatSlider(body, "Preview Age", m_Settings->Growth.PreviewAge, 0.0f, 1.0f,
                   &m_Settings->Growth.PreviewAge, "Growth timeline age for reveal evaluation.");
    AddFloatSlider(body, "Reveal Window", m_Settings->Growth.RevealWindow, 0.05f, 0.85f,
                   &m_Settings->Growth.RevealWindow, "Normalized duration for each vertex reveal ramp.");
    AddFloatSlider(body, "Hierarchy Weight", m_Settings->Growth.HierarchyWeight, 0.0f, 2.0f,
                   &m_Settings->Growth.HierarchyWeight, "Weight assigned to support-depth order.");
    AddFloatSlider(body, "Distance Weight", m_Settings->Growth.DistanceWeight, 0.0f, 2.0f,
                   &m_Settings->Growth.DistanceWeight, "Weight assigned to geodesic surface distance.");
    AddFloatSlider(body, "Curve Power", m_Settings->Growth.CurvePower, 0.35f, 3.0f,
                   &m_Settings->Growth.CurvePower, "Exponent applied to normalized birth times.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Smooth Reveal", "Use cubic smoothstep interpolation for reveal factors.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->Growth.SmoothStep))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                BotanicalSettings next = *m_Settings;
                next.Growth.SmoothStep = enabled;
                ApplyImmediateEdit("Toggle Smooth Reveal", next);
            });
        }
    }
}

void BotanicalGrowthPanel::BuildMorphRigSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Plant Growth Morph Rig");
    AddHintLine(body, "Compiles Wood, Twig, Tube, and Pop bindings so stems lengthen before leaves unfurl with zero detachment.");

    AddFloatSlider(body, "Preview Age", m_Settings->Morph.PreviewAge, 0.0f, 1.0f,
                   &m_Settings->Morph.PreviewAge, "Timeline age for morph-rig validation.");
    AddFloatSlider(body, "Wood Duration", m_Settings->Morph.WoodDuration, 0.05f, 1.0f,
                   &m_Settings->Morph.WoodDuration, "Relative growth duration for primary wood stems.");
    AddFloatSlider(body, "Twig Duration", m_Settings->Morph.TwigDuration, 0.05f, 1.0f,
                   &m_Settings->Morph.TwigDuration, "Relative growth duration for side twigs.");
    AddFloatSlider(body, "Tube Duration", m_Settings->Morph.TubeDuration, 0.05f, 1.0f,
                   &m_Settings->Morph.TubeDuration, "Relative growth duration for petiole tubes.");
    AddFloatSlider(body, "Pop Duration", m_Settings->Morph.PopDuration, 0.05f, 1.0f,
                   &m_Settings->Morph.PopDuration, "Relative unfurl duration for leaf buds.");
}

void BotanicalGrowthPanel::BuildTrellisSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Trellis-Guided Growth");
    AddHintLine(body, "Steers climbing branches toward a rectangular trellis surface grid using nearest-point attraction and tangent alignment.");

    AddFloatSlider(body, "Segment Length", m_Settings->Trellis.SegmentLength, 0.05f, 0.5f,
                   &m_Settings->Trellis.SegmentLength, "Step length for each climbing branch segment.");
    AddFloatSlider(body, "Attraction", m_Settings->Trellis.AttractionWeight, 0.0f, 2.0f,
                   &m_Settings->Trellis.AttractionWeight, "Nearest-point pull toward the trellis surface.");
    AddFloatSlider(body, "Tangent Align", m_Settings->Trellis.TangentAlignWeight, 0.0f, 2.0f,
                   &m_Settings->Trellis.TangentAlignWeight, "Alignment along the trellis upward climb axis.");
    AddFloatSlider(body, "Climb Stiffness", m_Settings->Trellis.ClimbStiffness, 0.0f, 0.95f,
                   &m_Settings->Trellis.ClimbStiffness, "Resistance against sudden turning per growth step.");
    AddFloatSlider(body, "Surface Offset", m_Settings->Trellis.TrellisOffset, 0.0f, 0.35f,
                   &m_Settings->Trellis.TrellisOffset, "Target clearance off the trellis plane.");
}

void BotanicalGrowthPanel::BuildBranchCollarSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Branch Collar Welding");
    AddHintLine(body, "Removes a trunk patch and stitches its rim onto a child branch ring via Hermite collar lofting.");

    AddFloatSlider(body, "Trunk Radius", m_Settings->Collar.TrunkRadius, 0.25f, 1.5f,
                   &m_Settings->Collar.TrunkRadius, "Base radius of the cylindrical trunk grid.");
    AddFloatSlider(body, "Branch Radius", m_Settings->Collar.BranchRadius, 0.08f, 0.6f,
                   &m_Settings->Collar.BranchRadius, "Radius of the welded child branch ring.");
    AddFloatSlider(body, "Branch Pitch", m_Settings->Collar.BranchPitchRadians, -0.8f, 0.8f,
                   &m_Settings->Collar.BranchPitchRadians, "Upward exit pitch angle in radians.");
    AddFloatSlider(body, "Collar Flare", m_Settings->Collar.CollarFlare, 0.0f, 0.45f,
                   &m_Settings->Collar.CollarFlare, "Outward swelling across the Hermite collar.");
    AddFloatSlider(body, "Tangent Scale", m_Settings->Collar.HermiteTangentScale, 0.15f, 1.25f,
                   &m_Settings->Collar.HermiteTangentScale, "Hermite endpoint tangent strength.");
}

void BotanicalGrowthPanel::BuildBarkSculptSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Procedural Bark Sculpting");
    AddHintLine(body, "Anchors root buttresses and helical vertical ribs once for analytic r(theta, y) evaluation.");

    AddFloatSlider(body, "Base Radius", m_Settings->Bark.BaseRadius, 0.2f, 1.2f,
                   &m_Settings->Bark.BaseRadius, "Unperturbed trunk base radius.");
    AddFloatSlider(body, "Buttress Amp", m_Settings->Bark.ButtressAmplitude, 0.0f, 0.8f,
                   &m_Settings->Bark.ButtressAmplitude, "Radial flare height of root buttress lobes.");
    AddFloatSlider(body, "Buttress Height", m_Settings->Bark.ButtressHeight, 0.25f, 3.0f,
                   &m_Settings->Bark.ButtressHeight, "Exponential decay height of root buttresses.");
    AddFloatSlider(body, "Rib Amplitude", m_Settings->Bark.RibAmplitude, 0.0f, 0.15f,
                   &m_Settings->Bark.RibAmplitude, "Height of smooth vertical bark ridges.");
    AddFloatSlider(body, "Rib Twist", m_Settings->Bark.RibTwist, -1.5f, 1.5f,
                   &m_Settings->Bark.RibTwist, "Helical twist rate along trunk height.");
    AddFloatSlider(body, "Furrow Depth", m_Settings->Bark.FurrowDepth, 0.0f, 0.12f,
                   &m_Settings->Bark.FurrowDepth, "Sharp valley indentation between ridges.");
}

void BotanicalGrowthPanel::BuildDifferentialGrowthSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Differential Growth Meshes");
    AddHintLine(body, "Expands edge rest lengths non-uniformly with spring, repulsion, smoothing, and anchor pinning.");

    AddFloatSlider(body, "Growth Rate", m_Settings->Differential.GrowthRate, 0.0f, 0.15f,
                   &m_Settings->Differential.GrowthRate, "Per-step edge rest-length expansion ratio.");
    AddFloatSlider(body, "Edge Bias", m_Settings->Differential.EdgeBias, 0.4f, 4.0f,
                   &m_Settings->Differential.EdgeBias, "Exponent concentrating growth near the outer rim.");
    AddFloatSlider(body, "Spring Stiff", m_Settings->Differential.SpringStiffness, 0.1f, 2.0f,
                   &m_Settings->Differential.SpringStiffness, "Rest-length restoration stiffness.");
    AddFloatSlider(body, "Repulsion", m_Settings->Differential.RepulsionStrength, 0.0f, 0.8f,
                   &m_Settings->Differential.RepulsionStrength, "Short-range pairwise vertex repulsion strength.");
    AddFloatSlider(body, "Smoothing", m_Settings->Differential.SmoothingStrength, 0.0f, 0.5f,
                   &m_Settings->Differential.SmoothingStrength, "Umbrella Laplacian smoothing weight.");
}

} // namespace GameEngine::BotanicalGrowth
