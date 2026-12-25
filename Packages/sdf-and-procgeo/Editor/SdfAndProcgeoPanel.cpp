#include "SdfAndProcgeoPanel.h"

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
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

static_assert(std::is_trivially_copyable_v<SdfAndProcgeoSettings>,
              "SdfAndProcgeoSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("sdf-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

const char* SdfAndProcgeoModeLabel(SdfAndProcgeoMode mode)
{
    switch (mode)
    {
    case SdfAndProcgeoMode::SdfScene: return "Live SDF Scenes";
    case SdfAndProcgeoMode::RockFormation: return "Procedural Rock Formations";
    case SdfAndProcgeoMode::RoadJunction: return "Road Junction Meshing";
    case SdfAndProcgeoMode::BranchingSdf: return "Branching SDF Growth";
    case SdfAndProcgeoMode::OrganismGrowth: return "Genome Organism Growth";
    }
    return "Live SDF Scenes";
}

void SdfAndProcgeoSettings::Sanitize()
{
    Sdf.Sanitize();
    Rock.Sanitize();
    Road.Sanitize();
    Branch.Sanitize();
    Organism.Sanitize();
}

struct SdfAndProcgeoPanel::SettingsSnapshotState
{
    std::weak_ptr<SdfAndProcgeoSettings> Target;
    std::weak_ptr<bool> Alive;
    SdfAndProcgeoPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(SdfAndProcgeoSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(SdfAndProcgeoSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(SdfAndProcgeoSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(SdfAndProcgeoSettings));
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

SdfAndProcgeoPanel::SdfAndProcgeoPanel()
    : AssetBoundDockPanel("SDF & ProcGeo", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<SdfAndProcgeoSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
}

SdfAndProcgeoPanel::~SdfAndProcgeoPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void SdfAndProcgeoPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("SdfProcgeoScroll"_sid).Get(),
                       FindById<UIElement>("SdfProcgeoFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("SdfProcgeoResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            SdfAndProcgeoSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset SDF & ProcGeo Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void SdfAndProcgeoPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void SdfAndProcgeoPanel::BeginEdit(const std::string& label)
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

void SdfAndProcgeoPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void SdfAndProcgeoPanel::ApplyImmediateEdit(const std::string& label, const SdfAndProcgeoSettings& nextSettings)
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

void SdfAndProcgeoPanel::AddFloatSlider(UIElement& body,
                                        const std::string& label,
                                        float current,
                                        float low,
                                        float high,
                                        float* memberPtr,
                                        const char* tooltip)
{
    auto onPreview = [this, label, memberPtr](float value) {
        BeginEdit("SDF & ProcGeo: " + label);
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

void SdfAndProcgeoPanel::RefreshMetrics()
{
    const SdfAndProcgeoSettings& s = *m_Settings;
    switch (s.Mode)
    {
    case SdfAndProcgeoMode::SdfScene:
    {
        const SdfProgram program = BuildShowcaseSdfScene(s.Sdf.SmoothBlendK, s.Sdf.Scale);
        const SdfRayHit hit = SphereTraceSdf(
            program,
            Mathematics::Vector3(0.0f, 0.35f, 4.5f),
            Mathematics::Vector3(0.0f, -0.05f, -1.0f),
            s.Sdf);
        m_LastDiagnostics.PrimaryLine = "Records: " + std::to_string(program.Records.size()) +
            " | Valid: " + (program.IsValid() ? "Yes" : "No");
        m_LastDiagnostics.SecondaryLine = hit.Hit
            ? ("Hit dist: " + FormatFixed(hit.Distance, 3) + " | Mat: " + std::to_string(hit.MaterialId))
            : "Hit: Miss";
        m_LastDiagnostics.SummaryLine = "Raymarch Steps: " + std::to_string(hit.Steps);
        break;
    }
    case SdfAndProcgeoMode::RockFormation:
    {
        RockFormationSettings preview = s.Rock;
        preview.GridResolution = std::min(preview.GridResolution, 24u);
        const RockFormationResult res = GenerateRockFormation(preview);
        m_LastDiagnostics.PrimaryLine = "Stone: " + std::string(StoneTypeLabel(preview.Stone)) +
            " | Verts: " + std::to_string(res.Mesh.Vertices.size()) +
            " | Tris: " + std::to_string(res.Mesh.TriangleCount());
        m_LastDiagnostics.SecondaryLine = "Volume: " + FormatFixed(res.SignedVolume, 2) +
            " | Boundary Edges: " + std::to_string(res.Topology.BoundaryEdges);
        m_LastDiagnostics.SummaryLine = res.Topology.IsWatertight()
            ? "Topology: Watertight 2-Manifold"
            : "Topology: Open Edges Detected";
        break;
    }
    case SdfAndProcgeoMode::RoadJunction:
    {
        const RoadJunctionResult res = GenerateRoadJunction(s.Road);
        m_LastDiagnostics.PrimaryLine = "Arms: " + std::to_string(s.Road.ArmCount) +
            " | Polygon Verts: " + std::to_string(res.JunctionPolygon.size()) +
            " | Area: " + FormatFixed(res.PolygonArea, 1);
        m_LastDiagnostics.SecondaryLine = "Road Tris: " + std::to_string(res.RoadMesh.TriangleCount()) +
            " | Sidewalk Tris: " + std::to_string(res.SidewalkMesh.TriangleCount());
        m_LastDiagnostics.SummaryLine = "Kerb Curves: " + std::to_string(res.KerbCurves.size()) +
            " (Quadratic Bezier)";
        break;
    }
    case SdfAndProcgeoMode::BranchingSdf:
    {
        const BranchSkeleton skel = BuildBranchSkeleton(s.Branch);
        BranchEvalStats bruteStats;
        BranchEvalStats culledStats;
        const Mathematics::Vector3 sample(0.9f, 1.3f, 0.25f);
        const BranchEvalResult bRes = EvaluateBranchingSdfBruteForce(skel, sample, &bruteStats);
        const BranchEvalResult cRes = EvaluateBranchingSdfCulled(skel, sample, &culledStats);
        m_LastDiagnostics.PrimaryLine = "Segments: " + std::to_string(skel.Segments.size()) +
            " | Visited: " + std::to_string(culledStats.VisitedSegments) +
            " / " + std::to_string(bruteStats.VisitedSegments);
        m_LastDiagnostics.SecondaryLine = "Culled Subtrees: " + std::to_string(culledStats.CulledSubtrees) +
            " | Delta: " + FormatFixed(std::abs(bRes.Distance - cRes.Distance), 5);
        m_LastDiagnostics.SummaryLine = "Nearest Dist: " + FormatFixed(cRes.Distance, 3);
        break;
    }
    case SdfAndProcgeoMode::OrganismGrowth:
    {
        const OrganismResult res = GenerateOrganism(s.Organism);
        m_LastDiagnostics.PrimaryLine = "Archetype: " + std::string(OrganismArchetypeLabel(res.Genome.ResolvedArchetype)) +
            " | Joints: " + std::to_string(res.Diagnostics.JointCount) +
            " | Limbs: " + std::to_string(res.Diagnostics.LimbCount);
        m_LastDiagnostics.SecondaryLine = "Mesh Tris: " + std::to_string(res.Mesh.TriangleCount()) +
            " | Ground Verts: " + std::to_string(res.Diagnostics.GroundContactVertices);
        m_LastDiagnostics.SummaryLine = "Height: " + FormatFixed(res.Diagnostics.Bounds.Size().y, 2) +
            " | Gap: " + FormatFixed(res.Diagnostics.MinGroundGap, 4);
        break;
    }
    }

    if (auto* primary = FindById<Label>("SdfProcgeoMetricsPrimary"_sid).Get())
        primary->SetText(m_LastDiagnostics.PrimaryLine);
    if (auto* secondary = FindById<Label>("SdfProcgeoMetricsSecondary"_sid).Get())
        secondary->SetText(m_LastDiagnostics.SecondaryLine);
    if (auto* summary = FindById<Label>("SdfProcgeoMetricsSummary"_sid).Get())
        summary->SetText(m_LastDiagnostics.SummaryLine);
}

void SdfAndProcgeoPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("SdfProcgeoFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildModeSection(*fields);
    BuildSdfSection(*fields);
    BuildRockSection(*fields);
    BuildRoadSection(*fields);
    BuildBranchSection(*fields);
    BuildOrganismSection(*fields);
    RefreshMetrics();
}

void SdfAndProcgeoPanel::BuildModeSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Active Diagnostics");
    const std::vector<Dropdown::Option> options = {
        {"0", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::SdfScene))},
        {"1", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::RockFormation))},
        {"2", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::RoadJunction))},
        {"3", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::BranchingSdf))},
        {"4", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::OrganismGrowth))},
    };
    Dropdown* dropdown = InspectorUI::AddDropdownRow(
        &body, "Subsystem", options, static_cast<int>(m_Settings->Mode),
        "Select which procedural geometry subsystem reports live metrics.");
    if (dropdown)
    {
        dropdown->SetOnValueChanged([this](const std::string& value) {
            SdfAndProcgeoSettings next = *m_Settings;
            if (value == "0") next.Mode = SdfAndProcgeoMode::SdfScene;
            else if (value == "1") next.Mode = SdfAndProcgeoMode::RockFormation;
            else if (value == "2") next.Mode = SdfAndProcgeoMode::RoadJunction;
            else if (value == "3") next.Mode = SdfAndProcgeoMode::BranchingSdf;
            else if (value == "4") next.Mode = SdfAndProcgeoMode::OrganismGrowth;
            ApplyImmediateEdit("Switch SDF & ProcGeo Mode", next);
        });
    }
}

