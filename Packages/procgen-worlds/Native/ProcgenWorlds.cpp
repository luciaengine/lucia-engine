#include "ProcgenWorlds.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>
#include <utility>

namespace GameEngine::ProcgenWorlds
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kGoldenRatio = 1.6180339887498948482f;

float Clamp01(float value)
{
    return std::clamp(SanitizeFloat(value, 0.0f), 0.0f, 1.0f);
}

float Lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

float SmoothStep01(float t)
{
    const float c = Clamp01(t);
    return c * c * (3.0f - 2.0f * c);
}

float Fade(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

std::uint32_t MixHash(std::uint32_t value)
{
    value ^= value >> 16u;
    value *= 0x7FEB352Du;
    value ^= value >> 15u;
    value *= 0x846CA68Bu;
    value ^= value >> 16u;
    return value;
}

std::uint32_t Hash2D(std::int32_t x, std::int32_t y, std::uint32_t seed)
{
    std::uint32_t h = seed ^ 0x9E3779B9u;
    h = MixHash(h ^ (static_cast<std::uint32_t>(x) * 0x85EBCA6Bu));
    h = MixHash(h ^ (static_cast<std::uint32_t>(y) * 0xC2B2AE35u));
    return h;
}

std::uint32_t Hash3D(std::int32_t x, std::int32_t y, std::int32_t z, std::uint32_t seed)
{
    std::uint32_t h = seed ^ 0x9E3779B9u;
    h = MixHash(h ^ (static_cast<std::uint32_t>(x) * 0x85EBCA6Bu));
    h = MixHash(h ^ (static_cast<std::uint32_t>(y) * 0xC2B2AE35u));
    h = MixHash(h ^ (static_cast<std::uint32_t>(z) * 0x27D4EB2Fu));
    return h;
}

float HashToUnitFloat(std::uint32_t hash)
{
    return static_cast<float>(hash & 0x00FFFFFFu) * (1.0f / static_cast<float>(0x01000000u));
}

struct SeededRng
{
    std::uint32_t State = 1u;

    explicit SeededRng(std::uint32_t seed) : State(seed == 0u ? 0xA341316Cu : seed) {}

    std::uint32_t NextU32()
    {
        std::uint32_t x = State;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        State = x;
        return x;
    }

    float NextUnitFloat()
    {
        return HashToUnitFloat(NextU32());
    }
};

float ValueNoise2D(float x, float y, std::uint32_t seed)
{
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const auto ix = static_cast<std::int32_t>(fx);
    const auto iy = static_cast<std::int32_t>(fy);
    const float u = Fade(x - fx);
    const float v = Fade(y - fy);

    const float n00 = HashToUnitFloat(Hash2D(ix, iy, seed));
    const float n10 = HashToUnitFloat(Hash2D(ix + 1, iy, seed));
    const float n01 = HashToUnitFloat(Hash2D(ix, iy + 1, seed));
    const float n11 = HashToUnitFloat(Hash2D(ix + 1, iy + 1, seed));

    return Lerp(Lerp(n00, n10, u), Lerp(n01, n11, u), v);
}

float ValueNoise3D(float x, float y, float z, std::uint32_t seed)
{
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const float fz = std::floor(z);
    const auto ix = static_cast<std::int32_t>(fx);
    const auto iy = static_cast<std::int32_t>(fy);
    const auto iz = static_cast<std::int32_t>(fz);
    const float u = Fade(x - fx);
    const float v = Fade(y - fy);
    const float w = Fade(z - fz);

    const float n000 = HashToUnitFloat(Hash3D(ix, iy, iz, seed));
    const float n100 = HashToUnitFloat(Hash3D(ix + 1, iy, iz, seed));
    const float n010 = HashToUnitFloat(Hash3D(ix, iy + 1, iz, seed));
    const float n110 = HashToUnitFloat(Hash3D(ix + 1, iy + 1, iz, seed));
    const float n001 = HashToUnitFloat(Hash3D(ix, iy, iz + 1, seed));
    const float n101 = HashToUnitFloat(Hash3D(ix + 1, iy, iz + 1, seed));
    const float n011 = HashToUnitFloat(Hash3D(ix, iy + 1, iz + 1, seed));
    const float n111 = HashToUnitFloat(Hash3D(ix + 1, iy + 1, iz + 1, seed));

    const float x00 = Lerp(n000, n100, u);
    const float x10 = Lerp(n010, n110, u);
    const float x01 = Lerp(n001, n101, u);
    const float x11 = Lerp(n011, n111, u);
    const float y0 = Lerp(x00, x10, v);
    const float y1 = Lerp(x01, x11, v);
    return Lerp(y0, y1, w);
}

std::uint32_t HighestPowerOfTwoAtLeast(std::uint32_t value)
{
    std::uint32_t p = 1u;
    while (p < value && p < (1u << 30u))
        p <<= 1u;
    return p;
}

std::uint64_t MakeEdgeKey(std::uint32_t a, std::uint32_t b)
{
    const std::uint32_t lo = std::min(a, b);
    const std::uint32_t hi = std::max(a, b);
    return (static_cast<std::uint64_t>(lo) << 32u) | static_cast<std::uint64_t>(hi);
}

void BuildIcosphere(int subdivisions,
                    std::vector<Mathematics::Vector3>& outDirections,
                    std::vector<PlanetTriangle>& outTriangles)
{
    outDirections.clear();
    outTriangles.clear();

    const std::array<Mathematics::Vector3, 12> baseVerts = {{
        {-1.0f,  kGoldenRatio, 0.0f},
        { 1.0f,  kGoldenRatio, 0.0f},
        {-1.0f, -kGoldenRatio, 0.0f},
        { 1.0f, -kGoldenRatio, 0.0f},
        {0.0f, -1.0f,  kGoldenRatio},
        {0.0f,  1.0f,  kGoldenRatio},
        {0.0f, -1.0f, -kGoldenRatio},
        {0.0f,  1.0f, -kGoldenRatio},
        { kGoldenRatio, 0.0f, -1.0f},
        { kGoldenRatio, 0.0f,  1.0f},
        {-kGoldenRatio, 0.0f, -1.0f},
        {-kGoldenRatio, 0.0f,  1.0f}
    }};

    outDirections.reserve(12u);
    for (const Mathematics::Vector3& v : baseVerts)
        outDirections.push_back(v.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f)));

    outTriangles = {
        {0u, 11u, 5u}, {0u, 5u, 1u},  {0u, 1u, 7u},  {0u, 7u, 10u}, {0u, 10u, 11u},
        {1u, 5u, 9u},  {5u, 11u, 4u}, {11u, 10u, 2u},{10u, 7u, 6u}, {7u, 1u, 8u},
        {3u, 9u, 4u},  {3u, 4u, 2u},  {3u, 2u, 6u},  {3u, 6u, 8u},  {3u, 8u, 9u},
        {4u, 9u, 5u},  {2u, 4u, 11u}, {6u, 2u, 10u}, {8u, 6u, 7u},  {9u, 8u, 1u}
    };

    const int clampedSubdiv = std::clamp(subdivisions, 0, 4);
    for (int level = 0; level < clampedSubdiv; ++level)
    {
        std::unordered_map<std::uint64_t, std::uint32_t> midpointCache;
        midpointCache.reserve(outTriangles.size() * 2u);

        std::vector<PlanetTriangle> nextTriangles;
        nextTriangles.reserve(outTriangles.size() * 4u);

        auto getMidpoint = [&](std::uint32_t a, std::uint32_t b) -> std::uint32_t {
            const std::uint64_t key = MakeEdgeKey(a, b);
            const auto found = midpointCache.find(key);
            if (found != midpointCache.end())
                return found->second;

            const Mathematics::Vector3 mid =
                ((outDirections[a] + outDirections[b]) * 0.5f).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
            const auto newIndex = static_cast<std::uint32_t>(outDirections.size());
            outDirections.push_back(mid);
            midpointCache.emplace(key, newIndex);
            return newIndex;
        };

        for (const PlanetTriangle& tri : outTriangles)
        {
            const std::uint32_t ab = getMidpoint(tri.A, tri.B);
            const std::uint32_t bc = getMidpoint(tri.B, tri.C);
            const std::uint32_t ca = getMidpoint(tri.C, tri.A);

            nextTriangles.push_back({tri.A, ab, ca});
            nextTriangles.push_back({tri.B, bc, ab});
            nextTriangles.push_back({tri.C, ca, bc});
            nextTriangles.push_back({ab, bc, ca});
        }
        outTriangles = std::move(nextTriangles);
    }
}

bool IsBorderSeedCell(const std::uint32_t* territoryIds,
                      std::uint32_t width,
                      std::uint32_t height,
                      std::uint32_t x,
                      std::uint32_t y,
                      bool eightConnected)
{
    const std::uint32_t id = territoryIds[y * width + x];
    static constexpr std::array<std::int32_t, 4> kDx4 = {-1, 1, 0, 0};
    static constexpr std::array<std::int32_t, 4> kDy4 = {0, 0, -1, 1};
    static constexpr std::array<std::int32_t, 8> kDx8 = {-1, 1, 0, 0, -1, 1, -1, 1};
    static constexpr std::array<std::int32_t, 8> kDy8 = {0, 0, -1, 1, -1, -1, 1, 1};

    const std::size_t count = eightConnected ? 8u : 4u;
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::int32_t nx = static_cast<std::int32_t>(x) + (eightConnected ? kDx8[i] : kDx4[i]);
        const std::int32_t ny = static_cast<std::int32_t>(y) + (eightConnected ? kDy8[i] : kDy4[i]);
        if (nx < 0 || ny < 0 ||
            nx >= static_cast<std::int32_t>(width) ||
            ny >= static_cast<std::int32_t>(height))
        {
            continue;
        }
        const std::uint32_t neighborId =
            territoryIds[static_cast<std::uint32_t>(ny) * width + static_cast<std::uint32_t>(nx)];
        if (neighborId != id)
            return true;
    }
    return false;
}

