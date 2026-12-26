#include "ProcgenCitiesPanel.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/World.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>

namespace GameEngine::ProcgenCities
{
namespace
{

static_assert(std::is_trivially_copyable_v<CitySettings>,
              "CitySettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("procgen-cities-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

CitySceneSpawnReport ExecuteCitySpawn(const CitySettings& settings,
                                      const CitySceneOverrides& overrides,
                                      const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Procedural" / "ProcgenCities";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const CitySceneSpawnReport report = SpawnCityInWorld(
        *world, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

void DestroyCityRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

} // namespace

struct ProcgenCitiesPanel::SettingsSnapshotState
{
    std::weak_ptr<CitySettings> Target;
    std::weak_ptr<bool> Alive;
    ProcgenCitiesPanel* Panel = nullptr;

    static bool Capture(
        const SettingsSnapshotState& state,
        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(CitySettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(CitySettings));
        return true;
    }

    static bool Apply(
        const SettingsSnapshotState& state,
        const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(CitySettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(CitySettings));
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

struct ProcgenCitiesPanel::GenerateCityCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenCitiesPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    CitySettings OldSettings{};
    CitySceneOverrides OldOverrides{};
    bool HadOld = false;
    CitySettings NewSettings{};
    CitySceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Generate Procgen City"; }
    std::string GetDescription() const override { return "Generate Procgen City"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        const CitySceneSpawnReport report = ExecuteCitySpawn(NewSettings, NewOverrides, RootTransform);
        SpawnedRoot = report.RootEntity;
        if (!SpawnedRoot.IsValid())
        {
            if (Alive.lock() && Panel)
                Panel->SetStatus(report.Summary);
            return;
        }
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyCityRoot(world, OldRoot);
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = SpawnedRoot;
            Panel->m_LastGeneratedSettings = NewSettings;
            Panel->m_LastGeneratedOverrides = NewOverrides;
            Panel->m_HasLastGeneratedSnapshot = SpawnedRoot.IsValid();
            Panel->SetStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!SpawnedRoot.IsValid())
            return;
        DestroyCityRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld)
        {
            const CitySceneSpawnReport report = ExecuteCitySpawn(OldSettings, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            if (Alive.lock() && Panel)
            {
                Panel->m_LastGeneratedRoot = OldRoot;
                Panel->m_LastGeneratedSettings = OldSettings;
                Panel->m_LastGeneratedOverrides = OldOverrides;
                Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
                Panel->SetStatus("Restored previous city.");
            }
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed generated city.");
        }
    }
};

struct ProcgenCitiesPanel::ClearCityCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenCitiesPanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    CitySettings SavedSettings{};
    CitySceneOverrides SavedOverrides{};
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Procgen City"; }
    std::string GetDescription() const override { return "Clear Procgen City"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyCityRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Cleared generated city from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate)
            return;
        const CitySceneSpawnReport report = ExecuteCitySpawn(SavedSettings, SavedOverrides, RootTransform);
        TargetRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = TargetRoot;
            Panel->m_LastGeneratedSettings = SavedSettings;
            Panel->m_LastGeneratedOverrides = SavedOverrides;
            Panel->m_HasLastGeneratedSnapshot = TargetRoot.IsValid();
            Panel->SetStatus("Restored cleared city.");
        }
    }
};

ProcgenCitiesPanel::ProcgenCitiesPanel()
    : AssetBoundDockPanel("Procgen Cities", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<CitySettings>(DowntownSample())),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
}