void SdfAndProcgeoPanel::BuildSdfSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Live Data-Driven SDF Scenes");
    AddHintLine(body, "Flat depth-first CSG bytecode evaluated by a fixed non-recursive stack machine.");
    AddFloatSlider(body, "Smooth Blend", m_Settings->Sdf.SmoothBlendK, 0.0f, 1.0f,
                   &m_Settings->Sdf.SmoothBlendK, "Smooth union blend radius k.");
    AddFloatSlider(body, "Scene Scale", m_Settings->Sdf.Scale, 0.5f, 2.5f,
                   &m_Settings->Sdf.Scale, "Uniform transform scale around the showcase CSG tree.");
    AddFloatSlider(body, "Hit Epsilon", m_Settings->Sdf.HitEpsilon, 0.0001f, 0.02f,
                   &m_Settings->Sdf.HitEpsilon, "Sphere-tracing surface hit threshold.");
}

void SdfAndProcgeoPanel::BuildRockSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Procedural Rock Formations");
    AddHintLine(body, "Plane-cut ellipsoids with stratified displacement clipped flat to terrain.");

    const std::vector<Dropdown::Option> stoneOptions = {
        {"0", std::string(StoneTypeLabel(StoneType::Granite))},
        {"1", std::string(StoneTypeLabel(StoneType::Sandstone))},
        {"2", std::string(StoneTypeLabel(StoneType::Limestone))},
    };
    Dropdown* stoneDropdown = InspectorUI::AddDropdownRow(
        &body, "Stone Type", stoneOptions, static_cast<int>(m_Settings->Rock.Stone),
        "Geological stratification profile.");
    if (stoneDropdown)
    {
        stoneDropdown->SetOnValueChanged([this](const std::string& value) {
            SdfAndProcgeoSettings next = *m_Settings;
            if (value == "0") next.Rock.Stone = StoneType::Granite;
            else if (value == "1") next.Rock.Stone = StoneType::Sandstone;
            else if (value == "2") next.Rock.Stone = StoneType::Limestone;
            ApplyImmediateEdit("Change Rock Stone Type", next);
        });
    }

    AddFloatSlider(body, "Base Radius", m_Settings->Rock.BaseRadius, 0.5f, 3.5f,
                   &m_Settings->Rock.BaseRadius, "Base boulder formation radius.");
    AddFloatSlider(body, "Displacement", m_Settings->Rock.DisplacementScale, 0.0f, 0.4f,
                   &m_Settings->Rock.DisplacementScale, "World-space rock stratification displacement.");
    AddFloatSlider(body, "Smooth Blend", m_Settings->Rock.SmoothBlend, 0.05f, 0.9f,
                   &m_Settings->Rock.SmoothBlend, "Smooth union blend between rock ellipsoid lobes.");
}

