#include "ProcgenWorldsPanel.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "ProcgenWorldComponent.h"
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
#include "UndoRedo/IEditorCommand.h"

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

WorldSceneSpawnReport ExecuteWorldSpawn(WorldSpawnKind kind,
                                        const ProcgenWorldsSettings& settings,
                                        const WorldSceneOverrides& overrides,
                                        const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Procedural" / "ProcgenWorlds";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const WorldSceneSpawnReport report =
        (kind == WorldSpawnKind::SphericalPlanet)
            ? SpawnPlanetInWorld(*world, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform)
            : SpawnWorldMapInWorld(*world, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

void DestroyWorldRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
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

struct ProcgenWorldsPanel::GenerateWorldCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenWorldsPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    WorldSpawnKind OldKind = WorldSpawnKind::WorldMapTerrain;
    ProcgenWorldsSettings OldSettings{};
    WorldSceneOverrides OldOverrides{};
    bool HadOld = false;
    WorldSpawnKind NewKind = WorldSpawnKind::WorldMapTerrain;
    ProcgenWorldsSettings NewSettings{};
    WorldSceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override
    {
        return (NewKind == WorldSpawnKind::SphericalPlanet)
                   ? "Generate Procgen Planet"
                   : "Generate Procgen World Terrain";
    }
    std::string GetDescription() const override { return GetName(); }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyWorldRoot(world, OldRoot);
        const WorldSceneSpawnReport report = ExecuteWorldSpawn(NewKind, NewSettings, NewOverrides, RootTransform);
        SpawnedRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = SpawnedRoot;
            Panel->m_LastGeneratedKind = NewKind;
            Panel->m_LastGeneratedSettings = NewSettings;
            Panel->m_LastGeneratedOverrides = NewOverrides;
            Panel->m_HasLastGeneratedSnapshot = SpawnedRoot.IsValid();
            Panel->SetStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyWorldRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld)
        {
            const WorldSceneSpawnReport report = ExecuteWorldSpawn(OldKind, OldSettings, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            if (Alive.lock() && Panel)
            {
                Panel->m_LastGeneratedRoot = OldRoot;
                Panel->m_LastGeneratedKind = OldKind;
                Panel->m_LastGeneratedSettings = OldSettings;
                Panel->m_LastGeneratedOverrides = OldOverrides;
                Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
                Panel->SetStatus("Restored previous generated world.");
            }
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed generated world.");
        }
    }
};

struct ProcgenWorldsPanel::ClearWorldCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    ProcgenWorldsPanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    WorldSpawnKind SavedKind = WorldSpawnKind::WorldMapTerrain;
    ProcgenWorldsSettings SavedSettings{};
    WorldSceneOverrides SavedOverrides{};
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Procgen World"; }
    std::string GetDescription() const override { return "Clear Procgen World"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyWorldRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Cleared generated world from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate)
            return;
        const WorldSceneSpawnReport report = ExecuteWorldSpawn(SavedKind, SavedSettings, SavedOverrides, RootTransform);
        TargetRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = TargetRoot;
            Panel->m_LastGeneratedKind = SavedKind;
            Panel->m_LastGeneratedSettings = SavedSettings;
            Panel->m_LastGeneratedOverrides = SavedOverrides;
            Panel->m_HasLastGeneratedSnapshot = TargetRoot.IsValid();
            Panel->SetStatus("Restored cleared world.");
        }
    }
};

ProcgenWorldsPanel::ProcgenWorldsPanel()
    : AssetBoundDockPanel("Procgen Worlds", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<ProcgenWorldsSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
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
                       FindById<UIElement>("ProcgenWorldsContent"_sid).Get());

    if (auto* spawnBtn = FindById<Button>("ProcgenWorldsSpawnComponentButton"_sid).Get())
        spawnBtn->SetOnClick([this](UIEvent&) { SpawnComponentInScene(m_LastGeneratedKind); });

    if (auto* terrainButton = FindById<Button>("ProcgenWorldsGenerateTerrainButton"_sid).Get())
        terrainButton->SetOnClick([this](UIEvent&) { GenerateInScene(WorldSpawnKind::WorldMapTerrain); });

    if (auto* planetButton = FindById<Button>("ProcgenWorldsGeneratePlanetButton"_sid).Get())
        planetButton->SetOnClick([this](UIEvent&) { GenerateInScene(WorldSpawnKind::SphericalPlanet); });

    if (auto* clearButton = FindById<Button>("ProcgenWorldsClearButton"_sid).Get())
        clearButton->SetOnClick([this](UIEvent&) { ClearGenerated(); });

    if (auto* resetButton = FindById<Button>("ProcgenWorldsResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            ProcgenWorldsSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Restore Island and Ice Planet Settings", defaults);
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

void ProcgenWorldsPanel::SetStatus(const std::string& message)
{
    if (auto* statusLabel = FindById<Label>("ProcgenWorldsStatus"_sid).Get())
        statusLabel->SetText(message);
}

void ProcgenWorldsPanel::SpawnComponentInScene(WorldSpawnKind kind)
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
    world->AddComponent<Components::Name>(entity, Components::MakeName("Procedural World"));
    world->AddComponent<Components::Transform>(entity, Components::Transform{});
    const Components::ProcgenWorld comp = MakeWorldComponent(*m_Settings, kind, m_Overrides);
    world->AddComponent<Components::ProcgenWorld>(entity, comp);
    m_LastLiveEntity = entity;

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    Editor::EditorSceneCommands::Get().SelectEntity(entity);
    SetStatus("Spawned live Procedural World entity into active scene.");
}