float SeedDistanceSquared(std::int32_t x, std::int32_t y, const BorderSeedCoord& seed)
{
    const float dx = static_cast<float>(x - seed.X);
    const float dy = static_cast<float>(y - seed.Y);
    return dx * dx + dy * dy;
}

bool IsPointInsideTerritory(const std::uint32_t* territoryIds,
                            std::uint32_t width,
                            std::uint32_t height,
                            std::uint32_t territoryId,
                            const Mathematics::Vector2& point)
{
    const auto ix = static_cast<std::int32_t>(std::floor(point.x + 0.5f));
    const auto iy = static_cast<std::int32_t>(std::floor(point.y + 0.5f));
    if (ix < 0 || iy < 0 ||
        ix >= static_cast<std::int32_t>(width) ||
        iy >= static_cast<std::int32_t>(height))
    {
        return false;
    }
    return territoryIds[static_cast<std::uint32_t>(iy) * width + static_cast<std::uint32_t>(ix)] == territoryId;
}

float SampleClearanceAt(const std::uint32_t* territoryIds,
                        const BorderSdfField& sdf,
                        std::uint32_t width,
                        std::uint32_t height,
                        std::uint32_t territoryId,
                        const Mathematics::Vector2& point)
{
    const auto ix = static_cast<std::int32_t>(std::floor(point.x + 0.5f));
    const auto iy = static_cast<std::int32_t>(std::floor(point.y + 0.5f));
    if (ix < 0 || iy < 0 ||
        ix >= static_cast<std::int32_t>(width) ||
        iy >= static_cast<std::int32_t>(height))
    {
        return -1.0f;
    }
    const std::uint32_t idx = static_cast<std::uint32_t>(iy) * width + static_cast<std::uint32_t>(ix);
    if (territoryIds[idx] != territoryId)
        return -1.0f;
    return sdf.UnsignedDistance[idx];
}

float EvaluateBaselineClearance(const std::uint32_t* territoryIds,
                                const BorderSdfField& sdf,
                                std::uint32_t width,
                                std::uint32_t height,
                                const MapLabelPlacement& placement,
                                bool& outAllInside)
{
    constexpr std::uint32_t kSamples = 11u;
    outAllInside = true;
    float minClearance = std::numeric_limits<float>::max();
    for (std::uint32_t i = 0; i < kSamples; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(kSamples - 1u);
        const Mathematics::Vector2 p = EvaluateLabelBaseline(placement, t);
        if (!IsPointInsideTerritory(territoryIds, width, height, placement.TerritoryId, p))
        {
            outAllInside = false;
            return -1.0f;
        }
        const float clearance = SampleClearanceAt(territoryIds, sdf, width, height, placement.TerritoryId, p);
        minClearance = std::min(minClearance, clearance);
    }
    return minClearance;
}

float BaselinePairMinDistance(const MapLabelPlacement& a, const MapLabelPlacement& b)
{
    const std::vector<Mathematics::Vector2> ptsA = SampleLabelBaseline(a, 7u);
    const std::vector<Mathematics::Vector2> ptsB = SampleLabelBaseline(b, 7u);
    float minDistSq = std::numeric_limits<float>::max();
    for (const Mathematics::Vector2& pa : ptsA)
    {
        for (const Mathematics::Vector2& pb : ptsB)
        {
            const float dx = pa.x - pb.x;
            const float dy = pa.y - pb.y;
            minDistSq = std::min(minDistSq, dx * dx + dy * dy);
        }
    }
    return std::sqrt(minDistSq);
}

bool LabelsOverlap(const MapLabelPlacement& a, const MapLabelPlacement& b, float padding)
{
    const float minSep = (a.EstimatedHeight * 0.5f) + (b.EstimatedHeight * 0.5f) + padding;
    return BaselinePairMinDistance(a, b) < minSep;
}

void UpdateBaselineGeometry(MapLabelPlacement& placement, float halfLength, float curvature)
{
    const Mathematics::Vector2 dir(std::cos(placement.AngleRadians), std::sin(placement.AngleRadians));
    const Mathematics::Vector2 normal(-dir.y, dir.x);
    placement.Curvature = curvature;
    placement.BaselineP0 = placement.Center - dir * halfLength;
    placement.BaselineP2 = placement.Center + dir * halfLength;
    placement.BaselineP1 = placement.Center + normal * (curvature * halfLength * 2.0f);
    placement.EstimatedWidth = std::max(0.5f, halfLength * 2.0f);
}

} // namespace

// ============================================================================
// Noise & Sanitization Helpers
// ============================================================================

float SanitizeFloat(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

float SampleFbm2D(float x, float y, std::uint32_t seed, int octaves, float lacunarity, float gain)
{
    const float sx = SanitizeFloat(x, 0.0f);
    const float sy = SanitizeFloat(y, 0.0f);
    const int clampedOctaves = std::clamp(octaves, 1, 8);
    const float safeLacunarity = std::clamp(SanitizeFloat(lacunarity, 2.0f), 1.1f, 4.0f);
    const float safeGain = std::clamp(SanitizeFloat(gain, 0.5f), 0.1f, 0.9f);

    float sum = 0.0f;
    float weightSum = 0.0f;
    float amplitude = 1.0f;
    float frequency = 1.0f;

    for (int octave = 0; octave < clampedOctaves; ++octave)
    {
        const std::uint32_t octaveSeed = seed + static_cast<std::uint32_t>(octave) * 1013u;
        sum += ValueNoise2D(sx * frequency, sy * frequency, octaveSeed) * amplitude;
        weightSum += amplitude;
        frequency *= safeLacunarity;
        amplitude *= safeGain;
    }

    return weightSum > 0.0f ? (sum / weightSum) : 0.0f;
}

float SampleFbm3D(const Mathematics::Vector3& position,
                  std::uint32_t seed,
                  int octaves,
                  float lacunarity,
                  float gain)
{
    const float sx = SanitizeFloat(position.x, 0.0f);
    const float sy = SanitizeFloat(position.y, 0.0f);
    const float sz = SanitizeFloat(position.z, 0.0f);
    const int clampedOctaves = std::clamp(octaves, 1, 8);
    const float safeLacunarity = std::clamp(SanitizeFloat(lacunarity, 2.0f), 1.1f, 4.0f);
    const float safeGain = std::clamp(SanitizeFloat(gain, 0.5f), 0.1f, 0.9f);

    float sum = 0.0f;
    float weightSum = 0.0f;
    float amplitude = 1.0f;
    float frequency = 1.0f;

    for (int octave = 0; octave < clampedOctaves; ++octave)
    {
        const std::uint32_t octaveSeed = seed + static_cast<std::uint32_t>(octave) * 1597u;
        sum += ValueNoise3D(sx * frequency, sy * frequency, sz * frequency, octaveSeed) * amplitude;
        weightSum += amplitude;
        frequency *= safeLacunarity;
        amplitude *= safeGain;
    }

    return weightSum > 0.0f ? (sum / weightSum) : 0.0f;
}

// ============================================================================
// 1. World Map Generation
// ============================================================================

std::string_view WorldBiomeLabel(WorldBiome biome)
{
    switch (biome)
    {
    case WorldBiome::Ocean: return "Ocean";
    case WorldBiome::Coast: return "Coast";
    case WorldBiome::Tundra: return "Tundra";
    case WorldBiome::Taiga: return "Taiga";
    case WorldBiome::Temperate: return "Temperate";
    case WorldBiome::Desert: return "Desert";
    case WorldBiome::Rainforest: return "Rainforest";
    case WorldBiome::Alpine: return "Alpine";
    }
    return "Ocean";
}

ColorLinear WorldBiomeColor(WorldBiome biome)
{
    switch (biome)
    {
    case WorldBiome::Ocean: return ColorLinear(0.03f, 0.14f, 0.30f, 1.0f);
    case WorldBiome::Coast: return ColorLinear(0.68f, 0.60f, 0.36f, 1.0f);
    case WorldBiome::Tundra: return ColorLinear(0.55f, 0.62f, 0.64f, 1.0f);
    case WorldBiome::Taiga: return ColorLinear(0.11f, 0.25f, 0.18f, 1.0f);
    case WorldBiome::Temperate: return ColorLinear(0.16f, 0.42f, 0.16f, 1.0f);
    case WorldBiome::Desert: return ColorLinear(0.64f, 0.50f, 0.20f, 1.0f);
    case WorldBiome::Rainforest: return ColorLinear(0.05f, 0.30f, 0.10f, 1.0f);
    case WorldBiome::Alpine: return ColorLinear(0.52f, 0.52f, 0.56f, 1.0f);
    }
    return ColorLinear(0.03f, 0.14f, 0.30f, 1.0f);
}

void WorldMapParams::Sanitize()
{
    Width = std::clamp(Width, 8u, 256u);
    Height = std::clamp(Height, 8u, 256u);
    RegionCount = std::clamp(RegionCount, 2u, 64u);
    RiverCount = std::clamp(RiverCount, 0u, 32u);
    Octaves = std::clamp(Octaves, 1, 8);
    NoiseFrequency = std::clamp(SanitizeFloat(NoiseFrequency, 2.4f), 0.5f, 8.0f);
    RadialFalloff = std::clamp(SanitizeFloat(RadialFalloff, 0.72f), 0.0f, 1.5f);
    SeaLevel = std::clamp(SanitizeFloat(SeaLevel, 0.44f), 0.05f, 0.90f);
    MoistureFrequency = std::clamp(SanitizeFloat(MoistureFrequency, 2.8f), 0.5f, 8.0f);
}

bool WorldMapData::IsValid() const
{
    const std::size_t expected = static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height);
    return Width > 0u && Height > 0u &&
           Elevation.size() == expected &&
           Moisture.size() == expected &&
           Temperature.size() == expected &&
           Biomes.size() == expected &&
           RegionIds.size() == expected &&
           LandRegionIds.size() == expected &&
           FlowAccumulation.size() == expected;
}

