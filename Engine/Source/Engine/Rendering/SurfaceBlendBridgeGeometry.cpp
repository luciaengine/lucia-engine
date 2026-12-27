#include "Engine/Rendering/SurfaceBlendBridgeGeometry.h"

#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

using Vec3 = Mathematics::Vector3;

inline Vec3 NormalizeSafe(const Vec3& v, const Vec3& fallback = Vec3(0.0f, 1.0f, 0.0f))
{
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lenSq <= 1e-10f)
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
    return Vec3(v.x * inv, v.y * inv, v.z * inv);
}

inline Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return Vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

inline float Dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float SmoothStep(float e0, float e1, float x)
{
    const float t = Math::Clamp01((x - e0) / std::max(e1 - e0, 1e-6f));
    return t * t * (3.0f - 2.0f * t);
}

inline Vec3 TransformPoint(const Mathematics::Matrix4x4& m, const Vec3& p)
{
    const float* d = m.Data();
    return Vec3(d[0] * p.x + d[4] * p.y + d[8] * p.z + d[12],
                d[1] * p.x + d[5] * p.y + d[9] * p.z + d[13],
                d[2] * p.x + d[6] * p.y + d[10] * p.z + d[14]);
}

inline Vec3 TransformDirection(const Mathematics::Matrix4x4& m, const Vec3& v)
{
    const float* d = m.Data();
    return Vec3(d[0] * v.x + d[4] * v.y + d[8] * v.z,
                d[1] * v.x + d[5] * v.y + d[9] * v.z,
                d[2] * v.x + d[6] * v.y + d[10] * v.z);
}

inline uint32_t HashU32(uint32_t x)
{
    x ^= x >> 16u;
    x *= 0x7FEB352Du;
    x ^= x >> 15u;
    x *= 0x846CA68Bu;
    x ^= x >> 16u;
    return x;
}

inline float HashGrid3(int32_t x, int32_t y, int32_t z, uint32_t seed)
{
    const uint32_t h = HashU32(static_cast<uint32_t>(x) * 374761393u ^
                               static_cast<uint32_t>(y) * 668265263u ^
                               static_cast<uint32_t>(z) * 2147483647u ^ (seed * 1274126177u));
    return static_cast<float>(h & 0x00FFFFFFu) / 16777215.0f;
}

float ValueNoise3D(float x, float y, float z, uint32_t seed)
{
    const int32_t ix = static_cast<int32_t>(std::floor(x));
    const int32_t iy = static_cast<int32_t>(std::floor(y));
    const int32_t iz = static_cast<int32_t>(std::floor(z));
    float fx = x - static_cast<float>(ix);
    float fy = y - static_cast<float>(iy);
    float fz = z - static_cast<float>(iz);
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    fz = fz * fz * (3.0f - 2.0f * fz);

    const float c000 = HashGrid3(ix, iy, iz, seed);
    const float c100 = HashGrid3(ix + 1, iy, iz, seed);
    const float c010 = HashGrid3(ix, iy + 1, iz, seed);
    const float c110 = HashGrid3(ix + 1, iy + 1, iz, seed);
    const float c001 = HashGrid3(ix, iy, iz + 1, seed);
    const float c101 = HashGrid3(ix + 1, iy, iz + 1, seed);
    const float c011 = HashGrid3(ix, iy + 1, iz + 1, seed);
    const float c111 = HashGrid3(ix + 1, iy + 1, iz + 1, seed);

    const float c00 = Math::Lerp(c000, c100, fx);
    const float c10 = Math::Lerp(c010, c110, fx);
    const float c01 = Math::Lerp(c001, c101, fx);
    const float c11 = Math::Lerp(c011, c111, fx);
    return Math::Lerp(Math::Lerp(c00, c10, fy), Math::Lerp(c01, c11, fy), fz);
}

float FbmNoise3D(float x, float y, float z, uint32_t seed, int octaves = 3)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    float freq = 1.0f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += amp * ValueNoise3D(x * freq, y * freq, z * freq, seed + static_cast<uint32_t>(i) * 97u);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.07f;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.5f;
}

float RidgedNoise3D(float x, float y, float z, uint32_t seed)
{
    const float n0 = 1.0f - std::abs(2.0f * ValueNoise3D(x, y, z, seed) - 1.0f);
    const float n1 = 1.0f - std::abs(2.0f * ValueNoise3D(x * 2.13f, y * 2.13f, z * 2.13f, seed + 131u) - 1.0f);
    return Math::Clamp01(0.65f * n0 * n0 + 0.35f * n1 * n1);
}

struct ContourBin
{
    float BaseRadius = 0.0f;
    float TopRadius = 0.0f;
    float ContourRiseSum = 0.0f;
    float MaxContourRise = 0.0f;
    float ContactWeight = 0.0f;
    Vec3 MeshNormal{0.0f, 1.0f, 0.0f};
    bool HasBase = false;
    bool HasTop = false;
    bool HasNormal = false;
};

int WrapIndex(int idx, int count)
{
    int m = idx % count;
    return (m < 0) ? (m + count) : m;
}

void FillMissingContourBins(std::vector<ContourBin>& bins, float fallbackRadius, float requestedRise,
                            bool hasSourceMesh)
{
    const int n = static_cast<int>(bins.size());
    bool anyBase = false;
    for (int i = 0; i < n; ++i)
        anyBase |= bins[static_cast<size_t>(i)].HasBase;

    auto fillScalar = [&](auto getHas, auto getVal, auto setVal, float fallback) {
        bool any = false;
        for (int i = 0; i < n; ++i)
            any |= getHas(bins[static_cast<size_t>(i)]);
        if (!any)
        {
            for (int i = 0; i < n; ++i)
                setVal(bins[static_cast<size_t>(i)], fallback);
            return;
        }
        for (int i = 0; i < n; ++i)
        {
            if (getHas(bins[static_cast<size_t>(i)]))
                continue;
            int prev = -1;
            int next = -1;
            for (int d = 1; d < n; ++d)
            {
                if (prev < 0 && getHas(bins[static_cast<size_t>(WrapIndex(i - d, n))]))
                    prev = d;
                if (next < 0 && getHas(bins[static_cast<size_t>(WrapIndex(i + d, n))]))
                    next = d;
                if (prev >= 0 && next >= 0)
                    break;
            }
            if (prev >= 0 && next >= 0)
            {
                const float vPrev = getVal(bins[static_cast<size_t>(WrapIndex(i - prev, n))]);
                const float vNext = getVal(bins[static_cast<size_t>(WrapIndex(i + next, n))]);
                const float t = static_cast<float>(prev) / static_cast<float>(prev + next);
                setVal(bins[static_cast<size_t>(i)], Math::Lerp(vPrev, vNext, t));
            }
            else if (prev >= 0)
            {
                setVal(bins[static_cast<size_t>(i)], getVal(bins[static_cast<size_t>(WrapIndex(i - prev, n))]));
            }
            else if (next >= 0)
            {
                setVal(bins[static_cast<size_t>(i)], getVal(bins[static_cast<size_t>(WrapIndex(i + next, n))]));
            }
            else
            {
                setVal(bins[static_cast<size_t>(i)], fallback);
            }
        }
    };

    fillScalar([](const ContourBin& b) { return b.HasBase; }, [](const ContourBin& b) { return b.BaseRadius; },
               [](ContourBin& b, float v) { b.BaseRadius = v; }, fallbackRadius);
    fillScalar([](const ContourBin& b) { return b.HasTop; }, [](const ContourBin& b) { return b.TopRadius; },
               [](ContourBin& b, float v) { b.TopRadius = v; }, fallbackRadius);

    for (int i = 0; i < n; ++i)
    {
        auto& b = bins[static_cast<size_t>(i)];
        if (!hasSourceMesh || !anyBase)
        {
            b.ContactWeight = 1.0f;
            b.MaxContourRise = std::max(b.MaxContourRise, requestedRise);
        }
        else
        {
            b.ContactWeight = b.HasBase ? 1.0f : 0.0f;
        }
        if (b.HasTop && !b.HasBase)
            b.BaseRadius = b.TopRadius;
        else if (b.HasBase && !b.HasTop)
            b.TopRadius = b.BaseRadius * 0.85f;
        b.BaseRadius = std::max(b.BaseRadius, 0.04f);
        // Inner ring must never overhang outside the terrain-contact intersection radius.
        b.TopRadius = std::clamp(b.TopRadius, 0.03f, b.BaseRadius);
        if (!b.HasNormal)
        {
            const float angle = (static_cast<float>(i) + 0.5f) * (kTwoPi / static_cast<float>(n));
            b.MeshNormal = NormalizeSafe(Vec3(std::cos(angle) * 0.82f, 0.57f, std::sin(angle) * 0.82f));
        }
        else
        {
            b.MeshNormal = NormalizeSafe(b.MeshNormal);
        }
    }
}

