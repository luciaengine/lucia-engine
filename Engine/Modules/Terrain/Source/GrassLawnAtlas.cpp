// Sheared-height lawn impostor atlas generator (16 azimuths x 12 cot(elevation) slopes).
// Adapted from SamG-Coder/SmartImposter (MIT License; see THIRD_PARTY_NOTICES.md).

#include "Terrain/GrassLawnAtlas.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>

namespace GameEngine::Terrain
{

namespace
{

constexpr uint32 kGridPerAxis = 9u;
constexpr uint32 kSegmentsPerBlade = 3u;
constexpr uint8 kQuantMax = 255u;

uint32 HashUint(uint32 x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float32 HashFloat(uint32 seed)
{
    return static_cast<float32>(HashUint(seed) & 0x00FFFFFFu) / 16777216.0f;
}

uint8 PackUnorm8(float32 v)
{
    const float32 clamped = std::clamp(v, 0.0f, 1.0f);
    return static_cast<uint8>(std::lround(clamped * 255.0f));
}

struct BladePoint
{
    float32 X = 0.0f;
    float32 Z = 0.0f;
    float32 Y = 0.0f; // normalized height in [0, 1]
    float32 HalfWidth = 0.0f;
    float32 T = 0.0f;
    float32 Nx = 0.0f;
    float32 Nz = 1.0f;
};

struct ProceduralBlade
{
    std::array<BladePoint, kSegmentsPerBlade + 1u> Points{};
    float32 Hash = 0.0f;
    float32 TipAO = 1.0f;
};

std::vector<ProceduralBlade> BuildMeadowPatch()
{
    std::vector<ProceduralBlade> blades;
    blades.reserve(kGridPerAxis * kGridPerAxis);
    constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;

    for (uint32 gz = 0; gz < kGridPerAxis; ++gz)
    {
        for (uint32 gx = 0; gx < kGridPerAxis; ++gx)
        {
            const uint32 id = gz * kGridPerAxis + gx + 17u;
            const float32 jx = (HashFloat(id * 3u + 1u) - 0.5f) * 0.85f;
            const float32 jz = (HashFloat(id * 3u + 2u) - 0.5f) * 0.85f;
            const float32 rx = (static_cast<float32>(gx) + 0.5f + jx) / static_cast<float32>(kGridPerAxis);
            const float32 rz = (static_cast<float32>(gz) + 0.5f + jz) / static_cast<float32>(kGridPerAxis);

            const float32 yaw = HashFloat(id * 7u + 3u) * kTwoPi;
            const float32 dirX = std::cos(yaw);
            const float32 dirZ = std::sin(yaw);
            const float32 lean = 0.02f + 0.06f * HashFloat(id * 7u + 4u);
            const float32 bend = 0.02f + 0.06f * HashFloat(id * 7u + 5u);
            const float32 maxH = 0.48f + 0.52f * HashFloat(id * 7u + 6u);
            const float32 baseWidth = 0.008f + 0.006f * HashFloat(id * 7u + 7u);

            // Alternating blade surface normal pointing sideways + slightly up to avoid flat grey cards.
            const float32 sideX = -dirZ;
            const float32 sideZ = dirX;

            ProceduralBlade blade;
            blade.Hash = HashFloat(id * 13u + 9u);
            blade.TipAO = 0.80f + 0.20f * HashFloat(id * 13u + 11u);
            for (uint32 s = 0; s <= kSegmentsPerBlade; ++s)
            {
                const float32 t = static_cast<float32>(s) / static_cast<float32>(kSegmentsPerBlade);
                const float32 horiz = lean * t + bend * (t * t);
                const float32 taper = 1.0f - 0.85f * (t * t);
                // Normal tilts toward viewer-agnostic blade curvature along its arc.
                const float32 nx = std::clamp(dirX * (0.45f + 0.35f * t) + sideX * 0.15f, -1.0f, 1.0f);
                const float32 nz = std::clamp(dirZ * (0.45f + 0.35f * t) + sideZ * 0.15f, -1.0f, 1.0f);
                blade.Points[s] = {rx + dirX * horiz, rz + dirZ * horiz, maxH * t, baseWidth * taper, t, nx, nz};
            }
            blades.push_back(blade);
        }
    }
    return blades;
}

float32 DistSqPointToSegment2D(float32 px, float32 py, float32 ax, float32 ay, float32 bx, float32 by, float32& outU)
{
    const float32 abx = bx - ax;
    const float32 aby = by - ay;
    const float32 apx = px - ax;
    const float32 apy = py - ay;
    const float32 lenSq = abx * abx + aby * aby;
    outU = lenSq > 1e-8f ? std::clamp((apx * abx + apy * aby) / lenSq, 0.0f, 1.0f) : 0.0f;
    const float32 cx = ax + abx * outU - px;
    const float32 cy = ay + aby * outU - py;
    return cx * cx + cy * cy;
}

void BuildTileMip(const std::vector<uint8>& srcMap0, const std::vector<uint8>& srcMap1, uint32 srcWidth,
                  std::vector<uint8>& dstMap0, std::vector<uint8>& dstMap1, uint32 dstWidth, uint32 tileX,
                  uint32 tileY, uint32 dstTileSize)
{
    const uint32 srcTileSize = dstTileSize * 2u;
    const uint32 srcOriginX = tileX * srcTileSize;
    const uint32 srcOriginY = tileY * srcTileSize;
    const uint32 dstOriginX = tileX * dstTileSize;
    const uint32 dstOriginY = tileY * dstTileSize;

    for (uint32 ty = 0; ty < dstTileSize; ++ty)
    {
        for (uint32 tx = 0; tx < dstTileSize; ++tx)
        {
            float32 covSum = 0.0f;
            float32 tSum = 0.0f;
            float32 aoSum = 0.0f;
            float32 hashSum = 0.0f;
            float32 nxSum = 0.0f;
            float32 nzSum = 0.0f;
            float32 hitSum = 0.0f;
            float32 tipSum = 0.0f;
            float32 emptyAoSum = 0.0f;
            float32 emptyCount = 0.0f;

            for (uint32 oy = 0; oy < 2u; ++oy)
            {
                for (uint32 ox = 0; ox < 2u; ++ox)
                {
                    const uint32 sx = srcOriginX + tx * 2u + ox;
                    const uint32 sy = srcOriginY + ty * 2u + oy;
                    const std::size_t idx = (static_cast<std::size_t>(sy) * srcWidth + sx) * 4u;
                    const float32 cov = static_cast<float32>(srcMap0[idx + 3u]) / 255.0f;
                    const float32 ao = static_cast<float32>(srcMap0[idx + 1u]) / 255.0f;
                    emptyAoSum += ao;
                    emptyCount += 1.0f;
                    if (cov <= 0.0f)
                        continue;
                    covSum += cov;
                    tSum += (static_cast<float32>(srcMap0[idx + 0u]) / 255.0f) * cov;
                    aoSum += ao * cov;
                    hashSum += (static_cast<float32>(srcMap0[idx + 2u]) / 255.0f) * cov;
                    nxSum += (static_cast<float32>(srcMap1[idx + 0u]) / 255.0f) * cov;
                    nzSum += (static_cast<float32>(srcMap1[idx + 1u]) / 255.0f) * cov;
                    hitSum += (static_cast<float32>(srcMap1[idx + 2u]) / 255.0f) * cov;
                    tipSum += (static_cast<float32>(srcMap1[idx + 3u]) / 255.0f) * cov;
                }
            }

            const std::size_t dstIdx =
                (static_cast<std::size_t>(dstOriginY + ty) * dstWidth + (dstOriginX + tx)) * 4u;
            const float32 meanCov = covSum * 0.25f;
            if (covSum > 1e-5f)
            {
                const float32 inv = 1.0f / covSum;
                dstMap0[dstIdx + 0u] = PackUnorm8(tSum * inv);
                dstMap0[dstIdx + 1u] = PackUnorm8(aoSum * inv);
                dstMap0[dstIdx + 2u] = PackUnorm8(hashSum * inv);
                dstMap0[dstIdx + 3u] = PackUnorm8(meanCov);
                dstMap1[dstIdx + 0u] = PackUnorm8(nxSum * inv);
                dstMap1[dstIdx + 1u] = PackUnorm8(nzSum * inv);
                dstMap1[dstIdx + 2u] = PackUnorm8(hitSum * inv);
                dstMap1[dstIdx + 3u] = PackUnorm8(tipSum * inv);
            }
            else
            {
                dstMap0[dstIdx + 0u] = 0u;
                dstMap0[dstIdx + 1u] = PackUnorm8(emptyAoSum / std::max(emptyCount, 1.0f));
                dstMap0[dstIdx + 2u] = 0u;
                dstMap0[dstIdx + 3u] = 0u;
                dstMap1[dstIdx + 0u] = 128u;
                dstMap1[dstIdx + 1u] = 128u;
                dstMap1[dstIdx + 2u] = 0u;
                dstMap1[dstIdx + 3u] = 0u;
            }
        }
    }
}

} // namespace

float32 GrassLawnSlopeCot(uint32 slopeIndex)
{
    const uint32 clamped = std::min(slopeIndex, kGrassLawnSlopeCount - 1u);
    const float32 t = static_cast<float32>(clamped) / static_cast<float32>(kGrassLawnSlopeCount - 1u);
    return kGrassLawnMinCot * std::pow(kGrassLawnMaxCot / kGrassLawnMinCot, t);
}

float32 GrassLawnCotToSlopeCoord(float32 cotElevation)
{
    const float32 clamped = std::clamp(cotElevation, kGrassLawnMinCot, kGrassLawnMaxCot);
    const float32 logRatio = std::log(clamped / kGrassLawnMinCot) / std::log(kGrassLawnMaxCot / kGrassLawnMinCot);
    return std::clamp(logRatio, 0.0f, 1.0f) * static_cast<float32>(kGrassLawnSlopeCount - 1u);
}

uint32 GrassLawnMipCount(uint32 tileSize)
{
    if (tileSize < kGrassLawnMinTileSize || !std::has_single_bit(tileSize))
        return 0u;
    return static_cast<uint32>(std::countr_zero(tileSize / kGrassLawnMinTileSize)) + 1u;
}

bool GrassLawnAtlasData::IsValid() const
{
    if (TileSize < kGrassLawnMinTileSize || !std::has_single_bit(TileSize))
        return false;
    const uint32 expectedMips = GrassLawnMipCount(TileSize);
    if (MipCount == 0u || MipCount != expectedMips)
        return false;
    if (Map0Mips.size() != MipCount || Map1Mips.size() != MipCount)
        return false;
    for (uint32 level = 0; level < MipCount; ++level)
    {
        const std::size_t expectedBytes =
            static_cast<std::size_t>(LevelWidth(level)) * static_cast<std::size_t>(LevelHeight(level)) * 4u;
        if (Map0Mips[level].size() != expectedBytes || Map1Mips[level].size() != expectedBytes)
            return false;
    }
    return true;
}

GrassLawnAtlasData BakeGrassLawnAtlas(uint32 tileSize)
{
    GrassLawnAtlasData atlas;
    if (tileSize < kGrassLawnMinTileSize || !std::has_single_bit(tileSize))
        tileSize = kGrassLawnTileSize;

    atlas.TileSize = tileSize;
    atlas.AzimuthCount = kGrassLawnAzimuthCount;
    atlas.SlopeCount = kGrassLawnSlopeCount;
    atlas.MipCount = GrassLawnMipCount(tileSize);
    atlas.Map0Mips.resize(atlas.MipCount);
    atlas.Map1Mips.resize(atlas.MipCount);

    const uint32 width0 = atlas.LevelWidth(0u);
    const uint32 height0 = atlas.LevelHeight(0u);
    atlas.Map0Mips[0].assign(static_cast<std::size_t>(width0) * height0 * 4u, 0u);
    atlas.Map1Mips[0].assign(static_cast<std::size_t>(width0) * height0 * 4u, 0u);

    const std::vector<ProceduralBlade> patch = BuildMeadowPatch();
    constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;
    const float32 texelSize = 1.0f / static_cast<float32>(tileSize);
    const float32 aaMargin = texelSize * 0.35f;

    std::vector<float32> tileDepth(static_cast<std::size_t>(tileSize) * tileSize, -1.0f);
    std::vector<float32> tileCov(static_cast<std::size_t>(tileSize) * tileSize, 0.0f);

    for (uint32 sl = 0; sl < atlas.SlopeCount; ++sl)
    {
        const float32 shearScale = GrassLawnSlopeCot(sl) * kGrassLawnSlabAspect;
        for (uint32 az = 0; az < atlas.AzimuthCount; ++az)
        {
            const float32 phi = (static_cast<float32>(az) / static_cast<float32>(atlas.AzimuthCount)) * kTwoPi;
            const float32 dirX = std::cos(phi);
            const float32 dirZ = std::sin(phi);
            const float32 shearX = dirX * shearScale;
            const float32 shearZ = dirZ * shearScale;

            const uint32 originX = az * tileSize;
            const uint32 originY = sl * tileSize;

            std::fill(tileDepth.begin(), tileDepth.end(), -1.0f);
            std::fill(tileCov.begin(), tileCov.end(), 0.0f);

            // Clear base ground texels in this tile (soil exposed between steep blades).
            for (uint32 ty = 0; ty < tileSize; ++ty)
            {
                for (uint32 tx = 0; tx < tileSize; ++tx)
                {
                    const std::size_t dstIdx =
                        (static_cast<std::size_t>(originY + ty) * width0 + (originX + tx)) * 4u;
                    atlas.Map0Mips[0][dstIdx + 0u] = 0u;
                    atlas.Map0Mips[0][dstIdx + 1u] = 200u;
                    atlas.Map0Mips[0][dstIdx + 2u] = 0u;
                    atlas.Map0Mips[0][dstIdx + 3u] = 0u;
                    atlas.Map1Mips[0][dstIdx + 0u] = 128u;
                    atlas.Map1Mips[0][dstIdx + 1u] = 128u;
                    atlas.Map1Mips[0][dstIdx + 2u] = 0u;
                    atlas.Map1Mips[0][dstIdx + 3u] = 0u;
                }
            }

            // Rasterize every blade segment projected onto the y = 1 top plane under sheared coordinates:
            // q(p) = (p.x + shearX * (1 - p.y), p.z + shearZ * (1 - p.y)).
            for (const ProceduralBlade& blade : patch)
            {
                for (uint32 s = 0; s < kSegmentsPerBlade; ++s)
                {
                    const BladePoint& a = blade.Points[s];
                    const BladePoint& b = blade.Points[s + 1u];

                    const float32 qax = a.X + shearX * (1.0f - a.Y);
                    const float32 qaz = a.Z + shearZ * (1.0f - a.Y);
                    const float32 qbx = b.X + shearX * (1.0f - b.Y);
                    const float32 qbz = b.Z + shearZ * (1.0f - b.Y);

                    const float32 maxRadius = std::max(a.HalfWidth, b.HalfWidth) + aaMargin;
                    const float32 minX = std::min(qax, qbx) - maxRadius;
                    const float32 maxX = std::max(qax, qbx) + maxRadius;
                    const float32 minZ = std::min(qaz, qbz) - maxRadius;
                    const float32 maxZ = std::max(qaz, qbz) + maxRadius;

                    const int32 gx0 = static_cast<int32>(std::floor(minX * static_cast<float32>(tileSize)));
                    const int32 gx1 = static_cast<int32>(std::floor(maxX * static_cast<float32>(tileSize)));
                    const int32 gz0 = static_cast<int32>(std::floor(minZ * static_cast<float32>(tileSize)));
                    const int32 gz1 = static_cast<int32>(std::floor(maxZ * static_cast<float32>(tileSize)));

                    for (int32 iz = gz0; iz <= gz1; ++iz)
                    {
                        const float32 pz = (static_cast<float32>(iz) + 0.5f) * texelSize;
                        const uint32 ty = static_cast<uint32>((iz % static_cast<int32>(tileSize) +
                                                               static_cast<int32>(tileSize)) %
                                                              static_cast<int32>(tileSize));
                        for (int32 ix = gx0; ix <= gx1; ++ix)
                        {
                            const float32 px = (static_cast<float32>(ix) + 0.5f) * texelSize;
                            float32 segU = 0.0f;
                            const float32 distSq = DistSqPointToSegment2D(px, pz, qax, qaz, qbx, qbz, segU);
                            const float32 radius = std::lerp(a.HalfWidth, b.HalfWidth, segU);
                            const float32 edgeOuter = radius + aaMargin;
                            if (distSq > edgeOuter * edgeOuter)
                                continue;

                            const float32 dist = std::sqrt(distSq);
                            const float32 cov =
                                std::clamp((radius + aaMargin * 0.5f - dist) / aaMargin + 0.5f, 0.0f, 1.0f);
                            if (cov <= 0.02f)
                                continue;

                            const uint32 tx = static_cast<uint32>((ix % static_cast<int32>(tileSize) +
                                                                   static_cast<int32>(tileSize)) %
                                                                  static_cast<int32>(tileSize));
                            const std::size_t localIdx = static_cast<std::size_t>(ty) * tileSize + tx;
                            const float32 yHit = std::lerp(a.Y, b.Y, segU);

                            // Coverage accumulates across sub-texel edges; front-most hit wins shading attributes.
                            tileCov[localIdx] = std::max(tileCov[localIdx], cov);
                            const std::size_t dstIdx =
                                (static_cast<std::size_t>(originY + ty) * width0 + (originX + tx)) * 4u;
                            atlas.Map0Mips[0][dstIdx + 3u] = PackUnorm8(tileCov[localIdx]);

                            if (yHit > tileDepth[localIdx] && (cov >= 0.35f || tileDepth[localIdx] < 0.0f))
                            {
                                tileDepth[localIdx] = yHit;
                                const float32 tFrac = std::lerp(a.T, b.T, segU);
                                const float32 ao = (0.45f + 0.55f * tFrac) * blade.TipAO;
                                const float32 nx = std::lerp(a.Nx, b.Nx, segU);
                                const float32 nz = std::lerp(a.Nz, b.Nz, segU);

                                atlas.Map0Mips[0][dstIdx + 0u] = PackUnorm8(tFrac);
                                atlas.Map0Mips[0][dstIdx + 1u] = PackUnorm8(ao);
                                atlas.Map0Mips[0][dstIdx + 2u] = PackUnorm8(blade.Hash);

                                atlas.Map1Mips[0][dstIdx + 0u] = PackUnorm8(nx * 0.5f + 0.5f);
                                atlas.Map1Mips[0][dstIdx + 1u] = PackUnorm8(nz * 0.5f + 0.5f);
                                atlas.Map1Mips[0][dstIdx + 2u] = PackUnorm8(yHit);
                                atlas.Map1Mips[0][dstIdx + 3u] = PackUnorm8(tFrac * tFrac);
                            }
                        }
                    }
                }
            }
        }
    }

    // Per-tile coverage-weighted mipmap chain (prevents cross-view atlas bleeding).
    for (uint32 level = 1u; level < atlas.MipCount; ++level)
    {
        const uint32 srcW = atlas.LevelWidth(level - 1u);
        const uint32 dstW = atlas.LevelWidth(level);
        const uint32 dstH = atlas.LevelHeight(level);
        const uint32 dstTileSize = tileSize >> level;
        atlas.Map0Mips[level].assign(static_cast<std::size_t>(dstW) * dstH * 4u, 0u);
        atlas.Map1Mips[level].assign(static_cast<std::size_t>(dstW) * dstH * 4u, 0u);

        for (uint32 sl = 0; sl < atlas.SlopeCount; ++sl)
        {
            for (uint32 az = 0; az < atlas.AzimuthCount; ++az)
            {
                BuildTileMip(atlas.Map0Mips[level - 1u], atlas.Map1Mips[level - 1u], srcW, atlas.Map0Mips[level],
                             atlas.Map1Mips[level], dstW, az, sl, dstTileSize);
            }
        }
    }

    return atlas;
}

} // namespace GameEngine::Terrain
