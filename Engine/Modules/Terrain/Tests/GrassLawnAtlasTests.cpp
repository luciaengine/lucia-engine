#include <gtest/gtest.h>

#include "Terrain/GrassLawnAtlas.h"

#include <numeric>

namespace
{

using namespace GameEngine;

double TileMeanCoverage(const Terrain::GrassLawnAtlasData& atlas, uint32 level, uint32 azIdx, uint32 slIdx)
{
    const uint32 tileSize = atlas.TileSize >> level;
    const uint32 atlasWidth = atlas.LevelWidth(level);
    const uint32 ox = azIdx * tileSize;
    const uint32 oy = slIdx * tileSize;
    double sum = 0.0;
    const std::vector<uint8>& map0 = atlas.Map0Mips[level];
    for (uint32 y = 0; y < tileSize; ++y)
    {
        for (uint32 x = 0; x < tileSize; ++x)
        {
            const std::size_t idx = (static_cast<std::size_t>(oy + y) * atlasWidth + (ox + x)) * 4u;
            sum += static_cast<double>(map0[idx + 3u]) / 255.0;
        }
    }
    return sum / static_cast<double>(tileSize * tileSize);
}

TEST(GrassLawnAtlasTests, SlopeGridCoversSteepToGrazingGeometrically)
{
    EXPECT_NEAR(Terrain::GrassLawnSlopeCot(0u), Terrain::kGrassLawnMinCot, 1e-5f);
    EXPECT_NEAR(Terrain::GrassLawnSlopeCot(Terrain::kGrassLawnSlopeCount - 1u), Terrain::kGrassLawnMaxCot, 1e-3f);

    float prevCot = 0.0f;
    for (uint32 i = 0u; i < Terrain::kGrassLawnSlopeCount; ++i)
    {
        const float cot = Terrain::GrassLawnSlopeCot(i);
        EXPECT_GT(cot, prevCot);
        EXPECT_NEAR(Terrain::GrassLawnCotToSlopeCoord(cot), static_cast<float>(i), 1e-4f);
        prevCot = cot;
    }
}

TEST(GrassLawnAtlasTests, BakedAtlasHasValidPerTileMipsAndGrazingShearedHeightCoverage)
{
    constexpr uint32 kTestTileSize = 32u;
    const Terrain::GrassLawnAtlasData atlas = Terrain::BakeGrassLawnAtlas(kTestTileSize);
    ASSERT_TRUE(atlas.IsValid());
    EXPECT_EQ(atlas.MipCount, Terrain::GrassLawnMipCount(kTestTileSize));
    EXPECT_EQ(atlas.MipCount, 4u);

    // Every sheared view must sample non-zero blade heights, and grazing elevation (sl=10)
    // must cover strictly more area than steep near-vertical overhead (sl=0) due to sheared overlap.
    double steepMean = 0.0;
    double grazingMean = 0.0;
    for (uint32 az = 0u; az < atlas.AzimuthCount; ++az)
    {
        steepMean += TileMeanCoverage(atlas, 0u, az, 0u);
        grazingMean += TileMeanCoverage(atlas, 0u, az, 10u);
    }
    steepMean /= static_cast<double>(atlas.AzimuthCount);
    grazingMean /= static_cast<double>(atlas.AzimuthCount);

    EXPECT_GT(steepMean, 0.05);
    EXPECT_LT(steepMean, 0.70);
    EXPECT_GT(grazingMean, steepMean + 0.15);

    // Verify bottom mip (4x4 per tile) preserves coverage and contains nonzero sheared hit heights.
    const double bottomGrazingCov = TileMeanCoverage(atlas, atlas.MipCount - 1u, 0u, 10u);
    EXPECT_GT(bottomGrazingCov, 0.50);

    bool sawNonZeroHeight = false;
    for (std::size_t i = 2u; i < atlas.Map1Mips[0].size(); i += 4u)
    {
        if (atlas.Map1Mips[0][i] > 0u)
        {
            sawNonZeroHeight = true;
            break;
        }
    }
    EXPECT_TRUE(sawNonZeroHeight);
}

} // namespace