void SmoothContourBins(std::vector<ContourBin>& bins, int passes)
{
    const int n = static_cast<int>(bins.size());
    if (n < 3 || passes <= 0)
        return;
    std::vector<float> tmpBase(static_cast<size_t>(n));
    std::vector<float> tmpTop(static_cast<size_t>(n));
    std::vector<float> tmpRise(static_cast<size_t>(n));
    std::vector<float> tmpContact(static_cast<size_t>(n));
    std::vector<Vec3> tmpNorm(static_cast<size_t>(n));
    for (int p = 0; p < passes; ++p)
    {
        for (int i = 0; i < n; ++i)
        {
            const auto& prev = bins[static_cast<size_t>(WrapIndex(i - 1, n))];
            const auto& cur = bins[static_cast<size_t>(i)];
            const auto& next = bins[static_cast<size_t>(WrapIndex(i + 1, n))];
            tmpBase[static_cast<size_t>(i)] = 0.25f * prev.BaseRadius + 0.5f * cur.BaseRadius + 0.25f * next.BaseRadius;
            tmpTop[static_cast<size_t>(i)] = 0.25f * prev.TopRadius + 0.5f * cur.TopRadius + 0.25f * next.TopRadius;
            tmpRise[static_cast<size_t>(i)] =
                0.25f * prev.MaxContourRise + 0.5f * cur.MaxContourRise + 0.25f * next.MaxContourRise;
            // Keep concave empty gaps near zero so collars tuck underground rather than arching over grass.
            tmpContact[static_cast<size_t>(i)] =
                cur.HasBase ? (0.20f * prev.ContactWeight + 0.60f * cur.ContactWeight + 0.20f * next.ContactWeight)
                            : (0.10f * prev.ContactWeight + 0.80f * cur.ContactWeight + 0.10f * next.ContactWeight);
            tmpNorm[static_cast<size_t>(i)] =
                NormalizeSafe(prev.MeshNormal * 0.25f + cur.MeshNormal * 0.5f + next.MeshNormal * 0.25f);
        }
        for (int i = 0; i < n; ++i)
        {
            auto& dst = bins[static_cast<size_t>(i)];
            dst.BaseRadius = tmpBase[static_cast<size_t>(i)];
            dst.TopRadius = std::min(tmpTop[static_cast<size_t>(i)], dst.BaseRadius);
            dst.MaxContourRise = tmpRise[static_cast<size_t>(i)];
            dst.ContactWeight = Math::Clamp01(tmpContact[static_cast<size_t>(i)]);
            dst.MeshNormal = tmpNorm[static_cast<size_t>(i)];
        }
    }
}

struct MeshXZGrid
{
    static constexpr int kDim = 24;
    float MinX = 0.0f;
    float MinZ = 0.0f;
    float InvCellX = 1.0f;
    float InvCellZ = 1.0f;
    bool HasSurfaceTriangles = false;
    std::vector<uint32_t> Cells[kDim * kDim];

    void Build(const std::vector<Vec3>& worldPos, const std::vector<uint32_t>& indices, float minBandY, float maxBandY)
    {
        if (indices.size() < 3u || worldPos.empty())
            return;

        MinX = std::numeric_limits<float>::max();
        MinZ = std::numeric_limits<float>::max();
        float maxX = -std::numeric_limits<float>::max();
        float maxZ = -std::numeric_limits<float>::max();
        for (const Vec3& p : worldPos)
        {
            if (p.y < minBandY - 4.0f || p.y > maxBandY + 4.0f)
                continue;
            MinX = std::min(MinX, p.x);
            MinZ = std::min(MinZ, p.z);
            maxX = std::max(maxX, p.x);
            maxZ = std::max(maxZ, p.z);
        }
        if (MinX > maxX)
            return;
        const float spanX = std::max(maxX - MinX, 1e-3f);
        const float spanZ = std::max(maxZ - MinZ, 1e-3f);
        InvCellX = static_cast<float>(kDim) / spanX;
        InvCellZ = static_cast<float>(kDim) / spanZ;

        const size_t triCount = indices.size() / 3u;
        const size_t stride = (triCount > 48000u) ? (triCount / 48000u) : 1u;
        for (size_t t = 0; t < triCount; t += stride)
        {
            const uint32_t i0 = indices[t * 3u + 0u];
            const uint32_t i1 = indices[t * 3u + 1u];
            const uint32_t i2 = indices[t * 3u + 2u];
            if (i0 >= worldPos.size() || i1 >= worldPos.size() || i2 >= worldPos.size())
                continue;
            const Vec3& a = worldPos[i0];
            const Vec3& b = worldPos[i1];
            const Vec3& c = worldPos[i2];
            // Restrict to ground-contact elevation band so high tree branches overhead never pollute
            // vertical overhang/surface queries near the terrain seam.
            const float triMinY = std::min({a.y, b.y, c.y});
            const float triMaxY = std::max({a.y, b.y, c.y});
            if (triMinY > maxBandY || triMaxY < minBandY)
                continue;
            // Skip purely vertical triangles (zero projected XZ area).
            const float area2 = (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
            if (std::abs(area2) <= 1e-7f)
                continue;

            HasSurfaceTriangles = true;
            const float triMinX = std::min({a.x, b.x, c.x});
            const float triMaxX = std::max({a.x, b.x, c.x});
            const float triMinZ = std::min({a.z, b.z, c.z});
            const float triMaxZ = std::max({a.z, b.z, c.z});
            const int x0 = std::clamp(static_cast<int>((triMinX - MinX) * InvCellX), 0, kDim - 1);
            const int x1 = std::clamp(static_cast<int>((triMaxX - MinX) * InvCellX), 0, kDim - 1);
            const int z0 = std::clamp(static_cast<int>((triMinZ - MinZ) * InvCellZ), 0, kDim - 1);
            const int z1 = std::clamp(static_cast<int>((triMaxZ - MinZ) * InvCellZ), 0, kDim - 1);
            for (int gz = z0; gz <= z1; ++gz)
            {
                for (int gx = x0; gx <= x1; ++gx)
                    Cells[gz * kDim + gx].push_back(static_cast<uint32_t>(t));
            }
        }
    }

    bool SampleHeightRange(const std::vector<Vec3>& worldPos, const std::vector<uint32_t>& indices, float wx, float wz,
                           float& outMinY, float& outMaxY) const
    {
        if (!HasSurfaceTriangles)
            return false;
        const int gx = static_cast<int>((wx - MinX) * InvCellX);
        const int gz = static_cast<int>((wz - MinZ) * InvCellZ);
        if (gx < 0 || gx >= kDim || gz < 0 || gz >= kDim)
            return false;
        const auto& cell = Cells[gz * kDim + gx];
        if (cell.empty())
            return false;

        bool hit = false;
        float minY = std::numeric_limits<float>::max();
        float maxY = -std::numeric_limits<float>::max();
        for (uint32_t triIdx : cell)
        {
            const Vec3& a = worldPos[indices[static_cast<size_t>(triIdx) * 3u + 0u]];
            const Vec3& b = worldPos[indices[static_cast<size_t>(triIdx) * 3u + 1u]];
            const Vec3& c = worldPos[indices[static_cast<size_t>(triIdx) * 3u + 2u]];
            const float v0x = c.x - a.x;
            const float v0z = c.z - a.z;
            const float v1x = b.x - a.x;
            const float v1z = b.z - a.z;
            const float denom = v0x * v1z - v0z * v1x;
            if (std::abs(denom) <= 1e-8f)
                continue;
            const float v2x = wx - a.x;
            const float v2z = wz - a.z;
            const float invD = 1.0f / denom;
            const float u = (v2x * v1z - v2z * v1x) * invD;
            const float v = (v0x * v2z - v0z * v2x) * invD;
            if (u >= -1e-4f && v >= -1e-4f && (u + v) <= 1.0001f)
            {
                const float y = a.y + u * (c.y - a.y) + v * (b.y - a.y);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
                hit = true;
            }
        }
        if (hit)
        {
            outMinY = minY;
            outMaxY = maxY;
        }
        return hit;
    }
};

void AppendPadding4(std::vector<uint8_t>& buf, uint8_t padByte)
{
    while ((buf.size() & 3u) != 0u)
        buf.push_back(padByte);
}

} // namespace

