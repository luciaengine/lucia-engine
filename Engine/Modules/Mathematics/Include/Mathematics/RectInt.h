#pragma once

#include <cstdint>

namespace GameEngine
{
namespace Mathematics
{

/// Axis-aligned rectangle of whole units, for pixel and cell bounds.
/// The caller picks the space. The right and bottom edges are exclusive.
struct RectInt
{
    int32_t X = 0;
    int32_t Y = 0;
    int32_t Width = 0;
    int32_t Height = 0;

    bool operator==(const RectInt&) const = default;

    int32_t Right() const { return X + Width; }
    int32_t Bottom() const { return Y + Height; }

    /// True when the point is inside. A point on the right or bottom edge is outside.
    bool Contains(int32_t x, int32_t y) const { return x >= X && x < Right() && y >= Y && y < Bottom(); }

    /// True when the rect holds no cell: a width or height of zero or less.
    bool IsEmpty() const { return Width <= 0 || Height <= 0; }

    /// The cells both rects hold. Empty (IsEmpty) when they do not overlap.
    RectInt Intersection(const RectInt& other) const
    {
        const int32_t left = X > other.X ? X : other.X;
        const int32_t top = Y > other.Y ? Y : other.Y;
        const int32_t right = Right() < other.Right() ? Right() : other.Right();
        const int32_t bottom = Bottom() < other.Bottom() ? Bottom() : other.Bottom();
        if (right <= left || bottom <= top)
            return RectInt{};
        return RectInt{left, top, right - left, bottom - top};
    }
};

} // namespace Mathematics
} // namespace GameEngine