float WorldMapData::GetOceanFraction() const
{
    if (!IsValid())
        return 0.0f;
    const std::uint32_t ocean = CountBiome(WorldBiome::Ocean);
    return static_cast<float>(ocean) / static_cast<float>(Biomes.size());
}

float WorldMapData::GetLandFraction() const
{
    return 1.0f - GetOceanFraction();
}

std::uint32_t WorldMapData::CountBiome(WorldBiome biome) const
{
    std::uint32_t count = 0u;
    for (WorldBiome cell : Biomes)
    {
        if (cell == biome)
            ++count;
    }
    return count;
}

std::uint32_t WorldMapData::CountDistinctBiomes() const
{
    std::array<bool, 8> seen{};
    for (WorldBiome cell : Biomes)
    {
        const auto index = static_cast<std::size_t>(cell);
        if (index < seen.size())
            seen[index] = true;
    }
    std::uint32_t count = 0u;
    for (bool flag : seen)
    {
        if (flag)
            ++count;
    }
    return count;
}

WorldBiome ClassifyWorldBiome(float elevation, float moisture, float temperature, float seaLevel)
{
    const float e = Clamp01(elevation);
    const float m = Clamp01(moisture);
    const float t = Clamp01(temperature);
    const float s = std::clamp(SanitizeFloat(seaLevel, 0.44f), 0.05f, 0.90f);

    if (e < s)
        return WorldBiome::Ocean;
    if (e < s + 0.045f)
        return WorldBiome::Coast;
    if (e > 0.78f)
        return WorldBiome::Alpine;
    if (t < 0.24f)
        return WorldBiome::Tundra;
    if (t < 0.42f)
        return WorldBiome::Taiga;
    if (m < 0.30f)
        return WorldBiome::Desert;
    if (m > 0.62f && t > 0.56f)
        return WorldBiome::Rainforest;
    return WorldBiome::Temperate;
}

WorldMapData GenerateWorldMap(const WorldMapParams& inputParams)
{
    WorldMapParams params = inputParams;
    params.Sanitize();

    WorldMapData map;
    map.Width = params.Width;
    map.Height = params.Height;
    const std::size_t cellCount = static_cast<std::size_t>(params.Width) * static_cast<std::size_t>(params.Height);
    map.Elevation.resize(cellCount, 0.0f);
    map.Moisture.resize(cellCount, 0.0f);
    map.Temperature.resize(cellCount, 0.0f);
    map.Biomes.resize(cellCount, WorldBiome::Ocean);
    map.RegionIds.resize(cellCount, 0u);
    map.LandRegionIds.resize(cellCount, 0u);
    map.FlowAccumulation.resize(cellCount, 0.0f);

    const float invW = 1.0f / static_cast<float>(params.Width);
    const float invH = 1.0f / static_cast<float>(params.Height);

    // 1. Elevation, moisture, temperature, and biome classification.
    for (std::uint32_t y = 0; y < params.Height; ++y)
    {
        const float v = (static_cast<float>(y) + 0.5f) * invH;
        const float ny = v * 2.0f - 1.0f;
        const float absLat = std::abs(ny);

        for (std::uint32_t x = 0; x < params.Width; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) * invW;
            const float nx = u * 2.0f - 1.0f;
            const float radialDist = std::min(1.5f, std::sqrt(nx * nx + ny * ny));

            const float baseNoise = SampleFbm2D(u * params.NoiseFrequency,
                                                v * params.NoiseFrequency,
                                                params.Seed,
                                                params.Octaves);
            const float ridge = 1.0f - std::abs(baseNoise * 2.0f - 1.0f);
            const float shapedNoise = Lerp(baseNoise, ridge * 0.85f, 0.18f);
            const float falloff = std::pow(radialDist, 1.85f) * params.RadialFalloff;
            const float elevation = Clamp01(shapedNoise + 0.18f - falloff);

            const float moistureNoise = SampleFbm2D(u * params.MoistureFrequency + 7.3f,
                                                    v * params.MoistureFrequency - 4.1f,
                                                    params.Seed + 911u,
                                                    std::max(2, params.Octaves - 1));
            const float coastalBoost = elevation >= params.SeaLevel
                ? std::max(0.0f, 1.0f - (elevation - params.SeaLevel) * 4.5f) * 0.22f
                : 0.25f;
            const float moisture = Clamp01(moistureNoise * 0.85f + coastalBoost);

            const float tempNoise = SampleFbm2D(u * 2.2f - 3.7f,
                                                v * 2.2f + 5.9f,
                                                params.Seed + 2029u,
                                                3);
            const float latTemp = 1.0f - std::pow(Clamp01(absLat), 1.35f);
            const float lapse = std::max(0.0f, elevation - params.SeaLevel) * 0.65f;
            const float temperature = Clamp01(latTemp * 0.88f + (tempNoise - 0.5f) * 0.22f - lapse);

            const std::uint32_t idx = map.CellIndex(x, y);
            map.Elevation[idx] = elevation;
            map.Moisture[idx] = moisture;
            map.Temperature[idx] = temperature;
            map.Biomes[idx] = ClassifyWorldBiome(elevation, moisture, temperature, params.SeaLevel);
        }
    }

    // 2. Deterministic stratified Voronoi political/region cells.
    SeededRng rng(params.Seed ^ 0x5F3759DFu);
    map.Regions.reserve(params.RegionCount);
    const std::uint32_t gridCols = std::max(1u, static_cast<std::uint32_t>(std::ceil(std::sqrt(
        static_cast<float>(params.RegionCount) * static_cast<float>(params.Width) * invH))));
    const std::uint32_t gridRows = std::max(1u, (params.RegionCount + gridCols - 1u) / gridCols);
    const float cellW = static_cast<float>(params.Width) / static_cast<float>(gridCols);
    const float cellH = static_cast<float>(params.Height) / static_cast<float>(gridRows);

    for (std::uint32_t i = 0; i < params.RegionCount; ++i)
    {
        const std::uint32_t gx = i % gridCols;
        const std::uint32_t gy = i / gridCols;
        const float jitterX = 0.2f + 0.6f * rng.NextUnitFloat();
        const float jitterY = 0.2f + 0.6f * rng.NextUnitFloat();
        const float sx = std::clamp((static_cast<float>(gx) + jitterX) * cellW, 0.5f,
                                    static_cast<float>(params.Width) - 0.5f);
        const float sy = std::clamp((static_cast<float>(gy) + jitterY) * cellH, 0.5f,
                                    static_cast<float>(params.Height) - 0.5f);
        VoronoiRegion region;
        region.Id = i + 1u;
        region.Site = Mathematics::Vector2(sx, sy);
        map.Regions.push_back(std::move(region));
    }

    std::vector<double> sumX(params.RegionCount, 0.0);
    std::vector<double> sumY(params.RegionCount, 0.0);
    std::vector<std::uint32_t> landCells(params.RegionCount, 0u);

    for (std::uint32_t y = 0; y < params.Height; ++y)
    {
        const float py = static_cast<float>(y) + 0.5f;
        for (std::uint32_t x = 0; x < params.Width; ++x)
        {
            const float px = static_cast<float>(x) + 0.5f;
            float bestDistSq = std::numeric_limits<float>::max();
            std::uint32_t bestRegionIdx = 0u;
            for (std::uint32_t r = 0; r < params.RegionCount; ++r)
            {
                const float dx = px - map.Regions[r].Site.x;
                const float dy = py - map.Regions[r].Site.y;
                const float distSq = dx * dx + dy * dy;
                if (distSq < bestDistSq)
                {
                    bestDistSq = distSq;
                    bestRegionIdx = r;
                }
            }
            const std::uint32_t idx = map.CellIndex(x, y);
            const std::uint32_t regionId = map.Regions[bestRegionIdx].Id;
            map.RegionIds[idx] = regionId;
            if (map.Biomes[idx] != WorldBiome::Ocean)
            {
                map.LandRegionIds[idx] = regionId;
                ++landCells[bestRegionIdx];
            }
            sumX[bestRegionIdx] += static_cast<double>(px);
            sumY[bestRegionIdx] += static_cast<double>(py);
            ++map.Regions[bestRegionIdx].CellCount;
        }
    }

    for (std::uint32_t r = 0; r < params.RegionCount; ++r)
    {
        if (map.Regions[r].CellCount > 0u)
        {
            map.Regions[r].Centroid = Mathematics::Vector2(
                static_cast<float>(sumX[r] / static_cast<double>(map.Regions[r].CellCount)),
                static_cast<float>(sumY[r] / static_cast<double>(map.Regions[r].CellCount)));
        }
        else
        {
            map.Regions[r].Centroid = map.Regions[r].Site;
        }
        map.Regions[r].IsLand = landCells[r] * 2u >= map.Regions[r].CellCount && landCells[r] > 0u;
    }

    // Build symmetric Voronoi adjacency graph.
    auto addNeighbor = [&](std::uint32_t idA, std::uint32_t idB) {
        if (idA == idB || idA == 0u || idB == 0u)
            return;
        auto& list = map.Regions[idA - 1u].Neighbors;
        if (std::find(list.begin(), list.end(), idB) == list.end())
            list.push_back(idB);
    };
    for (std::uint32_t y = 0; y < params.Height; ++y)
    {
        for (std::uint32_t x = 0; x < params.Width; ++x)
        {
            const std::uint32_t cur = map.RegionIds[map.CellIndex(x, y)];
            if (x + 1u < params.Width)
            {
                const std::uint32_t right = map.RegionIds[map.CellIndex(x + 1u, y)];
                addNeighbor(cur, right);
                addNeighbor(right, cur);
            }
            if (y + 1u < params.Height)
            {
                const std::uint32_t down = map.RegionIds[map.CellIndex(x, y + 1u)];
                addNeighbor(cur, down);
                addNeighbor(down, cur);
            }
        }
    }
    for (VoronoiRegion& region : map.Regions)
        std::sort(region.Neighbors.begin(), region.Neighbors.end());

    // 3. Steepest-descent river tracing from well-spaced high-elevation land peaks.
    if (params.RiverCount > 0u)
    {
        std::vector<std::pair<float, std::uint32_t>> candidates;
        candidates.reserve(cellCount / 4u);
        for (std::uint32_t y = 1u; y + 1u < params.Height; ++y)
        {
            for (std::uint32_t x = 1u; x + 1u < params.Width; ++x)
            {
                const std::uint32_t idx = map.CellIndex(x, y);
                if (map.Biomes[idx] == WorldBiome::Ocean || map.Biomes[idx] == WorldBiome::Coast)
                    continue;
                const float score = map.Elevation[idx] * 0.72f + map.Moisture[idx] * 0.28f;
                candidates.emplace_back(score, idx);
            }
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });

        const float minSourceSpacing = std::max(3.0f, std::min(static_cast<float>(params.Width),
                                                               static_cast<float>(params.Height)) * 0.14f);
        const float minSourceSpacingSq = minSourceSpacing * minSourceSpacing;
        std::vector<Mathematics::Vector2> chosenSources;

        static constexpr std::array<std::int32_t, 8> kDx = {-1, 0, 1, -1, 1, -1, 0, 1};
        static constexpr std::array<std::int32_t, 8> kDy = {-1, -1, -1, 0, 0, 1, 1, 1};
        const std::uint32_t maxSteps = params.Width + params.Height;

        for (const auto& [score, startIdx] : candidates)
        {
            (void)score;
            if (map.Rivers.size() >= params.RiverCount)
                break;

            const std::uint32_t sx = startIdx % params.Width;
            const std::uint32_t sy = startIdx / params.Width;
            const Mathematics::Vector2 startPos(static_cast<float>(sx) + 0.5f,
                                                static_cast<float>(sy) + 0.5f);

            bool tooClose = false;
            for (const Mathematics::Vector2& prev : chosenSources)
            {
                const float dx = startPos.x - prev.x;
                const float dy = startPos.y - prev.y;
                if (dx * dx + dy * dy < minSourceSpacingSq)
                {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose)
                continue;

            RiverPath path;
            path.SourceIndex = startIdx;
            path.PeakElevation = map.Elevation[startIdx];
            std::vector<std::uint8_t> visited(cellCount, 0u);

            std::uint32_t curX = sx;
            std::uint32_t curY = sy;
            std::uint32_t curIdx = startIdx;
            for (std::uint32_t step = 0; step < maxSteps; ++step)
            {
                visited[curIdx] = 1u;
                path.Points.emplace_back(static_cast<float>(curX) + 0.5f, static_cast<float>(curY) + 0.5f);
                map.FlowAccumulation[curIdx] += 1.0f;

                if (map.Biomes[curIdx] == WorldBiome::Ocean)
                    break;

                float bestElev = map.Elevation[curIdx];
                std::uint32_t nextIdx = curIdx;
                std::uint32_t nextX = curX;
                std::uint32_t nextY = curY;

                for (std::size_t n = 0; n < kDx.size(); ++n)
                {
                    const std::int32_t nx = static_cast<std::int32_t>(curX) + kDx[n];
                    const std::int32_t ny = static_cast<std::int32_t>(curY) + kDy[n];
                    if (nx < 0 || ny < 0 ||
                        nx >= static_cast<std::int32_t>(params.Width) ||
                        ny >= static_cast<std::int32_t>(params.Height))
                    {
                        continue;
                    }
                    const std::uint32_t candidateIdx =
                        map.CellIndex(static_cast<std::uint32_t>(nx), static_cast<std::uint32_t>(ny));
                    if (visited[candidateIdx] != 0u)
                        continue;
                    if (map.Elevation[candidateIdx] < bestElev)
                    {
                        bestElev = map.Elevation[candidateIdx];
                        nextIdx = candidateIdx;
                        nextX = static_cast<std::uint32_t>(nx);
                        nextY = static_cast<std::uint32_t>(ny);
                    }
                }

                if (nextIdx == curIdx)
                    break;
                curIdx = nextIdx;
                curX = nextX;
                curY = nextY;
            }

            if (path.Points.size() >= 3u)
            {
                path.MouthIndex = curIdx;
                chosenSources.push_back(startPos);
                map.Rivers.push_back(std::move(path));
            }
        }
    }

    return map;
}

