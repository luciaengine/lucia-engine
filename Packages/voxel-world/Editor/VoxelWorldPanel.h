#pragma once

#include "SparseVoxelTree.h"
#include "VoxelChunk.h"
#include "VoxelLighting.h"
#include "VoxelRemesh.h"
#include "VoxelWorldSceneBuilder.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::VoxelWorld
{

struct VoxelWorldTelemetry
{
    std::size_t LoadedChunks = 0;
    std::size_t NaiveQuads = 0;
    std::size_t GreedyQuads = 0;
    float QuadReductionPercent = 0.0f;
    std::size_t SvtNodes = 0;
    std::size_t SvtLeafNodes = 0;
    float RayHitRatePercent = 0.0f;
    float RayAverageSteps = 0.0f;
    std::size_t IlluminatedVoxels = 0;
    std::size_t SkyLitVoxels = 0;
    std::size_t SparseVolumeBytes = 0;
    std::size_t SparseLeafBlocks = 0;
    std::size_t RemeshQuads = 0;
};

class VoxelWorldPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "VoxelWorld";
    static constexpr const char* kAssetSourceAlias = "voxel-world";
    static constexpr const char* kLayoutAssetPath = "UI/VoxelWorldPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/VoxelWorldPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/VoxelWorldChrome.css";
    static constexpr const char* kTabIconClass = "voxel-world-tab-icon";

    VoxelWorldPanel();
    ~VoxelWorldPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const VoxelWorldSettings& GetSettings() const noexcept { return *m_Settings; }
    const VoxelSceneOverrides& GetOverrides() const noexcept { return m_Overrides; }
    const VoxelWorldTelemetry& GetTelemetry() const noexcept { return m_Telemetry; }

private:
    struct SettingsSnapshotState;
    struct SpawnVoxelVolumeCommand;
    struct GenerateVoxelCommand;
    struct ClearVoxelCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void BuildSceneSection(UIElement& fields);
    void RebuildChunkState();
    void RebuildSvt();
    void CastTestRays();
    void RefreshMetricsUi();
    void SetStatus(const std::string& message);
    void SpawnVoxelVolumeInScene();
    void GenerateInScene();
    void ExportSparseVolume();
    void ClearGenerated();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const VoxelWorldSettings& nextSettings, bool regenerateChunk);

    std::shared_ptr<VoxelWorldSettings> m_Settings;
    VoxelSceneOverrides m_Overrides;
    std::shared_ptr<bool> m_Alive;
    ChunkStreamer m_Streamer;
    VoxelChunk m_ActiveChunk;
    SparseVoxelTree m_Svt;
    VoxelLightVolume m_LightVolume;
    SparseVolume8 m_SparseVolume;
    VoxelWorldTelemetry m_Telemetry;
    ECS::EntityHandle m_LastGeneratedRoot{};
    VoxelWorldSettings m_LastGeneratedSettings{};
    VoxelSceneOverrides m_LastGeneratedOverrides{};
    bool m_HasLastGeneratedSnapshot = false;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::VoxelWorld
