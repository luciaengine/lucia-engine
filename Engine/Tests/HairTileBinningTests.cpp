#include "Engine/Rendering/Pipeline/Features/HairRenderFeature.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace
{
using GameEngine::Engine::Renderer::HairTileBinConfig;

struct Vec2
{
    float x = 0.0f;
    float y = 0.0f;
};

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Vec4
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

float Smoothstep(float edge0, float edge1, float x)
{
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Mirrors HairErf in Engine/Modules/Rendering/Shaders/Includes/hair_lighting.glsl.
float HairErf(float x)
{
    const float s = (x > 0.0f) ? 1.0f : ((x < 0.0f) ? -1.0f : 0.0f);
    const float a = std::abs(x);
    const float t = 1.0f / (1.0f + 0.3275911f * a);
    const float poly =
        (((((1.061405429f * t - 1.453152027f) * t) + 1.421413741f) * t - 0.284496736f) * t + 0.254829592f) * t;
    return s * (1.0f - poly * std::exp(-a * a));
}

// Mirrors HairAnalyticCoverage in Engine/Modules/Rendering/Shaders/Includes/hair_lighting.glsl.
float HairAnalyticCoverage(float distPx, float pixelRadius, float aaWidth)
{
    const float r = std::max(pixelRadius, 0.0f);
    const float w = std::max(aaWidth, 1e-4f);
    if (r <= 1e-6f || distPx >= r + w)
        return 0.0f;
    const float invSqrt2Sigma = 1.77245385f / w;
    const float raw = 0.5f * (HairErf((r - distPx) * invSqrt2Sigma) + HairErf((r + distPx) * invSqrt2Sigma));
    const float edgeFade = 1.0f - Smoothstep(r + 0.65f * w, r + w, distPx);
    return std::clamp(raw * edgeFade, 0.0f, 1.0f);
}

// Mirrors HairSegmentIntersectsRect in Engine/Modules/Rendering/Shaders/Includes/hair_lighting.glsl.
bool HairSegmentIntersectsRect(Vec2 p0, Vec2 p1, Vec2 rectMin, Vec2 rectMax)
{
    const Vec2 d{p1.x - p0.x, p1.y - p0.y};
    float tMin = 0.0f;
    float tMax = 1.0f;

    if (std::abs(d.x) < 1e-6f)
    {
        if (p0.x < rectMin.x || p0.x > rectMax.x)
            return false;
    }
    else
    {
        const float invDx = 1.0f / d.x;
        float tx0 = (rectMin.x - p0.x) * invDx;
        float tx1 = (rectMax.x - p0.x) * invDx;
        if (tx0 > tx1)
            std::swap(tx0, tx1);
        tMin = std::max(tMin, tx0);
        tMax = std::min(tMax, tx1);
        if (tMin > tMax)
            return false;
    }

    if (std::abs(d.y) < 1e-6f)
    {
        if (p0.y < rectMin.y || p0.y > rectMax.y)
            return false;
    }
    else
    {
        const float invDy = 1.0f / d.y;
        float ty0 = (rectMin.y - p0.y) * invDy;
        float ty1 = (rectMax.y - p0.y) * invDy;
        if (ty0 > ty1)
            std::swap(ty0, ty1);
        tMin = std::max(tMin, ty0);
        tMax = std::min(tMax, ty1);
        if (tMin > tMax)
            return false;
    }

    return true;
}

bool HairClipClipSpaceSegment(
    Vec4& c0,
    Vec4& c1,
    float& outU0,
    float& outU1)
{
    outU0 = 0.0f;
    outU1 = 1.0f;
    const bool behind0 = (c0.w <= HairTileBinConfig::kMinClipW);
    const bool behind1 = (c1.w <= HairTileBinConfig::kMinClipW);
    if (behind0 && behind1)
        return false;
    if (behind0)
    {
        const float denom = std::max(c1.w - c0.w, 1e-6f);
        const float s = std::clamp((HairTileBinConfig::kMinClipW - c0.w) / denom, 0.0f, 1.0f);
        c0 = Vec4{
            c0.x + (c1.x - c0.x) * s,
            c0.y + (c1.y - c0.y) * s,
            c0.z + (c1.z - c0.z) * s,
            HairTileBinConfig::kMinClipW,
        };
        outU0 = s;
    }
    else if (behind1)
    {
        const float denom = std::max(c0.w - c1.w, 1e-6f);
        const float s = std::clamp((HairTileBinConfig::kMinClipW - c1.w) / denom, 0.0f, 1.0f);
        c1 = Vec4{
            c1.x + (c0.x - c1.x) * s,
            c1.y + (c0.y - c1.y) * s,
            c1.z + (c0.z - c1.z) * s,
            HairTileBinConfig::kMinClipW,
        };
        outU1 = 1.0f - s;
    }
    return true;
}

struct TileBinBuffer
{
    uint32_t tilesX = 0u;
    uint32_t tilesY = 0u;
    std::vector<uint32_t> counts;
    std::vector<uint32_t> segments;
    uint32_t overflowCount = 0u;

    TileBinBuffer(uint32_t width, uint32_t height)
        : tilesX(HairTileBinConfig::ComputeTileCountX(width)),
          tilesY(HairTileBinConfig::ComputeTileCountY(height)),
          counts(size_t(tilesX) * tilesY, 0u),
          segments(size_t(tilesX) * tilesY * HairTileBinConfig::kMaxStrandsPerTile, 0u)
    {
    }

    void BinScreenSegment(
        uint32_t strandIdx,
        uint32_t segIdx,
        Vec2 p0,
        Vec2 p1,
        float ndcZ0,
        float ndcZ1,
        float dilatePx,
        uint32_t width,
        uint32_t height)
    {
        if (std::max(ndcZ0, ndcZ1) <= 0.0f)
            return;
        const float fW = static_cast<float>(width);
        const float fH = static_cast<float>(height);
        const Vec2 minPx{std::min(p0.x, p1.x) - dilatePx, std::min(p0.y, p1.y) - dilatePx};
        const Vec2 maxPx{std::max(p0.x, p1.x) + dilatePx, std::max(p0.y, p1.y) + dilatePx};
        if (maxPx.x < 0.0f || maxPx.y < 0.0f || minPx.x >= fW || minPx.y >= fH)
            return;

        const float invTile = 1.0f / static_cast<float>(HairTileBinConfig::kTileSize);
        const int maxTileX = static_cast<int>(tilesX) - 1;
        const int maxTileY = static_cast<int>(tilesY) - 1;
        const int minTx = std::clamp(static_cast<int>(std::floor(minPx.x * invTile)), 0, maxTileX);
        const int minTy = std::clamp(static_cast<int>(std::floor(minPx.y * invTile)), 0, maxTileY);
        const int maxTx = std::clamp(static_cast<int>(std::floor(maxPx.x * invTile)), 0, maxTileX);
        const int maxTy = std::clamp(static_cast<int>(std::floor(maxPx.y * invTile)), 0, maxTileY);
        const uint32_t packed = HairTileBinConfig::PackBinnedSegment(strandIdx, segIdx);

        for (int ty = minTy; ty <= maxTy; ++ty)
        {
            const float rMinY = static_cast<float>(ty * static_cast<int>(HairTileBinConfig::kTileSize)) - dilatePx;
            const float rMaxY = static_cast<float>((ty + 1) * static_cast<int>(HairTileBinConfig::kTileSize)) + dilatePx;
            for (int tx = minTx; tx <= maxTx; ++tx)
            {
                const Vec2 rectMin{
                    static_cast<float>(tx * static_cast<int>(HairTileBinConfig::kTileSize)) - dilatePx,
                    rMinY,
                };
                const Vec2 rectMax{
                    static_cast<float>((tx + 1) * static_cast<int>(HairTileBinConfig::kTileSize)) + dilatePx,
                    rMaxY,
                };
                if (!HairSegmentIntersectsRect(p0, p1, rectMin, rectMax))
                    continue;
                const uint32_t tileIdx = static_cast<uint32_t>(ty) * tilesX + static_cast<uint32_t>(tx);
                const uint32_t slot = counts[tileIdx]++;
                if (slot < HairTileBinConfig::kMaxStrandsPerTile)
                    segments[size_t(tileIdx) * HairTileBinConfig::kMaxStrandsPerTile + slot] = packed;
                else
                    ++overflowCount;
            }
        }
    }
};

struct FragmentInput
{
    uint32_t strandIdx = 0u;
    uint32_t segIdx = 0u;
    float depth = 0.0f;
    float coverage = 0.0f;
    Vec3 radiance{};
};

struct ResolvedPixel
{
    Vec3 color{};
    float alpha = 0.0f;
    uint32_t storedSlots = 0u;
};

// Mirrors k-buffer insertion, same-strand joint merge, tail accumulation, and resolve in hair_shade.comp.
ResolvedPixel ResolveKBuffer(const std::vector<FragmentInput>& fragments, Vec3 background)
{
    constexpr uint32_t kCap = HairTileBinConfig::kKBufferCapacity;
    std::array<FragmentInput, kCap> entries{};
    uint32_t count = 0u;

    Vec3 tailWeightedColor{};
    float tailAlphaSum = 0.0f;
    float tailTransmittance = 1.0f;

    auto accumulateTail = [&](const FragmentInput& f)
    {
        tailWeightedColor.x += f.radiance.x * f.coverage;
        tailWeightedColor.y += f.radiance.y * f.coverage;
        tailWeightedColor.z += f.radiance.z * f.coverage;
        tailAlphaSum += f.coverage;
        tailTransmittance *= (1.0f - f.coverage);
    };

    for (const FragmentInput& frag : fragments)
    {
        if (frag.coverage <= 1e-4f || frag.depth <= 0.0f)
            continue;

        bool merged = false;
        for (uint32_t m = 0u; m < count; ++m)
        {
            if (entries[m].strandIdx == frag.strandIdx && std::abs(entries[m].depth - frag.depth) < 1e-3f)
            {
                if (frag.coverage > entries[m].coverage)
                    entries[m].coverage = frag.coverage;
                if (frag.depth > entries[m].depth)
                {
                    entries[m].depth = frag.depth;
                    entries[m].segIdx = frag.segIdx;
                    entries[m].radiance = frag.radiance;
                }
                merged = true;
                break;
            }
        }
        if (merged)
            continue;

        if (count == kCap && frag.depth <= entries[kCap - 1u].depth)
        {
            accumulateTail(frag);
            continue;
        }
        if (count == kCap)
            accumulateTail(entries[kCap - 1u]);
        else
            ++count;

        uint32_t insertPos = count - 1u;
        while (insertPos > 0u && frag.depth > entries[insertPos - 1u].depth)
        {
            entries[insertPos] = entries[insertPos - 1u];
            --insertPos;
        }
        entries[insertPos] = frag;
    }

    Vec3 accumColor{};
    float transmittance = 1.0f;
    for (uint32_t k = 0u; k < count; ++k)
    {
        const float w = transmittance * entries[k].coverage;
        accumColor.x += entries[k].radiance.x * w;
        accumColor.y += entries[k].radiance.y * w;
        accumColor.z += entries[k].radiance.z * w;
        transmittance *= (1.0f - entries[k].coverage);
        if (transmittance < 0.01f)
            break;
    }

    if (tailAlphaSum > 1e-4f && transmittance > 0.01f)
    {
        const Vec3 tailRad{
            tailWeightedColor.x / tailAlphaSum,
            tailWeightedColor.y / tailAlphaSum,
            tailWeightedColor.z / tailAlphaSum,
        };
        const float tailCov = std::clamp(1.0f - tailTransmittance, 0.0f, 1.0f);
        const float w = transmittance * tailCov;
        accumColor.x += tailRad.x * w;
        accumColor.y += tailRad.y * w;
        accumColor.z += tailRad.z * w;
        transmittance *= (1.0f - tailCov);
    }

    const float accumAlpha = std::clamp(1.0f - transmittance, 0.0f, 1.0f);
    return ResolvedPixel{
        Vec3{
            accumColor.x + background.x * (1.0f - accumAlpha),
            accumColor.y + background.y * (1.0f - accumAlpha),
            accumColor.z + background.z * (1.0f - accumAlpha),
        },
        accumAlpha,
        count,
    };
}
} // namespace

TEST(HairTileBinningTests, SegmentPackingRoundTripsAcrossBounds)
{
    EXPECT_EQ(HairTileBinConfig::kTileSize, 16u);
    EXPECT_EQ(HairTileBinConfig::kMaxStrandsPerTile, 256u);

    const std::array<std::pair<uint32_t, uint32_t>, 5> cases = {{
        {0u, 0u},
        {1u, 1u},
        {42u, 17u},
        {HairTileBinConfig::kMaxStrandIndex, HairTileBinConfig::kSegmentIndexMask},
        {123456u, 511u},
    }};
    for (const auto& [strand, seg] : cases)
    {
        const uint32_t packed = HairTileBinConfig::PackBinnedSegment(strand, seg);
        EXPECT_EQ(HairTileBinConfig::UnpackStrandIndex(packed), strand);
        EXPECT_EQ(HairTileBinConfig::UnpackSegmentIndex(packed), seg);
    }
}

TEST(HairTileBinningTests, TileGridRoundsUpTo16PixelTiles)
{
    EXPECT_EQ(HairTileBinConfig::ComputeTileCountX(1u), 1u);
    EXPECT_EQ(HairTileBinConfig::ComputeTileCountX(16u), 1u);
    EXPECT_EQ(HairTileBinConfig::ComputeTileCountX(17u), 2u);
    EXPECT_EQ(HairTileBinConfig::ComputeTileCountX(32u), 2u);
    EXPECT_EQ(HairTileBinConfig::ComputeTileCountX(1920u), 120u);
    EXPECT_EQ(HairTileBinConfig::ComputeTileCountY(1080u), 68u);
}

TEST(HairTileBinningTests, DiagonalBinningCullsFarCornersAndBoundaryBinsBothSides)
{
    TileBinBuffer buf(64u, 64u);
    ASSERT_EQ(buf.tilesX, 4u);
    ASSERT_EQ(buf.tilesY, 4u);

    // Diagonal segment from top-left tile (0,0) to bottom-right tile (3,3).
    buf.BinScreenSegment(0u, 0u, Vec2{2.0f, 2.0f}, Vec2{62.0f, 62.0f}, 0.5f, 0.5f, 1.5f, 64u, 64u);
    EXPECT_GT(buf.counts[0u * 4u + 0u], 0u);
    EXPECT_GT(buf.counts[1u * 4u + 1u], 0u);
    EXPECT_GT(buf.counts[2u * 4u + 2u], 0u);
    EXPECT_GT(buf.counts[3u * 4u + 3u], 0u);
    EXPECT_EQ(buf.counts[0u * 4u + 3u], 0u) << "Top-right far corner must be culled by slab test";
    EXPECT_EQ(buf.counts[3u * 4u + 0u], 0u) << "Bottom-left far corner must be culled by slab test";
    EXPECT_EQ(buf.overflowCount, 0u);

    // Off-screen and behind-far-plane segments must produce zero binned entries.
    TileBinBuffer culled(64u, 64u);
    culled.BinScreenSegment(1u, 0u, Vec2{-50.0f, 10.0f}, Vec2{-10.0f, 30.0f}, 0.5f, 0.5f, 2.0f, 64u, 64u);
    culled.BinScreenSegment(2u, 0u, Vec2{20.0f, 20.0f}, Vec2{40.0f, 40.0f}, -0.5f, 0.0f, 2.0f, 64u, 64u);
    for (uint32_t c : culled.counts)
        EXPECT_EQ(c, 0u);

    // Vertical strand straddling the x=16 boundary between tiles (0,0) and (1,0).
    TileBinBuffer boundary(32u, 32u);
    boundary.BinScreenSegment(3u, 0u, Vec2{16.0f, 4.0f}, Vec2{16.0f, 12.0f}, 0.6f, 0.6f, 2.0f, 32u, 32u);
    EXPECT_EQ(boundary.counts[0u], 1u);
    EXPECT_EQ(boundary.counts[1u], 1u);
    EXPECT_EQ(boundary.counts[2u], 0u);
    EXPECT_EQ(boundary.counts[3u], 0u);
}

TEST(HairTileBinningTests, TileOverflowClampsStoredListAndCountsExcess)
{
    TileBinBuffer buf(16u, 16u);
    constexpr uint32_t kExtra = 17u;
    const uint32_t total = HairTileBinConfig::kMaxStrandsPerTile + kExtra;
    for (uint32_t s = 0u; s < total; ++s)
        buf.BinScreenSegment(s, 0u, Vec2{8.0f, 4.0f}, Vec2{8.0f, 12.0f}, 0.5f, 0.5f, 1.0f, 16u, 16u);

    EXPECT_EQ(buf.counts[0u], total);
    EXPECT_EQ(buf.overflowCount, kExtra);
    const uint32_t clampedCount = std::min(buf.counts[0u], HairTileBinConfig::kMaxStrandsPerTile);
    EXPECT_EQ(clampedCount, HairTileBinConfig::kMaxStrandsPerTile);
    EXPECT_EQ(HairTileBinConfig::UnpackStrandIndex(buf.segments[0u]), 0u);
    EXPECT_EQ(HairTileBinConfig::UnpackStrandIndex(buf.segments[clampedCount - 1u]), clampedCount - 1u);
}

TEST(HairTileBinningTests, NearPlaneClipPreservesVisibleHalfAndRejectsFullyBehind)
{
    Vec4 behind0{0.0f, 0.0f, 0.0f, -1.0f};
    Vec4 behind1{0.0f, 0.0f, 0.0f, -0.5f};
    float u0 = 0.0f;
    float u1 = 0.0f;
    EXPECT_FALSE(HairClipClipSpaceSegment(behind0, behind1, u0, u1));

    Vec4 c0{0.0f, 0.0f, 0.0f, -1.0f};
    Vec4 c1{2.0f, 4.0f, 1.0f, 1.0f};
    EXPECT_TRUE(HairClipClipSpaceSegment(c0, c1, u0, u1));
    EXPECT_NEAR(c0.w, HairTileBinConfig::kMinClipW, 1e-6f);
    EXPECT_NEAR(c1.w, 1.0f, 1e-6f);
    EXPECT_GT(u0, 0.49f);
    EXPECT_NEAR(u1, 1.0f, 1e-6f);
}

TEST(HairTileBinningTests, AnalyticCoverageIsEnergyConservingAndMonotonic)
{
    constexpr float kAa = HairTileBinConfig::kAaFilterWidthPx;
    EXPECT_FLOAT_EQ(HairAnalyticCoverage(0.0f, 0.0f, kAa), 0.0f);
    EXPECT_FLOAT_EQ(HairAnalyticCoverage(3.5f, 2.5f, kAa), 0.0f);
    EXPECT_NEAR(HairAnalyticCoverage(0.0f, 3.0f, kAa), 1.0f, 1e-3f);
    EXPECT_NEAR(HairAnalyticCoverage(3.0f, 3.0f, kAa), 0.5f, 1e-3f);

    // Thin sub-pixel strand center coverage approximates diameter 2r smoothly.
    const float covThin = HairAnalyticCoverage(0.0f, 0.1f, kAa);
    EXPECT_NEAR(covThin, 0.2f, 0.02f);

    float prev = 1.0f;
    for (int i = 0; i <= 40; ++i)
    {
        const float d = static_cast<float>(i) * 0.1f;
        const float cov = HairAnalyticCoverage(d, 2.0f, kAa);
        EXPECT_GE(cov, 0.0f);
        EXPECT_LE(cov, prev + 1e-6f);
        prev = cov;
    }
}

TEST(HairTileBinningTests, KBufferResolveIsOrderIndependentAndHandlesJointMergeAndTail)
{
    const Vec3 bg{0.0f, 0.0f, 0.0f};
    const FragmentInput nearRed{10u, 0u, 0.8f, 0.5f, Vec3{1.0f, 0.0f, 0.0f}};
    const FragmentInput midGreen{20u, 0u, 0.5f, 0.5f, Vec3{0.0f, 1.0f, 0.0f}};
    const FragmentInput farBlue{30u, 0u, 0.2f, 0.5f, Vec3{0.0f, 0.0f, 1.0f}};

    // Expected front-to-back composite: 0.5*R + 0.25*G + 0.125*B, alpha = 0.875.
    std::array<FragmentInput, 3> order = {nearRed, midGreen, farBlue};
    std::array<size_t, 3> perm = {0u, 1u, 2u};
    do
    {
        const std::vector<FragmentInput> input = {order[perm[0]], order[perm[1]], order[perm[2]]};
        const ResolvedPixel res = ResolveKBuffer(input, bg);
        EXPECT_EQ(res.storedSlots, 3u);
        EXPECT_NEAR(res.color.x, 0.5f, 1e-5f);
        EXPECT_NEAR(res.color.y, 0.25f, 1e-5f);
        EXPECT_NEAR(res.color.z, 0.125f, 1e-5f);
        EXPECT_NEAR(res.alpha, 0.875f, 1e-5f);
    } while (std::next_permutation(perm.begin(), perm.end()));

    // Adjacent segments on the same strand at equal depth merge instead of double-blending.
    const ResolvedPixel joint = ResolveKBuffer(
        {
            FragmentInput{7u, 0u, 0.6000f, 0.4f, Vec3{0.8f, 0.4f, 0.2f}},
            FragmentInput{7u, 1u, 0.6002f, 0.5f, Vec3{0.8f, 0.4f, 0.2f}},
        },
        bg);
    EXPECT_EQ(joint.storedSlots, 1u);
    EXPECT_NEAR(joint.alpha, 0.5f, 1e-5f);

    // Same strand curling back at a distinct depth keeps both layers.
    const ResolvedPixel curl = ResolveKBuffer(
        {
            FragmentInput{7u, 0u, 0.6f, 0.5f, Vec3{1.0f, 0.0f, 0.0f}},
            FragmentInput{7u, 5u, 0.4f, 0.5f, Vec3{0.0f, 0.0f, 1.0f}},
        },
        bg);
    EXPECT_EQ(curl.storedSlots, 2u);
    EXPECT_NEAR(curl.alpha, 0.75f, 1e-5f);

    // More than kKBufferCapacity overlapping strands preserve opacity via the tail accumulator.
    std::vector<FragmentInput> dense;
    for (uint32_t i = 0u; i < 12u; ++i)
    {
        dense.push_back(FragmentInput{
            i, 0u, 0.1f + 0.07f * static_cast<float>(i), 0.25f, Vec3{0.6f, 0.3f, 0.1f}});
    }
    const ResolvedPixel denseRes = ResolveKBuffer(dense, bg);
    EXPECT_EQ(denseRes.storedSlots, HairTileBinConfig::kKBufferCapacity);
    // 1 - 0.75^12 ~= 0.9683
    EXPECT_NEAR(denseRes.alpha, 1.0f - std::pow(0.75f, 12.0f), 1e-3f);
    EXPECT_TRUE(std::isfinite(denseRes.color.x));
    EXPECT_TRUE(std::isfinite(denseRes.color.y));
    EXPECT_TRUE(std::isfinite(denseRes.color.z));
}
