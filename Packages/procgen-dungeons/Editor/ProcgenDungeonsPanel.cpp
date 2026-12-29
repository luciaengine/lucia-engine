#include "ProcgenDungeonsPanel.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "ProcgenDungeonComponent.h"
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
#include "UndoRedo/IEditorCommand.h"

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

DungeonSceneSpawnReport ExecuteDungeonSpawn(const ProcgenDungeonsSettings& settings,
                                            const DungeonSceneOverrides& overrides,
                                            const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Procedural" / "ProcgenDungeons";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const DungeonSceneSpawnReport report = SpawnDungeonInWorld(
        *world, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

void DestroyDungeonRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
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
        const bool isCommit = (kind == Editor::EditChangeKind::Commit);
        const bool isUndoRedo = (kind == Editor::EditChangeKind::UndoRedo);
        state.Panel->PushSettingsToLiveEntity(isCommit || isUndoRedo);
        state.Panel->RefreshMetrics();
        if (isCommit)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->AutoRegenerateInPlace();
            });
        }
        else if (isUndoRedo)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
        }
    }
};

struct ProcgenDungeonsPanel::GenerateDungeonCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenDungeonsPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    ProcgenDungeonsSettings OldSettings{};
    DungeonSceneOverrides OldOverrides{};
    bool HadOld = false;
    ProcgenDungeonsSettings NewSettings{};
    DungeonSceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Generate Procgen Dungeon"; }
    std::string GetDescription() const override { return "Generate Procgen Dungeon"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyDungeonRoot(world, OldRoot);
        const DungeonSceneSpawnReport report = ExecuteDungeonSpawn(NewSettings, NewOverrides, RootTransform);
        SpawnedRoot = report.RootEntity;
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
        DestroyDungeonRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld)
        {
            const DungeonSceneSpawnReport report = ExecuteDungeonSpawn(OldSettings, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            if (Alive.lock() && Panel)
            {
                Panel->m_LastGeneratedRoot = OldRoot;
                Panel->m_LastGeneratedSettings = OldSettings;
                Panel->m_LastGeneratedOverrides = OldOverrides;
                Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
                Panel->SetStatus("Restored previous dungeon.");
            }
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed generated dungeon.");
        }
    }
};

struct ProcgenDungeonsPanel::ClearDungeonCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenDungeonsPanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    ProcgenDungeonsSettings SavedSettings{};
    DungeonSceneOverrides SavedOverrides{};
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Procgen Dungeon"; }
    std::string GetDescription() const override { return "Clear Procgen Dungeon"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyDungeonRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Cleared generated dungeon from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate)
            return;
        const DungeonSceneSpawnReport report = ExecuteDungeonSpawn(SavedSettings, SavedOverrides, RootTransform);
        TargetRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = TargetRoot;
            Panel->m_LastGeneratedSettings = SavedSettings;
            Panel->m_LastGeneratedOverrides = SavedOverrides;
            Panel->m_HasLastGeneratedSnapshot = TargetRoot.IsValid();
            Panel->SetStatus("Restored cleared dungeon.");
        }
    }
};

ProcgenDungeonsPanel::ProcgenDungeonsPanel()
    : AssetBoundDockPanel("Procgen Dungeons", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<ProcgenDungeonsSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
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
                       FindById<UIElement>("ProcgenContent"_sid).Get());

    if (auto* spawnBtn = FindById<Button>("ProcgenSpawnComponentButton"_sid).Get())
        spawnBtn->SetOnClick([this](UIEvent&) { SpawnComponentInScene(); });

    if (auto* generateButton = FindById<Button>("ProcgenGenerateButton"_sid).Get())
        generateButton->SetOnClick([this](UIEvent&) { GenerateInScene(); });

    if (auto* clearButton = FindById<Button>("ProcgenClearButton"_sid).Get())
        clearButton->SetOnClick([this](UIEvent&) { ClearGenerated(); });

    if (auto* resetButton = FindById<Button>("ProcgenResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            ProcgenDungeonsSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Restore The Vault Settings", defaults);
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

void ProcgenDungeonsPanel::SetStatus(const std::string& message)
{
    if (auto* statusLabel = FindById<Label>("ProcgenStatus"_sid).Get())
        statusLabel->SetText(message);
}

void ProcgenDungeonsPanel::SpawnComponentInScene()
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    ECS::EntityHandle entity = world->CreateEntity();
    world->AddComponent<Components::Name>(entity, Components::MakeName("Procedural Dungeon"));
    world->AddComponent<Components::Transform>(entity, Components::Transform{});
    const Components::ProcgenDungeon comp = MakeDungeonComponent(
        *m_Settings, m_Overrides.TileSize, m_Overrides.WallHeight);
    world->AddComponent<Components::ProcgenDungeon>(entity, comp);
    m_LastLiveEntity = entity;

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    Editor::EditorSceneCommands::Get().SelectEntity(entity);
    SetStatus("Spawned live Procedural Dungeon entity into active scene.");
}

