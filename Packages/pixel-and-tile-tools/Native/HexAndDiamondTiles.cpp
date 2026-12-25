#include "HexAndDiamondTiles.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::PixelAndTileTools
{
namespace
{

constexpr float kSqrt3 = 1.7320508075688772935f;
constexpr float kTwoPi = 6.2831853071795864769f;
constexpr float kMinLayoutExtent = 1.0e-3f;

float SanitizeFinite(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

int ParityShift(int index, bool oddOffset)
{
    const int parity = index & 1;
    return oddOffset ? ((index - parity) / 2) : ((index + parity) / 2);
}

int WrapDirection(int directionIndex)
{
    const int mod = directionIndex % 6;
    return mod < 0 ? (mod + 6) : mod;
}

HexCubeFrac LerpCube(const HexCubeFrac& a, const HexCubeFrac& b, float t)
{
    return {
        a.Q + (b.Q - a.Q) * t,
        a.R + (b.R - a.R) * t,
        a.S + (b.S - a.S) * t};
}

float DiamondNormalizedDistance(Mathematics::Vector2 pixel,
                                DiamondCell cell,
                                const DiamondGridLayout& layout)
{
    const Mathematics::Vector2 center = DiamondToPixel(cell, layout);
    const float halfW = std::max(kMinLayoutExtent, layout.TileWidth * 0.5f);
    const float halfH = std::max(kMinLayoutExtent, layout.TileHeight * 0.5f);
    return (std::fabs(pixel.x - center.x) / halfW) + (std::fabs(pixel.y - center.y) / halfH);
}

} // namespace

void HexGridLayout::Sanitize()
{
    Size.x = std::max(kMinLayoutExtent, SanitizeFinite(Size.x, 32.0f));
    Size.y = std::max(kMinLayoutExtent, SanitizeFinite(Size.y, 32.0f));
    Origin.x = SanitizeFinite(Origin.x, 0.0f);
    Origin.y = SanitizeFinite(Origin.y, 0.0f);
}

HexCube RoundCube(const HexCubeFrac& frac)
{
    const float fq = SanitizeFinite(frac.Q, 0.0f);
    const float fr = SanitizeFinite(frac.R, 0.0f);
    const float fs = SanitizeFinite(frac.S, -fq - fr);

    int rq = static_cast<int>(std::round(fq));
    int rr = static_cast<int>(std::round(fr));
    int rs = static_cast<int>(std::round(fs));

    const float qDiff = std::fabs(static_cast<float>(rq) - fq);
    const float rDiff = std::fabs(static_cast<float>(rr) - fr);
    const float sDiff = std::fabs(static_cast<float>(rs) - fs);

    if (qDiff > rDiff && qDiff > sDiff)
    {
        rq = -rr - rs;
    }
    else if (rDiff > sDiff)
    {
        rr = -rq - rs;
    }
    else
    {
        rs = -rq - rr;
    }

    return {rq, rr, rs};
}

HexCube OffsetToCube(HexOffsetCoord offset, HexOffsetLayout layout)
{
    int q = 0;
    int r = 0;
    switch (layout)
    {
    case HexOffsetLayout::OddR:
        q = offset.Col - ParityShift(offset.Row, true);
        r = offset.Row;
        break;
    case HexOffsetLayout::EvenR:
        q = offset.Col - ParityShift(offset.Row, false);
        r = offset.Row;
        break;
    case HexOffsetLayout::OddQ:
        q = offset.Col;
        r = offset.Row - ParityShift(offset.Col, true);
        break;
    case HexOffsetLayout::EvenQ:
        q = offset.Col;
        r = offset.Row - ParityShift(offset.Col, false);
        break;
    }
    return {q, r, -q - r};
}

HexOffsetCoord CubeToOffset(HexCube cube, HexOffsetLayout layout)
{
    switch (layout)
    {
    case HexOffsetLayout::OddR:
        return {cube.Q + ParityShift(cube.R, true), cube.R};
    case HexOffsetLayout::EvenR:
        return {cube.Q + ParityShift(cube.R, false), cube.R};
    case HexOffsetLayout::OddQ:
        return {cube.Q, cube.R + ParityShift(cube.Q, true)};
    case HexOffsetLayout::EvenQ:
        return {cube.Q, cube.R + ParityShift(cube.Q, false)};
    }
    return {cube.Q, cube.R};
}

HexAxial OffsetToAxial(HexOffsetCoord offset, HexOffsetLayout layout)
{
    return OffsetToCube(offset, layout).ToAxial();
}

HexOffsetCoord AxialToOffset(HexAxial axial, HexOffsetLayout layout)
{
    return CubeToOffset(HexCube::FromAxial(axial), layout);
}

Mathematics::Vector2 HexToPixel(HexAxial hex, const HexGridLayout& layout)
{
    HexGridLayout safe = layout;
    safe.Sanitize();

    const float q = static_cast<float>(hex.Q);
    const float r = static_cast<float>(hex.R);
    float x = 0.0f;
    float y = 0.0f;
    if (safe.Orientation == HexOrientation::PointyTop)
    {
        x = (kSqrt3 * q + (kSqrt3 * 0.5f) * r) * safe.Size.x;
        y = (1.5f * r) * safe.Size.y;
    }
    else
    {
        x = (1.5f * q) * safe.Size.x;
        y = ((kSqrt3 * 0.5f) * q + kSqrt3 * r) * safe.Size.y;
    }
    return {x + safe.Origin.x, y + safe.Origin.y};
}

Mathematics::Vector2 HexToPixel(HexCube cube, const HexGridLayout& layout)
{
    return HexToPixel(cube.ToAxial(), layout);
}

HexCubeFrac PixelToHexFractional(Mathematics::Vector2 pixel, const HexGridLayout& layout)
{
    HexGridLayout safe = layout;
    safe.Sanitize();

    const float px = (SanitizeFinite(pixel.x, 0.0f) - safe.Origin.x) / safe.Size.x;
    const float py = (SanitizeFinite(pixel.y, 0.0f) - safe.Origin.y) / safe.Size.y;

    float q = 0.0f;
    float r = 0.0f;
    if (safe.Orientation == HexOrientation::PointyTop)
    {
        q = ((kSqrt3 / 3.0f) * px) - ((1.0f / 3.0f) * py);
        r = (2.0f / 3.0f) * py;
    }
    else
    {
        q = (2.0f / 3.0f) * px;
        r = ((-1.0f / 3.0f) * px) + ((kSqrt3 / 3.0f) * py);
    }
    return {q, r, -q - r};
}

HexAxial PixelToHex(Mathematics::Vector2 pixel, const HexGridLayout& layout)
{
    return RoundCube(PixelToHexFractional(pixel, layout)).ToAxial();
}

HexCube PixelToHexCube(Mathematics::Vector2 pixel, const HexGridLayout& layout)
{
    return RoundCube(PixelToHexFractional(pixel, layout));
}

std::array<Mathematics::Vector2, 6> HexCorners(HexAxial hex, const HexGridLayout& layout)
{
    HexGridLayout safe = layout;
    safe.Sanitize();

    const Mathematics::Vector2 center = HexToPixel(hex, safe);
    const float startAngle = (safe.Orientation == HexOrientation::PointyTop) ? 0.5f : 0.0f;
    std::array<Mathematics::Vector2, 6> corners{};
    for (std::size_t i = 0; i < 6; ++i)
    {
        const float angle = kTwoPi * (startAngle - static_cast<float>(i)) / 6.0f;
        corners[i] = {
            center.x + safe.Size.x * std::cos(angle),
            center.y + safe.Size.y * std::sin(angle)};
    }
    return corners;
}

int HexDistance(HexCube a, HexCube b)
{
    const HexCube diff = a - b;
    return (std::abs(diff.Q) + std::abs(diff.R) + std::abs(diff.S)) / 2;
}

int HexDistance(HexAxial a, HexAxial b)
{
    return HexDistance(HexCube::FromAxial(a), HexCube::FromAxial(b));
}

const std::array<HexCube, 6>& HexDirections()
{
    static const std::array<HexCube, 6> kDirections = {
        HexCube{1, 0, -1},
        HexCube{1, -1, 0},
        HexCube{0, -1, 1},
        HexCube{-1, 0, 1},
        HexCube{-1, 1, 0},
        HexCube{0, 1, -1}};
    return kDirections;
}

HexCube HexNeighbor(HexCube cube, int directionIndex)
{
    return cube + HexDirections()[static_cast<std::size_t>(WrapDirection(directionIndex))];
}

std::vector<HexCube> HexRing(HexCube center, int radius)
{
    std::vector<HexCube> results;
    if (radius < 0)
        return results;
    if (radius == 0)
    {
        results.push_back(center);
        return results;
    }

    results.reserve(static_cast<std::size_t>(radius) * 6u);
    const auto& dirs = HexDirections();
    HexCube current = center + (dirs[4] * radius);
    for (int side = 0; side < 6; ++side)
    {
        for (int step = 0; step < radius; ++step)
        {
            results.push_back(current);
            current = current + dirs[static_cast<std::size_t>(side)];
        }
    }
    return results;
}

std::vector<HexCube> HexSpiral(HexCube center, int maxRadius)
{
    std::vector<HexCube> results;
    if (maxRadius < 0)
        return results;

    const std::size_t total = static_cast<std::size_t>(1 + 3 * maxRadius * (maxRadius + 1));
    results.reserve(total);
    for (int r = 0; r <= maxRadius; ++r)
    {
        const std::vector<HexCube> ring = HexRing(center, r);
        results.insert(results.end(), ring.begin(), ring.end());
    }
    return results;
}

std::vector<HexCube> HexLineDraw(HexCube a, HexCube b)
{
    const int steps = HexDistance(a, b);
    std::vector<HexCube> line;
    line.reserve(static_cast<std::size_t>(steps + 1));
    if (steps == 0)
    {
        line.push_back(a);
        return line;
    }

    // Tiny deterministic nudge breaks exact hex-edge ties consistently.
    const HexCubeFrac startNudge{
        static_cast<float>(a.Q) + 1.0e-6f,
        static_cast<float>(a.R) + 2.0e-6f,
        static_cast<float>(a.S) - 3.0e-6f};
    const HexCubeFrac endNudge{
        static_cast<float>(b.Q) + 1.0e-6f,
        static_cast<float>(b.R) + 2.0e-6f,
        static_cast<float>(b.S) - 3.0e-6f};

    const float invSteps = 1.0f / static_cast<float>(steps);
    for (int i = 0; i <= steps; ++i)
    {
        line.push_back(RoundCube(LerpCube(startNudge, endNudge, static_cast<float>(i) * invSteps)));
    }
    return line;
}

bool HexLineOfSight(HexCube a, HexCube b, const std::function<bool(HexCube)>& isOpaque)
{
    if (!isOpaque)
        return true;

    const std::vector<HexCube> line = HexLineDraw(a, b);
    if (line.size() <= 2)
        return true;

    for (std::size_t i = 1; i + 1 < line.size(); ++i)
    {
        if (isOpaque(line[i]))
            return false;
    }
    return true;
}

void DiamondGridLayout::Sanitize()
{
    TileWidth = std::max(kMinLayoutExtent, SanitizeFinite(TileWidth, 64.0f));
    TileHeight = std::max(kMinLayoutExtent, SanitizeFinite(TileHeight, 32.0f));
    Origin.x = SanitizeFinite(Origin.x, 0.0f);
    Origin.y = SanitizeFinite(Origin.y, 0.0f);
}

bool DiamondGridLayout::IsStaggeredIndex(int index) const
{
    const int parity = index & 1;
    return (StaggerIndex == DiamondStaggerIndex::Odd) ? (parity == 1) : (parity == 0);
}

Mathematics::Vector2 DiamondToPixel(DiamondCell cell, const DiamondGridLayout& layout)
{
    DiamondGridLayout safe = layout;
    safe.Sanitize();

    const float halfW = safe.TileWidth * 0.5f;
    const float halfH = safe.TileHeight * 0.5f;
    if (safe.StaggerAxis == DiamondStaggerAxis::Y)
    {
        const float staggerX = safe.IsStaggeredIndex(cell.Row) ? halfW : 0.0f;
        return {
            safe.Origin.x + static_cast<float>(cell.Col) * safe.TileWidth + staggerX + halfW,
            safe.Origin.y + static_cast<float>(cell.Row) * halfH + halfH};
    }

    const float staggerY = safe.IsStaggeredIndex(cell.Col) ? halfH : 0.0f;
    return {
        safe.Origin.x + static_cast<float>(cell.Col) * halfW + halfW,
        safe.Origin.y + static_cast<float>(cell.Row) * safe.TileHeight + staggerY + halfH};
}

DiamondCell PixelToDiamond(Mathematics::Vector2 pixel, const DiamondGridLayout& layout)
{
    DiamondGridLayout safe = layout;
    safe.Sanitize();

    const Mathematics::Vector2 safePixel{
        SanitizeFinite(pixel.x, 0.0f),
        SanitizeFinite(pixel.y, 0.0f)};
    const float lx = safePixel.x - safe.Origin.x;
    const float ly = safePixel.y - safe.Origin.y;
    const float halfW = safe.TileWidth * 0.5f;
    const float halfH = safe.TileHeight * 0.5f;

    int approxCol = 0;
    int approxRow = 0;
    if (safe.StaggerAxis == DiamondStaggerAxis::Y)
    {
        approxRow = static_cast<int>(std::floor((ly - halfH) / halfH));
        const float staggerX = safe.IsStaggeredIndex(approxRow) ? halfW : 0.0f;
        approxCol = static_cast<int>(std::floor((lx - staggerX - halfW) / safe.TileWidth));
    }
    else
    {
        approxCol = static_cast<int>(std::floor((lx - halfW) / halfW));
        const float staggerY = safe.IsStaggeredIndex(approxCol) ? halfH : 0.0f;
        approxRow = static_cast<int>(std::floor((ly - staggerY - halfH) / safe.TileHeight));
    }

    DiamondCell best{approxCol, approxRow};
    float bestDistance = std::numeric_limits<float>::max();
    for (int dr = -2; dr <= 2; ++dr)
    {
        for (int dc = -2; dc <= 2; ++dc)
        {
            const DiamondCell candidate{approxCol + dc, approxRow + dr};
            const float dist = DiamondNormalizedDistance(safePixel, candidate, safe);
            if (dist < bestDistance)
            {
                bestDistance = dist;
                best = candidate;
            }
        }
    }
    return best;
}

std::array<Mathematics::Vector2, 4> DiamondCorners(DiamondCell cell, const DiamondGridLayout& layout)
{
    DiamondGridLayout safe = layout;
    safe.Sanitize();

    const Mathematics::Vector2 center = DiamondToPixel(cell, safe);
    const float halfW = safe.TileWidth * 0.5f;
    const float halfH = safe.TileHeight * 0.5f;
    return {
        Mathematics::Vector2{center.x, center.y - halfH},
        Mathematics::Vector2{center.x + halfW, center.y},
        Mathematics::Vector2{center.x, center.y + halfH},
        Mathematics::Vector2{center.x - halfW, center.y}};
}

PixelRect DiamondCellBounds(DiamondCell cell, const DiamondGridLayout& layout)
{
    DiamondGridLayout safe = layout;
    safe.Sanitize();

    const Mathematics::Vector2 center = DiamondToPixel(cell, safe);
    const float halfW = safe.TileWidth * 0.5f;
    const float halfH = safe.TileHeight * 0.5f;
    return {center.x - halfW, center.y - halfH, center.x + halfW, center.y + halfH};
}

bool IsPointInsideDiamond(Mathematics::Vector2 pixel, DiamondCell cell, const DiamondGridLayout& layout)
{
    return DiamondNormalizedDistance(pixel, cell, layout) <= 1.0f + 1.0e-5f;
}

std::vector<DiamondCell> EnumerateVisibleDiamondCells(const PixelRect& viewport,
                                                      const DiamondGridLayout& layout,
                                                      int gridMinCol,
                                                      int gridMinRow,
                                                      int gridMaxCol,
                                                      int gridMaxRow)
{
    std::vector<DiamondCell> visible;
    if (gridMinCol > gridMaxCol || gridMinRow > gridMaxRow)
        return visible;
    if (viewport.MaxX < viewport.MinX || viewport.MaxY < viewport.MinY)
        return visible;

    DiamondGridLayout safe = layout;
    safe.Sanitize();

    const float minX = SanitizeFinite(viewport.MinX, 0.0f) - safe.Origin.x;
    const float maxX = SanitizeFinite(viewport.MaxX, 0.0f) - safe.Origin.x;
    const float minY = SanitizeFinite(viewport.MinY, 0.0f) - safe.Origin.y;
    const float maxY = SanitizeFinite(viewport.MaxY, 0.0f) - safe.Origin.y;

    const float halfW = safe.TileWidth * 0.5f;
    const float halfH = safe.TileHeight * 0.5f;

    int colStart = 0;
    int colEnd = 0;
    int rowStart = 0;
    int rowEnd = 0;

    if (safe.StaggerAxis == DiamondStaggerAxis::Y)
    {
        rowStart = static_cast<int>(std::floor((minY - safe.TileHeight) / halfH)) - 1;
        rowEnd = static_cast<int>(std::ceil(maxY / halfH)) + 1;
        colStart = static_cast<int>(std::floor((minX - safe.TileWidth * 1.5f) / safe.TileWidth)) - 1;
        colEnd = static_cast<int>(std::ceil(maxX / safe.TileWidth)) + 1;
    }
    else
    {
        colStart = static_cast<int>(std::floor((minX - safe.TileWidth) / halfW)) - 1;
        colEnd = static_cast<int>(std::ceil(maxX / halfW)) + 1;
        rowStart = static_cast<int>(std::floor((minY - safe.TileHeight * 1.5f) / safe.TileHeight)) - 1;
        rowEnd = static_cast<int>(std::ceil(maxY / safe.TileHeight)) + 1;
    }

    colStart = std::max(colStart, gridMinCol);
    colEnd = std::min(colEnd, gridMaxCol);
    rowStart = std::max(rowStart, gridMinRow);
    rowEnd = std::min(rowEnd, gridMaxRow);

    if (colStart > colEnd || rowStart > rowEnd)
        return visible;

    const PixelRect safeViewport{
        SanitizeFinite(viewport.MinX, 0.0f),
        SanitizeFinite(viewport.MinY, 0.0f),
        SanitizeFinite(viewport.MaxX, 0.0f),
        SanitizeFinite(viewport.MaxY, 0.0f)};

    for (int row = rowStart; row <= rowEnd; ++row)
    {
        for (int col = colStart; col <= colEnd; ++col)
        {
            const DiamondCell cell{col, row};
            if (DiamondCellBounds(cell, safe).Overlaps(safeViewport))
            {
                visible.push_back(cell);
            }
        }
    }
    return visible;
}

} // namespace GameEngine::PixelAndTileTools