ECS::EntityHandle ProcgenWorldsPanel::FindLiveEntity(ECS::World* world)
{
    if (!world)
        return {};
    if (m_LastLiveEntity.IsValid() && world->IsValid(m_LastLiveEntity) &&
        world->GetComponent<Components::ProcgenWorld>(m_LastLiveEntity))
        return m_LastLiveEntity;

    ECS::EntityHandle found{};
    world->Query<ECS::Read<Components::ProcgenWorld>>().Each(
        [&](ECS::EntityHandle entity, const Components::ProcgenWorld&) {
            if (!found.IsValid())
                found = entity;
        });
    m_LastLiveEntity = found;
    return found;
}

void ProcgenWorldsPanel::PushSettingsToLiveEntity(bool bumpRevision)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = FindLiveEntity(world);
    if (!world || !entity.IsValid())
        return;
    const auto* existing = world->GetComponent<Components::ProcgenWorld>(entity);
    if (!existing)
        return;
    const WorldSpawnKind kind = (existing->Mode == static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet))
                                    ? WorldSpawnKind::SphericalPlanet
                                    : WorldSpawnKind::WorldMapTerrain;
    Components::ProcgenWorld next = MakeWorldComponent(*m_Settings, kind, m_Overrides);
    next.CastsShadows = existing->CastsShadows;
    next.Revision = bumpRevision ? (existing->Revision + 1u) : existing->Revision;
    SanitizeWorldComponent(next);
    world->AddComponentImmediate(entity, next);
}

void ProcgenWorldsPanel::AutoRegenerateInPlace()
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
    DestroyWorldRoot(world, m_LastGeneratedRoot);
    const WorldSceneSpawnReport report = ExecuteWorldSpawn(m_LastGeneratedKind, *m_Settings, m_Overrides, rootTransform);
    m_LastGeneratedRoot = report.RootEntity;
    m_LastGeneratedSettings = *m_Settings;
    m_LastGeneratedOverrides = m_Overrides;
    m_HasLastGeneratedSnapshot = m_LastGeneratedRoot.IsValid();
    SetStatus(report.Summary);
    m_IsAutoRegenerating = false;
}