ECS::EntityHandle ProcgenDungeonsPanel::FindLiveEntity(ECS::World* world)
{
    if (!world)
        return {};
    if (m_LastLiveEntity.IsValid() && world->IsValid(m_LastLiveEntity) &&
        world->GetComponent<Components::ProcgenDungeon>(m_LastLiveEntity))
        return m_LastLiveEntity;

    ECS::EntityHandle found{};
    world->Query<ECS::Read<Components::ProcgenDungeon>>().Each(
        [&](ECS::EntityHandle entity, const Components::ProcgenDungeon&) {
            if (!found.IsValid())
                found = entity;
        });
    m_LastLiveEntity = found;
    return found;
}

void ProcgenDungeonsPanel::PushSettingsToLiveEntity(bool bumpRevision)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = FindLiveEntity(world);
    if (!world || !entity.IsValid())
        return;
    const auto* existing = world->GetComponent<Components::ProcgenDungeon>(entity);
    if (!existing)
        return;
    Components::ProcgenDungeon next = MakeDungeonComponent(
        *m_Settings, m_Overrides.TileSize, m_Overrides.WallHeight);
    next.CastsShadows = existing->CastsShadows;
    next.FloorThickness = existing->FloorThickness;
    next.Revision = bumpRevision ? (existing->Revision + 1u) : existing->Revision;
    SanitizeDungeonComponent(next);
    world->AddComponentImmediate(entity, next);
}

void ProcgenDungeonsPanel::AutoRegenerateInPlace()
{
    if (m_IsAutoRegenerating || !m_Overrides.ReplacePrevious)
        return;
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
        return;

    m_IsAutoRegenerating = true;
    Components::Transform rootTransform{};
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
        rootTransform = *existingXf;
    DestroyDungeonRoot(world, m_LastGeneratedRoot);
    const DungeonSceneSpawnReport report = ExecuteDungeonSpawn(*m_Settings, m_Overrides, rootTransform);
    m_LastGeneratedRoot = report.RootEntity;
    m_LastGeneratedSettings = *m_Settings;
    m_LastGeneratedOverrides = m_Overrides;
    m_HasLastGeneratedSnapshot = m_LastGeneratedRoot.IsValid();
    SetStatus(report.Summary);
    m_IsAutoRegenerating = false;
}

void ProcgenDungeonsPanel::GenerateInScene()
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

    auto cmd = std::make_unique<GenerateDungeonCommand>();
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

