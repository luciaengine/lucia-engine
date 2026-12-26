#pragma once

#include "SparseVoxelTree.h"
#include "VoxelChunk.h"
#include "VoxelLighting.h"
#include "VoxelRemesh.h"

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

struct VoxelWorldSettings
{
    std::int32_t BiomeSeed = 1337;
    std::int32_t LoadRadius = 2;
    RemeshMode ActiveRemeshMode = RemeshMode::DualContouringQef;
    bool EnableLighting = true;

    bool operator==(const VoxelWorldSettings&) const = default;
    void Sanitize();
};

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
    const VoxelWorldTelemetry& GetTelemetry() const noexcept { return m_Telemetry; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RebuildChunkState();
    void RebuildSvt();
    void CastTestRays();
    void RefreshMetricsUi();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const VoxelWorldSettings& nextSettings, bool regenerateChunk);

    std::shared_ptr<VoxelWorldSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    ChunkStreamer m_Streamer;
    VoxelChunk m_ActiveChunk;
    SparseVoxelTree m_Svt;
    VoxelLightVolume m_LightVolume;
    SparseVolume8 m_SparseVolume;
    VoxelWorldTelemetry m_Telemetry;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::VoxelWorld