void ProcgenWorldsPanel::GenerateInScene(WorldSpawnKind kind)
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

    auto cmd = std::make_unique<GenerateWorldCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->OldRoot = oldRoot;
    cmd->RootTransform = rootTransform;
    cmd->OldKind = m_LastGeneratedKind;
    cmd->OldSettings = m_LastGeneratedSettings;
    cmd->OldOverrides = m_LastGeneratedOverrides;
    cmd->HadOld = hadOld;
    cmd->NewKind = kind;
    cmd->NewSettings = *m_Settings;
    cmd->NewOverrides = m_Overrides;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void ProcgenWorldsPanel::ClearGenerated()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
    {
        SetStatus("No generated world to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearWorldCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->TargetRoot = m_LastGeneratedRoot;
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
        cmd->RootTransform = *existingXf;
    cmd->SavedKind = m_LastGeneratedKind;
    cmd->SavedSettings = m_LastGeneratedSettings;
    cmd->SavedOverrides = m_LastGeneratedOverrides;
    cmd->CanRegenerate = m_HasLastGeneratedSnapshot;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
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
        PushSettingsToLiveEntity(true);
        AutoRegenerateInPlace();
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
    BuildSceneOutputSection(*fields);
    BuildBorderSection(*fields);
    BuildLabelSection(*fields);
    RefreshMetrics();
}

void ProcgenWorldsPanel::BuildSceneOutputSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Scene Output & Object Overrides");
    AddHintLine(body, "Leave slots empty to generate procedural biome-textured meshes. Assign Models, Prefabs, or Materials to replace landmarks, props, or surfaces.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Replace Previous World", "Replace the last generated world or planet in place instead of spawning another root.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ReplacePrevious = enabled; });
    }

    auto worldSizeRow = InspectorDrag::AddFloatSliderRow(
        &body, "World Size (m)", m_Overrides.WorldSizeMeters, 20.0f, 300.0f,
        [this](float v) { m_Overrides.WorldSizeMeters = v; },
        [this](float v) { m_Overrides.WorldSizeMeters = v; m_Overrides.Sanitize(); },
        "Horizontal span of the generated terrain map.");
    InspectorDrag::SetupLabelDragSlider(worldSizeRow.Label, worldSizeRow.Slider, nullptr, nullptr, m_Overrides.WorldSizeMeters);

    auto elevRow = InspectorDrag::AddFloatSliderRow(
        &body, "Elevation Height (m)", m_Overrides.ElevationScaleMeters, 4.0f, 80.0f,
        [this](float v) { m_Overrides.ElevationScaleMeters = v; },
        [this](float v) { m_Overrides.ElevationScaleMeters = v; m_Overrides.Sanitize(); },
        "Maximum terrain elevation height above zero.");
    InspectorDrag::SetupLabelDragSlider(elevRow.Label, elevRow.Slider, nullptr, nullptr, m_Overrides.ElevationScaleMeters);

    auto radiusRow = InspectorDrag::AddFloatSliderRow(
        &body, "Planet Radius (m)", m_Overrides.PlanetRadiusMeters, 4.0f, 100.0f,
        [this](float v) { m_Overrides.PlanetRadiusMeters = v; },
        [this](float v) { m_Overrides.PlanetRadiusMeters = v; m_Overrides.Sanitize(); },
        "Base radius of the generated spherical planet.");
    InspectorDrag::SetupLabelDragSlider(radiusRow.Label, radiusRow.Slider, nullptr, nullptr, m_Overrides.PlanetRadiusMeters);

    auto propCountRow = InspectorDrag::AddFloatSliderRow(
        &body, "Prop Count", static_cast<float>(m_Overrides.PropScatterCount), 0.0f, 200.0f,
        [this](float v) { m_Overrides.PropScatterCount = static_cast<int>(v + 0.5f); },
        [this](float v) { m_Overrides.PropScatterCount = static_cast<int>(v + 0.5f); m_Overrides.Sanitize(); },
        "Maximum biome prop instances scattered across terrain land cells.");
    InspectorDrag::SetupLabelDragSlider(propCountRow.Label, propCountRow.Slider, nullptr, nullptr, static_cast<float>(m_Overrides.PropScatterCount));

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    const std::vector<AssetType> objectTypes = {AssetType::Model, AssetType::Prefab};
    const std::vector<AssetType> materialTypes = {AssetType::Material};

    InspectorUI::AddAssetFieldRow(&body, "Region Landmark", m_Overrides.LandmarkAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.LandmarkAsset = g; },
                                  nullptr, "Optional Model or Prefab placed at each land region center.");
    InspectorUI::AddAssetFieldRow(&body, "Biome Prop", m_Overrides.BiomePropAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.BiomePropAsset = g; },
                                  nullptr, "Optional Model or Prefab scattered across land cells.");
    InspectorUI::AddAssetFieldRow(&body, "Land Material", m_Overrides.LandMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.LandMaterialAsset = g; },
                                  nullptr, "Optional Material override replacing the biome-textured land surface.");
    InspectorUI::AddAssetFieldRow(&body, "Water Material", m_Overrides.WaterMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.WaterMaterialAsset = g; },
                                  nullptr, "Optional Material override replacing the ocean surface.");

    auto scaleRow = InspectorDrag::AddFloatSliderRow(
        &body, "Replacement Scale", m_Overrides.ReplacementScale, 0.1f, 5.0f,
        [this](float v) { m_Overrides.ReplacementScale = v; },
        [this](float v) { m_Overrides.ReplacementScale = v; m_Overrides.Sanitize(); },
        "Uniform scale multiplier applied to replacement Models and Prefabs.");
    InspectorDrag::SetupLabelDragSlider(scaleRow.Label, scaleRow.Slider, nullptr, nullptr, m_Overrides.ReplacementScale);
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
            PushSettingsToLiveEntity(false);
            RefreshMetrics();
        }
    };
    auto onCommit = [this, memberPtr](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
        else
        {
            *memberPtr = value;
            PushSettingsToLiveEntity(true);
            AutoRegenerateInPlace();
        }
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
            PushSettingsToLiveEntity(false);
            RefreshMetrics();
        }
    };
    auto onCommit = [this, low, high, memberPtr](float value) {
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
            PushSettingsToLiveEntity(false);
            RefreshMetrics();
        }
    };
    auto onCommit = [this, low, high, memberPtr](float value) {
        const float clamped = std::clamp(value, static_cast<float>(low), static_cast<float>(high));
        const auto rounded = static_cast<std::uint32_t>(clamped + 0.5f);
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
}

void ProcgenWorldsPanel::BuildWorldMapSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "World Map Generation");
    AddHintLine(body, "Change the seed for a new coastline or adjust the number of rivers and regions.");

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
    AddHintLine(body, "Set the ocean coverage and ice caps. Increase subdivisions for a smoother horizon.");

    AddUIntSlider(body, "Seed", m_Settings->Planet.Seed, 1u, 9999u,
                  &m_Settings->Planet.Seed, "Deterministic 3D spherical noise seed.");
    AddIntSlider(body, "Subdivisions", m_Settings->Planet.Subdivisions, 0, 5,
                 &m_Settings->Planet.Subdivisions, "Icosphere subdivision level (3 = 642, 5 = 10,242 vertices).");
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
