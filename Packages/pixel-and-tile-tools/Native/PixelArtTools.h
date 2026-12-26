#pragma once

#include "Types/Color.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::PixelAndTileTools
{

enum class PixelColorMode : std::uint8_t
{
    Rgba = 0,
    Indexed = 1
};

enum class SymmetryMode : std::uint8_t
{
    None = 0,
    Horizontal = 1,
    Vertical = 2,
    Both = 3
};

struct PixelPoint
{
    int X = 0;
    int Y = 0;

    constexpr PixelPoint() = default;
    constexpr PixelPoint(int x, int y) : X(x), Y(y) {}

    constexpr bool operator==(const PixelPoint&) const = default;
};

struct Rgba8
{
    std::uint8_t R = 0;
    std::uint8_t G = 0;
    std::uint8_t B = 0;
    std::uint8_t A = 0;

    constexpr Rgba8() = default;
    constexpr Rgba8(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255)
        : R(r), G(g), B(b), A(a) {}

    constexpr bool operator==(const Rgba8&) const = default;

    ColorLinear ToLinear() const;
    static Rgba8 FromLinear(const ColorLinear& linear);
};

struct SpriteFrame
{
    std::vector<Rgba8> RgbaPixels;
    std::vector<std::uint16_t> Indices;

    bool operator==(const SpriteFrame&) const = default;
};

class PixelPalette
{
public:
    PixelPalette() = default;
    explicit PixelPalette(std::vector<Rgba8> colors);

    std::size_t Size() const { return m_Colors.size(); }
    bool Empty() const { return m_Colors.empty(); }
    const std::vector<Rgba8>& Colors() const { return m_Colors; }

    std::uint16_t AddColor(Rgba8 color);
    bool SetColor(std::uint16_t index, Rgba8 color);
    Rgba8 GetColor(std::uint16_t index) const;
    bool SwapEntries(std::uint16_t indexA, std::uint16_t indexB);
    std::uint16_t FindNearestIndex(Rgba8 color) const;
    void Clear();

    static PixelPalette CreateDefaultRetroPalette();

    bool operator==(const PixelPalette&) const = default;

private:
    std::vector<Rgba8> m_Colors;
};

// Pure drawing helpers usable independently of PixelCanvas.
std::vector<PixelPoint> RasterizeBresenhamLine(PixelPoint start, PixelPoint end);
std::vector<PixelPoint> RemovePixelPerfectCorners(std::span<const PixelPoint> rawStroke);
std::vector<PixelPoint> ExpandSymmetry(PixelPoint point, int width, int height, SymmetryMode mode);

class PixelCanvas
{
public:
    static constexpr std::size_t kDefaultMaxUndoSteps = 64;

    PixelCanvas(int width,
                int height,
                PixelColorMode colorMode = PixelColorMode::Rgba,
                std::size_t initialFrameCount = 1,
                std::size_t maxUndoSteps = kDefaultMaxUndoSteps);

    int Width() const { return m_Width; }
    int Height() const { return m_Height; }
    PixelColorMode ColorMode() const { return m_ColorMode; }
    SymmetryMode Symmetry() const { return m_Symmetry; }
    void SetSymmetry(SymmetryMode mode) { m_Symmetry = mode; }

    std::size_t FrameCount() const { return m_Frames.size(); }
    std::size_t ActiveFrameIndex() const { return m_ActiveFrame; }
    bool SetActiveFrame(std::size_t index);
    std::size_t StepFrame(int delta, bool wrap = true);

    std::size_t AddFrame(bool copyCurrent = false);
    std::size_t DuplicateFrame(std::size_t index);
    bool RemoveFrame(std::size_t index);
    bool MoveFrame(std::size_t fromIndex, std::size_t toIndex);
    bool CopyFrameTo(std::size_t sourceIndex, std::size_t destinationIndex);

    PixelPalette& Palette() { return m_Palette; }
    const PixelPalette& Palette() const { return m_Palette; }
    void SetPalette(PixelPalette palette);

    bool InBounds(int x, int y) const;
    Rgba8 GetRgba(int x, int y) const;
    Rgba8 GetRgba(std::size_t frameIndex, int x, int y) const;
    std::uint16_t GetIndex(int x, int y) const;
    std::uint16_t GetIndex(std::size_t frameIndex, int x, int y) const;
    Rgba8 ResolvePixelRgba(std::size_t frameIndex, int x, int y) const;

    // Direct writes (single undo step when recordUndo is true).
    bool SetPixelRgba(int x, int y, Rgba8 color, bool recordUndo = true);
    bool SetPixelIndex(int x, int y, std::uint16_t paletteIndex, bool recordUndo = true);
    void ClearActiveFrame(Rgba8 fill = {}, std::uint16_t fillIndex = 0);

    // Stroke and fill tools (each records a single undo snapshot).
    std::size_t DrawLineStroke(PixelPoint start,
                               PixelPoint end,
                               Rgba8 color,
                               bool pixelPerfect = false,
                               std::uint16_t paletteIndex = 0);
    std::size_t DrawFreehandStroke(std::span<const PixelPoint> samples,
                                   Rgba8 color,
                                   bool pixelPerfect = true,
                                   std::uint16_t paletteIndex = 0);
    std::size_t FloodFill(PixelPoint seed,
                          Rgba8 replacementColor,
                          std::uint16_t replacementIndex = 0,
                          bool respectSymmetry = true);

    // Palette and color swaps.
    bool SwapPaletteColors(std::uint16_t indexA, std::uint16_t indexB, bool remapFrames = true);
    std::size_t SwapRgbaColor(Rgba8 from, Rgba8 to, bool allFrames = false);

    // Export helpers.
    std::vector<std::uint8_t> ExtractAlphaMask(std::size_t frameIndex) const;
    std::vector<ColorLinear> FlattenFrameLinear(std::size_t frameIndex) const;
    std::size_t CountOpaquePixels(std::size_t frameIndex, std::uint8_t alphaThreshold = 1) const;

    // Canvas-local undo/redo history.
    bool CanUndo() const { return !m_UndoStack.empty(); }
    bool CanRedo() const { return !m_RedoStack.empty(); }
    std::size_t UndoDepth() const { return m_UndoStack.size(); }
    std::size_t RedoDepth() const { return m_RedoStack.size(); }
    bool Undo();
    bool Redo();
    void ClearHistory();

private:
    struct Snapshot
    {
        std::vector<SpriteFrame> Frames;
        PixelPalette Palette;
        std::size_t ActiveFrame = 0;
    };

    SpriteFrame MakeBlankFrame() const;
    std::size_t PixelOffset(int x, int y) const;
    void RecordUndoSnapshot();
    void StampSinglePixelNoUndo(int x, int y, Rgba8 color, std::uint16_t paletteIndex);
    std::size_t FloodFillSingleSeedRgba(std::size_t frameIndex, PixelPoint seed, Rgba8 replacement);
    std::size_t FloodFillSingleSeedIndexed(std::size_t frameIndex, PixelPoint seed, std::uint16_t replacement);

    int m_Width = 1;
    int m_Height = 1;
    PixelColorMode m_ColorMode = PixelColorMode::Rgba;
    SymmetryMode m_Symmetry = SymmetryMode::None;
    std::size_t m_ActiveFrame = 0;
    std::size_t m_MaxUndoSteps = kDefaultMaxUndoSteps;
    PixelPalette m_Palette;
    std::vector<SpriteFrame> m_Frames;
    std::vector<Snapshot> m_UndoStack;
    std::vector<Snapshot> m_RedoStack;
};

} // namespace GameEngine::PixelAndTileTools
