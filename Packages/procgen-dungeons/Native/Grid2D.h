#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenDungeons
{

struct IntPoint
{
    int X = 0;
    int Y = 0;

    bool operator==(const IntPoint&) const = default;
    auto operator<=>(const IntPoint&) const = default;

    IntPoint operator+(const IntPoint& other) const { return {X + other.X, Y + other.Y}; }
    IntPoint operator-(const IntPoint& other) const { return {X - other.X, Y - other.Y}; }
};

// Half-open integer rectangle [MinX, MaxX) x [MinY, MaxY).
struct IntRect
{
    int MinX = 0;
    int MinY = 0;
    int MaxX = 0;
    int MaxY = 0;

    bool operator==(const IntRect&) const = default;

    int Width() const { return std::max(0, MaxX - MinX); }
    int Height() const { return std::max(0, MaxY - MinY); }
    std::int64_t Area() const
    {
        return static_cast<std::int64_t>(Width()) * static_cast<std::int64_t>(Height());
    }
    bool IsValid() const { return MaxX > MinX && MaxY > MinY; }

    bool Contains(int x, int y) const
    {
        return x >= MinX && x < MaxX && y >= MinY && y < MaxY;
    }

    bool Intersects(const IntRect& other) const
    {
        return MinX < other.MaxX && MaxX > other.MinX &&
               MinY < other.MaxY && MaxY > other.MinY;
    }

    IntPoint Center() const
    {
        return {MinX + Width() / 2, MinY + Height() / 2};
    }

    IntRect Translated(const IntPoint& offset) const
    {
        return {MinX + offset.X, MinY + offset.Y, MaxX + offset.X, MaxY + offset.Y};
    }
};

enum class CardinalDirection : std::uint8_t
{
    North = 0, // +Y in grid coordinates (or -Y depending on convention; kept consistent across helpers)
    East = 1,  // +X
    South = 2, // -Y
    West = 3   // -X
};

constexpr std::size_t kCardinalCount = 4;

constexpr CardinalDirection OppositeDirection(CardinalDirection direction)
{
    switch (direction)
    {
    case CardinalDirection::North:
        return CardinalDirection::South;
    case CardinalDirection::East:
        return CardinalDirection::West;
    case CardinalDirection::South:
        return CardinalDirection::North;
    case CardinalDirection::West:
        return CardinalDirection::East;
    }
    return CardinalDirection::North;
}

constexpr IntPoint DirectionOffset(CardinalDirection direction)
{
    switch (direction)
    {
    case CardinalDirection::North:
        return {0, 1};
    case CardinalDirection::East:
        return {1, 0};
    case CardinalDirection::South:
        return {0, -1};
    case CardinalDirection::West:
        return {-1, 0};
    }
    return {0, 0};
}

template <typename T>
class Grid2D
{
public:
    Grid2D() = default;

    Grid2D(int width, int height, const T& fill = T{})
        : m_Width(std::max(0, width)),
          m_Height(std::max(0, height)),
          m_Cells(static_cast<std::size_t>(m_Width) * static_cast<std::size_t>(m_Height), fill)
    {
    }

    int GetWidth() const { return m_Width; }
    int GetHeight() const { return m_Height; }
    bool IsEmpty() const { return m_Width <= 0 || m_Height <= 0; }
    std::size_t CellCount() const { return m_Cells.size(); }

    bool InBounds(int x, int y) const
    {
        return x >= 0 && x < m_Width && y >= 0 && y < m_Height;
    }

    std::size_t IndexOf(int x, int y) const
    {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(m_Width) +
               static_cast<std::size_t>(x);
    }

    T& At(int x, int y) { return m_Cells[IndexOf(x, y)]; }
    const T& At(int x, int y) const { return m_Cells[IndexOf(x, y)]; }

    void Fill(const T& value)
    {
        std::fill(m_Cells.begin(), m_Cells.end(), value);
    }

    const std::vector<T>& Data() const { return m_Cells; }
    std::vector<T>& Data() { return m_Cells; }

    bool operator==(const Grid2D<T>& other) const
    {
        return m_Width == other.m_Width &&
               m_Height == other.m_Height &&
               m_Cells == other.m_Cells;
    }

private:
    int m_Width = 0;
    int m_Height = 0;
    std::vector<T> m_Cells;
};

// Deterministic platform-independent SplitMix64 PRNG.
class DeterministicRng
{
public:
    explicit DeterministicRng(std::uint64_t seed = 1337u)
        : m_State(seed)
    {
    }

    std::uint64_t NextUint64()
    {
        m_State += 0x9E3779B97F4A7C15ull;
        std::uint64_t value = m_State;
        value = (value ^ (value >> 30u)) * 0xBF58476D1CE4E5B9ull;
        value = (value ^ (value >> 27u)) * 0x94D049BB133111EBull;
        return value ^ (value >> 31u);
    }

    std::uint32_t NextUint32()
    {
        return static_cast<std::uint32_t>(NextUint64() >> 32u);
    }

    // Returns uniform double in [0, 1).
    double NextUnitDouble()
    {
        constexpr double kScale = 1.0 / 9007199254740992.0; // 2^53
        return static_cast<double>(NextUint64() >> 11u) * kScale;
    }

    float NextUnitFloat()
    {
        return static_cast<float>(NextUnitDouble());
    }

    // Returns integer in [inclusiveMin, inclusiveMax].
    int NextInt(int inclusiveMin, int inclusiveMax)
    {
        if (inclusiveMax <= inclusiveMin)
            return inclusiveMin;
        const std::uint64_t span =
            static_cast<std::uint64_t>(static_cast<std::int64_t>(inclusiveMax) -
                                       static_cast<std::int64_t>(inclusiveMin)) +
            1ull;
        return inclusiveMin + static_cast<int>(NextUint64() % span);
    }

    std::size_t NextIndex(std::size_t count)
    {
        if (count == 0)
            return 0;
        return static_cast<std::size_t>(NextUint64() % static_cast<std::uint64_t>(count));
    }

private:
    std::uint64_t m_State = 1337u;
};

} // namespace GameEngine::ProcgenDungeons