ProcgenCitiesPanel::~ProcgenCitiesPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void ProcgenCitiesPanel::OnLayoutBound()
{
    MountScrollContent(
        FindById<ScrollView>("ProcgenCitiesScroll"_sid).Get(),
        FindById<UIElement>("ProcgenCitiesContent"_sid).Get());

    if (auto* generateButton = FindById<Button>("ProcgenCitiesGenerateButton"_sid).Get())
        generateButton->SetOnClick([this](UIEvent&) { GenerateInScene(); });

    if (auto* clearButton = FindById<Button>("ProcgenCitiesClearButton"_sid).Get())
        clearButton->SetOnClick([this](UIEvent&) { ClearGenerated(); });

    if (auto* resetButton = FindById<Button>("ProcgenCitiesResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            CitySettings defaults = DowntownSample();
            defaults.Sanitize();
            ApplyImmediateEdit("Restore Downtown Settings", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void ProcgenCitiesPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void ProcgenCitiesPanel::SetStatus(const std::string& message)
{
    if (auto* statusLabel = FindById<Label>("ProcgenCitiesStatus"_sid).Get())
        statusLabel->SetText(message);
}

void ProcgenCitiesPanel::GenerateInScene()
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    Components::Transform rootTransform{};
    ECS::EntityHandle oldRoot{};
    bool hadOld = false;
    if (m_Overrides.ReplacePrevious && m_LastGeneratedRoot.IsValid() && world->IsValid(m_LastGeneratedRoot))
    {
        if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
            rootTransform = *existingXf;
        oldRoot = m_LastGeneratedRoot;
        hadOld = m_HasLastGeneratedSnapshot;
    }

    auto cmd = std::make_unique<GenerateCityCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->OldRoot = oldRoot;
    cmd->RootTransform = rootTransform;
    cmd->OldSettings = m_LastGeneratedSettings;
    cmd->OldOverrides = m_LastGeneratedOverrides;
    cmd->HadOld = hadOld;
    cmd->NewSettings = *m_Settings;
    cmd->NewOverrides = m_Overrides;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void ProcgenCitiesPanel::ClearGenerated()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
    {
        SetStatus("No generated city to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearCityCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->TargetRoot = m_LastGeneratedRoot;
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
        cmd->RootTransform = *existingXf;
    cmd->SavedSettings = m_LastGeneratedSettings;
    cmd->SavedOverrides = m_LastGeneratedOverrides;
    cmd->CanRegenerate = m_HasLastGeneratedSnapshot;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void ProcgenCitiesPanel::BeginEdit(const std::string& label)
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

void ProcgenCitiesPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void ProcgenCitiesPanel::ApplyImmediateEdit(const std::string& label, const CitySettings& nextSettings)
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

void ProcgenCitiesPanel::AddFloatSlider(
    UIElement& body,
    const std::string& label,
    float current,
    float low,
    float high,
    float* memberPtr,
    const char* tooltip)
{
    auto onPreview = [this, label, memberPtr](float value) {
        BeginEdit("Procgen Cities: " + label);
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

void ProcgenCitiesPanel::AddIntSlider(
    UIElement& body,
    const std::string& label,
    int current,
    int low,
    int high,
    int* memberPtr,
    const char* tooltip)
{
    auto onPreview = [this, label, memberPtr, low, high](float value) {
        BeginEdit("Procgen Cities: " + label);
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
}

void ProcgenCitiesPanel::RefreshMetrics()
{
    const CityGenerationResult preview = GenerateCityPipeline(*m_Settings);
    m_LastMetrics = preview.Metrics;

    if (!m_LastMetrics.Buildings)
        SetStatus("No buildings fit. Reduce lot width or setbacks, or restore the sample.");
    else
        SetStatus(std::to_string(m_LastMetrics.Buildings) + " buildings planned. Generate City to update the scene.");

    if (auto* roadsLabel = FindById<Label>("ProcgenCitiesMetricsRoads"_sid).Get())
    {
        roadsLabel->SetText(
            "Roads: " + std::to_string(m_LastMetrics.RoadSegments) + " segments, " +
            std::to_string(m_LastMetrics.Intersections) + " intersections (" +
            std::to_string(m_LastMetrics.RoadNodes) + " nodes)");
    }

    if (auto* blocksLabel = FindById<Label>("ProcgenCitiesMetricsBlocks"_sid).Get())
    {
        blocksLabel->SetText(
            "Urban: " + std::to_string(m_LastMetrics.Blocks) + " blocks, " +
            std::to_string(m_LastMetrics.Lots) + " lots, " +
            std::to_string(m_LastMetrics.Buildings) + " buildings (" +
            std::to_string(m_LastMetrics.BuildingTriangles) + " tris)");
    }

    if (auto* lanesLabel = FindById<Label>("ProcgenCitiesMetricsLanes"_sid).Get())
    {
        lanesLabel->SetText(
            "Lanes: " + std::to_string(m_LastMetrics.Lanes) + " lanes, " +
            std::to_string(m_LastMetrics.TurnConnectors) + " connectors, " +
            std::to_string(m_LastMetrics.Crosswalks) + " crosswalks");
    }

    if (auto* geoLabel = FindById<Label>("ProcgenCitiesMetricsGeometry"_sid).Get())
    {
        geoLabel->SetText(
            "Grid & Assembly: " + std::to_string(m_LastMetrics.QuadGridFaces) +
            " quads (err " + FormatFixed(m_LastMetrics.QuadMeanAngleErrorDeg, 1) + " deg), " +
            std::to_string(m_LastMetrics.ModularPieces) + " modules");
    }
}

void ProcgenCitiesPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("ProcgenCitiesFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildRoadSection(*fields);
    BuildBlockLotSection(*fields);
    BuildBuildingSection(*fields);
    BuildSceneOutputSection(*fields);
    BuildLaneSection(*fields);
    BuildQuadGridSection(*fields);
    BuildModularSection(*fields);
    RefreshMetrics();
}

void ProcgenCitiesPanel::BuildSceneOutputSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Scene Output & Object Overrides");
    AddHintLine(body, "Leave slots empty to generate procedural 3D meshes. Assign any Model, Prefab, or Material to replace generated objects.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Replace Previous City", "Replace the last generated city in place instead of spawning another root.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ReplacePrevious = enabled; });
    }

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    const std::vector<AssetType> objectTypes = {AssetType::Model, AssetType::Prefab};
    const std::vector<AssetType> materialTypes = {AssetType::Material};

    InspectorUI::AddAssetFieldRow(&body, "Commercial Building", m_Overrides.CommercialBuildingAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.CommercialBuildingAsset = g; },
                                  nullptr, "Model or Prefab used in place of generated commercial buildings.");
    InspectorUI::AddAssetFieldRow(&body, "Residential Building", m_Overrides.ResidentialBuildingAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.ResidentialBuildingAsset = g; },
                                  nullptr, "Model or Prefab used in place of generated residential buildings.");
    InspectorUI::AddAssetFieldRow(&body, "Park Prop", m_Overrides.ParkPropAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.ParkPropAsset = g; },
                                  nullptr, "Optional Model or Prefab placed at the center of each park block.");
    InspectorUI::AddAssetFieldRow(&body, "Road Material", m_Overrides.RoadMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.RoadMaterialAsset = g; },
                                  nullptr, "Optional Material override for the generated road network.");
    InspectorUI::AddAssetFieldRow(&body, "Building Material", m_Overrides.BuildingMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.BuildingMaterialAsset = g; },
                                  nullptr, "Optional Material override applied to generated buildings.");

    auto scaleRow = InspectorDrag::AddFloatSliderRow(
        &body, "Replacement Scale", m_Overrides.ReplacementScale, 0.1f, 5.0f,
        [this](float v) { m_Overrides.ReplacementScale = v; },
        [this](float v) { m_Overrides.ReplacementScale = v; m_Overrides.Sanitize(); },
        "Uniform scale multiplier applied to replacement Models and Prefabs.");
    InspectorDrag::SetupLabelDragSlider(scaleRow.Label, scaleRow.Slider, nullptr, nullptr, m_Overrides.ReplacementScale);

    auto maxBldgRow = InspectorDrag::AddFloatSliderRow(
        &body, "Max Buildings", static_cast<float>(m_Overrides.MaxBuildings), 10.0f, 200.0f,
        [this](float v) { m_Overrides.MaxBuildings = static_cast<int>(v + 0.5f); },
        [this](float v) { m_Overrides.MaxBuildings = static_cast<int>(v + 0.5f); m_Overrides.Sanitize(); },
        "Maximum number of buildings spawned into the scene.");
    InspectorDrag::SetupLabelDragSlider(maxBldgRow.Label, maxBldgRow.Slider, nullptr, nullptr, static_cast<float>(m_Overrides.MaxBuildings));
}

void ProcgenCitiesPanel::BuildRoadSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Street Layout");
    AddHintLine(body, "Increase Radial Blend to bend the grid around the city center.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Race Circuit", "Connect four streets to a closed course around the city.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->RaceCircuit))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                CitySettings next = *m_Settings;
                next.RaceCircuit = enabled;
                ApplyImmediateEdit("Toggle Race Circuit", next);
            });
        }
    }
    AddFloatSlider(body, "World Radius", m_Settings->Roads.WorldRadius, 40.0f, 220.0f,
                   &m_Settings->Roads.WorldRadius, "Outer radius for street growth and density falloff.");
    AddFloatSlider(body, "Grid Angle", m_Settings->Roads.GridAngleDegrees, -90.0f, 90.0f,
                   &m_Settings->Roads.GridAngleDegrees, "Primary arterial orientation in degrees.");
    AddFloatSlider(body, "Radial Blend", m_Settings->Roads.RadialBlend, 0.0f, 1.0f,
                   &m_Settings->Roads.RadialBlend, "Blend weight between orthogonal grid and radial field.");
    AddFloatSlider(body, "Highway Spacing", m_Settings->Roads.HighwaySpacing, 24.0f, 96.0f,
                   &m_Settings->Roads.HighwaySpacing, "Spacing between primary arterial corridors.");
    AddFloatSlider(body, "Local Spacing", m_Settings->Roads.LocalSpacing, 12.0f, 48.0f,
                   &m_Settings->Roads.LocalSpacing, "Spacing between local residential streets.");
    AddFloatSlider(body, "Snap Radius", m_Settings->Roads.SnapRadius, 1.5f, 12.0f,
                   &m_Settings->Roads.SnapRadius, "Merge radius for snapping nearby road intersections.");
    AddFloatSlider(body, "Max Slope", m_Settings->Roads.MaxSlope, 0.1f, 1.0f,
                   &m_Settings->Roads.MaxSlope, "Maximum terrain rise-over-run permitted for road growth.");
}