void ProcgenDungeonsPanel::ClearGenerated()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
    {
        SetStatus("No generated dungeon to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearDungeonCommand>();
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
        PushSettingsToLiveEntity(true);
        AutoRegenerateInPlace();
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
    BuildSceneOutputSection(*fields);
    BuildSolverSection(*fields);
    BuildPreviewSection(*fields);
    RefreshMetrics();
}

void ProcgenDungeonsPanel::BuildSceneOutputSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Scene Output & Object Overrides");
    AddHintLine(body, "Leave slots empty to generate procedural 3D meshes. Assign any Model, Prefab, or Material to replace tiles, doors, or markers.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Replace Previous Dungeon", "Replace the last generated dungeon in place instead of spawning another root.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ReplacePrevious = enabled; });
    }

    auto tileSizeRow = InspectorDrag::AddFloatSliderRow(
        &body, "Tile Size (m)", m_Overrides.TileSize, 1.0f, 8.0f,
        [this](float v) { m_Overrides.TileSize = v; },
        [this](float v) { m_Overrides.TileSize = v; m_Overrides.Sanitize(); },
        "World-space width and depth of each dungeon grid cell.");
    InspectorDrag::SetupLabelDragSlider(tileSizeRow.Label, tileSizeRow.Slider, nullptr, nullptr, m_Overrides.TileSize);

    auto wallHeightRow = InspectorDrag::AddFloatSliderRow(
        &body, "Wall Height (m)", m_Overrides.WallHeight, 1.5f, 10.0f,
        [this](float v) { m_Overrides.WallHeight = v; },
        [this](float v) { m_Overrides.WallHeight = v; m_Overrides.Sanitize(); },
        "Height of generated perimeter walls and door frames.");
    InspectorDrag::SetupLabelDragSlider(wallHeightRow.Label, wallHeightRow.Slider, nullptr, nullptr, m_Overrides.WallHeight);

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    const std::vector<AssetType> objectTypes = {AssetType::Model, AssetType::Prefab};
    const std::vector<AssetType> materialTypes = {AssetType::Material};

    InspectorUI::AddAssetFieldRow(&body, "Floor Tile", m_Overrides.FloorTileAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.FloorTileAsset = g; },
                                  nullptr, "Optional Model or Prefab spawned per walkable cell.");
    InspectorUI::AddAssetFieldRow(&body, "Wall Tile", m_Overrides.WallTileAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.WallTileAsset = g; },
                                  nullptr, "Optional Model or Prefab spawned per perimeter wall cell.");
    InspectorUI::AddAssetFieldRow(&body, "Door", m_Overrides.DoorAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.DoorAsset = g; },
                                  nullptr, "Optional Model or Prefab placed at each doorway.");
    InspectorUI::AddAssetFieldRow(&body, "Start Prop", m_Overrides.StartPropAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.StartPropAsset = g; },
                                  nullptr, "Optional Model or Prefab marking the start room.");
    InspectorUI::AddAssetFieldRow(&body, "End Prop", m_Overrides.EndPropAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.EndPropAsset = g; },
                                  nullptr, "Optional Model or Prefab marking the goal room.");
    InspectorUI::AddAssetFieldRow(&body, "Floor Material", m_Overrides.FloorMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.FloorMaterialAsset = g; },
                                  nullptr, "Optional Material override for dungeon floors.");
    InspectorUI::AddAssetFieldRow(&body, "Wall Material", m_Overrides.WallMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.WallMaterialAsset = g; },
                                  nullptr, "Optional Material override for dungeon walls.");

    auto scaleRow = InspectorDrag::AddFloatSliderRow(
        &body, "Replacement Scale", m_Overrides.ReplacementScale, 0.1f, 5.0f,
        [this](float v) { m_Overrides.ReplacementScale = v; },
        [this](float v) { m_Overrides.ReplacementScale = v; m_Overrides.Sanitize(); },
        "Uniform scale multiplier applied to replacement Models and Prefabs.");
    InspectorDrag::SetupLabelDragSlider(scaleRow.Label, scaleRow.Slider, nullptr, nullptr, m_Overrides.ReplacementScale);
}

void ProcgenDungeonsPanel::BuildDungeonSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Dungeon Generator");
    AddHintLine(body, "Choose a room layout or a cavern. Increase Loop Ratio for more routes between rooms.");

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
                PushSettingsToLiveEntity(false);
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr, low, high](float value) {
            const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
            else
            {
                *memberPtr = rounded;
                PushSettingsToLiveEntity(true);
                AutoRegenerateInPlace();
            }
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
            PushSettingsToLiveEntity(false);
            RefreshMetrics();
        }
    };
    auto onLoopCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->LoopEdgeRatio = value; });
        else
        {
            m_Settings->LoopEdgeRatio = value;
            PushSettingsToLiveEntity(true);
            AutoRegenerateInPlace();
        }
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
                PushSettingsToLiveEntity(false);
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr, low, high](float value) {
            const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, rounded] { *memberPtr = rounded; });
            else
            {
                *memberPtr = rounded;
                PushSettingsToLiveEntity(true);
                AutoRegenerateInPlace();
            }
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
