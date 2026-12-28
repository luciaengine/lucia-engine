#include "VoxelWorldPanel.h"

#include "VoxelWorldComponent.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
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

namespace GameEngine::VoxelWorld
{
namespace
{

static_assert(std::is_trivially_copyable_v<VoxelWorldSettings>,
              "VoxelWorldSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("voxel-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

VoxelSceneSpawnReport ExecuteVoxelSpawn(const VoxelWorldSettings& settings,
                                        const VoxelSceneOverrides& overrides,
                                        const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "VoxelWorld";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const VoxelSceneSpawnReport report = SpawnVoxelWorldInWorld(
        *world, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

void DestroyVoxelRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

} // namespace

struct VoxelWorldPanel::SettingsSnapshotState
{
    std::weak_ptr<VoxelWorldSettings> Target;
    std::weak_ptr<bool> Alive;
    VoxelWorldPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(VoxelWorldSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(VoxelWorldSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(VoxelWorldSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(VoxelWorldSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RebuildChunkState();
        if (kind == Editor::EditChangeKind::UndoRedo)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
        }
    }
};

struct VoxelWorldPanel::SpawnVoxelVolumeCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    VoxelWorldPanel* Panel = nullptr;
    Components::VoxelWorldVolume InitialVolume{};
    ECS::EntityHandle Created{};

    const char* GetName() const override { return "Spawn Voxel World Volume"; }
    std::string GetDescription() const override { return "Spawn Voxel World Volume"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;

        Created = world->CreateEntity();
        world->AddComponent<Components::Name>(Created, Components::MakeName("Voxel World Volume"));
        world->AddComponent<Components::Transform>(
            Created,
            Components::Transform::FromTRS(
                Mathematics::WorldPosition{},
                Mathematics::Quaternion::Identity(),
                Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        Components::VoxelWorldVolume volume = InitialVolume;
        Components::SanitizeVoxelWorldVolume(volume);
        world->AddComponent<Components::VoxelWorldVolume>(Created, volume);

        Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        Editor::EditorSceneCommands::Get().SelectEntity(Created);
        if (Alive.lock() && Panel)
            Panel->SetStatus("Spawned Voxel World Volume entity in scene.");
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world || !Created.IsValid() || !world->IsValid(Created))
            return;
        world->DestroyEntity(Created);
        Created = {};
        Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        if (Alive.lock() && Panel)
            Panel->SetStatus("Removed Voxel World Volume entity.");
    }
};

struct VoxelWorldPanel::GenerateVoxelCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    VoxelWorldPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    VoxelWorldSettings OldSettings{};
    VoxelSceneOverrides OldOverrides{};
    bool HadOld = false;
    VoxelWorldSettings NewSettings{};
    VoxelSceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Generate Voxel World"; }
    std::string GetDescription() const override { return "Generate Voxel World"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyVoxelRoot(world, OldRoot);
        const VoxelSceneSpawnReport report = ExecuteVoxelSpawn(NewSettings, NewOverrides, RootTransform);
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
        DestroyVoxelRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld)
        {
            const VoxelSceneSpawnReport report = ExecuteVoxelSpawn(OldSettings, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            if (Alive.lock() && Panel)
            {
                Panel->m_LastGeneratedRoot = OldRoot;
                Panel->m_LastGeneratedSettings = OldSettings;
                Panel->m_LastGeneratedOverrides = OldOverrides;
                Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
                Panel->SetStatus("Restored previous voxel world.");
            }
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed generated voxel world.");
        }
    }
};

struct VoxelWorldPanel::ClearVoxelCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    VoxelWorldPanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    VoxelWorldSettings SavedSettings{};
    VoxelSceneOverrides SavedOverrides{};
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Voxel World"; }
    std::string GetDescription() const override { return "Clear Voxel World"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyVoxelRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Cleared generated voxel world from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate)
            return;
        const VoxelSceneSpawnReport report = ExecuteVoxelSpawn(SavedSettings, SavedOverrides, RootTransform);
        TargetRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = TargetRoot;
            Panel->m_LastGeneratedSettings = SavedSettings;
            Panel->m_LastGeneratedOverrides = SavedOverrides;
            Panel->m_HasLastGeneratedSnapshot = TargetRoot.IsValid();
            Panel->SetStatus("Restored cleared voxel world.");
        }
    }
};

VoxelWorldPanel::VoxelWorldPanel()
    : AssetBoundDockPanel("Voxel World", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<VoxelWorldSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    RebuildChunkState();
}

VoxelWorldPanel::~VoxelWorldPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void VoxelWorldPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("VoxelScroll"_sid).Get(),
                       FindById<UIElement>("VoxelFields"_sid).Get());