SurfaceBlendBridgeResult GenerateSurfaceBlendBridgeMesh(const SurfaceBlendBridgeInput& input)
{
    SurfaceBlendBridgeResult out{};
    if (!input.SampleSurface)
        return out;

    using SB = Components::SurfaceBlendBridge;
    const float width = std::clamp(input.Settings.Width, SB::kMinWidthMeters, SB::kMaxWidthMeters);
    const float riseHeight = std::clamp(input.Settings.RiseHeight, SB::kMinRiseMeters, SB::kMaxRiseMeters);
    const float filletCurve = std::clamp(input.Settings.FilletCurve, SB::kMinFilletCurve, SB::kMaxFilletCurve);
    const int radialSegments = std::clamp(input.Settings.RadialSegments, SB::kMinRadialSegments, SB::kMaxRadialSegments);
    const int profileRings = std::clamp(input.Settings.ProfileRings, SB::kMinProfileRings, SB::kMaxProfileRings);
    const float noiseAmp = std::clamp(input.Settings.NoiseAmplitude, SB::kMinNoiseAmplitude, SB::kMaxNoiseAmplitude);
    const float noiseScale = std::clamp(input.Settings.NoiseScale, SB::kMinNoiseScale, SB::kMaxNoiseScale);
    const int clumpLobes = std::clamp(input.Settings.ClumpLobes, SB::kMinClumpLobes, SB::kMaxClumpLobes);
    const float terrainSink = std::clamp(input.Settings.TerrainSink, 0.0f, 0.3f);
    const float meshInset = std::clamp(input.Settings.MeshInset, 0.0f, 0.3f);
    const float uvTiling = std::clamp(input.Settings.UvTiling, SB::kMinUvTiling, SB::kMaxUvTiling);

    // Estimate horizontal footprint center and fallback radius from transformed local bounds.
    const Vec3 localCenter = (input.LocalBoundsMin + input.LocalBoundsMax) * 0.5f;
    const Vec3 worldBoundsCenter = TransformPoint(input.HostWorldMatrix, localCenter);
    const Vec3 seedCenter =
        (Dot(input.ContourSeedWorld, input.ContourSeedWorld) > 1e-10f)
            ? input.ContourSeedWorld
            : Vec3(worldBoundsCenter.x, worldBoundsCenter.y, worldBoundsCenter.z);

    float fallbackRadius = 0.0f;
    for (int corner = 0; corner < 8; ++corner)
    {
        const Vec3 lp((corner & 1) ? input.LocalBoundsMax.x : input.LocalBoundsMin.x,
                      (corner & 2) ? input.LocalBoundsMax.y : input.LocalBoundsMin.y,
                      (corner & 4) ? input.LocalBoundsMax.z : input.LocalBoundsMin.z);
        const Vec3 wp = TransformPoint(input.HostWorldMatrix, lp);
        const float dx = wp.x - seedCenter.x;
        const float dz = wp.z - seedCenter.z;
        fallbackRadius = std::max(fallbackRadius, std::sqrt(dx * dx + dz * dz));
    }
    fallbackRadius = std::clamp(fallbackRadius * 0.55f, 0.15f, 12.0f);

    const SurfaceBlendBridgeHeightSample centerSample = input.SampleSurface(seedCenter.x, seedCenter.z);
    if (!centerSample.Valid)
        return out;

    const float originX = seedCenter.x;
    const float originY = centerSample.Height;
    const float originZ = seedCenter.z;
    out.OriginWorld = Vec3(originX, originY, originZ);

    // Phase 1: Trace real 3D mesh-vs-terrain intersection contour into polar bins.
    std::vector<ContourBin> bins(static_cast<size_t>(radialSegments));
    uint32_t tracedSamples = 0u;

    auto recordContourPoint = [&](const Vec3& wp, const Vec3& wn, float heightAboveTerrain, bool isBase, bool isTop) {
        const float dx = wp.x - originX;
        const float dz = wp.z - originZ;
        const float r = std::sqrt(dx * dx + dz * dz);
        if (r < 1e-4f || r > fallbackRadius * 3.0f + width * 1.5f)
            return;
        float angle = std::atan2(dz, dx);
        if (angle < 0.0f)
            angle += kTwoPi;
        const int binIdx =
            std::clamp(static_cast<int>(std::floor(angle / kTwoPi * static_cast<float>(radialSegments))), 0,
                       radialSegments - 1);
        auto& bin = bins[static_cast<size_t>(binIdx)];
        if (isBase)
        {
            if (!bin.HasBase || r > bin.BaseRadius)
            {
                bin.BaseRadius = r;
                bin.HasBase = true;
            }
        }
        if (isTop)
        {
            if (!bin.HasTop || r > bin.TopRadius)
            {
                bin.TopRadius = r;
                bin.HasTop = true;
            }
        }
        // Only record mesh height above terrain near the actual terrain-contact wall so a taller interior
        // feature never inflates a low sloping perimeter into a floating collar rim.
        if (heightAboveTerrain > 0.0f &&
            (!bin.HasBase || (r >= bin.BaseRadius * 0.65f && r <= bin.BaseRadius * 1.08f)))
        {
            bin.MaxContourRise = std::max(bin.MaxContourRise, heightAboveTerrain);
        }
        if (Dot(wn, wn) > 1e-6f)
        {
            if (!bin.HasNormal)
            {
                bin.MeshNormal = wn;
                bin.HasNormal = true;
            }
            else if (r >= bin.BaseRadius * 0.85f || r >= bin.TopRadius * 0.85f)
            {
                bin.MeshNormal = NormalizeSafe(bin.MeshNormal + wn);
            }
        }
        ++tracedSamples;
    };

    const bool hasSourceMesh = input.SourceMesh && !input.SourceMesh->Vertices.empty();
    std::vector<Vec3> worldPos;
    std::vector<Vec3> worldNorm;
    MeshXZGrid meshGrid{};

    auto rasterizeContourSegment = [&](const Vec3& pa, const Vec3& na, const Vec3& pb, const Vec3& nb,
                                       float triMaxRise, bool isBase, bool isTop) {
        recordContourPoint(pa, na, triMaxRise, isBase, isTop);
        recordContourPoint(pb, nb, triMaxRise, isBase, isTop);

        const float ax = pa.x - originX;
        const float az = pa.z - originZ;
        const float bx = pb.x - originX;
        const float bz = pb.z - originZ;
        float angA = std::atan2(az, ax);
        float angB = std::atan2(bz, bx);
        if (angA < 0.0f)
            angA += kTwoPi;
        if (angB < 0.0f)
            angB += kTwoPi;

        // Walk along the shorter angular arc spanned by segment (pa, pb) so coarse meshes never leave
        // skipped polar bins between adjacent vertices.
        float delta = angB - angA;
        if (delta > kPi)
            delta -= kTwoPi;
        else if (delta < -kPi)
            delta += kTwoPi;

        const float binStep = kTwoPi / static_cast<float>(radialSegments);
        const int steps = std::clamp(static_cast<int>(std::ceil(std::abs(delta) / (binStep * 0.5f))), 1,
                                     radialSegments / 2);
        for (int s = 1; s < steps; ++s)
        {
            const float t = static_cast<float>(s) / static_cast<float>(steps);
            const Vec3 p = Mathematics::Lerp(pa, pb, t);
            const Vec3 n = NormalizeSafe(na * (1.0f - t) + nb * t);
            recordContourPoint(p, n, triMaxRise, isBase, isTop);
        }
    };

    if (hasSourceMesh)
    {
        const auto& verts = input.SourceMesh->Vertices;
        const auto& indices = input.SourceMesh->Indices;

        worldPos.resize(verts.size());
        worldNorm.resize(verts.size());
        for (size_t i = 0; i < verts.size(); ++i)
        {
            const Vec3 lp(verts[i].Position[0], verts[i].Position[1], verts[i].Position[2]);
            const Vec3 ln(verts[i].Normal[0], verts[i].Normal[1], verts[i].Normal[2]);
            worldPos[i] = TransformPoint(input.HostWorldMatrix, lp);
            worldNorm[i] = NormalizeSafe(TransformDirection(input.HostWorldMatrix, ln));
        }

        meshGrid.Build(worldPos, indices, originY - std::max(2.5f, width * 2.0f),
                       originY + riseHeight + std::max(2.5f, width * 2.0f));

        // Strict terrain-intersection slicing: intersect each triangle with terrainY(x,z) (level = 0)
        // and with terrainY(x,z) + riseHeight (level = riseHeight), rasterizing every crossing segment
        // across all polar bins it spans.
        const float tightBaseBand = 0.06f;
        const float maxSearchAbove = riseHeight + std::max(0.6f, width * 0.5f);
        const float maxSearchBelow = std::max(0.8f, width * 0.75f);

        auto sliceTriangleAtLevel = [&](const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& n0,
                                        const Vec3& n1, const Vec3& n2, float v0, float v1, float v2, float level,
                                        float triMaxRise, bool isBase, bool isTop) {
            const Vec3 pts[3] = {p0, p1, p2};
            const Vec3 nms[3] = {n0, n1, n2};
            const float vals[3] = {v0 - level, v1 - level, v2 - level};

            Vec3 hits[3];
            Vec3 hitNorms[3];
            int hitCount = 0;
            constexpr int edges[3][2] = {{0, 1}, {1, 2}, {2, 0}};
            for (int e = 0; e < 3; ++e)
            {
                const int a = edges[e][0];
                const int b = edges[e][1];
                const float fa = vals[a];
                const float fb = vals[b];
                if ((fa <= 0.0f && fb >= 0.0f) || (fa >= 0.0f && fb <= 0.0f))
                {
                    const float denom = fb - fa;
                    const float t = (std::abs(denom) > 1e-6f) ? Math::Clamp01(-fa / denom) : 0.5f;
                    const Vec3 hp = pts[a] + (pts[b] - pts[a]) * t;
                    const Vec3 hn = NormalizeSafe(nms[a] * (1.0f - t) + nms[b] * t);
                    bool duplicate = false;
                    for (int k = 0; k < hitCount; ++k)
                    {
                        const Vec3 d = hp - hits[k];
                        if (Dot(d, d) <= 1e-8f)
                        {
                            duplicate = true;
                            break;
                        }
                    }
                    if (!duplicate && hitCount < 3)
                    {
                        hits[hitCount] = hp;
                        hitNorms[hitCount] = hn;
                        ++hitCount;
                    }
                }
            }
            if (hitCount >= 2)
                rasterizeContourSegment(hits[0], hitNorms[0], hits[1], hitNorms[1], triMaxRise, isBase, isTop);
            else if (hitCount == 1)
                recordContourPoint(hits[0], hitNorms[0], triMaxRise, isBase, isTop);
        };

        if (indices.size() >= 3u)
        {
            const size_t triCount = indices.size() / 3u;
            const size_t stride = (triCount > 24000u) ? (triCount / 24000u) : 1u;
            for (size_t t = 0; t < triCount; t += stride)
            {
                const uint32_t a = indices[t * 3u + 0u];
                const uint32_t b = indices[t * 3u + 1u];
                const uint32_t c = indices[t * 3u + 2u];
                if (a >= worldPos.size() || b >= worldPos.size() || c >= worldPos.size())
                    continue;
                const Vec3& p0 = worldPos[a];
                const Vec3& p1 = worldPos[b];
                const Vec3& p2 = worldPos[c];
                const float minY = std::min({p0.y, p1.y, p2.y});
                const float maxY = std::max({p0.y, p1.y, p2.y});
                if (minY > originY + maxSearchAbove + 8.0f || maxY < originY - maxSearchBelow - 8.0f)
                    continue;

                const auto s0 = input.SampleSurface(p0.x, p0.z);
                const auto s1 = input.SampleSurface(p1.x, p1.z);
                const auto s2 = input.SampleSurface(p2.x, p2.z);
                if (!s0.Valid || !s1.Valid || !s2.Valid)
                    continue;

                const float f0 = p0.y - s0.Height;
                const float f1 = p1.y - s1.Height;
                const float f2 = p2.y - s2.Height;
                const float triMaxRise = std::max({0.0f, f0, f1, f2});

                sliceTriangleAtLevel(p0, p1, p2, worldNorm[a], worldNorm[b], worldNorm[c], f0, f1, f2, 0.0f,
                                     triMaxRise, true, false);
                sliceTriangleAtLevel(p0, p1, p2, worldNorm[a], worldNorm[b], worldNorm[c], f0, f1, f2, riseHeight,
                                     std::max(triMaxRise, riseHeight), false, true);

                if (f0 >= -tightBaseBand && f0 <= tightBaseBand)
                    recordContourPoint(p0, worldNorm[a], std::max(0.0f, f0), true, false);
                if (f1 >= -tightBaseBand && f1 <= tightBaseBand)
                    recordContourPoint(p1, worldNorm[b], std::max(0.0f, f1), true, false);
                if (f2 >= -tightBaseBand && f2 <= tightBaseBand)
                    recordContourPoint(p2, worldNorm[c], std::max(0.0f, f2), true, false);
            }
        }
        else
        {
            for (size_t i = 0; i < worldPos.size(); ++i)
            {
                const auto s = input.SampleSurface(worldPos[i].x, worldPos[i].z);
                if (!s.Valid)
                    continue;
                const float f = worldPos[i].y - s.Height;
                if (std::abs(f) <= tightBaseBand)
                    recordContourPoint(worldPos[i], worldNorm[i], std::max(f, 0.0f), true, false);
                else if (f > tightBaseBand && f <= riseHeight * 1.5f)
                    recordContourPoint(worldPos[i], worldNorm[i], f, false, f >= riseHeight * 0.7f);
            }
        }

        // Second pass: measure real local mesh height right inside each bin's traced terrain contour
        // so low sloping boulder edges clamp tightly to the actual rock wall instead of floating above it.
        for (size_t i = 0; i < worldPos.size(); ++i)
        {
            const float dx = worldPos[i].x - originX;
            const float dz = worldPos[i].z - originZ;
            const float r = std::sqrt(dx * dx + dz * dz);
            if (r < 1e-4f)
                continue;
            float angle = std::atan2(dz, dx);
            if (angle < 0.0f)
                angle += kTwoPi;
            const int binIdx =
                std::clamp(static_cast<int>(std::floor(angle / kTwoPi * static_cast<float>(radialSegments))), 0,
                           radialSegments - 1);
            auto& bin = bins[static_cast<size_t>(binIdx)];
            if (!bin.HasBase)
                continue;
            if (r >= bin.BaseRadius * 0.65f && r <= bin.BaseRadius * 1.05f)
            {
                const auto s = input.SampleSurface(worldPos[i].x, worldPos[i].z);
                if (s.Valid)
                {
                    const float f = worldPos[i].y - s.Height;
                    if (f > 0.0f)
                        bin.MaxContourRise = std::max(bin.MaxContourRise, f);
                }
            }
        }
    }

    FillMissingContourBins(bins, fallbackRadius, riseHeight, hasSourceMesh);
    SmoothContourBins(bins, 1);

    // Phase 2: Build conformed multi-ring quad-strip bridge mesh.
    const int cols = radialSegments + 1; // +1 duplicates seam for clean UV wrap
    const int rows = profileRings + 1;   // row 0 = inner mesh ring, row profileRings = outer terrain ring
    const size_t vertexCount = static_cast<size_t>(cols) * static_cast<size_t>(rows);

    Mesh mesh{};
    mesh.Name = "SurfaceBlendBridge";
    mesh.Vertices.resize(vertexCount);
    mesh.Color0.resize(vertexCount * 4u);
    mesh.Indices.reserve(static_cast<size_t>(radialSegments) * static_cast<size_t>(profileRings) * 6u);

    const float phase = static_cast<float>(HashU32(input.Seed) & 0xFFFFu) / 65535.0f * kTwoPi;
    std::vector<Vec3> terrainNormals(vertexCount, Vec3(0.0f, 1.0f, 0.0f));
    std::vector<Vec3> meshRingNormals(static_cast<size_t>(cols), Vec3(0.0f, 1.0f, 0.0f));

    // Precompute cumulative circumferential arc length along the mid-ring for stretch-free UVs.
    std::vector<float> arcLength(static_cast<size_t>(cols), 0.0f);
    std::vector<float> effectiveInnerR(static_cast<size_t>(cols), 0.0f);
    std::vector<float> effectiveOuterR(static_cast<size_t>(cols), 0.0f);
    std::vector<float> lobeValues(static_cast<size_t>(cols), 0.0f);

    double sumInnerR = 0.0;
    double sumOuterR = 0.0;
    for (int i = 0; i < cols; ++i)
    {
        const int wrapI = (i == radialSegments) ? 0 : i;
        const auto& bin = bins[static_cast<size_t>(wrapI)];
        const float angle = (static_cast<float>(wrapI) + 0.5f) * (kTwoPi / static_cast<float>(radialSegments));
        const float dirX = std::cos(angle);
        const float dirZ = std::sin(angle);

        float lobeVal = 0.0f;
        if (clumpLobes > 0)
        {
            const float harmonicA = 0.5f + 0.5f * std::cos(static_cast<float>(clumpLobes) * angle + phase);
            const float harmonicB =
                0.5f + 0.5f * std::cos(static_cast<float>(std::max(1, clumpLobes - 2)) * angle - phase * 0.7f);
            lobeVal = std::pow(0.72f * harmonicA + 0.28f * harmonicB, 1.65f);
        }
        lobeValues[static_cast<size_t>(i)] = lobeVal;

        float widthScale = 1.0f;
        if (input.Settings.Profile == Components::SurfaceBlendBridgeProfile::RootCollar)
            widthScale = 0.78f + 0.65f * lobeVal;
        else if (input.Settings.Profile == Components::SurfaceBlendBridgeProfile::RubbleSkirt)
            widthScale = 0.85f + 0.45f * lobeVal;
        else if (input.Settings.Profile == Components::SurfaceBlendBridgeProfile::SoilMound)
            widthScale = 0.92f + 0.22f * lobeVal;

        // Subtle angular organic radius breakup along outer perimeter.
        const float angNoise =
            FbmNoise3D((originX + dirX * bin.BaseRadius) * noiseScale * 0.45f,
                       originY * noiseScale * 0.45f,
                       (originZ + dirZ * bin.BaseRadius) * noiseScale * 0.45f, input.Seed + 401u, 2);
        const float radialJitter = (angNoise - 0.5f) * 2.0f * std::min(noiseAmp, width * 0.35f) * 0.65f;

        const float contactW = bin.ContactWeight;
        float inR = std::max(0.02f, std::min(bin.TopRadius, bin.BaseRadius) - meshInset);
        float outR =
            std::max(inR + 0.05f, bin.BaseRadius + width * widthScale * (0.20f + 0.80f * contactW) + radialJitter * contactW);
        // For solid/closed low meshes (where no vertical wall reached riseHeight), anchor the inner ring
        // strictly inside the actual mesh XZ footprint by probing gently inward.
        if (hasSourceMesh && meshGrid.HasSurfaceTriangles && contactW > 0.05f && !bin.HasTop)
        {
            float probeMinY = 0.0f;
            float probeMaxY = 0.0f;
            const float probeOffsets[4] = {0.0f, 0.04f, 0.10f, 0.18f};
            for (float off : probeOffsets)
            {
                const float candR = std::max(0.02f, inR - off);
                if (meshGrid.SampleHeightRange(worldPos, input.SourceMesh->Indices, originX + dirX * candR,
                                               originZ + dirZ * candR, probeMinY, probeMaxY))
                {
                    inR = candR;
                    break;
                }
            }
            outR = std::max(outR, inR + 0.05f);
        }
        effectiveInnerR[static_cast<size_t>(i)] = inR;
        effectiveOuterR[static_cast<size_t>(i)] = outR;
        meshRingNormals[static_cast<size_t>(i)] = bin.MeshNormal;

        if (i < radialSegments)
        {
            sumInnerR += inR;
            sumOuterR += outR;
        }
        if (i > 0)
        {
            const float prevAngle = (static_cast<float>(i - 1) + 0.5f) * (kTwoPi / static_cast<float>(radialSegments));
            const float prevMidR = 0.5f * (effectiveInnerR[static_cast<size_t>(i - 1)] +
                                           effectiveOuterR[static_cast<size_t>(i - 1)]);
            const float curMidR = 0.5f * (inR + outR);
            const float px = std::cos(prevAngle) * prevMidR;
            const float pz = std::sin(prevAngle) * prevMidR;
            const float cx = dirX * curMidR;
            const float cz = dirZ * curMidR;
            arcLength[static_cast<size_t>(i)] =
                arcLength[static_cast<size_t>(i - 1)] + std::sqrt((cx - px) * (cx - px) + (cz - pz) * (cz - pz));
        }
    }

    for (int i = 0; i < cols; ++i)
    {
        const int wrapI = (i == radialSegments) ? 0 : i;
        const float angle = (static_cast<float>(wrapI) + 0.5f) * (kTwoPi / static_cast<float>(radialSegments));
        const float dirX = std::cos(angle);
        const float dirZ = std::sin(angle);
        const float inR = effectiveInnerR[static_cast<size_t>(i)];
        const float outR = effectiveOuterR[static_cast<size_t>(i)];
        const float lobeVal = lobeValues[static_cast<size_t>(i)];
        const float skirtSpan = std::max(outR - inR, 0.05f);
        const auto& bin = bins[static_cast<size_t>(wrapI)];
        const float contactW = bin.ContactWeight;
        // Clamp inner rise tightly against actual mesh surface height at (inX, inZ) and contact presence
        // so low boulders or concave rock-cluster gaps never produce floating arches or protruding collars.
        // When both terrain contact (HasBase) and upper collar contact (HasTop) were directly traced on
        // the mesh wall (e.g. a tree trunk whose interior is hollow), the mesh wall is proven to rise to
        // at least riseHeight there.
        float meshCeiling = hasSourceMesh ? std::max(0.0f, bin.MaxContourRise * 0.94f) : riseHeight;
        if (hasSourceMesh && meshGrid.HasSurfaceTriangles && contactW > 0.05f && !bin.HasTop)
        {
            const float inWX = originX + dirX * inR;
            const float inWZ = originZ + dirZ * inR;
            const auto inSurf = input.SampleSurface(inWX, inWZ);
            const float inTerrH = inSurf.Valid ? inSurf.Height : originY;
            float hitMinY = 0.0f;
            float hitMaxY = 0.0f;
            if (meshGrid.SampleHeightRange(worldPos, input.SourceMesh->Indices, inWX, inWZ, hitMinY, hitMaxY))
            {
                // If the lowest mesh surface at (inWX, inWZ) hovers above terrain, this is an overhang/gap.
                if (hitMinY > inTerrH + 0.12f || hitMaxY <= inTerrH + 0.01f)
                    meshCeiling = 0.0f;
                else
                    meshCeiling = std::min(meshCeiling, std::max(0.0f, (hitMaxY - inTerrH) * 0.92f));
            }
            else
            {
                // Inner ring falls outside the actual solid mesh footprint -> drop cleanly into terrain.
                meshCeiling = 0.0f;
            }
        }
        const float localRise = std::min(riseHeight, meshCeiling) * contactW;

        for (int j = 0; j < rows; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(profileRings);
            const float radialT = v;
            const float r = inR + skirtSpan * radialT;
            const float wx = originX + dirX * r;
            const float wz = originZ + dirZ * r;

            SurfaceBlendBridgeHeightSample surf = input.SampleSurface(wx, wz);
            const float terrH = surf.Valid ? surf.Height : originY;
            const Vec3 terrN = surf.Valid ? NormalizeSafe(surf.Normal) : Vec3(0.0f, 1.0f, 0.0f);

            float deltaY = -terrainSink;
            const float bell = std::sin(kPi * v);
            const float outerTaper = std::pow(1.0f - v, 1.15f);
            if (contactW > 0.05f && localRise > 1e-4f)
            {
                switch (input.Settings.Profile)
                {
                case Components::SurfaceBlendBridgeProfile::ConcaveFillet: {
                    const float expVal = 2.65f - 1.60f * filletCurve;
                    deltaY = localRise * std::pow(1.0f - v, expVal);
                    break;
                }
                case Components::SurfaceBlendBridgeProfile::SoilMound: {
                    const float expVal = 2.00f - 1.15f * filletCurve;
                    const float shoulder =
                        0.32f * filletCurve * std::sin(kPi * std::pow(v, 0.85f)) * std::pow(1.0f - v, 0.35f);
                    deltaY = localRise * (std::pow(1.0f - v, expVal) + shoulder);
                    break;
                }
                case Components::SurfaceBlendBridgeProfile::RootCollar: {
                    const float expVal = 2.30f - 1.25f * filletCurve;
                    const float flareScale = 0.82f + 0.65f * lobeVal;
                    const float rootRidge =
                        0.22f * localRise * lobeVal * std::sin(kPi * std::pow(v, 0.85f)) * outerTaper;
                    deltaY = localRise * flareScale * std::pow(1.0f - v, expVal) + rootRidge;
                    break;
                }
                case Components::SurfaceBlendBridgeProfile::RubbleSkirt: {
                    const float expVal = 2.10f - 1.00f * filletCurve;
                    const float ridge = RidgedNoise3D(wx * noiseScale * 0.9f, terrH * noiseScale * 0.9f,
                                                      wz * noiseScale * 0.9f, input.Seed + 911u);
                    deltaY = localRise * std::pow(1.0f - v, expVal) +
                             (0.22f * localRise + 0.40f * noiseAmp) * ridge * bell * outerTaper * contactW;
                    break;
                }
                }

                if (noiseAmp > 1e-5f && j > 0 && j < profileRings)
                {
                    const float n = FbmNoise3D(wx * noiseScale, (terrH + deltaY) * noiseScale, wz * noiseScale,
                                               input.Seed + 17u, 3);
                    deltaY += (n - 0.5f) * 2.0f * noiseAmp * bell * outerTaper * contactW;
                }
                // Smoothly taper outer skirt lip below terrainY(x, z) across steep slopes so skirts never float.
                if (v > 0.76f)
                {
                    const float lipT = SmoothStep(0.76f, 1.0f, v);
                    deltaY = deltaY * (1.0f - lipT) + (-terrainSink) * lipT;
                }
            }

            if (j == profileRings)
                deltaY = -terrainSink;
            else if (deltaY < -terrainSink)
                deltaY = -terrainSink;

            const size_t vIdx = static_cast<size_t>(i * rows + j);
            Vertex& vert = mesh.Vertices[vIdx];
            vert.Position[0] = wx - originX;
            vert.Position[1] = (terrH + deltaY) - originY;
            vert.Position[2] = wz - originZ;
            vert.TexCoords[0] = arcLength[static_cast<size_t>(i)] * uvTiling;
            vert.TexCoords[1] = (v * skirtSpan) * uvTiling;

            terrainNormals[vIdx] = terrN;

            // Encode radial blend factor in Color0 alpha (1 at inner mesh, 0 at outer terrain).
            mesh.Color0[vIdx * 4u + 0u] = 1.0f;
            mesh.Color0[vIdx * 4u + 1u] = 1.0f;
            mesh.Color0[vIdx * 4u + 2u] = 1.0f;
            mesh.Color0[vIdx * 4u + 3u] = 1.0f - v;
        }
    }

    // Build CCW outward-facing triangles (verified against +Y upward terrain normal).
    for (int i = 0; i < radialSegments; ++i)
    {
        for (int j = 0; j < profileRings; ++j)
        {
            const uint32_t i00 = static_cast<uint32_t>(i * rows + j);
            const uint32_t i10 = static_cast<uint32_t>((i + 1) * rows + j);
            const uint32_t i01 = static_cast<uint32_t>(i * rows + (j + 1));
            const uint32_t i11 = static_cast<uint32_t>((i + 1) * rows + (j + 1));

            // Angle increases from +X toward +Z (clockwise around +Y), so (i00 -> i10 -> i01)
            // has cross((P10-P00), (P01-P00)) pointing +Y upward!
            mesh.Indices.push_back(i00);
            mesh.Indices.push_back(i10);
            mesh.Indices.push_back(i01);

            mesh.Indices.push_back(i10);
            mesh.Indices.push_back(i11);
            mesh.Indices.push_back(i01);
        }
    }

    // Compute smooth area-weighted geometric normals across all triangles.
    std::vector<Vec3> accumNormals(vertexCount, Vec3(0.0f, 0.0f, 0.0f));
    for (size_t t = 0; t + 2u < mesh.Indices.size(); t += 3u)
    {
        const uint32_t a = mesh.Indices[t + 0u];
        const uint32_t b = mesh.Indices[t + 1u];
        const uint32_t c = mesh.Indices[t + 2u];
        const Vec3 pa(mesh.Vertices[a].Position[0], mesh.Vertices[a].Position[1], mesh.Vertices[a].Position[2]);
        const Vec3 pb(mesh.Vertices[b].Position[0], mesh.Vertices[b].Position[1], mesh.Vertices[b].Position[2]);
        const Vec3 pc(mesh.Vertices[c].Position[0], mesh.Vertices[c].Position[1], mesh.Vertices[c].Position[2]);
        const Vec3 faceN = Cross(pb - pa, pc - pa);
        accumNormals[a] = accumNormals[a] + faceN;
        accumNormals[b] = accumNormals[b] + faceN;
        accumNormals[c] = accumNormals[c] + faceN;
    }
    // Weld seam normals across i == 0 and i == radialSegments.
    for (int j = 0; j < rows; ++j)
    {
        const size_t first = static_cast<size_t>(j);
        const size_t last = static_cast<size_t>(radialSegments * rows + j);
        const Vec3 shared = accumNormals[first] + accumNormals[last];
        accumNormals[first] = shared;
        accumNormals[last] = shared;
    }

    // Blend geometric normals smoothly into inner mesh normals (v -> 0) and outer terrain normals (v -> 1),
    // then generate orthonormal glTF tangents.
    for (int i = 0; i < cols; ++i)
    {
        const int wrapI = (i == radialSegments) ? 0 : i;
        const float angle = (static_cast<float>(wrapI) + 0.5f) * (kTwoPi / static_cast<float>(radialSegments));
        const Vec3 circumDir(-std::sin(angle), 0.0f, std::cos(angle));
        const Vec3 innerMeshN = meshRingNormals[static_cast<size_t>(i)];

        for (int j = 0; j < rows; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(profileRings);
            const size_t vIdx = static_cast<size_t>(i * rows + j);
            const Vec3 geomN = NormalizeSafe(accumNormals[vIdx], terrainNormals[vIdx]);
            const Vec3 terrN = terrainNormals[vIdx];

            const float innerBlend = SmoothStep(0.28f, 0.0f, v);
            const float outerBlend = SmoothStep(0.62f, 1.0f, v);
            Vec3 blendedN = geomN;
            if (innerBlend > 0.0f)
                blendedN = NormalizeSafe(blendedN * (1.0f - innerBlend) + innerMeshN * innerBlend, geomN);
            if (outerBlend > 0.0f)
                blendedN = NormalizeSafe(blendedN * (1.0f - outerBlend) + terrN * outerBlend, terrN);

            // Gram-Schmidt tangent orthogonal to blendedN.
            Vec3 tangent = circumDir - blendedN * Dot(blendedN, circumDir);
            if (Dot(tangent, tangent) <= 1e-8f)
                tangent = Cross(blendedN, Vec3(1.0f, 0.0f, 0.0f));
            tangent = NormalizeSafe(tangent, Vec3(1.0f, 0.0f, 0.0f));

            Vertex& vert = mesh.Vertices[vIdx];
            vert.Normal[0] = blendedN.x;
            vert.Normal[1] = blendedN.y;
            vert.Normal[2] = blendedN.z;
            vert.Tangent[0] = tangent.x;
            vert.Tangent[1] = tangent.y;
            vert.Tangent[2] = tangent.z;
            vert.Tangent[3] = 1.0f;
        }
    }

    out.GeneratedMesh = std::move(mesh);
    out.ContourPointCount = static_cast<uint32_t>(radialSegments);
    out.MeshTracedSampleCount = tracedSamples;
    out.AverageInnerRadiusMeters = static_cast<float>(sumInnerR / static_cast<double>(radialSegments));
    out.AverageOuterRadiusMeters = static_cast<float>(sumOuterR / static_cast<double>(radialSegments));
    out.Valid = !out.GeneratedMesh.Vertices.empty() && !out.GeneratedMesh.Indices.empty();
    return out;
}

