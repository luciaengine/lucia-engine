#pragma once

#include "AssetCore/GUID.h"
#include "Sprite2D/SpriteAtlasPacker.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::Sprite2D
{

struct PixelColor
{
    uint8 R = 0;
    uint8 G = 0;
    uint8 B = 0;
    uint8 A = 255;

    bool operator==(const PixelColor&) const = default;
};

enum class PixelTool : uint8
{
    Pencil = 0,
    Eraser = 1,
    Line = 2,
    Rectangle = 3,
    RectangleFilled = 4,
    FloodFill = 5,
    Eyedropper = 6,
};

enum class PixelSymmetry : uint8
{
    None = 0,
    Horizontal = 1,
    Vertical = 2,
    Both = 3,
};

struct PixelLayer
{
    std::string Name;
    bool Visible = true;
    float32 Opacity = 1.0f;
    std::vector<uint8> Pixels; // RGBA8, Width * Height * 4
};

struct PixelFrame
{
    std::vector<PixelLayer> Layers;
    float32 DurationSeconds = 0.1f;
};

/**
 * @brief Multi-layer, multi-frame RGBA8 pixel-art document with undo/redo,
 * symmetry mirroring, onion-skin compositing, palette management, and PNG /
 * `.spriteframes` atlas export.
 */
class PixelCanvas
{
public:
    static constexpr size_t kMaxUndoSnapshots = 64;

    PixelCanvas(uint32 width = 16, uint32 height = 16);

    void Reset(uint32 width, uint32 height);
    uint32 Width() const { return m_Width; }
    uint32 Height() const { return m_Height; }

    size_t FrameCount() const { return m_Frames.size(); }
    size_t ActiveFrameIndex() const { return m_ActiveFrame; }
    bool SetActiveFrame(size_t index);
    size_t AddFrame(float32 durationSeconds = 0.1f);
    size_t DuplicateActiveFrame();
    bool RemoveFrame(size_t index);
    PixelFrame* ActiveFrame();
    const PixelFrame* ActiveFrame() const;
    const std::vector<PixelFrame>& Frames() const { return m_Frames; }

    size_t ActiveLayerIndex() const { return m_ActiveLayer; }
    bool SetActiveLayer(size_t index);
    size_t AddLayer(const std::string& name);
    bool RemoveLayer(size_t index);
    bool SetLayerVisible(size_t index, bool visible);
    bool SetLayerOpacity(size_t index, float32 opacity);
    PixelLayer* ActiveLayer();
    const PixelLayer* ActiveLayer() const;

    void BeginStroke();
    void EndStroke();
    bool Undo();
    bool Redo();
    bool CanUndo() const { return !m_UndoStack.empty(); }
    bool CanRedo() const { return !m_RedoStack.empty(); }

    void SetSymmetry(PixelSymmetry symmetry) { m_Symmetry = symmetry; }
    PixelSymmetry Symmetry() const { return m_Symmetry; }

    void PlotPixel(int32 x, int32 y, const PixelColor& color, bool recordUndo = false);
    void DrawLine(int32 x0, int32 y0, int32 x1, int32 y1, const PixelColor& color, bool recordUndo = true);
    void DrawRect(int32 x0, int32 y0, int32 x1, int32 y1, const PixelColor& color, bool filled, bool recordUndo = true);
    uint32 FloodFill(int32 x, int32 y, const PixelColor& color, bool recordUndo = true);
    PixelColor SamplePixel(size_t frameIndex, int32 x, int32 y) const;
    PixelColor GetLayerPixel(size_t frameIndex, size_t layerIndex, int32 x, int32 y) const;

    const std::vector<PixelColor>& Palette() const { return m_Palette; }
    void AddPaletteColor(const PixelColor& color);
    bool RemovePaletteColor(size_t index);

    /** Composites all visible layers of `frameIndex` using straight-alpha Porter-Duff over. */
    void CompositeFrame(size_t frameIndex, std::vector<uint8>& outRgba) const;

    /**
     * Composites `frameIndex` with optional previous-frame (cool cyan tint) and
     * next-frame (warm green-amber tint) onion-skin overlays behind the active frame.
     */
    void CompositeWithOnionSkin(size_t frameIndex,
                                bool showPrevious,
                                bool showNext,
                                float32 onionAlpha,
                                std::vector<uint8>& outRgba) const;

    bool ExportFramePng(size_t frameIndex, const std::filesystem::path& pngPath) const;
    bool ExportToSpriteFrames(const std::filesystem::path& atlasPngPath,
                              const std::filesystem::path& spriteFramesPath,
                              const std::string& animName,
                              const GUID& sheetGuid,
                              const AtlasPackOptions& packOptions = {}) const;

private:
    struct Snapshot
    {
        std::vector<PixelFrame> Frames;
        size_t ActiveFrame = 0;
        size_t ActiveLayer = 0;
    };

    void PushUndoSnapshot();
    void PlotSingleRaw(PixelLayer& layer, int32 x, int32 y, const PixelColor& color);
    void PlotWithSymmetry(PixelLayer& layer, int32 x, int32 y, const PixelColor& color);
    void InitDefaultPalette();

    uint32 m_Width = 16;
    uint32 m_Height = 16;
    std::vector<PixelFrame> m_Frames;
    size_t m_ActiveFrame = 0;
    size_t m_ActiveLayer = 0;
    PixelSymmetry m_Symmetry = PixelSymmetry::None;
    bool m_InStroke = false;
    std::vector<PixelColor> m_Palette;
    std::vector<Snapshot> m_UndoStack;
    std::vector<Snapshot> m_RedoStack;
};

} // namespace GameEngine::Sprite2D