    if (auto* spawnVolumeButton = FindById<Button>("VoxelSpawnVolumeButton"_sid).Get())
        spawnVolumeButton->SetOnClick([this](UIEvent&) { SpawnVoxelVolumeInScene(); });

    if (auto* generateButton = FindById<Button>("VoxelGenerateButton"_sid).Get())
        generateButton->SetOnClick([this](UIEvent&) { GenerateInScene(); });

    if (auto* exportButton = FindById<Button>("VoxelExportButton"_sid).Get())
        exportButton->SetOnClick([this](UIEvent&) { ExportSparseVolume(); });

    if (auto* clearButton = FindById<Button>("VoxelClearButton"_sid).Get())
        clearButton->SetOnClick([this](UIEvent&) { ClearGenerated(); });

    if (auto* regenButton = FindById<Button>("VoxelRegenerateButton"_sid).Get())
        regenButton->SetOnClick([this](UIEvent&) { RebuildChunkState(); });

    if (auto* svtButton = FindById<Button>("VoxelRebuildSvtButton"_sid).Get())
    {
        svtButton->SetOnClick([this](UIEvent&) {
            RebuildSvt();
            RefreshMetricsUi();
        });
    }

    if (auto* raysButton = FindById<Button>("VoxelCastRaysButton"_sid).Get())
    {
        raysButton->SetOnClick([this](UIEvent&) {
            CastTestRays();
            RefreshMetricsUi();
        });
    }

