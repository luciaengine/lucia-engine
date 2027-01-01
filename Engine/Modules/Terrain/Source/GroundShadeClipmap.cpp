#include "Terrain/GroundShadeClipmap.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Terrain
{

GroundShadeClipmap::GroundShadeClipmap(const GroundShadeClipmapConfig& config)
    : m_Config(config)
{
    m_Config.RingCount = std::max(1u, m_Config.RingCount);
    m_Config.TilesPerSide = std::max(2u, m_Config.TilesPerSide);
    m_Config.TexelsPerTile = std::max(1u, m_Config.TexelsPerTile);
    m_Config.InnerTileWorldMeters = std::max(0.25f, m_Config.InnerTileWorldMeters);
    m_Config.MinCachedSlopeCos = Math::Clamp01(m_Config.MinCachedSlopeCos);

    const std::size_t tileCount = static_cast<std::size_t>(m_Config.TilesPerSide) * m_Config.TilesPerSide;
    const std::size_t texelsPerTile = static_cast<std::size_t>(m_Config.TexelsPerTile) * m_Config.TexelsPerTile;

    m_Rings.resize(m_Config.RingCount);
    for (uint32 r = 0u; r < m_Config.RingCount; ++r)
    {
        Ring& ring = m_Rings[r];
        ring.TileWorldMeters = m_Config.InnerTileWorldMeters * static_cast<float32>(1u << r);
        ring.Tiles.resize(tileCount);
        for (TileState& tile : ring.Tiles)
        {
            tile.Valid = false;
            tile.Dirty = true;
            tile.Texels.resize(texelsPerTile);
        }
    }
}

int32 GroundShadeClipmap::WrapSlot(int32 value, uint32 period) noexcept
{
    const int32 p = static_cast<int32>(period);
    const int32 mod = value % p;
    return mod < 0 ? mod + p : mod;
}

std::size_t GroundShadeClipmap::TileFlatIndex(uint32 slotX, uint32 slotZ) const noexcept
{
    return static_cast<std::size_t>(slotZ) * m_Config.TilesPerSide + slotX;
}

uint32 GroundShadeClipmap::UpdateCamera(float32 worldX, float32 worldZ)
{
    const int32 halfTiles = static_cast<int32>(m_Config.TilesPerSide / 2u);
    uint32 newlyDirtied = 0u;

    for (Ring& ring : m_Rings)
    {
        const int32 centerTileX = static_cast<int32>(std::floor(worldX / ring.TileWorldMeters));
        const int32 centerTileZ = static_cast<int32>(std::floor(worldZ / ring.TileWorldMeters));
        const int32 newOriginX = centerTileX - halfTiles;
        const int32 newOriginZ = centerTileZ - halfTiles;

        if (ring.Initialized && newOriginX == ring.OriginTileX && newOriginZ == ring.OriginTileZ)
        {
            continue;
        }

        ring.OriginTileX = newOriginX;
        ring.OriginTileZ = newOriginZ;
        ring.Initialized = true;

        for (uint32 dz = 0u; dz < m_Config.TilesPerSide; ++dz)
        {
            const int32 worldTileZ = newOriginZ + static_cast<int32>(dz);
            const uint32 slotZ = static_cast<uint32>(WrapSlot(worldTileZ, m_Config.TilesPerSide));
            for (uint32 dx = 0u; dx < m_Config.TilesPerSide; ++dx)
            {
                const int32 worldTileX = newOriginX + static_cast<int32>(dx);
                const uint32 slotX = static_cast<uint32>(WrapSlot(worldTileX, m_Config.TilesPerSide));
                TileState& tile = ring.Tiles[TileFlatIndex(slotX, slotZ)];
                if (!tile.Valid || tile.WorldTileX != worldTileX || tile.WorldTileZ != worldTileZ)
                {
                    if (!tile.Dirty || tile.WorldTileX != worldTileX || tile.WorldTileZ != worldTileZ)
                    {
                        ++newlyDirtied;
                    }
                    tile.WorldTileX = worldTileX;
                    tile.WorldTileZ = worldTileZ;
                    tile.Valid = false;
                    tile.Dirty = true;
                }
            }
        }
    }

    return newlyDirtied;
}

uint32 GroundShadeClipmap::InvalidateWorldRect(float32 minX, float32 minZ, float32 maxX, float32 maxZ)
{
    if (minX > maxX)
        std::swap(minX, maxX);
    if (minZ > maxZ)
        std::swap(minZ, maxZ);

    uint32 invalidated = 0u;
    for (Ring& ring : m_Rings)
    {
        if (!ring.Initialized)
            continue;

        const int32 tileMinX = static_cast<int32>(std::floor(minX / ring.TileWorldMeters));
        const int32 tileMaxX = static_cast<int32>(std::floor(maxX / ring.TileWorldMeters));
        const int32 tileMinZ = static_cast<int32>(std::floor(minZ / ring.TileWorldMeters));
        const int32 tileMaxZ = static_cast<int32>(std::floor(maxZ / ring.TileWorldMeters));

        const int32 ringMaxX = ring.OriginTileX + static_cast<int32>(m_Config.TilesPerSide) - 1;
        const int32 ringMaxZ = ring.OriginTileZ + static_cast<int32>(m_Config.TilesPerSide) - 1;

        const int32 overlapMinX = std::max(tileMinX, ring.OriginTileX);
        const int32 overlapMaxX = std::min(tileMaxX, ringMaxX);
        const int32 overlapMinZ = std::max(tileMinZ, ring.OriginTileZ);
        const int32 overlapMaxZ = std::min(tileMaxZ, ringMaxZ);
        if (overlapMinX > overlapMaxX || overlapMinZ > overlapMaxZ)
            continue;

        for (int32 wz = overlapMinZ; wz <= overlapMaxZ; ++wz)
        {
            const uint32 slotZ = static_cast<uint32>(WrapSlot(wz, m_Config.TilesPerSide));
            for (int32 wx = overlapMinX; wx <= overlapMaxX; ++wx)
            {
                const uint32 slotX = static_cast<uint32>(WrapSlot(wx, m_Config.TilesPerSide));
                TileState& tile = ring.Tiles[TileFlatIndex(slotX, slotZ)];
                if (tile.Valid || !tile.Dirty)
                {
                    tile.Valid = false;
                    tile.Dirty = true;
                    ++invalidated;
                }
            }
        }
    }
    return invalidated;
}

uint32 GroundShadeClipmap::BakePendingTiles(uint32 maxTiles, const EvaluatorFn& evaluator)
{
    if (maxTiles == 0u || !evaluator)
        return 0u;

    uint32 baked = 0u;
    const uint32 side = m_Config.TexelsPerTile;
    for (Ring& ring : m_Rings)
    {
        if (!ring.Initialized)
            continue;

        const float32 texelSize = ring.TileWorldMeters / static_cast<float32>(side);
        for (TileState& tile : ring.Tiles)
        {
            if (!tile.Dirty)
                continue;

            const float32 baseX = static_cast<float32>(tile.WorldTileX) * ring.TileWorldMeters;
            const float32 baseZ = static_cast<float32>(tile.WorldTileZ) * ring.TileWorldMeters;
            for (uint32 ty = 0u; ty < side; ++ty)
            {
                const float32 wz = baseZ + (static_cast<float32>(ty) + 0.5f) * texelSize;
                for (uint32 tx = 0u; tx < side; ++tx)
                {
                    const float32 wx = baseX + (static_cast<float32>(tx) + 0.5f) * texelSize;
                    tile.Texels[static_cast<std::size_t>(ty) * side + tx] = evaluator(wx, wz, texelSize);
                }
            }
            tile.Dirty = false;
            tile.Valid = true;
            ++baked;
            if (baked >= maxTiles)
                return baked;
        }
    }
    return baked;
}

GroundShadeSampleQuery GroundShadeClipmap::Sample(
    float32 worldX,
    float32 worldZ,
    float32 surfaceNormalY,
    GroundShadeFallbackMask dynamicFlags) const
{
    GroundShadeSampleQuery query{};
    if (dynamicFlags != GroundShadeFallbackMask::None)
    {
        query.FallbackReason = dynamicFlags;
        return query;
    }
    if (surfaceNormalY < m_Config.MinCachedSlopeCos)
    {
        query.FallbackReason = GroundShadeFallbackMask::SteepSlope;
        return query;
    }

    bool coveredByAnyRing = false;
    for (uint32 r = 0u; r < m_Config.RingCount; ++r)
    {
        const Ring& ring = m_Rings[r];
        if (!ring.Initialized)
            continue;

        const int32 tileX = static_cast<int32>(std::floor(worldX / ring.TileWorldMeters));
        const int32 tileZ = static_cast<int32>(std::floor(worldZ / ring.TileWorldMeters));
        if (tileX < ring.OriginTileX || tileX >= ring.OriginTileX + static_cast<int32>(m_Config.TilesPerSide) ||
            tileZ < ring.OriginTileZ || tileZ >= ring.OriginTileZ + static_cast<int32>(m_Config.TilesPerSide))
        {
            continue;
        }

        coveredByAnyRing = true;
        const uint32 slotX = static_cast<uint32>(WrapSlot(tileX, m_Config.TilesPerSide));
        const uint32 slotZ = static_cast<uint32>(WrapSlot(tileZ, m_Config.TilesPerSide));
        const TileState& tile = ring.Tiles[TileFlatIndex(slotX, slotZ)];
        if (!tile.Valid || tile.Dirty || tile.WorldTileX != tileX || tile.WorldTileZ != tileZ)
        {
            continue;
        }

        const float32 localX = Math::Clamp01((worldX - static_cast<float32>(tileX) * ring.TileWorldMeters) / ring.TileWorldMeters);
        const float32 localZ = Math::Clamp01((worldZ - static_cast<float32>(tileZ) * ring.TileWorldMeters) / ring.TileWorldMeters);
        const uint32 tx = std::min(m_Config.TexelsPerTile - 1u, static_cast<uint32>(localX * static_cast<float32>(m_Config.TexelsPerTile)));
        const uint32 ty = std::min(m_Config.TexelsPerTile - 1u, static_cast<uint32>(localZ * static_cast<float32>(m_Config.TexelsPerTile)));

        query.UseCache = true;
        query.RingIndex = r;
        query.TileSlotX = slotX;
        query.TileSlotY = slotZ;
        query.U = localX;
        query.V = localZ;
        query.FallbackReason = GroundShadeFallbackMask::None;
        query.Texel = tile.Texels[static_cast<std::size_t>(ty) * m_Config.TexelsPerTile + tx];
        return query;
    }

    query.FallbackReason = coveredByAnyRing ? GroundShadeFallbackMask::TilePending : GroundShadeFallbackMask::OutOfRings;
    return query;
}

uint32 GroundShadeClipmap::PendingDirtyTileCount() const noexcept
{
    uint32 count = 0u;
    for (const Ring& ring : m_Rings)
    {
        for (const TileState& tile : ring.Tiles)
        {
            if (tile.Dirty)
                ++count;
        }
    }
    return count;
}

uint32 GroundShadeClipmap::ValidTileCount() const noexcept
{
    uint32 count = 0u;
    for (const Ring& ring : m_Rings)
    {
        for (const TileState& tile : ring.Tiles)
        {
            if (tile.Valid)
                ++count;
        }
    }
    return count;
}

} // namespace GameEngine::Terrain