void SdfAndProcgeoPanel::BuildRoadSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Road Junction Meshing");
    AddHintLine(body, "Incident ribbon setback, quadratic Bezier kerb corners, and swept sidewalks.");

    auto onArmsPreview = [this](float value) {
        BeginEdit("SDF & ProcGeo: Junction Arms");
        const std::uint32_t count = std::clamp(static_cast<std::uint32_t>(value + 0.5f), 2u, 8u);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, count] { m_Settings->Road.ArmCount = count; });
        else
        {
            m_Settings->Road.ArmCount = count;
            RefreshMetrics();
        }
    };
    auto onArmsCommit = [this](float value) {
        const std::uint32_t count = std::clamp(static_cast<std::uint32_t>(value + 0.5f), 2u, 8u);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, count] { m_Settings->Road.ArmCount = count; });
        else
            m_Settings->Road.ArmCount = count;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto armsRow = InspectorDrag::AddFloatSliderRow(
        &body, "Arm Count", static_cast<float>(m_Settings->Road.ArmCount), 3.0f, 6.0f,
        onArmsPreview, onArmsCommit, "Number of incident road ribbons entering the junction.");
    InspectorDrag::SetupLabelDragSlider(armsRow.Label, armsRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->Road.ArmCount));

    AddFloatSlider(body, "Road Half Width", m_Settings->Road.RoadHalfWidth, 0.8f, 5.0f,
                   &m_Settings->Road.RoadHalfWidth, "Half width of each incident road ribbon.");
    AddFloatSlider(body, "Kerb Radius", m_Settings->Road.KerbRadius, 0.4f, 4.0f,
                   &m_Settings->Road.KerbRadius, "Minimum setback radius for Bezier kerb corners.");
    AddFloatSlider(body, "Sidewalk Width", m_Settings->Road.SidewalkWidth, 0.4f, 3.5f,
                   &m_Settings->Road.SidewalkWidth, "Swept sidewalk ribbon width.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Asymmetric", "Vary incident arm angle and road width.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->Road.Asymmetric))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                SdfAndProcgeoSettings next = *m_Settings;
                next.Road.Asymmetric = enabled;
                ApplyImmediateEdit("Toggle Asymmetric Junction", next);
            });
        }
    }
}