    if (auto* resetButton = FindById<Button>("VoxelResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            VoxelWorldSettings defaults;
            defaults.Sanitize();
            m_Overrides = {};
            m_Overrides.Sanitize();
            ApplyImmediateEdit("Reset Voxel World Defaults", defaults, true);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void VoxelWorldPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void VoxelWorldPanel::SetStatus(const std::string& message)
{
    if (auto* statusLabel = FindById<Label>("VoxelSceneStatus"_sid).Get())
        statusLabel->SetText(message);
}

void VoxelWorldPanel::SpawnVoxelVolumeInScene()
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();

    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    auto cmd = std::make_unique<SpawnVoxelVolumeCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->InitialVolume.Seed = m_Settings->BiomeSeed;
    cmd->InitialVolume.VoxelScale = m_Overrides.VoxelScale;
    cmd->InitialVolume.GreedyMeshing = (m_Settings->ActiveRemeshMode == RemeshMode::GreedyVoxel);
    Components::SanitizeVoxelWorldVolume(cmd->InitialVolume);

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void VoxelWorldPanel::GenerateInScene()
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

    auto cmd = std::make_unique<GenerateVoxelCommand>();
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

void VoxelWorldPanel::ExportSparseVolume()
{
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "VoxelWorld";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const std::filesystem::path written = ExportSparseVolumeAsset(
        m_ActiveChunk, m_Settings->BiomeSeed, outDir, registerAssets);
    if (written.empty())
        SetStatus("Failed to export .lsv8 sparse volume.");
    else
        SetStatus("Exported sparse volume: " + written.filename().string());
}

void VoxelWorldPanel::ClearGenerated()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
    {
        SetStatus("No generated voxel world to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearVoxelCommand>();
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

void VoxelWorldPanel::BeginEdit(const std::string& label)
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

void VoxelWorldPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void VoxelWorldPanel::ApplyImmediateEdit(const std::string& label,
                                         const VoxelWorldSettings& nextSettings,
                                         bool regenerateChunk)
{
    if (*m_Settings == nextSettings && !regenerateChunk)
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

    if (regenerateChunk)
        RebuildChunkState();
    else
        RefreshMetricsUi();
}

void VoxelWorldPanel::RebuildChunkState()
{
    m_Settings->Sanitize();

    ChunkStreamingConfig streamConfig;
    streamConfig.LoadRadius = m_Settings->LoadRadius;
    streamConfig.UnloadHysteresis = 1;
    streamConfig.MaxChunksPerFrame = 64;
    streamConfig.MaxCachedChunks = 128;
    streamConfig.Seed = static_cast<std::uint32_t>(m_Settings->BiomeSeed);

    m_Streamer.SetConfig(streamConfig);
    m_Streamer.Reset(streamConfig.Seed);
    m_Streamer.Update(Mathematics::Vector3(8.0f, 8.0f, 8.0f));
    m_Telemetry.LoadedChunks = m_Streamer.LoadedCount();

    if (const VoxelChunk* centerChunk = m_Streamer.GetChunk({0, 0, 0}))
        m_ActiveChunk = *centerChunk;
    else
        m_ActiveChunk = GenerateTerrainChunk({0, 0, 0}, streamConfig.Seed);

    const MeshComparisonStats meshStats = CompareChunkMeshing(m_ActiveChunk);
    m_Telemetry.NaiveQuads = meshStats.NaiveQuads;
    m_Telemetry.GreedyQuads = meshStats.GreedyQuads;
    m_Telemetry.QuadReductionPercent = meshStats.ReductionPercent;

    if (m_Settings->ActiveRemeshMode == RemeshMode::GreedyVoxel)
    {
        m_Telemetry.RemeshQuads = meshStats.GreedyQuads;
    }
    else
    {
        const SdfGrid sdf = BuildSdfFromChunk(m_ActiveChunk, 2);
        const bool useQef = (m_Settings->ActiveRemeshMode == RemeshMode::DualContouringQef);
        const RemeshMesh remeshed = RemeshSdf(sdf, useQef, 0.05f);
        m_Telemetry.RemeshQuads = remeshed.CountQuads();
    }

    RebuildSvt();
    CastTestRays();

    if (m_Settings->EnableLighting)
    {
        m_LightVolume.LoadFromChunk(m_ActiveChunk, true);
        m_Telemetry.IlluminatedVoxels = m_LightVolume.CountIlluminatedVoxels();
        m_Telemetry.SkyLitVoxels = m_LightVolume.CountSkyLitVoxels();
    }
    else
    {
        m_LightVolume.Clear(false);
        m_Telemetry.IlluminatedVoxels = 0;
        m_Telemetry.SkyLitVoxels = 0;
    }

    m_SparseVolume.BuildFromChunk(m_ActiveChunk);
    m_Telemetry.SparseVolumeBytes = m_SparseVolume.SerializedByteSize();
    m_Telemetry.SparseLeafBlocks = m_SparseVolume.CountLeafBlocks();

    RefreshMetricsUi();
}

void VoxelWorldPanel::RebuildSvt()
{
    m_Svt.BuildFromChunk(m_ActiveChunk);
    m_Telemetry.SvtNodes = m_Svt.CountNodes();
    m_Telemetry.SvtLeafNodes = m_Svt.CountLeafNodes();
}

void VoxelWorldPanel::CastTestRays()
{
    const SvtRayBatchStats stats = CastDiagnosticRayBatch(m_Svt, &m_ActiveChunk, 8);
    m_Telemetry.RayHitRatePercent = stats.HitRatePercent;
    m_Telemetry.RayAverageSteps = stats.AverageSteps;
}

void VoxelWorldPanel::RefreshMetricsUi()
{
    if (auto* chunksLabel = FindById<Label>("VoxelMetricsChunks"_sid).Get())
    {
        chunksLabel->SetText("Loaded Chunks: " + std::to_string(m_Telemetry.LoadedChunks) +
                             " (radius " + std::to_string(m_Settings->LoadRadius) + ")");
    }

    if (auto* meshingLabel = FindById<Label>("VoxelMetricsMeshing"_sid).Get())
    {
        meshingLabel->SetText("Quads: " + std::to_string(m_Telemetry.NaiveQuads) + " naive -> " +
                              std::to_string(m_Telemetry.GreedyQuads) + " greedy (" +
                              FormatFixed(m_Telemetry.QuadReductionPercent, 1) + "% saved)");
    }

    if (auto* svtLabel = FindById<Label>("VoxelMetricsSvt"_sid).Get())
    {
        svtLabel->SetText("SVT: " + std::to_string(m_Telemetry.SvtNodes) + " nodes | Ray Hit Rate: " +
                          FormatFixed(m_Telemetry.RayHitRatePercent, 1) + "% (" +
                          FormatFixed(m_Telemetry.RayAverageSteps, 1) + " avg steps)");
    }

    if (auto* lightLabel = FindById<Label>("VoxelMetricsLighting"_sid).Get())
    {
        lightLabel->SetText("Illuminated Voxels: " + std::to_string(m_Telemetry.IlluminatedVoxels) +
                            " (" + std::to_string(m_Telemetry.SkyLitVoxels) + " sky)");
    }

    if (auto* sparseLabel = FindById<Label>("VoxelMetricsSparse"_sid).Get())
    {
        sparseLabel->SetText("Sparse Volume: " + std::to_string(m_Telemetry.SparseVolumeBytes) + " B (" +
                             std::to_string(m_Telemetry.SparseLeafBlocks) + " leaves) | " +
                             RemeshModeLabel(m_Settings->ActiveRemeshMode) + ": " +
                             std::to_string(m_Telemetry.RemeshQuads) + " quads");
    }
}

void VoxelWorldPanel::BuildSceneSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Scene Generation & Replacements");
    AddHintLine(body, "Leave override slots empty to use generated PBR materials. Assign any Material or Model/Prefab to replace voxel layers or scatter props.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Replace Previous", "Replace the last generated voxel world root instead of spawning another copy.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ReplacePrevious = enabled; });
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Export .lsv8 Volume", "Write a sparse 8x8x8 .lsv8 volume asset alongside generated meshes.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ExportSparseVolume))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ExportSparseVolume = enabled; });
    }