void ProcgenCitiesPanel::BuildBlockLotSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Blocks and Lots");
    AddHintLine(body, "Lots need enough frontage for a building and both side setbacks.");

    AddFloatSlider(body, "Front Setback", m_Settings->Lots.SetbackFront, 0.0f, 8.0f,
                   &m_Settings->Lots.SetbackFront, "Setback distance from the inset street edge.");
    AddFloatSlider(body, "Side Setback", m_Settings->Lots.SetbackSide, 0.0f, 6.0f,
                   &m_Settings->Lots.SetbackSide, "Minimum lateral gap between adjacent building lots.");
    AddFloatSlider(body, "Min Lot Width", m_Settings->Lots.MinLotWidth, 4.0f, 20.0f,
                   &m_Settings->Lots.MinLotWidth, "Minimum frontage width of a packed parcel.");
    AddFloatSlider(body, "Max Lot Width", m_Settings->Lots.MaxLotWidth, 8.0f, 36.0f,
                   &m_Settings->Lots.MaxLotWidth, "Maximum frontage width of a packed parcel.");
    AddFloatSlider(body, "Commercial Ratio", m_Settings->Lots.CommercialRadiusRatio, 0.1f, 1.0f,
                   &m_Settings->Lots.CommercialRadiusRatio, "Normalized radius assigned to commercial zoning.");
}

