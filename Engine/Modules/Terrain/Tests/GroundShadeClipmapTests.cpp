#include "Terrain/GroundShadeClipmap.h"

#include <gtest/gtest.h>

#include <cmath>

namespace GameEngine::Terrain
{
namespace
{

GroundShadeTexel EvalPattern(float32 wx, float32 wz, float32)
{
    const auto r = static_cast<uint8>(std::fmod(std::abs(wx) * 3.0f, 255.0f));
    const auto g = static_cast<uint8>(std::fmod(std::abs(wz) * 5.0f, 255.0f));
    return GroundShadeTexel{{r, g, 128u, 255u}, {128u, 128u, 255u, 200u}};
}

TEST(GroundShadeClipmap, InitialBakePrioritizesInnerRingsAndReturnsExpectedTexel)
{
    GroundShadeClipmapConfig cfg{};
    cfg.RingCount = 3u;
    cfg.TilesPerSide = 4u;
    cfg.TexelsPerTile = 4u;
    cfg.InnerTileWorldMeters = 4.0f;

    GroundShadeClipmap clipmap(cfg);
    clipmap.UpdateCamera(0.0f, 0.0f);
    EXPECT_EQ(clipmap.PendingDirtyTileCount(), 48u);

    // Baking one ring's worth fills ring 0 first.
    const uint32 baked = clipmap.BakePendingTiles(16u, EvalPattern);
    EXPECT_EQ(baked, 16u);
    EXPECT_EQ(clipmap.ValidTileCount(), 16u);

    const GroundShadeSampleQuery hit = clipmap.Sample(1.5f, 2.5f, 1.0f);
    EXPECT_TRUE(hit.UseCache);
    EXPECT_EQ(hit.RingIndex, 0u);
    EXPECT_EQ(hit.FallbackReason, GroundShadeFallbackMask::None);

    // Unbaked outer ring falls back with TilePending.
    const GroundShadeSampleQuery miss = clipmap.Sample(10.0f, 10.0f, 1.0f);
    EXPECT_FALSE(miss.UseCache);
    EXPECT_EQ(miss.FallbackReason, GroundShadeFallbackMask::TilePending);

    // Outside every ring falls back with OutOfRings.
    const GroundShadeSampleQuery farMiss = clipmap.Sample(500.0f, 500.0f, 1.0f);
    EXPECT_FALSE(farMiss.UseCache);
    EXPECT_EQ(farMiss.FallbackReason, GroundShadeFallbackMask::OutOfRings);
}

TEST(GroundShadeClipmap, CameraShiftPreservesInteriorTilesAndDirtiesBorderOnly)
{
    GroundShadeClipmapConfig cfg{};
    cfg.RingCount = 1u;
    cfg.TilesPerSide = 4u;
    cfg.TexelsPerTile = 2u;
    cfg.InnerTileWorldMeters = 4.0f;

    GroundShadeClipmap clipmap(cfg);
    clipmap.UpdateCamera(0.0f, 0.0f);
    EXPECT_EQ(clipmap.BakePendingTiles(100u, EvalPattern), 16u);
    EXPECT_EQ(clipmap.PendingDirtyTileCount(), 0u);

    // Shift camera by exactly 1 tile in +X: only 4 border tiles invalidate.
    const uint32 dirtied = clipmap.UpdateCamera(4.0f, 0.0f);
    EXPECT_EQ(dirtied, 4u);
    EXPECT_EQ(clipmap.PendingDirtyTileCount(), 4u);
    EXPECT_EQ(clipmap.ValidTileCount(), 12u);
}

TEST(GroundShadeClipmap, WorldRectInvalidationAndDynamicFallbacksWork)
{
    GroundShadeClipmapConfig cfg{};
    cfg.RingCount = 1u;
    cfg.TilesPerSide = 4u;
    cfg.TexelsPerTile = 2u;
    cfg.InnerTileWorldMeters = 4.0f;

    GroundShadeClipmap clipmap(cfg);
    clipmap.UpdateCamera(0.0f, 0.0f);
    clipmap.BakePendingTiles(100u, EvalPattern);

    const uint32 invalidated = clipmap.InvalidateWorldRect(0.5f, 0.5f, 1.5f, 1.5f);
    EXPECT_EQ(invalidated, 1u);
    EXPECT_EQ(clipmap.ValidTileCount(), 15u);

    // Steep slope bypasses cache.
    const GroundShadeSampleQuery steep = clipmap.Sample(-4.0f, -4.0f, 0.2f);
    EXPECT_FALSE(steep.UseCache);
    EXPECT_EQ(steep.FallbackReason, GroundShadeFallbackMask::SteepSlope);

    // Dynamic flags bypass cache with exact reason.
    const GroundShadeSampleQuery edited = clipmap.Sample(-4.0f, -4.0f, 1.0f, GroundShadeFallbackMask::TerrainEdited);
    EXPECT_FALSE(edited.UseCache);
    EXPECT_TRUE(HasFallbackFlag(edited.FallbackReason, GroundShadeFallbackMask::TerrainEdited));

    const GroundShadeSampleQuery cave = clipmap.Sample(-4.0f, -4.0f, 1.0f, GroundShadeFallbackMask::UndergroundCave);
    EXPECT_FALSE(cave.UseCache);
    EXPECT_TRUE(HasFallbackFlag(cave.FallbackReason, GroundShadeFallbackMask::UndergroundCave));

    const GroundShadeSampleQuery snow = clipmap.Sample(-4.0f, -4.0f, 1.0f, GroundShadeFallbackMask::SnowCovered);
    EXPECT_FALSE(snow.UseCache);
    EXPECT_TRUE(HasFallbackFlag(snow.FallbackReason, GroundShadeFallbackMask::SnowCovered));
}

} // namespace
} // namespace GameEngine::Terrain