// ============================================================================
// 2. Procedural Planets (3D spherical noise on subdivided icosphere)
// ============================================================================

std::string_view PlanetBiomeLabel(PlanetBiome biome)
{
    switch (biome)
    {
    case PlanetBiome::Ocean: return "Ocean";
    case PlanetBiome::Coast: return "Coast";
    case PlanetBiome::IceCap: return "Ice Cap";
    case PlanetBiome::Tundra: return "Tundra";
    case PlanetBiome::Taiga: return "Taiga";
    case PlanetBiome::Temperate: return "Temperate";
    case PlanetBiome::Desert: return "Desert";
    case PlanetBiome::Rainforest: return "Rainforest";
    case PlanetBiome::Alpine: return "Alpine";
    }
    return "Ocean";
}

ColorLinear PlanetBiomeColor(PlanetBiome biome)
{
    switch (biome)
    {
    case PlanetBiome::Ocean: return ColorLinear(0.02f, 0.13f, 0.28f, 1.0f);
    case PlanetBiome::Coast: return ColorLinear(0.70f, 0.62f, 0.38f, 1.0f);
    case PlanetBiome::IceCap: return ColorLinear(0.84f, 0.90f, 0.96f, 1.0f);
    case PlanetBiome::Tundra: return ColorLinear(0.50f, 0.57f, 0.60f, 1.0f);
    case PlanetBiome::Taiga: return ColorLinear(0.11f, 0.24f, 0.18f, 1.0f);
    case PlanetBiome::Temperate: return ColorLinear(0.16f, 0.44f, 0.18f, 1.0f);
    case PlanetBiome::Desert: return ColorLinear(0.66f, 0.52f, 0.22f, 1.0f);
    case PlanetBiome::Rainforest: return ColorLinear(0.05f, 0.32f, 0.11f, 1.0f);
    case PlanetBiome::Alpine: return ColorLinear(0.50f, 0.50f, 0.55f, 1.0f);
    }
    return ColorLinear(0.02f, 0.13f, 0.28f, 1.0f);
}

void PlanetParams::Sanitize()
{
    Subdivisions = std::clamp(Subdivisions, 0, 4);
    Octaves = std::clamp(Octaves, 1, 8);
    NoiseFrequency = std::clamp(SanitizeFloat(NoiseFrequency, 2.1f), 0.5f, 8.0f);
    SeaLevel = std::clamp(SanitizeFloat(SeaLevel, 0.48f), 0.05f, 0.95f);
    PolarIceLatitude = std::clamp(SanitizeFloat(PolarIceLatitude, 0.78f), 0.35f, 0.98f);
    IceTemperatureThreshold = std::clamp(SanitizeFloat(IceTemperatureThreshold, 0.16f), 0.0f, 0.5f);
    TargetOceanFraction = std::clamp(SanitizeFloat(TargetOceanFraction, 0.65f), 0.05f, 0.95f);
}

bool ProceduralPlanetData::IsValid() const
{
    const std::size_t n = Directions.size();
    return n > 0u &&
           Radii.size() == n &&
           Elevation.size() == n &&
           Moisture.size() == n &&
           Temperature.size() == n &&
           Biomes.size() == n &&
           !Triangles.empty();
}

std::uint32_t ProceduralPlanetData::CountBiome(PlanetBiome biome) const
{
    std::uint32_t count = 0u;
    for (PlanetBiome b : Biomes)
    {
        if (b == biome)
            ++count;
    }
    return count;
}