void ProcgenCitiesPanel::BuildLaneSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Lane Graph");
    AddHintLine(body, "Synthesizes directed lanes, junction turn connectors, stop bars, and crosswalk markers.");

    AddFloatSlider(body, "Lane Width", m_Settings->Lanes.LaneWidth, 2.2f, 5.0f,
                   &m_Settings->Lanes.LaneWidth, "Lateral width of each traffic lane.");
    AddIntSlider(body, "Highway Lanes", m_Settings->Lanes.HighwayLanesPerDirection, 1, 4,
                 &m_Settings->Lanes.HighwayLanesPerDirection, "Directed lanes per side on arterial roads.");
    AddIntSlider(body, "Local Lanes", m_Settings->Lanes.LocalLanesPerDirection, 1, 3,
                 &m_Settings->Lanes.LocalLanesPerDirection, "Directed lanes per side on local streets.");
    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Right-Hand Traffic", "Flip driving lane offset side across road centerlines.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->Lanes.RightHandTraffic))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                CitySettings next = *m_Settings;
                next.Lanes.RightHandTraffic = enabled;
                ApplyImmediateEdit("Toggle Traffic Side", next);
            });
        }
    }
}

void ProcgenCitiesPanel::BuildBuildingSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Building Grammar");
    AddHintLine(body, "Set floor heights, window spacing and roof shapes. Each window has a recessed room.");

    AddFloatSlider(body, "Floor Height", m_Settings->Buildings.FloorHeight, 2.4f, 5.0f,
                   &m_Settings->Buildings.FloorHeight, "Story height for upper shaft and crown floors.");
    AddFloatSlider(body, "Bay Width", m_Settings->Buildings.BayWidth, 1.8f, 6.0f,
                   &m_Settings->Buildings.BayWidth, "Target horizontal bay rhythm along each facade.");
    AddFloatSlider(body, "Podium Setback", m_Settings->Buildings.PodiumSetback, 0.0f, 2.5f,
                   &m_Settings->Buildings.PodiumSetback, "Horizontal setback from podium to tower shaft.");
    AddFloatSlider(body, "Crown Setback", m_Settings->Buildings.CrownSetback, 0.0f, 3.0f,
                   &m_Settings->Buildings.CrownSetback, "Additional upper setback applied to crown floors.");
    AddIntSlider(body, "Commercial Max", m_Settings->Buildings.CommercialMaxFloors, 2, 24,
                 &m_Settings->Buildings.CommercialMaxFloors, "Upper floor count bound for commercial lots.");
    AddIntSlider(body, "Residential Max", m_Settings->Buildings.ResidentialMaxFloors, 1, 12,
                 &m_Settings->Buildings.ResidentialMaxFloors, "Upper floor count bound for residential lots.");
    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Roof Variety", "Allow gabled and hipped roofs on residential buildings.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->Buildings.EnableRoofVariety))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                CitySettings next = *m_Settings;
                next.Buildings.EnableRoofVariety = enabled;
                ApplyImmediateEdit("Toggle Roof Variety", next);
            });
        }
    }
}

