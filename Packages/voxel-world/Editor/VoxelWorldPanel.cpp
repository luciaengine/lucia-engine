#include "VoxelWorldPanel.h"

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

} // namespace

void VoxelWorldSettings::Sanitize()
{
    BiomeSeed = std::clamp(BiomeSeed, 1, 99999);
    LoadRadius = std::clamp(LoadRadius, 1, 4);
}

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

VoxelWorldPanel::VoxelWorldPanel()
    : AssetBoundDockPanel("Voxel World", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<VoxelWorldSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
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

    if (auto* regenButton = FindById<Button>("VoxelRegenerateButton"_sid).Get())
    {
        regenButton->SetOnClick([this](UIEvent&) {
            RebuildChunkState();
        });
    }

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

void VoxelWorldPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("VoxelFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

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
        onRadiusPreview, onRadiusCommit, "Chebyshev chunk load radius around the origin camera.");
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