void SdfAndProcgeoPanel::BuildBranchSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Branching SDF Growth");
    AddHintLine(body, "Conservative subtree bounding spheres skip far branches with identical SDF results.");
    AddFloatSlider(body, "Trunk Length", m_Settings->Branch.TrunkLength, 0.6f, 3.5f,
                   &m_Settings->Branch.TrunkLength, "Length of primary stem segment.");
    AddFloatSlider(body, "Branch Angle", m_Settings->Branch.BranchAngleDeg, 15.0f, 75.0f,
                   &m_Settings->Branch.BranchAngleDeg, "Lateral branch divergence angle in degrees.");
    AddFloatSlider(body, "Smooth Blend", m_Settings->Branch.SmoothBlend, 0.0f, 0.25f,
                   &m_Settings->Branch.SmoothBlend, "Log-sum-exp smooth blend radius between branches.");
    AddFloatSlider(body, "Cup Depth", m_Settings->Branch.CupDepth, 0.0f, 1.0f,
                   &m_Settings->Branch.CupDepth, "Terminal bud cup recess depth.");
}

void SdfAndProcgeoPanel::BuildOrganismSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Genome-Driven Organism Growth");
    AddHintLine(body, "Seed -> species genome -> depth-bounded grammar -> grounded skinned mesh.");

    const std::vector<Dropdown::Option> archetypeOptions = {
        {"0", std::string(OrganismArchetypeLabel(OrganismArchetype::Auto))},
        {"1", std::string(OrganismArchetypeLabel(OrganismArchetype::Biped))},
        {"2", std::string(OrganismArchetypeLabel(OrganismArchetype::Quadruped))},
        {"3", std::string(OrganismArchetypeLabel(OrganismArchetype::Hexapod))},
        {"4", std::string(OrganismArchetypeLabel(OrganismArchetype::Radial))},
    };
    Dropdown* archDropdown = InspectorUI::AddDropdownRow(
        &body, "Archetype", archetypeOptions, static_cast<int>(m_Settings->Organism.Archetype),
        "Override or auto-select species body plan from seed.");
    if (archDropdown)
    {
        archDropdown->SetOnValueChanged([this](const std::string& value) {
            SdfAndProcgeoSettings next = *m_Settings;
            if (value == "0") next.Organism.Archetype = OrganismArchetype::Auto;
            else if (value == "1") next.Organism.Archetype = OrganismArchetype::Biped;
            else if (value == "2") next.Organism.Archetype = OrganismArchetype::Quadruped;
            else if (value == "3") next.Organism.Archetype = OrganismArchetype::Hexapod;
            else if (value == "4") next.Organism.Archetype = OrganismArchetype::Radial;
            ApplyImmediateEdit("Change Organism Archetype", next);
        });
    }

    AddFloatSlider(body, "Global Scale", m_Settings->Organism.GlobalScale, 0.4f, 2.5f,
                   &m_Settings->Organism.GlobalScale, "Uniform organism scale.");
    AddFloatSlider(body, "Limb Flex", m_Settings->Organism.LimbFlexBias, 0.0f, 1.0f,
                   &m_Settings->Organism.LimbFlexBias, "Articulated joint flexion bias.");
}

} // namespace GameEngine::SdfAndProcgeo