void ProcgenCitiesPanel::BuildQuadGridSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Irregular Quad Grid");
    AddHintLine(body, "Hex-ring triangulation, random pair merging, all-quad refinement, and Laplacian/edge relaxation.");

    AddIntSlider(body, "Ring Count", m_Settings->QuadGrid.RingCount, 1, 8,
                 &m_Settings->QuadGrid.RingCount, "Number of concentric hexagonal rings.");
    AddFloatSlider(body, "Pair Merge Prob", m_Settings->QuadGrid.PairMergeProbability, 0.0f, 1.0f,
                   &m_Settings->QuadGrid.PairMergeProbability, "Probability of merging adjacent triangles into quads.");
    AddIntSlider(body, "Relax Iterations", m_Settings->QuadGrid.RelaxationIterations, 0, 80,
                 &m_Settings->QuadGrid.RelaxationIterations, "Iterations of combined Laplacian and edge-length relaxation.");
    AddFloatSlider(body, "Laplacian Weight", m_Settings->QuadGrid.LaplacianWeight, 0.0f, 1.0f,
                   &m_Settings->QuadGrid.LaplacianWeight, "Strength of vertex smoothing toward neighbor averages.");
    AddFloatSlider(body, "Edge Weight", m_Settings->QuadGrid.EdgeLengthWeight, 0.0f, 1.0f,
                   &m_Settings->QuadGrid.EdgeLengthWeight, "Strength of spring pull toward mean edge length.");
}

void ProcgenCitiesPanel::BuildModularSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Modular Voxel Assembly");
    AddHintLine(body, "Recursive weighted-random voxel assembly snapping typed connector markers with collision checks.");

    AddIntSlider(body, "Max Depth", m_Settings->Modular.MaxDepth, 1, 12,
                 &m_Settings->Modular.MaxDepth, "Maximum recursive socket expansion depth.");
    AddIntSlider(body, "Max Pieces", m_Settings->Modular.MaxPieces, 1, 180,
                 &m_Settings->Modular.MaxPieces, "Maximum total modular voxel pieces placed.");
    AddIntSlider(body, "Bounds Radius", m_Settings->Modular.BoundsHalfExtentX, 2, 24,
                 &m_Settings->Modular.BoundsHalfExtentX, "Horizontal X assembly volume half-extent in voxels.");
    AddIntSlider(body, "Bounds Height", m_Settings->Modular.BoundsMaxY, 2, 24,
                 &m_Settings->Modular.BoundsMaxY, "Maximum assembly elevation in voxels.");
    AddFloatSlider(body, "Termination Bias", m_Settings->Modular.TerminationBias, 0.0f, 0.9f,
                   &m_Settings->Modular.TerminationBias, "Bias toward placing roof cap terminators on open sockets.");
}

} // namespace GameEngine::ProcgenCities
