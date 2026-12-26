#include "PixelArtTools.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

namespace GameEngine::PixelAndTileTools
{
namespace
{

void AppendUniquePoint(std::vector<PixelPoint>& list, PixelPoint pt)
{
    if (std::find(list.begin(), list.end(), pt) == list.end())
    {
        list.push_back(pt);
    }
}

bool AreOrthogonalNeighbors(PixelPoint a, PixelPoint b)
{
    return (std::abs(a.X - b.X) + std::abs(a.Y - b.Y)) == 1;
}

bool AreDiagonalNeighbors(PixelPoint a, PixelPoint b)
{
    return std::abs(a.X - b.X) == 1 && std::abs(a.Y - b.Y) == 1;
}

} // namespace

ColorLinear Rgba8::ToLinear() const
{
    return ColorSRGB::FromSRGB255(R, G, B, A).ToLinear();
}

Rgba8 Rgba8::FromLinear(const ColorLinear& linear)
{
    const ColorSRGB srgb = linear.ToSRGB();
    const auto toByte = [](float c) -> std::uint8_t {
        return static_cast<std::uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return {toByte(srgb.r), toByte(srgb.g), toByte(srgb.b), toByte(srgb.a)};
}

PixelPalette::PixelPalette(std::vector<Rgba8> colors)
    : m_Colors(std::move(colors))
{
}

std::uint16_t PixelPalette::AddColor(Rgba8 color)
{
    constexpr std::size_t kMaxIndex = static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max());
    if (m_Colors.size() >= kMaxIndex)
        return static_cast<std::uint16_t>(kMaxIndex - 1u);

    m_Colors.push_back(color);
    return static_cast<std::uint16_t>(m_Colors.size() - 1u);
}

bool PixelPalette::SetColor(std::uint16_t index, Rgba8 color)
{
    if (static_cast<std::size_t>(index) >= m_Colors.size())
        return false;
    m_Colors[index] = color;
    return true;
}

Rgba8 PixelPalette::GetColor(std::uint16_t index) const
{
    if (static_cast<std::size_t>(index) >= m_Colors.size())
        return {};
    return m_Colors[index];
}

bool PixelPalette::SwapEntries(std::uint16_t indexA, std::uint16_t indexB)
{
    if (static_cast<std::size_t>(indexA) >= m_Colors.size() ||
        static_cast<std::size_t>(indexB) >= m_Colors.size())
    {
        return false;
    }
    if (indexA == indexB)
        return true;
    std::swap(m_Colors[indexA], m_Colors[indexB]);
    return true;
}

std::uint16_t PixelPalette::FindNearestIndex(Rgba8 color) const
{
    if (m_Colors.empty())
        return 0;

    std::uint16_t bestIndex = 0;
    int bestDistance = std::numeric_limits<int>::max();
    for (std::size_t i = 0; i < m_Colors.size(); ++i)
    {
        const Rgba8 c = m_Colors[i];
        const int dr = static_cast<int>(c.R) - static_cast<int>(color.R);
        const int dg = static_cast<int>(c.G) - static_cast<int>(color.G);
        const int db = static_cast<int>(c.B) - static_cast<int>(color.B);
        const int da = static_cast<int>(c.A) - static_cast<int>(color.A);
        const int dist = dr * dr + dg * dg + db * db + da * da;
        if (dist < bestDistance)
        {
            bestDistance = dist;
            bestIndex = static_cast<std::uint16_t>(i);
        }
    }
    return bestIndex;
}

void PixelPalette::Clear()
{
    m_Colors.clear();
}

PixelPalette PixelPalette::CreateDefaultRetroPalette()
{
    return PixelPalette({
        Rgba8{0, 0, 0, 0},
        Rgba8{24, 28, 40, 255},
        Rgba8{56, 72, 102, 255},
        Rgba8{92, 225, 230, 255},
        Rgba8{122, 229, 130, 255},
        Rgba8{244, 192, 86, 255},
        Rgba8{238, 108, 108, 255},
        Rgba8{235, 240, 248, 255},
    });
}

std::vector<PixelPoint> RasterizeBresenhamLine(PixelPoint start, PixelPoint end)
{
    std::vector<PixelPoint> points;
    int x0 = start.X;
    int y0 = start.Y;
    const int x1 = end.X;
    const int y1 = end.Y;

    const int dx = std::abs(x1 - x0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int dy = -std::abs(y1 - y0);
    const int sy = (y0 < y1) ? 1 : -1;
    int error = dx + dy;

    points.reserve(static_cast<std::size_t>(std::max(dx, -dy) + 1));
    while (true)
    {
        points.push_back({x0, y0});
        if (x0 == x1 && y0 == y1)
            break;
        const int doubleError = 2 * error;
        if (doubleError >= dy)
        {
            error += dy;
            x0 += sx;
        }
        if (doubleError <= dx)
        {
            error += dx;
            y0 += sy;
        }
    }
    return points;
}

std::vector<PixelPoint> RemovePixelPerfectCorners(std::span<const PixelPoint> rawStroke)
{
    // Collapse consecutive duplicate pixels before detecting L-corners.
    std::vector<PixelPoint> deduped;
    deduped.reserve(rawStroke.size());
    for (const PixelPoint& pt : rawStroke)
    {
        if (deduped.empty() || deduped.back() != pt)
        {
            deduped.push_back(pt);
        }
    }

    if (deduped.size() < 3)
        return deduped;

    std::vector<PixelPoint> cleaned;
    cleaned.reserve(deduped.size());
    cleaned.push_back(deduped[0]);

    std::size_t i = 1;
    while (i + 1 < deduped.size())
    {
        const PixelPoint prev = cleaned.back();
        const PixelPoint curr = deduped[i];
        const PixelPoint next = deduped[i + 1];

        const bool isLCorner = AreOrthogonalNeighbors(prev, curr) &&
                               AreOrthogonalNeighbors(curr, next) &&
                               AreDiagonalNeighbors(prev, next);
        if (isLCorner)
        {
            // Skip the redundant orthogonal corner pixel so diagonal steps stay 1-pixel crisp.
            cleaned.push_back(next);
            i += 2;
        }
        else
        {
            cleaned.push_back(curr);
            ++i;
        }
    }

    if (i < deduped.size())
    {
        cleaned.push_back(deduped[i]);
    }
    return cleaned;
}

std::vector<PixelPoint> ExpandSymmetry(PixelPoint point, int width, int height, SymmetryMode mode)
{
    std::vector<PixelPoint> points;
    points.reserve(4);
    points.push_back(point);

    const bool mirrorH = (mode == SymmetryMode::Horizontal || mode == SymmetryMode::Both);
    const bool mirrorV = (mode == SymmetryMode::Vertical || mode == SymmetryMode::Both);
    const int mx = (width - 1) - point.X;
    const int my = (height - 1) - point.Y;

    if (mirrorH)
        AppendUniquePoint(points, {mx, point.Y});
    if (mirrorV)
        AppendUniquePoint(points, {point.X, my});
    if (mirrorH && mirrorV)
        AppendUniquePoint(points, {mx, my});

    return points;
}

PixelCanvas::PixelCanvas(int width,
                         int height,
                         PixelColorMode colorMode,
                         std::size_t initialFrameCount,
                         std::size_t maxUndoSteps)
    : m_Width(std::max(1, width)),
      m_Height(std::max(1, height)),
      m_ColorMode(colorMode),
      m_MaxUndoSteps(std::max<std::size_t>(1, maxUndoSteps)),
      m_Palette(PixelPalette::CreateDefaultRetroPalette())
{
    const std::size_t count = std::max<std::size_t>(1, initialFrameCount);
    m_Frames.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        m_Frames.push_back(MakeBlankFrame());
    }
}

SpriteFrame PixelCanvas::MakeBlankFrame() const
{
    const std::size_t pixelCount = static_cast<std::size_t>(m_Width) * static_cast<std::size_t>(m_Height);
    SpriteFrame frame;
    if (m_ColorMode == PixelColorMode::Rgba)
    {
        frame.RgbaPixels.assign(pixelCount, Rgba8{});
    }
    else
    {
        frame.Indices.assign(pixelCount, 0u);
    }
    return frame;
}

std::size_t PixelCanvas::PixelOffset(int x, int y) const
{
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(m_Width) + static_cast<std::size_t>(x);
}

void PixelCanvas::RecordUndoSnapshot()
{
    Snapshot snap;
    snap.Frames = m_Frames;
    snap.Palette = m_Palette;
    snap.ActiveFrame = m_ActiveFrame;
    m_UndoStack.push_back(std::move(snap));
    if (m_UndoStack.size() > m_MaxUndoSteps)
    {
        m_UndoStack.erase(m_UndoStack.begin());
    }
    m_RedoStack.clear();
}

bool PixelCanvas::SetActiveFrame(std::size_t index)
{
    if (index >= m_Frames.size())
        return false;
    m_ActiveFrame = index;
    return true;
}

std::size_t PixelCanvas::StepFrame(int delta, bool wrap)
{
    if (m_Frames.empty())
        return 0;

    const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(m_Frames.size());
    std::ptrdiff_t next = static_cast<std::ptrdiff_t>(m_ActiveFrame) + static_cast<std::ptrdiff_t>(delta);
    if (wrap)
    {
        next %= count;
        if (next < 0)
            next += count;
    }
    else
    {
        next = std::clamp<std::ptrdiff_t>(next, 0, count - 1);
    }
    m_ActiveFrame = static_cast<std::size_t>(next);
    return m_ActiveFrame;
}

std::size_t PixelCanvas::AddFrame(bool copyCurrent)
{
    RecordUndoSnapshot();
    if (copyCurrent && m_ActiveFrame < m_Frames.size())
    {
        m_Frames.push_back(m_Frames[m_ActiveFrame]);
    }
    else
    {
        m_Frames.push_back(MakeBlankFrame());
    }
    m_ActiveFrame = m_Frames.size() - 1u;
    return m_ActiveFrame;
}

std::size_t PixelCanvas::DuplicateFrame(std::size_t index)
{
    if (index >= m_Frames.size())
        return m_ActiveFrame;

    RecordUndoSnapshot();
    SpriteFrame copy = m_Frames[index];
    const std::size_t insertAt = index + 1u;
    m_Frames.insert(m_Frames.begin() + static_cast<std::ptrdiff_t>(insertAt), std::move(copy));
    m_ActiveFrame = insertAt;
    return insertAt;
}

bool PixelCanvas::RemoveFrame(std::size_t index)
{
    if (m_Frames.size() <= 1u || index >= m_Frames.size())
        return false;

    RecordUndoSnapshot();
    m_Frames.erase(m_Frames.begin() + static_cast<std::ptrdiff_t>(index));
    if (m_ActiveFrame >= m_Frames.size())
    {
        m_ActiveFrame = m_Frames.size() - 1u;
    }
    return true;
}

bool PixelCanvas::MoveFrame(std::size_t fromIndex, std::size_t toIndex)
{
    if (fromIndex >= m_Frames.size() || toIndex >= m_Frames.size() || fromIndex == toIndex)
        return false;

    RecordUndoSnapshot();
    SpriteFrame moved = std::move(m_Frames[fromIndex]);
    m_Frames.erase(m_Frames.begin() + static_cast<std::ptrdiff_t>(fromIndex));
    m_Frames.insert(m_Frames.begin() + static_cast<std::ptrdiff_t>(toIndex), std::move(moved));

    if (m_ActiveFrame == fromIndex)
    {
        m_ActiveFrame = toIndex;
    }
    else if (fromIndex < m_ActiveFrame && toIndex >= m_ActiveFrame)
    {
        --m_ActiveFrame;
    }
    else if (fromIndex > m_ActiveFrame && toIndex <= m_ActiveFrame)
    {
        ++m_ActiveFrame;
    }
    return true;
}

bool PixelCanvas::CopyFrameTo(std::size_t sourceIndex, std::size_t destinationIndex)
{
    if (sourceIndex >= m_Frames.size() || destinationIndex >= m_Frames.size())
        return false;
    if (sourceIndex == destinationIndex)
        return true;

    RecordUndoSnapshot();
    m_Frames[destinationIndex] = m_Frames[sourceIndex];
    return true;
}

void PixelCanvas::SetPalette(PixelPalette palette)
{
    RecordUndoSnapshot();
    m_Palette = std::move(palette);
}

bool PixelCanvas::InBounds(int x, int y) const
{
    return x >= 0 && y >= 0 && x < m_Width && y < m_Height;
}

Rgba8 PixelCanvas::GetRgba(int x, int y) const
{
    return GetRgba(m_ActiveFrame, x, y);
}

Rgba8 PixelCanvas::GetRgba(std::size_t frameIndex, int x, int y) const
{
    if (frameIndex >= m_Frames.size() || !InBounds(x, y))
        return {};
    return ResolvePixelRgba(frameIndex, x, y);
}

std::uint16_t PixelCanvas::GetIndex(int x, int y) const
{
    return GetIndex(m_ActiveFrame, x, y);
}

std::uint16_t PixelCanvas::GetIndex(std::size_t frameIndex, int x, int y) const
{
    if (m_ColorMode != PixelColorMode::Indexed || frameIndex >= m_Frames.size() || !InBounds(x, y))
        return 0;
    return m_Frames[frameIndex].Indices[PixelOffset(x, y)];
}

Rgba8 PixelCanvas::ResolvePixelRgba(std::size_t frameIndex, int x, int y) const
{
    if (frameIndex >= m_Frames.size() || !InBounds(x, y))
        return {};
    const std::size_t offset = PixelOffset(x, y);
    if (m_ColorMode == PixelColorMode::Rgba)
    {
        return m_Frames[frameIndex].RgbaPixels[offset];
    }
    return m_Palette.GetColor(m_Frames[frameIndex].Indices[offset]);
}

void PixelCanvas::StampSinglePixelNoUndo(int x, int y, Rgba8 color, std::uint16_t paletteIndex)
{
    if (!InBounds(x, y))
        return;
    const std::size_t offset = PixelOffset(x, y);
    if (m_ColorMode == PixelColorMode::Rgba)
    {
        m_Frames[m_ActiveFrame].RgbaPixels[offset] = color;
    }
    else
    {
        m_Frames[m_ActiveFrame].Indices[offset] = paletteIndex;
    }
}

bool PixelCanvas::SetPixelRgba(int x, int y, Rgba8 color, bool recordUndo)
{
    if (!InBounds(x, y))
        return false;

    const std::uint16_t mappedIndex = (m_ColorMode == PixelColorMode::Indexed)
        ? m_Palette.FindNearestIndex(color)
        : 0u;
    if (recordUndo)
        RecordUndoSnapshot();

    const std::vector<PixelPoint> targets = ExpandSymmetry({x, y}, m_Width, m_Height, m_Symmetry);
    for (const PixelPoint& pt : targets)
    {
        StampSinglePixelNoUndo(pt.X, pt.Y, color, mappedIndex);
    }
    return true;
}

bool PixelCanvas::SetPixelIndex(int x, int y, std::uint16_t paletteIndex, bool recordUndo)
{
    if (m_ColorMode != PixelColorMode::Indexed || !InBounds(x, y))
        return false;

    if (recordUndo)
        RecordUndoSnapshot();

    const Rgba8 resolved = m_Palette.GetColor(paletteIndex);
    const std::vector<PixelPoint> targets = ExpandSymmetry({x, y}, m_Width, m_Height, m_Symmetry);
    for (const PixelPoint& pt : targets)
    {
        StampSinglePixelNoUndo(pt.X, pt.Y, resolved, paletteIndex);
    }
    return true;
}

void PixelCanvas::ClearActiveFrame(Rgba8 fill, std::uint16_t fillIndex)
{
    RecordUndoSnapshot();
    SpriteFrame& frame = m_Frames[m_ActiveFrame];
    if (m_ColorMode == PixelColorMode::Rgba)
    {
        std::fill(frame.RgbaPixels.begin(), frame.RgbaPixels.end(), fill);
    }
    else
    {
        std::fill(frame.Indices.begin(), frame.Indices.end(), fillIndex);
    }
}

std::size_t PixelCanvas::DrawLineStroke(PixelPoint start,
                                        PixelPoint end,
                                        Rgba8 color,
                                        bool pixelPerfect,
                                        std::uint16_t paletteIndex)
{
    std::vector<PixelPoint> stroke = RasterizeBresenhamLine(start, end);
    if (pixelPerfect)
    {
        stroke = RemovePixelPerfectCorners(stroke);
    }
    if (stroke.empty())
        return 0;

    RecordUndoSnapshot();
    std::size_t stamped = 0;
    for (const PixelPoint& pt : stroke)
    {
        const std::vector<PixelPoint> targets = ExpandSymmetry(pt, m_Width, m_Height, m_Symmetry);
        for (const PixelPoint& target : targets)
        {
            if (InBounds(target.X, target.Y))
            {
                StampSinglePixelNoUndo(target.X, target.Y, color, paletteIndex);
                ++stamped;
            }
        }
    }
    return stamped;
}

std::size_t PixelCanvas::DrawFreehandStroke(std::span<const PixelPoint> samples,
                                            Rgba8 color,
                                            bool pixelPerfect,
                                            std::uint16_t paletteIndex)
{
    if (samples.empty())
        return 0;

    std::vector<PixelPoint> raw;
    raw.push_back(samples[0]);
    for (std::size_t i = 1; i < samples.size(); ++i)
    {
        const std::vector<PixelPoint> seg = RasterizeBresenhamLine(samples[i - 1], samples[i]);
        for (std::size_t k = 1; k < seg.size(); ++k)
        {
            raw.push_back(seg[k]);
        }
    }

    const std::vector<PixelPoint> finalStroke = pixelPerfect ? RemovePixelPerfectCorners(raw) : std::move(raw);
    if (finalStroke.empty())
        return 0;

    RecordUndoSnapshot();
    std::size_t stamped = 0;
    for (const PixelPoint& pt : finalStroke)
    {
        const std::vector<PixelPoint> targets = ExpandSymmetry(pt, m_Width, m_Height, m_Symmetry);
        for (const PixelPoint& target : targets)
        {
            if (InBounds(target.X, target.Y))
            {
                StampSinglePixelNoUndo(target.X, target.Y, color, paletteIndex);
                ++stamped;
            }
        }
    }
    return stamped;
}

std::size_t PixelCanvas::FloodFillSingleSeedRgba(std::size_t frameIndex, PixelPoint seed, Rgba8 replacement)
{
    if (!InBounds(seed.X, seed.Y))
        return 0;

    auto& pixels = m_Frames[frameIndex].RgbaPixels;
    const Rgba8 target = pixels[PixelOffset(seed.X, seed.Y)];
    if (target == replacement)
        return 0;

    std::vector<PixelPoint> stack;
    stack.push_back(seed);
    std::size_t filled = 0;

    while (!stack.empty())
    {
        const PixelPoint pt = stack.back();
        stack.pop_back();
        if (!InBounds(pt.X, pt.Y) || pixels[PixelOffset(pt.X, pt.Y)] != target)
            continue;

        int leftX = pt.X;
        while (leftX > 0 && pixels[PixelOffset(leftX - 1, pt.Y)] == target)
        {
            --leftX;
        }
        int rightX = pt.X;
        while (rightX + 1 < m_Width && pixels[PixelOffset(rightX + 1, pt.Y)] == target)
        {
            ++rightX;
        }

        bool spanAbove = false;
        bool spanBelow = false;
        for (int x = leftX; x <= rightX; ++x)
        {
            pixels[PixelOffset(x, pt.Y)] = replacement;
            ++filled;

            if (pt.Y > 0)
            {
                const bool matchesAbove = (pixels[PixelOffset(x, pt.Y - 1)] == target);
                if (!spanAbove && matchesAbove)
                {
                    stack.push_back({x, pt.Y - 1});
                    spanAbove = true;
                }
                else if (spanAbove && !matchesAbove)
                {
                    spanAbove = false;
                }
            }

            if (pt.Y + 1 < m_Height)
            {
                const bool matchesBelow = (pixels[PixelOffset(x, pt.Y + 1)] == target);
                if (!spanBelow && matchesBelow)
                {
                    stack.push_back({x, pt.Y + 1});
                    spanBelow = true;
                }
                else if (spanBelow && !matchesBelow)
                {
                    spanBelow = false;
                }
            }
        }
    }
    return filled;
}

std::size_t PixelCanvas::FloodFillSingleSeedIndexed(std::size_t frameIndex, PixelPoint seed, std::uint16_t replacement)
{
    if (!InBounds(seed.X, seed.Y))
        return 0;

    auto& indices = m_Frames[frameIndex].Indices;
    const std::uint16_t target = indices[PixelOffset(seed.X, seed.Y)];
    if (target == replacement)
        return 0;

    std::vector<PixelPoint> stack;
    stack.push_back(seed);
    std::size_t filled = 0;

    while (!stack.empty())
    {
        const PixelPoint pt = stack.back();
        stack.pop_back();
        if (!InBounds(pt.X, pt.Y) || indices[PixelOffset(pt.X, pt.Y)] != target)
            continue;

        int leftX = pt.X;
        while (leftX > 0 && indices[PixelOffset(leftX - 1, pt.Y)] == target)
        {
            --leftX;
        }
        int rightX = pt.X;
        while (rightX + 1 < m_Width && indices[PixelOffset(rightX + 1, pt.Y)] == target)
        {
            ++rightX;
        }

        bool spanAbove = false;
        bool spanBelow = false;
        for (int x = leftX; x <= rightX; ++x)
        {
            indices[PixelOffset(x, pt.Y)] = replacement;
            ++filled;

            if (pt.Y > 0)
            {
                const bool matchesAbove = (indices[PixelOffset(x, pt.Y - 1)] == target);
                if (!spanAbove && matchesAbove)
                {
                    stack.push_back({x, pt.Y - 1});
                    spanAbove = true;
                }
                else if (spanAbove && !matchesAbove)
                {
                    spanAbove = false;
                }
            }

            if (pt.Y + 1 < m_Height)
            {
                const bool matchesBelow = (indices[PixelOffset(x, pt.Y + 1)] == target);
                if (!spanBelow && matchesBelow)
                {
                    stack.push_back({x, pt.Y + 1});
                    spanBelow = true;
                }
                else if (spanBelow && !matchesBelow)
                {
                    spanBelow = false;
                }
            }
        }
    }
    return filled;
}

std::size_t PixelCanvas::FloodFill(PixelPoint seed,
                                   Rgba8 replacementColor,
                                   std::uint16_t replacementIndex,
                                   bool respectSymmetry)
{
    if (!InBounds(seed.X, seed.Y))
        return 0;

    const std::vector<PixelPoint> seeds = respectSymmetry
        ? ExpandSymmetry(seed, m_Width, m_Height, m_Symmetry)
        : std::vector<PixelPoint>{seed};

    const auto savedRedo = m_RedoStack;
    RecordUndoSnapshot();
    std::size_t totalFilled = 0;
    for (const PixelPoint& pt : seeds)
    {
        if (m_ColorMode == PixelColorMode::Rgba)
        {
            totalFilled += FloodFillSingleSeedRgba(m_ActiveFrame, pt, replacementColor);
        }
        else
        {
            totalFilled += FloodFillSingleSeedIndexed(m_ActiveFrame, pt, replacementIndex);
        }
    }

    // Drop the snapshot and preserve redo history if the fill was a no-op.
    if (totalFilled == 0 && !m_UndoStack.empty())
    {
        m_UndoStack.pop_back();
        m_RedoStack = savedRedo;
    }
    return totalFilled;
}

bool PixelCanvas::SwapPaletteColors(std::uint16_t indexA, std::uint16_t indexB, bool remapFrames)
{
    if (indexA >= m_Palette.Size() || indexB >= m_Palette.Size())
        return false;
    if (indexA == indexB)
        return true;

    RecordUndoSnapshot();
    m_Palette.SwapEntries(indexA, indexB);

    if (remapFrames && m_ColorMode == PixelColorMode::Indexed)
    {
        for (SpriteFrame& frame : m_Frames)
        {
            for (std::uint16_t& index : frame.Indices)
            {
                if (index == indexA)
                    index = indexB;
                else if (index == indexB)
                    index = indexA;
            }
        }
    }
    return true;
}

std::size_t PixelCanvas::SwapRgbaColor(Rgba8 from, Rgba8 to, bool allFrames)
{
    if (m_ColorMode != PixelColorMode::Rgba || from == to)
        return 0;

    const auto savedRedo = m_RedoStack;
    RecordUndoSnapshot();
    std::size_t replaced = 0;
    const std::size_t begin = allFrames ? 0u : m_ActiveFrame;
    const std::size_t end = allFrames ? m_Frames.size() : (m_ActiveFrame + 1u);
    for (std::size_t f = begin; f < end; ++f)
    {
        for (Rgba8& pixel : m_Frames[f].RgbaPixels)
        {
            if (pixel == from)
            {
                pixel = to;
                ++replaced;
            }
        }
    }
    if (replaced == 0 && !m_UndoStack.empty())
    {
        m_UndoStack.pop_back();
        m_RedoStack = savedRedo;
    }
    return replaced;
}

std::vector<std::uint8_t> PixelCanvas::ExtractAlphaMask(std::size_t frameIndex) const
{
    const std::size_t count = static_cast<std::size_t>(m_Width) * static_cast<std::size_t>(m_Height);
    std::vector<std::uint8_t> alpha(count, 0u);
    if (frameIndex >= m_Frames.size())
        return alpha;

    for (int y = 0; y < m_Height; ++y)
    {
        for (int x = 0; x < m_Width; ++x)
        {
            alpha[PixelOffset(x, y)] = ResolvePixelRgba(frameIndex, x, y).A;
        }
    }
    return alpha;
}

std::vector<ColorLinear> PixelCanvas::FlattenFrameLinear(std::size_t frameIndex) const
{
    const std::size_t count = static_cast<std::size_t>(m_Width) * static_cast<std::size_t>(m_Height);
    std::vector<ColorLinear> out(count, ColorLinear{});
    if (frameIndex >= m_Frames.size())
        return out;

    for (int y = 0; y < m_Height; ++y)
    {
        for (int x = 0; x < m_Width; ++x)
        {
            out[PixelOffset(x, y)] = ResolvePixelRgba(frameIndex, x, y).ToLinear();
        }
    }
    return out;
}

std::size_t PixelCanvas::CountOpaquePixels(std::size_t frameIndex, std::uint8_t alphaThreshold) const
{
    if (frameIndex >= m_Frames.size())
        return 0;

    std::size_t count = 0;
    for (int y = 0; y < m_Height; ++y)
    {
        for (int x = 0; x < m_Width; ++x)
        {
            if (ResolvePixelRgba(frameIndex, x, y).A >= alphaThreshold)
                ++count;
        }
    }
    return count;
}

bool PixelCanvas::Undo()
{
    if (m_UndoStack.empty())
        return false;

    Snapshot current;
    current.Frames = std::move(m_Frames);
    current.Palette = std::move(m_Palette);
    current.ActiveFrame = m_ActiveFrame;
    m_RedoStack.push_back(std::move(current));

    Snapshot prev = std::move(m_UndoStack.back());
    m_UndoStack.pop_back();
    m_Frames = std::move(prev.Frames);
    m_Palette = std::move(prev.Palette);
    m_ActiveFrame = std::min(prev.ActiveFrame, m_Frames.size() - 1u);
    return true;
}

bool PixelCanvas::Redo()
{
    if (m_RedoStack.empty())
        return false;

    Snapshot current;
    current.Frames = std::move(m_Frames);
    current.Palette = std::move(m_Palette);
    current.ActiveFrame = m_ActiveFrame;
    m_UndoStack.push_back(std::move(current));

    Snapshot next = std::move(m_RedoStack.back());
    m_RedoStack.pop_back();
    m_Frames = std::move(next.Frames);
    m_Palette = std::move(next.Palette);
    m_ActiveFrame = std::min(next.ActiveFrame, m_Frames.size() - 1u);
    return true;
}

void PixelCanvas::ClearHistory()
{
    m_UndoStack.clear();
    m_RedoStack.clear();
}

} // namespace GameEngine::PixelAndTileTools