PlanetBiome ClassifyPlanetBiome(float elevation,
                                float moisture,
                                float temperature,
                                float absLatitude,
                                float seaLevel,
                                float polarIceLatitude,
                                float iceTemperatureThreshold)
{
    const float e = Clamp01(elevation);
    const float m = Clamp01(moisture);
    const float t = Clamp01(temperature);
    const float lat = Clamp01(absLatitude);

    if (lat >= polarIceLatitude || t <= iceTemperatureThreshold)
        return PlanetBiome::IceCap;
    if (e < seaLevel)
        return PlanetBiome::Ocean;
    if (e < seaLevel + 0.04f)
        return PlanetBiome::Coast;
    if (e > 0.79f)
        return PlanetBiome::Alpine;
    if (t < 0.28f)
        return PlanetBiome::Tundra;
    if (t < 0.44f)
        return PlanetBiome::Taiga;
    if (m < 0.30f)
        return PlanetBiome::Desert;
    if (m > 0.62f && t > 0.55f)
        return PlanetBiome::Rainforest;
    return PlanetBiome::Temperate;
}

PlanetSample SamplePlanetDirection(const Mathematics::Vector3& direction,
                                   const PlanetParams& inputParams,
                                   float seaLevelOverride)
{
    PlanetParams params = inputParams;
    params.Sanitize();

    const Mathematics::Vector3 unit = direction.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const float seaLevel = seaLevelOverride >= 0.0f
        ? std::clamp(SanitizeFloat(seaLevelOverride, params.SeaLevel), 0.05f, 0.95f)
        : params.SeaLevel;

    // 3D Cartesian noise guarantees zero polar pinch and zero ±pi longitude seam.
    const Mathematics::Vector3 freqPos = unit * params.NoiseFrequency;
    const float continent = SampleFbm3D(freqPos + Mathematics::Vector3(11.3f, -4.7f, 6.1f),
                                        params.Seed,
                                        params.Octaves);
    const float detail = SampleFbm3D(freqPos * 2.1f + Mathematics::Vector3(-5.2f, 9.4f, -3.8f),
                                     params.Seed + 401u,
                                     std::max(2, params.Octaves - 2));
    const float elevation = Clamp01(continent * 0.78f + detail * 0.22f);

    const float moisture = Clamp01(SampleFbm3D(freqPos * 1.4f + Mathematics::Vector3(3.1f, 7.2f, -8.5f),
                                               params.Seed + 1237u,
                                               std::max(2, params.Octaves - 1)));

    const float absLat = Clamp01(std::abs(unit.y));
    const float tempNoise = SampleFbm3D(freqPos * 1.2f + Mathematics::Vector3(-2.4f, 1.9f, 4.7f),
                                        params.Seed + 2617u,
                                        3);
    const float lapse = std::max(0.0f, elevation - seaLevel) * 0.55f;
    const float temperature = Clamp01((1.0f - std::pow(absLat, 1.45f)) * 0.92f +
                                      (tempNoise - 0.5f) * 0.16f - lapse);

    const PlanetBiome biome = ClassifyPlanetBiome(elevation,
                                                  moisture,
                                                  temperature,
                                                  absLat,
                                                  seaLevel,
                                                  params.PolarIceLatitude,
                                                  params.IceTemperatureThreshold);
    PlanetSample sample;
    sample.Elevation = elevation;
    sample.Moisture = moisture;
    sample.Temperature = temperature;
    sample.Biome = biome;
    sample.IsOcean = (biome == PlanetBiome::Ocean);
    sample.IsPolarCap = (biome == PlanetBiome::IceCap);
    return sample;
}

float MeasurePlanetSeamMaxDelta(const PlanetParams& inputParams, std::uint32_t latitudeSteps)
{
    PlanetParams params = inputParams;
    params.Sanitize();

    const std::uint32_t steps = std::max(4u, latitudeSteps);
    float maxDelta = 0.0f;

    for (std::uint32_t i = 0; i <= steps; ++i)
    {
        const float lat = Lerp(-kPi * 0.48f, kPi * 0.48f,
                               static_cast<float>(i) / static_cast<float>(steps));
        const float cosLat = std::cos(lat);
        const float sinLat = std::sin(lat);

        const Mathematics::Vector3 dirNegPi(cosLat * std::cos(-kPi), sinLat, cosLat * std::sin(-kPi));
        const Mathematics::Vector3 dirPosPi(cosLat * std::cos(kPi), sinLat, cosLat * std::sin(kPi));

        const PlanetSample a = SamplePlanetDirection(dirNegPi, params);
        const PlanetSample b = SamplePlanetDirection(dirPosPi, params);
        maxDelta = std::max(maxDelta, std::abs(a.Elevation - b.Elevation));
        maxDelta = std::max(maxDelta, std::abs(a.Moisture - b.Moisture));
        maxDelta = std::max(maxDelta, std::abs(a.Temperature - b.Temperature));
    }

    // Verify polar convergence across azimuths.
    const PlanetSample northA = SamplePlanetDirection(Mathematics::Vector3(0.0f, 1.0f, 0.0f), params);
    const PlanetSample northB = SamplePlanetDirection(
        Mathematics::Vector3(std::cos(kTwoPi * 0.37f) * 1e-6f, 1.0f, std::sin(kTwoPi * 0.37f) * 1e-6f), params);
    maxDelta = std::max(maxDelta, std::abs(northA.Elevation - northB.Elevation));

    const PlanetSample southA = SamplePlanetDirection(Mathematics::Vector3(0.0f, -1.0f, 0.0f), params);
    const PlanetSample southB = SamplePlanetDirection(
        Mathematics::Vector3(std::cos(kTwoPi * 0.71f) * 1e-6f, -1.0f, std::sin(kTwoPi * 0.71f) * 1e-6f), params);
    maxDelta = std::max(maxDelta, std::abs(southA.Elevation - southB.Elevation));

    return maxDelta;
}

ProceduralPlanetData GenerateProceduralPlanet(const PlanetParams& inputParams)
{
    PlanetParams params = inputParams;
    params.Sanitize();

    ProceduralPlanetData planet;
    BuildIcosphere(params.Subdivisions, planet.Directions, planet.Triangles);
    const std::size_t count = planet.Directions.size();
    planet.Radii.resize(count, 1.0f);
    planet.Elevation.resize(count, 0.0f);
    planet.Moisture.resize(count, 0.0f);
    planet.Temperature.resize(count, 0.0f);
    planet.Biomes.resize(count, PlanetBiome::Ocean);

    // First pass: gather elevation values so we can optionally solve sea level for exact ocean fraction.
    for (std::size_t i = 0; i < count; ++i)
    {
        const PlanetSample s = SamplePlanetDirection(planet.Directions[i], params, params.SeaLevel);
        planet.Elevation[i] = s.Elevation;
    }

    float resolvedSeaLevel = params.SeaLevel;
    if (params.SolveSeaLevelForOceanFraction && !planet.Elevation.empty())
    {
        std::vector<float> sorted = planet.Elevation;
        std::sort(sorted.begin(), sorted.end());
        const auto targetIdx = static_cast<std::size_t>(std::clamp(
            params.TargetOceanFraction * static_cast<float>(sorted.size() - 1u),
            0.0f,
            static_cast<float>(sorted.size() - 1u)));
        resolvedSeaLevel = std::clamp(sorted[targetIdx], 0.05f, 0.95f);
    }
    planet.ResolvedSeaLevel = resolvedSeaLevel;

    std::uint32_t oceanCount = 0u;
    std::uint32_t iceCapCount = 0u;
    for (std::size_t i = 0; i < count; ++i)
    {
        const PlanetSample s = SamplePlanetDirection(planet.Directions[i], params, resolvedSeaLevel);
        planet.Elevation[i] = s.Elevation;
        planet.Moisture[i] = s.Moisture;
        planet.Temperature[i] = s.Temperature;
        planet.Biomes[i] = s.Biome;
        const float heightOffset = std::max(0.0f, s.Elevation - resolvedSeaLevel) * 0.16f;
        planet.Radii[i] = 1.0f + heightOffset;
        if (s.Elevation < resolvedSeaLevel)
            ++oceanCount;
        if (s.IsPolarCap)
            ++iceCapCount;
    }

    planet.OceanFraction = count > 0u ? static_cast<float>(oceanCount) / static_cast<float>(count) : 0.0f;
    planet.IceCapFraction = count > 0u ? static_cast<float>(iceCapCount) / static_cast<float>(count) : 0.0f;
    planet.MaxSeamDelta = MeasurePlanetSeamMaxDelta(params, 16u);
    return planet;
}

// ============================================================================
// 3. Map Border Rendering (Jump Flood Algorithm border SDF)
// ============================================================================

void BorderSdfParams::Sanitize()
{
    OutlineWidth = std::clamp(SanitizeFloat(OutlineWidth, 1.5f), 0.1f, 16.0f);
    FeatherWidth = std::clamp(SanitizeFloat(FeatherWidth, 0.75f), 0.0f, 8.0f);
    MaxDistance = std::clamp(SanitizeFloat(MaxDistance, 24.0f), 1.0f, 512.0f);
}

bool BorderSdfField::IsValid() const
{
    const std::size_t expected = static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height);
    return Width > 0u && Height > 0u &&
           IsBorderSeed.size() == expected &&
           NearestSeed.size() == expected &&
           UnsignedDistance.size() == expected &&
           SignedDistance.size() == expected;
}

