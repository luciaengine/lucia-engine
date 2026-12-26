#pragma once

#include "Mathematics/Vector2.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::PixelAndTileTools
{

enum class HexOrientation : std::uint8_t
{
    PointyTop = 0,
    FlatTop = 1
};

enum class HexOffsetLayout : std::uint8_t
{
    OddR = 0,
    EvenR = 1,
    OddQ = 2,
    EvenQ = 3
};

struct HexAxial
{
    int Q = 0;
    int R = 0;

    constexpr HexAxial() = default;
    constexpr HexAxial(int q, int r) : Q(q), R(r) {}

    constexpr int S() const { return -Q - R; }
    constexpr bool operator==(const HexAxial&) const = default;
    constexpr HexAxial operator+(const HexAxial& other) const { return {Q + other.Q, R + other.R}; }
    constexpr HexAxial operator-(const HexAxial& other) const { return {Q - other.Q, R - other.R}; }
    constexpr HexAxial operator*(int scale) const { return {Q * scale, R * scale}; }
};

struct HexCube
{
    int Q = 0;
    int R = 0;
    int S = 0;

    constexpr HexCube() = default;
    constexpr HexCube(int q, int r, int s) : Q(q), R(r), S(s) {}

    static constexpr HexCube FromAxial(HexAxial axial) { return {axial.Q, axial.R, axial.S()}; }
    constexpr HexAxial ToAxial() const { return {Q, R}; }
    constexpr bool IsValid() const { return (Q + R + S) == 0; }
    constexpr bool operator==(const HexCube&) const = default;
    constexpr HexCube operator+(const HexCube& other) const { return {Q + other.Q, R + other.R, S + other.S}; }
    constexpr HexCube operator-(const HexCube& other) const { return {Q - other.Q, R - other.R, S - other.S}; }
    constexpr HexCube operator*(int scale) const { return {Q * scale, R * scale, S * scale}; }
};

struct HexCubeFrac
{
    float Q = 0.0f;
    float R = 0.0f;
    float S = 0.0f;

    constexpr HexCubeFrac() = default;
    constexpr HexCubeFrac(float q, float r, float s) : Q(q), R(r), S(s) {}
};

struct HexOffsetCoord
{
    int Col = 0;
    int Row = 0;

    constexpr HexOffsetCoord() = default;
    constexpr HexOffsetCoord(int col, int row) : Col(col), Row(row) {}

    constexpr bool operator==(const HexOffsetCoord&) const = default;
};

struct HexAxialHash
{
    std::size_t operator()(const HexAxial& hex) const noexcept
    {
        const std::size_t hq = std::hash<int>{}(hex.Q);
        const std::size_t hr = std::hash<int>{}(hex.R);
        return hq ^ (hr + 0x9e3779b9u + (hq << 6u) + (hq >> 2u));
    }
};

struct HexCubeHash
{
    std::size_t operator()(const HexCube& cube) const noexcept
    {
        return HexAxialHash{}(cube.ToAxial());
    }
};

struct HexGridLayout
{
    HexOrientation Orientation = HexOrientation::PointyTop;
    Mathematics::Vector2 Size{32.0f, 32.0f};
    Mathematics::Vector2 Origin{0.0f, 0.0f};

    bool operator==(const HexGridLayout&) const = default;
    void Sanitize();
};

// Cube rounding and coordinate conversions.
HexCube RoundCube(const HexCubeFrac& frac);
HexCube OffsetToCube(HexOffsetCoord offset, HexOffsetLayout layout);
HexOffsetCoord CubeToOffset(HexCube cube, HexOffsetLayout layout);
HexAxial OffsetToAxial(HexOffsetCoord offset, HexOffsetLayout layout);
HexOffsetCoord AxialToOffset(HexAxial axial, HexOffsetLayout layout);

// Pixel mapping and geometry.
Mathematics::Vector2 HexToPixel(HexAxial hex, const HexGridLayout& layout);
Mathematics::Vector2 HexToPixel(HexCube cube, const HexGridLayout& layout);
HexCubeFrac PixelToHexFractional(Mathematics::Vector2 pixel, const HexGridLayout& layout);
HexAxial PixelToHex(Mathematics::Vector2 pixel, const HexGridLayout& layout);
HexCube PixelToHexCube(Mathematics::Vector2 pixel, const HexGridLayout& layout);
std::array<Mathematics::Vector2, 6> HexCorners(HexAxial hex, const HexGridLayout& layout);

// Topology, traversal, and line-of-sight queries.
int HexDistance(HexCube a, HexCube b);
int HexDistance(HexAxial a, HexAxial b);
const std::array<HexCube, 6>& HexDirections();
HexCube HexNeighbor(HexCube cube, int directionIndex);
std::vector<HexCube> HexRing(HexCube center, int radius);
std::vector<HexCube> HexSpiral(HexCube center, int maxRadius);
std::vector<HexCube> HexLineDraw(HexCube a, HexCube b);
bool HexLineOfSight(HexCube a, HexCube b, const std::function<bool(HexCube)>& isOpaque);

// Diamond isometric staggered grid layout.
enum class DiamondStaggerAxis : std::uint8_t
{
    Y = 0,
    X = 1
};

enum class DiamondStaggerIndex : std::uint8_t
{
    Odd = 0,
    Even = 1
};

struct DiamondCell
{
    int Col = 0;
    int Row = 0;

    constexpr DiamondCell() = default;
    constexpr DiamondCell(int col, int row) : Col(col), Row(row) {}

    constexpr bool operator==(const DiamondCell&) const = default;
};

struct PixelRect
{
    float MinX = 0.0f;
    float MinY = 0.0f;
    float MaxX = 0.0f;
    float MaxY = 0.0f;

    constexpr bool Overlaps(const PixelRect& other) const
    {
        return MinX <= other.MaxX && MaxX >= other.MinX &&
               MinY <= other.MaxY && MaxY >= other.MinY;
    }
};

struct DiamondGridLayout
{
    float TileWidth = 64.0f;
    float TileHeight = 32.0f;
    Mathematics::Vector2 Origin{0.0f, 0.0f};
    DiamondStaggerAxis StaggerAxis = DiamondStaggerAxis::Y;
    DiamondStaggerIndex StaggerIndex = DiamondStaggerIndex::Odd;

    bool operator==(const DiamondGridLayout&) const = default;
    void Sanitize();
    bool IsStaggeredIndex(int index) const;
};

Mathematics::Vector2 DiamondToPixel(DiamondCell cell, const DiamondGridLayout& layout);
DiamondCell PixelToDiamond(Mathematics::Vector2 pixel, const DiamondGridLayout& layout);
std::array<Mathematics::Vector2, 4> DiamondCorners(DiamondCell cell, const DiamondGridLayout& layout);
PixelRect DiamondCellBounds(DiamondCell cell, const DiamondGridLayout& layout);
bool IsPointInsideDiamond(Mathematics::Vector2 pixel, DiamondCell cell, const DiamondGridLayout& layout);
std::vector<DiamondCell> EnumerateVisibleDiamondCells(const PixelRect& viewport,
                                                      const DiamondGridLayout& layout,
                                                      int gridMinCol,
                                                      int gridMinRow,
                                                      int gridMaxCol,
                                                      int gridMaxRow);

} // namespace GameEngine::PixelAndTileTools
