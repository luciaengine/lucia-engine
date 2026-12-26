#pragma once

#include "HexAndDiamondTiles.h"
#include "PixelArtTools.h"
#include "SpriteAutoMesh.h"
#include "TileAutomapping.h"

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

namespace GameEngine::PixelAndTileTools
{

struct PixelAndTileToolSettings
{
    HexOrientation Orientation = HexOrientation::PointyTop;
    HexOffsetLayout OffsetLayout = HexOffsetLayout::OddR;
    float HexSize = 28.0f;
    int HexSpiralRadius = 2;

    DiamondStaggerAxis StaggerAxis = DiamondStaggerAxis::Y;
    DiamondStaggerIndex StaggerIndex = DiamondStaggerIndex::Odd;
    float DiamondTileWidth = 64.0f;
    float DiamondTileHeight = 32.0f;

    SymmetryMode Symmetry = SymmetryMode::Horizontal;
    bool PixelPerfectStroke = true;

    int AlphaThreshold = 16;
    float MeshPaddingPixels = 0.5f;
    float MeshSimplifyEpsilon = 1.0f;
    int SkinSmoothIterations = 2;
    float SkinPruneThreshold = 0.02f;

    int AutomapSeed = 1337;
    float AutomapProbability = 0.85f;
    bool AutomapEnableScatter = true;

    bool operator==(const PixelAndTileToolSettings&) const = default;
    void Sanitize();
};

struct ToolPreviewMetrics
{
    std::size_t HexSpiralCells = 0;
    std::size_t VisibleDiamondCells = 0;
    std::size_t RawStrokePoints = 0;
    std::size_t CleanStrokePoints = 0;
    std::size_t OpaquePixels = 0;
    std::size_t MeshContourCount = 0;
    std::size_t MeshVertexCount = 0;
    std::size_t MeshTriangleCount = 0;
    std::uint8_t MaxBoneInfluences = 0;
    std::size_t AutomapRules = 0;
    std::size_t AutomapMatches = 0;
    std::size_t AutomapTilesStamped = 0;
};

class PixelAndTileToolsPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "PixelAndTileTools";
    static constexpr const char* kAssetSourceAlias = "pixel-and-tile-tools";
    static constexpr const char* kLayoutAssetPath = "UI/PixelAndTileToolsPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/PixelAndTileToolsPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/PixelAndTileToolsChrome.css";
    static constexpr const char* kTabIconClass = "pixel-and-tile-tools-tab-icon";

    PixelAndTileToolsPanel();
    ~PixelAndTileToolsPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const PixelAndTileToolSettings& GetSettings() const { return *m_Settings; }
    const ToolPreviewMetrics& GetLastMetrics() const { return m_LastMetrics; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void SeedSampleCanvas();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const PixelAndTileToolSettings& nextSettings);
    void BuildHexDiamondSection(UIElement& fields);
    void BuildPixelArtSection(UIElement& fields);
    void BuildSpriteMeshSection(UIElement& fields);
    void BuildAutomapSection(UIElement& fields);

    std::shared_ptr<PixelAndTileToolSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    PixelCanvas m_PreviewCanvas;
    ToolPreviewMetrics m_LastMetrics;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::PixelAndTileTools