float BorderSdfField::SampleSignedDistance(float x, float y) const
{
    if (!IsValid())
        return 0.0f;
    const float cx = std::clamp(SanitizeFloat(x, 0.0f), 0.0f, static_cast<float>(Width - 1u));
    const float cy = std::clamp(SanitizeFloat(y, 0.0f), 0.0f, static_cast<float>(Height - 1u));
    const auto x0 = static_cast<std::uint32_t>(std::floor(cx));
    const auto y0 = static_cast<std::uint32_t>(std::floor(cy));
    const std::uint32_t x1 = std::min(x0 + 1u, Width - 1u);
    const std::uint32_t y1 = std::min(y0 + 1u, Height - 1u);
    const float fx = cx - static_cast<float>(x0);
    const float fy = cy - static_cast<float>(y0);

    const float d00 = SignedDistance[CellIndex(x0, y0)];
    const float d10 = SignedDistance[CellIndex(x1, y0)];
    const float d01 = SignedDistance[CellIndex(x0, y1)];
    const float d11 = SignedDistance[CellIndex(x1, y1)];
    return Lerp(Lerp(d00, d10, fx), Lerp(d01, d11, fx), fy);
}

float ComputeBorderOutlineAlpha(float distanceToBorder, float outlineWidth, float featherWidth)
{
    const float dist = std::max(0.0f, SanitizeFloat(distanceToBorder, 0.0f));
    const float width = std::max(0.0f, SanitizeFloat(outlineWidth, 1.5f));
    const float feather = std::max(0.0f, SanitizeFloat(featherWidth, 0.75f));
    if (feather <= 1e-5f)
        return dist <= width ? 1.0f : 0.0f;
    return 1.0f - SmoothStep01((dist - width) / feather);
}

float BorderSdfField::EvaluateOutlineAlpha(std::uint32_t x,
                                           std::uint32_t y,
                                           float outlineWidth,
                                           float featherWidth) const
{
    if (!IsValid() || x >= Width || y >= Height)
        return 0.0f;
    return ComputeBorderOutlineAlpha(UnsignedDistance[CellIndex(x, y)], outlineWidth, featherWidth);
}

BorderSdfField ComputeBorderSdfJumpFlood(const std::uint32_t* territoryIds,
                                         std::uint32_t width,
                                         std::uint32_t height,
                                         const BorderSdfParams& inputParams)
{
    BorderSdfParams params = inputParams;
    params.Sanitize();

    BorderSdfField field;
    if (!territoryIds || width == 0u || height == 0u)
        return field;

    field.Width = width;
    field.Height = height;
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    field.IsBorderSeed.resize(count, 0u);
    field.NearestSeed.resize(count);
    field.UnsignedDistance.resize(count, params.MaxDistance);
    field.SignedDistance.resize(count, params.MaxDistance);

    // Seed texels adjacent to territory ID boundaries.
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            if (IsBorderSeedCell(territoryIds, width, height, x, y, params.EightConnectedBoundary))
            {
                const std::uint32_t idx = field.CellIndex(x, y);
                field.IsBorderSeed[idx] = 1u;
                field.NearestSeed[idx] = {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
                ++field.SeedCount;
            }
        }
    }

    if (field.SeedCount == 0u)
    {
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(count); ++i)
        {
            const bool unclaimed = params.TreatZeroAsUnclaimed && territoryIds[i] == 0u;
            field.UnsignedDistance[i] = params.MaxDistance;
            field.SignedDistance[i] = unclaimed ? -params.MaxDistance : params.MaxDistance;
        }
        return field;
    }

    // Build step schedule: maxPow2/2 ... 2, 1 (plus optional extra step=1 JFA+1 refinement pass).
    const std::uint32_t maxDim = std::max(width, height);
    const std::uint32_t initialStep = std::max(1u, HighestPowerOfTwoAtLeast(maxDim) >> 1u);
    std::vector<std::int32_t> steps;
    for (std::uint32_t step = initialStep; step >= 1u; step >>= 1u)
        steps.push_back(static_cast<std::int32_t>(step));
    if (params.IncludeRefinementPass)
        steps.push_back(1);

    std::vector<BorderSeedCoord> ping = field.NearestSeed;
    std::vector<BorderSeedCoord> pong(count);

    for (std::int32_t step : steps)
    {
        ++field.FloodPasses;
        for (std::uint32_t y = 0; y < height; ++y)
        {
            const auto iy = static_cast<std::int32_t>(y);
            for (std::uint32_t x = 0; x < width; ++x)
            {
                const auto ix = static_cast<std::int32_t>(x);
                const std::uint32_t idx = field.CellIndex(x, y);
                BorderSeedCoord best = ping[idx];
                float bestDistSq = best.IsValid()
                    ? SeedDistanceSquared(ix, iy, best)
                    : std::numeric_limits<float>::max();

                for (std::int32_t dy = -1; dy <= 1; ++dy)
                {
                    const std::int32_t ny = iy + dy * step;
                    if (ny < 0 || ny >= static_cast<std::int32_t>(height))
                        continue;
                    for (std::int32_t dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0)
                            continue;
                        const std::int32_t nx = ix + dx * step;
                        if (nx < 0 || nx >= static_cast<std::int32_t>(width))
                            continue;
                        const BorderSeedCoord candidate =
                            ping[static_cast<std::uint32_t>(ny) * width + static_cast<std::uint32_t>(nx)];
                        if (!candidate.IsValid())
                            continue;
                        const float distSq = SeedDistanceSquared(ix, iy, candidate);
                        if (distSq < bestDistSq)
                        {
                            bestDistSq = distSq;
                            best = candidate;
                        }
                    }
                }
                pong[idx] = best;
            }
        }
        ping.swap(pong);
    }

    field.NearestSeed = std::move(ping);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint32_t idx = field.CellIndex(x, y);
            const BorderSeedCoord seed = field.NearestSeed[idx];
            const float dist = seed.IsValid()
                ? std::min(params.MaxDistance, std::sqrt(SeedDistanceSquared(static_cast<std::int32_t>(x),
                                                                             static_cast<std::int32_t>(y),
                                                                             seed)))
                : params.MaxDistance;
            const bool unclaimed = params.TreatZeroAsUnclaimed && territoryIds[idx] == 0u;
            field.UnsignedDistance[idx] = dist;
            field.SignedDistance[idx] = unclaimed ? -dist : dist;
        }
    }

    return field;
}

BorderSdfField ComputeBorderSdfBruteForce(const std::uint32_t* territoryIds,
                                          std::uint32_t width,
                                          std::uint32_t height,
                                          const BorderSdfParams& inputParams)
{
    BorderSdfParams params = inputParams;
    params.Sanitize();

    BorderSdfField field;
    if (!territoryIds || width == 0u || height == 0u)
        return field;

    field.Width = width;
    field.Height = height;
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    field.IsBorderSeed.resize(count, 0u);
    field.NearestSeed.resize(count);
    field.UnsignedDistance.resize(count, params.MaxDistance);
    field.SignedDistance.resize(count, params.MaxDistance);

    std::vector<BorderSeedCoord> seeds;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            if (IsBorderSeedCell(territoryIds, width, height, x, y, params.EightConnectedBoundary))
            {
                const std::uint32_t idx = field.CellIndex(x, y);
                field.IsBorderSeed[idx] = 1u;
                seeds.push_back({static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)});
            }
        }
    }
    field.SeedCount = static_cast<std::uint32_t>(seeds.size());

    if (seeds.empty())
    {
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(count); ++i)
        {
            const bool unclaimed = params.TreatZeroAsUnclaimed && territoryIds[i] == 0u;
            field.UnsignedDistance[i] = params.MaxDistance;
            field.SignedDistance[i] = unclaimed ? -params.MaxDistance : params.MaxDistance;
        }
        return field;
    }

    for (std::uint32_t y = 0; y < height; ++y)
    {
        const auto iy = static_cast<std::int32_t>(y);
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const auto ix = static_cast<std::int32_t>(x);
            float bestDistSq = std::numeric_limits<float>::max();
            BorderSeedCoord bestSeed;
            for (const BorderSeedCoord& seed : seeds)
            {
                const float distSq = SeedDistanceSquared(ix, iy, seed);
                if (distSq < bestDistSq)
                {
                    bestDistSq = distSq;
                    bestSeed = seed;
                }
            }
            const std::uint32_t idx = field.CellIndex(x, y);
            const float dist = std::min(params.MaxDistance, std::sqrt(bestDistSq));
            const bool unclaimed = params.TreatZeroAsUnclaimed && territoryIds[idx] == 0u;
            field.NearestSeed[idx] = bestSeed;
            field.UnsignedDistance[idx] = dist;
            field.SignedDistance[idx] = unclaimed ? -dist : dist;
        }
    }

    return field;
}

// ============================================================================
// 4. Map Label Placement (pole of inaccessibility, curved baseline, non-overlap)
// ============================================================================

void LabelPlacementParams::Sanitize()
{
    MinBorderMargin = std::clamp(SanitizeFloat(MinBorderMargin, 1.25f), 0.0f, 16.0f);
    BaseFontScale = std::clamp(SanitizeFloat(BaseFontScale, 1.0f), 0.25f, 4.0f);
    MinFontScale = std::clamp(SanitizeFloat(MinFontScale, 0.45f), 0.15f, 1.0f);
    MaxCurvature = std::clamp(SanitizeFloat(MaxCurvature, 0.22f), 0.0f, 0.45f);
    LabelAspectRatio = std::clamp(SanitizeFloat(LabelAspectRatio, 3.2f), 1.0f, 8.0f);
    CollisionPadding = std::clamp(SanitizeFloat(CollisionPadding, 0.75f), 0.0f, 8.0f);
}