    auto scaleRow = InspectorDrag::AddFloatSliderRow(
        &body, "Voxel Scale", m_Overrides.VoxelScale, 0.25f, 4.0f,
        [this](float v) { m_Overrides.VoxelScale = v; },
        [this](float v) { m_Overrides.VoxelScale = v; m_Overrides.Sanitize(); },
        "World-space size of one voxel cell in meters.");
    InspectorDrag::SetupLabelDragSlider(scaleRow.Label, scaleRow.Slider, nullptr, nullptr, m_Overrides.VoxelScale);

    auto propCountRow = InspectorDrag::AddFloatSliderRow(
        &body, "Prop Scatter Count", static_cast<float>(m_Overrides.ScatterPropCount), 0.0f, 64.0f,
        [this](float v) { m_Overrides.ScatterPropCount = static_cast<int>(v + 0.5f); },
        [this](float v) { m_Overrides.ScatterPropCount = static_cast<int>(v + 0.5f); m_Overrides.Sanitize(); },
        "Maximum number of surface prop instances scattered across exposed turf or snow tops.");
    InspectorDrag::SetupLabelDragSlider(propCountRow.Label, propCountRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Overrides.ScatterPropCount));

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    const std::vector<AssetType> materialTypes = {AssetType::Material};
    const std::vector<AssetType> objectTypes = {AssetType::Model, AssetType::Prefab};

    InspectorUI::AddAssetFieldRow(&body, "Turf Material", m_Overrides.TurfMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.TurfMaterialAsset = g; },
                                  nullptr, "Optional Material override for turf, soil, sand, and remeshed surfaces.");
    InspectorUI::AddAssetFieldRow(&body, "Stone Material", m_Overrides.StoneMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.StoneMaterialAsset = g; },
                                  nullptr, "Optional Material override for stone voxels.");
    InspectorUI::AddAssetFieldRow(&body, "Snow Material", m_Overrides.SnowMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.SnowMaterialAsset = g; },
                                  nullptr, "Optional Material override for snow voxels.");
    InspectorUI::AddAssetFieldRow(&body, "Emissive Material", m_Overrides.EmissiveMaterialAsset,
                                  materialTypes, registry,
                                  [this](const GUID& g) { m_Overrides.EmissiveMaterialAsset = g; },
                                  nullptr, "Optional Material override for emissive voxels.");
    InspectorUI::AddAssetFieldRow(&body, "Surface Prop", m_Overrides.SurfacePropAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.SurfacePropAsset = g; },
                                  nullptr, "Optional Model or Prefab scattered on exposed voxel surface tops.");
}

void VoxelWorldPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("VoxelFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildSceneSection(*fields);

    UIElement& worldBody = AddSection(*fields, "World Streaming");
    AddHintLine(worldBody, "Deterministic seeded terrain chunks managed by a camera-centered LRU streamer with unload hysteresis.");

    auto onSeedPreview = [this](float value) {
        BeginEdit("Voxel: Biome Seed");
        const int seed = std::clamp(static_cast<int>(value + 0.5f), 1, 99999);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, seed] { m_Settings->BiomeSeed = seed; });
        else
            m_Settings->BiomeSeed = seed;
    };
    auto onSeedCommit = [this](float value) {
        const int seed = std::clamp(static_cast<int>(value + 0.5f), 1, 99999);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, seed] { m_Settings->BiomeSeed = seed; });
        else
            m_Settings->BiomeSeed = seed;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildChunkState();
    };
    auto seedRow = InspectorDrag::AddFloatSliderRow(
        &worldBody, "Biome Seed", static_cast<float>(m_Settings->BiomeSeed), 1.0f, 5000.0f,
        onSeedPreview, onSeedCommit, "Seed used for deterministic terrain chunk generation.");
    InspectorDrag::SetupLabelDragSlider(seedRow.Label, seedRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->BiomeSeed));

    auto onRadiusPreview = [this](float value) {
        BeginEdit("Voxel: Load Radius");
        const int radius = std::clamp(static_cast<int>(value + 0.5f), 1, 4);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, radius] { m_Settings->LoadRadius = radius; });
        else
            m_Settings->LoadRadius = radius;
    };
    auto onRadiusCommit = [this](float value) {
        const int radius = std::clamp(static_cast<int>(value + 0.5f), 1, 4);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, radius] { m_Settings->LoadRadius = radius; });
        else
            m_Settings->LoadRadius = radius;
        m_Settings->Sanitize();
        CommitEdit();
        RebuildChunkState();
    };
    auto radiusRow = InspectorDrag::AddFloatSliderRow(
        &worldBody, "Load Radius", static_cast<float>(m_Settings->LoadRadius), 1.0f, 4.0f,
        onRadiusPreview, onRadiusCommit, "Chebyshev chunk load radius around the origin camera (scene export clamps at 2).");
    InspectorDrag::SetupLabelDragSlider(radiusRow.Label, radiusRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->LoadRadius));

    UIElement& meshBody = AddSection(*fields, "Meshing & Remeshing");
    AddHintLine(meshBody, "Compare greedy quad merging against smooth Surface Net and sharp-feature QEF Dual Contouring.");

    const std::vector<Dropdown::Option> remeshOptions = {
        {"0", std::string(RemeshModeLabel(RemeshMode::GreedyVoxel))},
        {"1", std::string(RemeshModeLabel(RemeshMode::SurfaceNet))},
        {"2", std::string(RemeshModeLabel(RemeshMode::DualContouringQef))},
    };
    if (Dropdown* modeDropdown = InspectorUI::AddDropdownRow(
            &meshBody,
            "Remesh Mode",
            remeshOptions,
            static_cast<int>(m_Settings->ActiveRemeshMode),
            "Select the surface extraction method evaluated for the active chunk."))
    {
        modeDropdown->SetOnValueChanged([this](const std::string& value) {
            VoxelWorldSettings next = *m_Settings;
            if (value == "0")
                next.ActiveRemeshMode = RemeshMode::GreedyVoxel;
            else if (value == "1")
                next.ActiveRemeshMode = RemeshMode::SurfaceNet;
            else if (value == "2")
                next.ActiveRemeshMode = RemeshMode::DualContouringQef;
            ApplyImmediateEdit("Change Voxel Remesh Mode", next, true);
        });
    }

    UIElement& lightBody = AddSection(*fields, "Lighting");
    AddHintLine(lightBody, "Per-channel RGB and skylight BFS flood-fill with exact destructive removal and neighbor reseeding.");
    if (UIElement* row = InspectorUI::AddRow(&lightBody))
    {
        InspectorUI::AddLabel(row, "Enable Lighting", "Toggle RGB block and sky flood-fill propagation on the active chunk.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->EnableLighting))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                VoxelWorldSettings next = *m_Settings;
                next.EnableLighting = enabled;
                ApplyImmediateEdit("Toggle Voxel Lighting", next, true);
            });
        }
    }

    RefreshMetricsUi();
}

} // namespace GameEngine::VoxelWorld
