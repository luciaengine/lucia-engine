#pragma once

#include "Types/Types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::Terrain
{

struct GroundShadeTexel
{
    std::array<uint8, 4> AlbedoAo{0u, 0u, 0u, 255u};
    std::array<uint8, 4> NormalRoughness{128u, 128u, 255u, 128u};

    bool operator==(const GroundShadeTexel& other) const = default;
};

enum class GroundShadeFallbackMask : uint32
{
    None = 0u,
    SteepSlope = 1u << 0,
    TerrainEdited = 1u << 1,
    UndergroundCave = 1u << 2,
    SnowCovered = 1u << 3,
    OutOfRings = 1u << 4,
    TilePending = 1u << 5,
};

inline constexpr GroundShadeFallbackMask operator|(GroundShadeFallbackMask a, GroundShadeFallbackMask b) noexcept
{
    return static_cast<GroundShadeFallbackMask>(static_cast<uint32>(a) | static_cast<uint32>(b));
}

inline constexpr GroundShadeFallbackMask operator&(GroundShadeFallbackMask a, GroundShadeFallbackMask b) noexcept
{
    return static_cast<GroundShadeFallbackMask>(static_cast<uint32>(a) & static_cast<uint32>(b));
}

inline constexpr bool HasFallbackFlag(GroundShadeFallbackMask value, GroundShadeFallbackMask flag) noexcept
{
    return (static_cast<uint32>(value) & static_cast<uint32>(flag)) != 0u;
}

struct GroundShadeClipmapConfig
{
    uint32 RingCount = 4u;
    uint32 TilesPerSide = 16u;
    uint32 TexelsPerTile = 16u;
    float32 InnerTileWorldMeters = 4.0f;
    float32 MinCachedSlopeCos = 0.65f;
};

struct GroundShadeSampleQuery
{
    bool UseCache = false;
    uint32 RingIndex = 0u;
    uint32 TileSlotX = 0u;
    uint32 TileSlotY = 0u;
    float32 U = 0.0f;
    float32 V = 0.0f;
    GroundShadeFallbackMask FallbackReason = GroundShadeFallbackMask::None;
    GroundShadeTexel Texel{};
};

/// Camera-centered toroidal clipmap cache storing pre-evaluated multi-layer ground
/// shading texels across concentric resolution rings.
class GroundShadeClipmap
{
public:
    using EvaluatorFn = std::function<GroundShadeTexel(float32 worldX, float32 worldZ, float32 texelWorldSize)>;

    explicit GroundShadeClipmap(const GroundShadeClipmapConfig& config = {});

    const GroundShadeClipmapConfig& Config() const noexcept { return m_Config; }

    /// Snap each ring's tile origin to the camera position and mark only newly
    /// entered border tiles dirty. Returns the number of newly dirtied tiles.
    uint32 UpdateCamera(float32 worldX, float32 worldZ);

    /// Invalidate every cached tile intersecting the given world-space XZ rectangle.
    uint32 InvalidateWorldRect(float32 minX, float32 minZ, float32 maxX, float32 maxZ);

    /// Bake up to @p maxTiles dirty tiles (innermost rings first).
    uint32 BakePendingTiles(uint32 maxTiles, const EvaluatorFn& evaluator);

    /// Sample the finest valid ring covering (worldX, worldZ), falling back to live
    /// evaluation when slope, dynamic flags, bounds, or tile readiness disallow caching.
    GroundShadeSampleQuery Sample(
        float32 worldX,
        float32 worldZ,
        float32 surfaceNormalY,
        GroundShadeFallbackMask dynamicFlags = GroundShadeFallbackMask::None) const;

    uint32 PendingDirtyTileCount() const noexcept;
    uint32 ValidTileCount() const noexcept;

private:
    struct TileState
    {
        int32 WorldTileX = 0;
        int32 WorldTileZ = 0;
        bool Valid = false;
        bool Dirty = true;
        std::vector<GroundShadeTexel> Texels;
    };

    struct Ring
    {
        float32 TileWorldMeters = 4.0f;
        int32 OriginTileX = 0;
        int32 OriginTileZ = 0;
        bool Initialized = false;
        std::vector<TileState> Tiles;
    };

    static int32 WrapSlot(int32 value, uint32 period) noexcept;
    std::size_t TileFlatIndex(uint32 slotX, uint32 slotZ) const noexcept;

    GroundShadeClipmapConfig m_Config{};
    std::vector<Ring> m_Rings;
};

} // namespace GameEngine::Terrain