Mathematics::Vector2 EvaluateLabelBaseline(const MapLabelPlacement& placement, float t)
{
    const float u = Clamp01(t);
    const float inv = 1.0f - u;
    return placement.BaselineP0 * (inv * inv) +
           placement.BaselineP1 * (2.0f * inv * u) +
           placement.BaselineP2 * (u * u);
}

std::vector<Mathematics::Vector2> SampleLabelBaseline(const MapLabelPlacement& placement,
                                                      std::uint32_t sampleCount)
{
    const std::uint32_t count = std::max(2u, sampleCount);
    std::vector<Mathematics::Vector2> points;
    points.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1u);
        points.push_back(EvaluateLabelBaseline(placement, t));
    }
    return points;
}

MapLabelLayoutResult ComputeMapLabelPlacements(const std::uint32_t* territoryIds,
                                               std::uint32_t width,
                                               std::uint32_t height,
                                               const BorderSdfField& sdf,
                                               const LabelPlacementParams& inputParams)
{
    LabelPlacementParams params = inputParams;
    params.Sanitize();

    MapLabelLayoutResult result;
    if (!territoryIds || width == 0u || height == 0u || !sdf.IsValid() ||
        sdf.Width != width || sdf.Height != height)
    {
        return result;
    }

    struct TerritoryAccum
    {
        std::uint32_t Id = 0u;
        std::vector<std::uint32_t> Cells;
        double SumX = 0.0;
        double SumY = 0.0;
        float BestPoleRadius = -1.0f;
        std::uint32_t BestPoleCell = 0u;
    };

    std::unordered_map<std::uint32_t, std::size_t> idToIndex;
    std::vector<TerritoryAccum> territories;

    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint32_t idx = y * width + x;
            const std::uint32_t id = territoryIds[idx];
            if (id == 0u)
                continue;

            auto it = idToIndex.find(id);
            std::size_t tIdx = 0u;
            if (it == idToIndex.end())
            {
                tIdx = territories.size();
                idToIndex.emplace(id, tIdx);
                TerritoryAccum accum;
                accum.Id = id;
                territories.push_back(std::move(accum));
            }
            else
            {
                tIdx = it->second;
            }

            TerritoryAccum& t = territories[tIdx];
            t.Cells.push_back(idx);
            t.SumX += static_cast<double>(x);
            t.SumY += static_cast<double>(y);

            const float dist = sdf.UnsignedDistance[idx];
            if (dist > t.BestPoleRadius)
            {
                t.BestPoleRadius = dist;
                t.BestPoleCell = idx;
            }
        }
    }

    // Refine pole-of-inaccessibility tie-break toward the territory centroid.
    for (TerritoryAccum& t : territories)
    {
        const float cx = static_cast<float>(t.SumX / static_cast<double>(t.Cells.size()));
        const float cy = static_cast<float>(t.SumY / static_cast<double>(t.Cells.size()));
        float bestCentroidDistSq = std::numeric_limits<float>::max();
        for (std::uint32_t idx : t.Cells)
        {
            const float dist = sdf.UnsignedDistance[idx];
            if (std::abs(dist - t.BestPoleRadius) <= 1e-4f)
            {
                const auto x = static_cast<float>(idx % width);
                const auto y = static_cast<float>(idx / width);
                const float dx = x - cx;
                const float dy = y - cy;
                const float dSq = dx * dx + dy * dy;
                if (dSq < bestCentroidDistSq)
                {
                    bestCentroidDistSq = dSq;
                    t.BestPoleCell = idx;
                }
            }
        }
    }

    // Place larger / thicker territories first for strong hierarchy and overlap avoidance.
    std::sort(territories.begin(), territories.end(),
              [](const TerritoryAccum& a, const TerritoryAccum& b) {
                  if (std::abs(a.BestPoleRadius - b.BestPoleRadius) > 1e-3f)
                      return a.BestPoleRadius > b.BestPoleRadius;
                  if (a.Cells.size() != b.Cells.size())
                      return a.Cells.size() > b.Cells.size();
                  return a.Id < b.Id;
              });

    result.Placements.reserve(territories.size());

    for (const TerritoryAccum& t : territories)
    {
        if (t.Cells.empty())
            continue;

        const float poleX = static_cast<float>(t.BestPoleCell % width);
        const float poleY = static_cast<float>(t.BestPoleCell / width);
        const Mathematics::Vector2 pole(poleX, poleY);

        // Compute distance-weighted PCA orientation of the territory interior.
        double wSum = 0.0;
        double cxx = 0.0;
        double cyy = 0.0;
        double cxy = 0.0;
        for (std::uint32_t idx : t.Cells)
        {
            const float x = static_cast<float>(idx % width) - poleX;
            const float y = static_cast<float>(idx / width) - poleY;
            const double w = 1.0 + static_cast<double>(sdf.UnsignedDistance[idx]);
            wSum += w;
            cxx += w * static_cast<double>(x * x);
            cyy += w * static_cast<double>(y * y);
            cxy += w * static_cast<double>(x * y);
        }
        float pcaAngle = 0.0f;
        if (wSum > 0.0)
            pcaAngle = 0.5f * static_cast<float>(std::atan2(2.0 * cxy, cxx - cyy));
        while (pcaAngle < 0.0f)
            pcaAngle += kPi;
        while (pcaAngle >= kPi)
            pcaAngle -= kPi;
        // Prefer readable horizontal orientation when nearly isotropic.
        if (std::abs(cxx - cyy) < 1e-3 && std::abs(cxy) < 1e-3)
            pcaAngle = 0.0f;

        std::vector<float> candidateAngles;
        candidateAngles.reserve(13u);
        candidateAngles.push_back(pcaAngle);
        for (int i = 0; i < 12; ++i)
            candidateAngles.push_back((static_cast<float>(i) / 12.0f) * kPi);

        const float requiredClearance = std::min(params.MinBorderMargin, std::max(0.0f, t.BestPoleRadius * 0.4f));
        const float maxRayLen = static_cast<float>(std::max(width, height));

        float bestScore = -1.0f;
        float bestAngle = pcaAngle;
        float bestHalfSpan = 0.5f;
        Mathematics::Vector2 bestCenter = pole;

        for (float angle : candidateAngles)
        {
            // Keep baseline readable left-to-right (angle in [-pi/2, pi/2]).
            float readableAngle = angle;
            if (readableAngle > kPi * 0.5f)
                readableAngle -= kPi;
            if (readableAngle < -kPi * 0.5f)
                readableAngle += kPi;

            const Mathematics::Vector2 dir(std::cos(readableAngle), std::sin(readableAngle));
            auto traceRay = [&](float sign, float& outClearanceSum, std::uint32_t& outSteps) -> float {
                float dist = 0.0f;
                outClearanceSum = 0.0f;
                outSteps = 0u;
                for (float step = 0.5f; step <= maxRayLen; step += 0.5f)
                {
                    const Mathematics::Vector2 p = pole + dir * (sign * step);
                    const float clearance = SampleClearanceAt(territoryIds, sdf, width, height, t.Id, p);
                    if (clearance < requiredClearance)
                        break;
                    dist = step;
                    outClearanceSum += clearance;
                    ++outSteps;
                }
                return dist;
            };

            float posSum = 0.0f;
            float negSum = 0.0f;
            std::uint32_t posSteps = 0u;
            std::uint32_t negSteps = 0u;
            const float posLen = traceRay(1.0f, posSum, posSteps);
            const float negLen = traceRay(-1.0f, negSum, negSteps);
            const float totalLen = posLen + negLen;
            const float avgClearance = (posSteps + negSteps) > 0u
                ? (posSum + negSum) / static_cast<float>(posSteps + negSteps)
                : t.BestPoleRadius;
            // Mild preference for horizontal readability.
            const float horizontalBonus = 0.88f + 0.12f * std::abs(dir.x);
            const float score = (totalLen + 0.5f) * (0.35f + 0.65f * avgClearance) * horizontalBonus;
            if (score > bestScore)
            {
                bestScore = score;
                bestAngle = readableAngle;
                bestHalfSpan = std::max(0.25f, totalLen * 0.36f);
                const float midOffset = (posLen - negLen) * 0.25f;
                const Mathematics::Vector2 shifted = pole + dir * midOffset;
                bestCenter = IsPointInsideTerritory(territoryIds, width, height, t.Id, shifted) ? shifted : pole;
            }
        }

        MapLabelPlacement placement;
        placement.TerritoryId = t.Id;
        placement.Center = bestCenter;
        placement.AngleRadians = bestAngle;
        placement.PoleRadius = std::max(0.0f, t.BestPoleRadius);

        const float desiredHeight = std::max(0.8f, std::min(3.0f, placement.PoleRadius * 0.85f) * params.BaseFontScale);
        const float desiredHalfWidth = desiredHeight * params.LabelAspectRatio * 0.5f;
        const float fitRatio = desiredHalfWidth > 1e-4f ? std::min(1.0f, bestHalfSpan / desiredHalfWidth) : 1.0f;
        placement.FontScaleFit = std::clamp(fitRatio, params.MinFontScale, 1.0f);
        placement.EstimatedHeight = desiredHeight * placement.FontScaleFit;
        const float activeHalfLength = std::min(bestHalfSpan, desiredHalfWidth * placement.FontScaleFit);

        UpdateBaselineGeometry(placement, activeHalfLength, 0.0f);

        bool allInside = false;
        float bestClearance = EvaluateBaselineClearance(territoryIds, sdf, width, height, placement, allInside);
        float chosenCurvature = 0.0f;

        if (!allInside)
        {
            // Pull back toward the pole until the baseline lies completely inside the territory.
            placement.Center = pole;
            float shrunkHalf = activeHalfLength;
            for (int iter = 0; iter < 8; ++iter)
            {
                shrunkHalf *= 0.72f;
                UpdateBaselineGeometry(placement, shrunkHalf, 0.0f);
                bestClearance = EvaluateBaselineClearance(territoryIds, sdf, width, height, placement, allInside);
                if (allInside)
                    break;
            }
            if (!allInside)
            {
                UpdateBaselineGeometry(placement, 0.0f, 0.0f);
                bestClearance = EvaluateBaselineClearance(territoryIds, sdf, width, height, placement, allInside);
            }
            placement.FontScaleFit = std::clamp(
                desiredHalfWidth > 1e-4f ? (shrunkHalf / desiredHalfWidth) : params.MinFontScale,
                params.MinFontScale, 1.0f);
        }

        // Fit gentle curved spline baseline if it stays strictly inside and preserves clearance.
        if (params.AllowCurvedBaselines && allInside && activeHalfLength >= 1.5f && params.MaxCurvature > 0.0f)
        {
            const std::array<float, 4> curveCandidates = {
                params.MaxCurvature * 0.5f,
                -params.MaxCurvature * 0.5f,
                params.MaxCurvature,
                -params.MaxCurvature
            };
            const float curHalf = placement.EstimatedWidth * 0.5f;
            for (float k : curveCandidates)
            {
                MapLabelPlacement trial = placement;
                UpdateBaselineGeometry(trial, curHalf, k);
                bool trialInside = false;
                const float trialClearance =
                    EvaluateBaselineClearance(territoryIds, sdf, width, height, trial, trialInside);
                if (trialInside && trialClearance > bestClearance + 0.08f)
                {
                    bestClearance = trialClearance;
                    chosenCurvature = k;
                }
            }
            UpdateBaselineGeometry(placement, curHalf, chosenCurvature);
        }

        placement.MinBorderClearance = allInside ? std::max(0.0f, bestClearance) : 0.0f;
        placement.Valid = allInside;

        // Overlap resolution against already-placed labels.
        if (params.AvoidOverlaps && placement.Valid)
        {
            auto hasOverlap = [&](const MapLabelPlacement& candidate) -> bool {
                for (const MapLabelPlacement& other : result.Placements)
                {
                    if (other.Valid && LabelsOverlap(candidate, other, params.CollisionPadding))
                        return true;
                }
                return false;
            };

            if (hasOverlap(placement))
            {
                bool resolved = false;
                const float origHalf = placement.EstimatedWidth * 0.5f;
                const float origHeight = placement.EstimatedHeight;
                const float origScale = placement.FontScaleFit;
                const Mathematics::Vector2 origCenter = placement.Center;
                const Mathematics::Vector2 perp(-std::sin(placement.AngleRadians),
                                                std::cos(placement.AngleRadians));

                // Try perpendicular nudges inside the territory first.
                const std::array<float, 4> shiftFactors = {1.0f, -1.0f, 1.8f, -1.8f};
                for (float factor : shiftFactors)
                {
                    MapLabelPlacement trial = placement;
                    trial.Center = origCenter + perp * (factor * std::max(0.8f, origHeight * 0.75f));
                    UpdateBaselineGeometry(trial, origHalf, chosenCurvature);
                    bool trialInside = false;
                    const float trialClearance =
                        EvaluateBaselineClearance(territoryIds, sdf, width, height, trial, trialInside);
                    if (trialInside && !hasOverlap(trial))
                    {
                        trial.MinBorderClearance = std::max(0.0f, trialClearance);
                        placement = trial;
                        resolved = true;
                        break;
                    }
                }

                // Next try shrinking font scale down to MinFontScale.
                if (!resolved)
                {
                    for (float scaleMult : {0.82f, 0.65f, 0.50f})
                    {
                        const float nextScale = std::max(params.MinFontScale, origScale * scaleMult);
                        MapLabelPlacement trial = placement;
                        trial.Center = origCenter;
                        trial.FontScaleFit = nextScale;
                        trial.EstimatedHeight = origHeight * (nextScale / std::max(origScale, 1e-4f));
                        UpdateBaselineGeometry(trial, origHalf * (nextScale / std::max(origScale, 1e-4f)),
                                               chosenCurvature);
                        bool trialInside = false;
                        const float trialClearance =
                            EvaluateBaselineClearance(territoryIds, sdf, width, height, trial, trialInside);
                        if (trialInside && !hasOverlap(trial))
                        {
                            trial.MinBorderClearance = std::max(0.0f, trialClearance);
                            placement = trial;
                            resolved = true;
                            break;
                        }
                    }
                }

                if (resolved)
                    ++result.OverlapsResolved;
            }
        }

        result.Placements.push_back(placement);
    }

    // Final pairwise overlap and separation diagnostics.
    float minCenterSep = std::numeric_limits<float>::max();
    std::size_t validPairs = 0u;
    for (std::size_t i = 0; i < result.Placements.size(); ++i)
    {
        if (!result.Placements[i].Valid)
            continue;
        ++result.ValidCount;
        for (std::size_t j = i + 1u; j < result.Placements.size(); ++j)
        {
            if (!result.Placements[j].Valid)
                continue;
            const Mathematics::Vector2 diff = result.Placements[i].Center - result.Placements[j].Center;
            minCenterSep = std::min(minCenterSep, diff.Length());
            ++validPairs;
            if (LabelsOverlap(result.Placements[i], result.Placements[j], params.CollisionPadding))
            {
                result.Placements[i].OverlapsOther = true;
                result.Placements[j].OverlapsOther = true;
            }
        }
    }
    for (const MapLabelPlacement& p : result.Placements)
    {
        if (p.Valid && p.OverlapsOther)
            ++result.OverlapCount;
    }
    result.MinCenterSeparation = validPairs > 0u ? minCenterSep : 0.0f;

    return result;
}