bool ExportSurfaceBlendBridgeToGlb(const Mesh& mesh, const std::filesystem::path& outputPath, std::string* outError)
{
    if (mesh.Vertices.empty() || mesh.Indices.empty())
    {
        if (outError)
            *outError = "Cannot export empty bridge mesh to GLB.";
        return false;
    }

    std::error_code ec;
    if (outputPath.has_parent_path())
        std::filesystem::create_directories(outputPath.parent_path(), ec);

    const size_t vCount = mesh.Vertices.size();
    const size_t iCount = mesh.Indices.size();

    std::vector<uint8_t> bin;
    auto appendRaw = [&](const void* data, size_t bytes) -> size_t {
        AppendPadding4(bin, 0u);
        const size_t offset = bin.size();
        const auto* ptr = static_cast<const uint8_t*>(data);
        bin.insert(bin.end(), ptr, ptr + bytes);
        return offset;
    };

    std::vector<float> pos(vCount * 3u);
    std::vector<float> norm(vCount * 3u);
    std::vector<float> uv(vCount * 2u);
    std::vector<float> tan(vCount * 4u);
    std::array<float, 3> minPos = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                                   std::numeric_limits<float>::max()};
    std::array<float, 3> maxPos = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                                   std::numeric_limits<float>::lowest()};

    for (size_t i = 0; i < vCount; ++i)
    {
        const Vertex& v = mesh.Vertices[i];
        for (int k = 0; k < 3; ++k)
        {
            pos[i * 3u + static_cast<size_t>(k)] = v.Position[k];
            norm[i * 3u + static_cast<size_t>(k)] = v.Normal[k];
            minPos[static_cast<size_t>(k)] = std::min(minPos[static_cast<size_t>(k)], v.Position[k]);
            maxPos[static_cast<size_t>(k)] = std::max(maxPos[static_cast<size_t>(k)], v.Position[k]);
        }
        uv[i * 2u + 0u] = v.TexCoords[0];
        uv[i * 2u + 1u] = v.TexCoords[1];
        for (int k = 0; k < 4; ++k)
            tan[i * 4u + static_cast<size_t>(k)] = v.Tangent[k];
    }

    const size_t posOff = appendRaw(pos.data(), pos.size() * sizeof(float));
    const size_t normOff = appendRaw(norm.data(), norm.size() * sizeof(float));
    const size_t uvOff = appendRaw(uv.data(), uv.size() * sizeof(float));
    const size_t tanOff = appendRaw(tan.data(), tan.size() * sizeof(float));
    const size_t idxOff = appendRaw(mesh.Indices.data(), iCount * sizeof(uint32_t));
    AppendPadding4(bin, 0u);

    nlohmann::json gltf = {
        {"asset", {{"version", "2.0"}, {"generator", "Lucia SurfaceBlendBridge"}}},
        {"scene", 0},
        {"scenes", nlohmann::json::array({{{"nodes", {0}}}})},
        {"nodes", nlohmann::json::array({{{"mesh", 0}, {"name", mesh.Name.empty() ? "SurfaceBlendBridge" : mesh.Name}}})},
        {"meshes",
         nlohmann::json::array({{{"name", mesh.Name.empty() ? "SurfaceBlendBridge" : mesh.Name},
                                 {"primitives",
                                  nlohmann::json::array({{{"attributes",
                                                           {{"POSITION", 0},
                                                            {"NORMAL", 1},
                                                            {"TEXCOORD_0", 2},
                                                            {"TANGENT", 3}}},
                                                          {"indices", 4},
                                                          {"mode", 4}}})}}})},
        {"buffers", nlohmann::json::array({{{"byteLength", bin.size()}}})},
        {"bufferViews",
         nlohmann::json::array({
             {{"buffer", 0}, {"byteOffset", posOff}, {"byteLength", pos.size() * sizeof(float)}, {"target", 34962}},
             {{"buffer", 0}, {"byteOffset", normOff}, {"byteLength", norm.size() * sizeof(float)}, {"target", 34962}},
             {{"buffer", 0}, {"byteOffset", uvOff}, {"byteLength", uv.size() * sizeof(float)}, {"target", 34962}},
             {{"buffer", 0}, {"byteOffset", tanOff}, {"byteLength", tan.size() * sizeof(float)}, {"target", 34962}},
             {{"buffer", 0}, {"byteOffset", idxOff}, {"byteLength", iCount * sizeof(uint32_t)}, {"target", 34963}},
         })},
        {"accessors",
         nlohmann::json::array({
             {{"bufferView", 0},
              {"componentType", 5126},
              {"count", vCount},
              {"type", "VEC3"},
              {"min", {minPos[0], minPos[1], minPos[2]}},
              {"max", {maxPos[0], maxPos[1], maxPos[2]}}},
             {{"bufferView", 1}, {"componentType", 5126}, {"count", vCount}, {"type", "VEC3"}},
             {{"bufferView", 2}, {"componentType", 5126}, {"count", vCount}, {"type", "VEC2"}},
             {{"bufferView", 3}, {"componentType", 5126}, {"count", vCount}, {"type", "VEC4"}},
             {{"bufferView", 4}, {"componentType", 5125}, {"count", iCount}, {"type", "SCALAR"}},
         })},
    };

    std::string jsonStr = gltf.dump();
    std::vector<uint8_t> jsonBytes(jsonStr.begin(), jsonStr.end());
    AppendPadding4(jsonBytes, static_cast<uint8_t>(' '));

    const uint32_t totalLength =
        12u + 8u + static_cast<uint32_t>(jsonBytes.size()) + 8u + static_cast<uint32_t>(bin.size());

    std::ofstream file(outputPath, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
        if (outError)
            *outError = "Failed to open output GLB path: " + outputPath.string();
        return false;
    }

    auto writeU32 = [&](uint32_t v) { file.write(reinterpret_cast<const char*>(&v), 4); };
    // GLB header: magic 'glTF', version 2, totalLength
    writeU32(0x46546C67u);
    writeU32(2u);
    writeU32(totalLength);
    // JSON chunk
    writeU32(static_cast<uint32_t>(jsonBytes.size()));
    writeU32(0x4E4F534Au);
    file.write(reinterpret_cast<const char*>(jsonBytes.data()), static_cast<std::streamsize>(jsonBytes.size()));
    // BIN chunk
    writeU32(static_cast<uint32_t>(bin.size()));
    writeU32(0x004E4942u);
    file.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));

    if (!file.good())
    {
        if (outError)
            *outError = "Write error while saving GLB: " + outputPath.string();
        return false;
    }
    return true;
}