// ============================================================================
// Unified Settings & Preview Metrics
// ============================================================================

void ProcgenWorldsSettings::Sanitize()
{
    WorldMap.Sanitize();
    Planet.Sanitize();
    BorderSdf.Sanitize();
    Labels.Sanitize();
}

ProcgenSummaryMetrics EvaluatePreviewMetrics(const ProcgenWorldsSettings& inputSettings)
{
    ProcgenWorldsSettings settings = inputSettings;
    settings.Sanitize();

    ProcgenSummaryMetrics metrics;

    const WorldMapData world = GenerateWorldMap(settings.WorldMap);
    metrics.WorldOceanFraction = world.GetOceanFraction();
    metrics.WorldBiomeCount = world.CountDistinctBiomes();
    metrics.WorldRegionCount = static_cast<std::uint32_t>(world.Regions.size());
    metrics.WorldRiverCount = static_cast<std::uint32_t>(world.Rivers.size());

    const ProceduralPlanetData planet = GenerateProceduralPlanet(settings.Planet);
    metrics.PlanetVertexCount = static_cast<std::uint32_t>(planet.Directions.size());
    metrics.PlanetTriangleCount = static_cast<std::uint32_t>(planet.Triangles.size());
    metrics.PlanetOceanFraction = planet.OceanFraction;
    metrics.PlanetIceCapFraction = planet.IceCapFraction;
    metrics.PlanetSeamDelta = planet.MaxSeamDelta;

    const BorderSdfField jfaSdf = ComputeBorderSdfJumpFlood(
        world.LandRegionIds.data(), world.Width, world.Height, settings.BorderSdf);
    const BorderSdfField refSdf = ComputeBorderSdfBruteForce(
        world.LandRegionIds.data(), world.Width, world.Height, settings.BorderSdf);
    metrics.BorderSeedCount = jfaSdf.SeedCount;
    metrics.BorderFloodPasses = jfaSdf.FloodPasses;

    float maxErr = 0.0f;
    for (std::size_t i = 0; i < jfaSdf.UnsignedDistance.size() && i < refSdf.UnsignedDistance.size(); ++i)
        maxErr = std::max(maxErr, std::abs(jfaSdf.UnsignedDistance[i] - refSdf.UnsignedDistance[i]));
    metrics.BorderMaxErrorVsBruteForce = maxErr;

    const MapLabelLayoutResult labels = ComputeMapLabelPlacements(
        world.LandRegionIds.data(), world.Width, world.Height, jfaSdf, settings.Labels);
    metrics.LabelValidCount = labels.ValidCount;
    metrics.LabelOverlapCount = labels.OverlapCount;
    if (labels.ValidCount > 0u)
    {
        float scaleSum = 0.0f;
        for (const MapLabelPlacement& p : labels.Placements)
        {
            if (p.Valid)
                scaleSum += p.FontScaleFit;
        }
        metrics.LabelAverageFontScale = scaleSum / static_cast<float>(labels.ValidCount);
    }

    return metrics;
}

} // namespace GameEngine::ProcgenWorlds