bool ExportSurfaceBlendBridgeToObj(const Mesh& mesh, const std::filesystem::path& outputPath, std::string* outError)
{
    if (mesh.Vertices.empty() || mesh.Indices.empty())
    {
        if (outError)
            *outError = "Cannot export empty bridge mesh to OBJ.";
        return false;
    }

    std::error_code ec;
    if (outputPath.has_parent_path())
        std::filesystem::create_directories(outputPath.parent_path(), ec);

    std::ofstream file(outputPath, std::ios::trunc);
    if (!file.is_open())
    {
        if (outError)
            *outError = "Failed to open output OBJ path: " + outputPath.string();
        return false;
    }

    file << "# Lucia SurfaceBlendBridge procedural transition mesh\n";
    file << "o " << (mesh.Name.empty() ? "SurfaceBlendBridge" : mesh.Name) << "\n";
    for (const Vertex& v : mesh.Vertices)
        file << "v " << v.Position[0] << " " << v.Position[1] << " " << v.Position[2] << "\n";
    for (const Vertex& v : mesh.Vertices)
        file << "vt " << v.TexCoords[0] << " " << v.TexCoords[1] << "\n";
    for (const Vertex& v : mesh.Vertices)
        file << "vn " << v.Normal[0] << " " << v.Normal[1] << " " << v.Normal[2] << "\n";
    for (size_t t = 0; t + 2u < mesh.Indices.size(); t += 3u)
    {
        const uint32_t a = mesh.Indices[t + 0u] + 1u;
        const uint32_t b = mesh.Indices[t + 1u] + 1u;
        const uint32_t c = mesh.Indices[t + 2u] + 1u;
        file << "f " << a << "/" << a << "/" << a << " " << b << "/" << b << "/" << b << " " << c << "/" << c << "/"
             << c << "\n";
    }
    if (!file.good())
    {
        if (outError)
            *outError = "Write error while saving OBJ: " + outputPath.string();
        return false;
    }
    return true;
}

} // namespace GameEngine::Engine::Renderer
