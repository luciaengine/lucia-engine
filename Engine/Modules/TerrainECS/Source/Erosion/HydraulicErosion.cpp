// SPDX-License-Identifier: MIT

#include "TerrainECS/Erosion/HydraulicErosion.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::TerrainECS::Erosion
{
namespace
{

constexpr float64 kPi = 3.14159265358979323846;
constexpr float64 kTwoPi = 6.28318530717958647692;
constexpr float64 kSqrt2 = 1.41421356237309504880;
constexpr float64 kBoundaryEpsilon = 1e-6;
constexpr float64 kMinDirectionLength = 1e-12;
constexpr float64 kMinWater = 1e-4;
constexpr float64 kMinWeightSum = 1e-12;

struct BrushOffset
{
    int32 OffsetX = 0;
    int32 OffsetZ = 0;
    float64 Weight = 0.0;
};

struct NeighborOffset
{
    int32 OffsetX = 0;
    int32 OffsetZ = 0;
    float64 DistanceScale = 1.0;
};

constexpr std::array<NeighborOffset, 8> kNeighbors = {{
    { -1,  0, 1.0 },
    {  1,  0, 1.0 },
    {  0, -1, 1.0 },
    {  0,  1, 1.0 },
    { -1, -1, kSqrt2 },
    {  1, -1, kSqrt2 },
    { -1,  1, kSqrt2 },
    {  1,  1, kSqrt2 },
}};

// Deterministic cross-platform PRNG (SplitMix64) so identical seeds produce
// bit-identical heightfields regardless of standard library distribution quirks.
class DeterministicRandom
{
public:
    explicit DeterministicRandom(uint64 seed) : m_State(seed) {}

    uint64 NextUInt64()
    {
        m_State += 0x9E3779B97F4A7C15ULL;
        uint64 z = m_State;
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    }

    // Returns a double uniformly distributed in [0, 1).
    float64 NextUnitFloat()
    {
        return static_cast<float64>(NextUInt64() >> 11u) * (1.0 / 9007199254740992.0);
    }

    float64 NextRange(float64 minValue, float64 maxValue)
    {
        return minValue + (maxValue - minValue) * NextUnitFloat();
    }

private:
    uint64 m_State = 0;
};

struct HeightAndGradient
{
    float64 Height = 0.0;
    float64 GradX = 0.0;
    float64 GradZ = 0.0;
};

size_t CellIndex(uint32 width, uint32 x, uint32 z)
{
    return static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x);
}

float64 SumBuffer(const Vector<float64>& heights)
{
    float64 sum = 0.0;
    for (float64 h : heights)
        sum += h;
    return sum;
}

float32 ComputeMaxSlopeFromDouble(const Vector<float64>& heights,
                                  uint32 width,
                                  uint32 height,
                                  float64 cellSpacing,
                                  bool useDiagonalNeighbors)
{
    const uint32 neighborCount = useDiagonalNeighbors ? 8u : 4u;
    float64 maxSlope = 0.0;

    for (uint32 z = 0; z < height; ++z)
    {
        for (uint32 x = 0; x < width; ++x)
        {
            const float64 h = heights[CellIndex(width, x, z)];
            for (uint32 n = 0; n < neighborCount; ++n)
            {
                const int64 nx = static_cast<int64>(x) + static_cast<int64>(kNeighbors[n].OffsetX);
                const int64 nz = static_cast<int64>(z) + static_cast<int64>(kNeighbors[n].OffsetZ);
                if (nx < 0 || nz < 0 || nx >= static_cast<int64>(width) || nz >= static_cast<int64>(height))
                    continue;
                const float64 nh = heights[CellIndex(width, static_cast<uint32>(nx), static_cast<uint32>(nz))];
                const float64 dist = cellSpacing * kNeighbors[n].DistanceScale;
                const float64 slope = std::abs(h - nh) / dist;
                if (slope > maxSlope)
                    maxSlope = slope;
            }
        }
    }

    return static_cast<float32>(maxSlope);
}

HeightAndGradient SampleHeightAndGradient(const Vector<float64>& heights,
                                          uint32 width,
                                          uint32 height,
                                          float64 cellSpacing,
                                          float64 posX,
                                          float64 posZ)
{
    const float64 maxX = static_cast<float64>(width - 1) - kBoundaryEpsilon;
    const float64 maxZ = static_cast<float64>(height - 1) - kBoundaryEpsilon;
    const float64 clampedX = std::clamp(posX, 0.0, maxX);
    const float64 clampedZ = std::clamp(posZ, 0.0, maxZ);

    const uint32 nodeX = std::min(static_cast<uint32>(clampedX), width - 2u);
    const uint32 nodeZ = std::min(static_cast<uint32>(clampedZ), height - 2u);

    const float64 u = clampedX - static_cast<float64>(nodeX);
    const float64 v = clampedZ - static_cast<float64>(nodeZ);

    const float64 h00 = heights[CellIndex(width, nodeX, nodeZ)];
    const float64 h10 = heights[CellIndex(width, nodeX + 1u, nodeZ)];
    const float64 h01 = heights[CellIndex(width, nodeX, nodeZ + 1u)];
    const float64 h11 = heights[CellIndex(width, nodeX + 1u, nodeZ + 1u)];

    const float64 invSpacing = 1.0 / cellSpacing;

    HeightAndGradient result;
    result.GradX = ((h10 - h00) * (1.0 - v) + (h11 - h01) * v) * invSpacing;
    result.GradZ = ((h01 - h00) * (1.0 - u) + (h11 - h10) * u) * invSpacing;
    result.Height = h00 * (1.0 - u) * (1.0 - v) +
                    h10 * u * (1.0 - v) +
                    h01 * (1.0 - u) * v +
                    h11 * u * v;
    return result;
}

Vector<BrushOffset> BuildNormalizedBrush(uint32 radius)
{
    Vector<BrushOffset> offsets;
    if (radius == 0u)
    {
        offsets.push_back(BrushOffset{ 0, 0, 1.0 });
        return offsets;
    }

    // Use 1.5 effective radius for radius==1 so a radius of 1 forms a smoothing 5-tap cross;
    // radii >= 2 use the exact circular radius.
    const float64 effectiveRadius = (radius == 1u) ? 1.5 : static_cast<float64>(radius);
    const int32 intRadius = static_cast<int32>(radius);
    float64 weightSum = 0.0;

    for (int32 oz = -intRadius; oz <= intRadius; ++oz)
    {
        for (int32 ox = -intRadius; ox <= intRadius; ++ox)
        {
            const float64 dist = std::sqrt(static_cast<float64>(ox * ox + oz * oz));
            if (dist < effectiveRadius)
            {
                const float64 w = effectiveRadius - dist;
                offsets.push_back(BrushOffset{ ox, oz, w });
                weightSum += w;
            }
        }
    }

    if (offsets.empty() || weightSum <= kMinWeightSum)
    {
        offsets.clear();
        offsets.push_back(BrushOffset{ 0, 0, 1.0 });
        return offsets;
    }

    const float64 invSum = 1.0 / weightSum;
    for (BrushOffset& offset : offsets)
        offset.Weight *= invSum;
    return offsets;
}

float64 DepositBilinear(Vector<float64>& heights,
                        Vector<float64>& sedimentAccum,
                        uint32 width,
                        uint32 height,
                        float64 posX,
                        float64 posZ,
                        float64 amount)
{
    if (amount <= 0.0)
        return 0.0;

    const float64 maxX = static_cast<float64>(width - 1) - kBoundaryEpsilon;
    const float64 maxZ = static_cast<float64>(height - 1) - kBoundaryEpsilon;
    const float64 clampedX = std::clamp(posX, 0.0, maxX);
    const float64 clampedZ = std::clamp(posZ, 0.0, maxZ);

    const uint32 nodeX = std::min(static_cast<uint32>(clampedX), width - 2u);
    const uint32 nodeZ = std::min(static_cast<uint32>(clampedZ), height - 2u);

    const float64 u = clampedX - static_cast<float64>(nodeX);
    const float64 v = clampedZ - static_cast<float64>(nodeZ);

    const float64 w00 = (1.0 - u) * (1.0 - v);
    const float64 w10 = u * (1.0 - v);
    const float64 w01 = (1.0 - u) * v;
    const float64 w11 = u * v;

    const size_t i00 = CellIndex(width, nodeX, nodeZ);
    const size_t i10 = CellIndex(width, nodeX + 1u, nodeZ);
    const size_t i01 = CellIndex(width, nodeX, nodeZ + 1u);
    const size_t i11 = CellIndex(width, nodeX + 1u, nodeZ + 1u);

    const float64 d00 = amount * w00;
    const float64 d10 = amount * w10;
    const float64 d01 = amount * w01;
    const float64 d11 = amount * w11;

    heights[i00] += d00;
    heights[i10] += d10;
    heights[i01] += d01;
    heights[i11] += d11;

    sedimentAccum[i00] += d00;
    sedimentAccum[i10] += d10;
    sedimentAccum[i01] += d01;
    sedimentAccum[i11] += d11;

    return d00 + d10 + d01 + d11;
}

void AccumulateFlowBilinear(Vector<float64>& flowAccum,
                            uint32 width,
                            uint32 height,
                            float64 posX,
                            float64 posZ,
                            float64 waterAmount)
{
    if (waterAmount <= 0.0)
        return;

    const float64 maxX = static_cast<float64>(width - 1) - kBoundaryEpsilon;
    const float64 maxZ = static_cast<float64>(height - 1) - kBoundaryEpsilon;
    const float64 clampedX = std::clamp(posX, 0.0, maxX);
    const float64 clampedZ = std::clamp(posZ, 0.0, maxZ);

    const uint32 nodeX = std::min(static_cast<uint32>(clampedX), width - 2u);
    const uint32 nodeZ = std::min(static_cast<uint32>(clampedZ), height - 2u);

    const float64 u = clampedX - static_cast<float64>(nodeX);
    const float64 v = clampedZ - static_cast<float64>(nodeZ);

    flowAccum[CellIndex(width, nodeX, nodeZ)] += waterAmount * (1.0 - u) * (1.0 - v);
    flowAccum[CellIndex(width, nodeX + 1u, nodeZ)] += waterAmount * u * (1.0 - v);
    flowAccum[CellIndex(width, nodeX, nodeZ + 1u)] += waterAmount * (1.0 - u) * v;
    flowAccum[CellIndex(width, nodeX + 1u, nodeZ + 1u)] += waterAmount * u * v;
}

float64 ErodeWithNormalizedBrush(Vector<float64>& heights,
                                 uint32 width,
                                 uint32 height,
                                 int32 centerX,
                                 int32 centerZ,
                                 const Vector<BrushOffset>& brush,
                                 float64 amountToErode)
{
    if (amountToErode <= 0.0)
        return 0.0;

    float64 inBoundsWeightSum = 0.0;
    for (const BrushOffset& offset : brush)
    {
        const int64 tx = static_cast<int64>(centerX) + static_cast<int64>(offset.OffsetX);
        const int64 tz = static_cast<int64>(centerZ) + static_cast<int64>(offset.OffsetZ);
        if (tx >= 0 && tz >= 0 && tx < static_cast<int64>(width) && tz < static_cast<int64>(height))
            inBoundsWeightSum += offset.Weight;
    }

    if (inBoundsWeightSum <= kMinWeightSum)
        return 0.0;

    const float64 invWeightSum = 1.0 / inBoundsWeightSum;
    float64 actualEroded = 0.0;

    for (const BrushOffset& offset : brush)
    {
        const int64 tx = static_cast<int64>(centerX) + static_cast<int64>(offset.OffsetX);
        const int64 tz = static_cast<int64>(centerZ) + static_cast<int64>(offset.OffsetZ);
        if (tx < 0 || tz < 0 || tx >= static_cast<int64>(width) || tz >= static_cast<int64>(height))
            continue;
        const float64 delta = amountToErode * (offset.Weight * invWeightSum);
        heights[CellIndex(width, static_cast<uint32>(tx), static_cast<uint32>(tz))] -= delta;
        actualEroded += delta;
    }

    return actualEroded;
}

void CopyToDouble(const HeightfieldView& field, Vector<float64>& outHeights)
{
    const size_t count = field.Heights.size();
    outHeights.resize(count);
    for (size_t i = 0; i < count; ++i)
        outHeights[i] = static_cast<float64>(field.Heights[i]);
}

void CopyFromDouble(const Vector<float64>& heights, HeightfieldView& field)
{
    const size_t count = heights.size();
    for (size_t i = 0; i < count; ++i)
        field.Heights[i] = static_cast<float32>(heights[i]);
}

void RunThermalRelaxation(Vector<float64>& heights,
                          uint32 width,
                          uint32 height,
                          float64 cellSpacing,
                          const ThermalErosionParams& params,
                          ErosionMetrics& metrics)
{
    const float64 clampedAngleDeg = std::clamp(static_cast<float64>(params.TalusAngleDegrees), 0.0, 89.9);
    const float64 maxSlope = std::tan(clampedAngleDeg * (kPi / 180.0));
    const float64 strength = std::clamp(static_cast<float64>(params.Strength), 0.0, 1.0);
    const uint32 neighborCount = params.UseDiagonalNeighbors ? 8u : 4u;

    if (params.Iterations == 0u || strength <= 0.0)
        return;

    const size_t cellCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    Vector<float64> delta(cellCount, 0.0);

    std::array<float64, 8> excesses{};
    std::array<size_t, 8> neighborIndices{};

    for (uint32 iter = 0; iter < params.Iterations; ++iter)
    {
        std::fill(delta.begin(), delta.end(), 0.0);
        float64 iterationMaxExcess = 0.0;

        for (uint32 z = 0; z < height; ++z)
        {
            for (uint32 x = 0; x < width; ++x)
            {
                const size_t currentIdx = CellIndex(width, x, z);
                const float64 currentHeight = heights[currentIdx];

                float64 totalExcess = 0.0;
                float64 localMaxExcess = 0.0;
                uint32 lowerCount = 0u;

                for (uint32 n = 0; n < neighborCount; ++n)
                {
                    const int64 nx = static_cast<int64>(x) + static_cast<int64>(kNeighbors[n].OffsetX);
                    const int64 nz = static_cast<int64>(z) + static_cast<int64>(kNeighbors[n].OffsetZ);
                    if (nx < 0 || nz < 0 || nx >= static_cast<int64>(width) || nz >= static_cast<int64>(height))
                        continue;

                    const size_t nIdx = CellIndex(width, static_cast<uint32>(nx), static_cast<uint32>(nz));
                    const float64 heightDiff = currentHeight - heights[nIdx];
                    const float64 talusLimit = cellSpacing * kNeighbors[n].DistanceScale * maxSlope;
                    const float64 excess = heightDiff - talusLimit;

                    if (excess > 0.0)
                    {
                        excesses[lowerCount] = excess;
                        neighborIndices[lowerCount] = nIdx;
                        ++lowerCount;
                        totalExcess += excess;
                        if (excess > localMaxExcess)
                            localMaxExcess = excess;
                    }
                }

                if (lowerCount == 0u || totalExcess <= 0.0)
                    continue;

                if (localMaxExcess > iterationMaxExcess)
                    iterationMaxExcess = localMaxExcess;

                // Moving 0.5 * maxExcess scaled by strength prevents oscillation/inversion on steep slopes.
                const float64 transferTotal = 0.5 * strength * localMaxExcess;
                const float64 invTotalExcess = 1.0 / totalExcess;

                for (uint32 i = 0; i < lowerCount; ++i)
                {
                    const float64 moved = transferTotal * (excesses[i] * invTotalExcess);
                    delta[currentIdx] -= moved;
                    delta[neighborIndices[i]] += moved;
                }
            }
        }

        if (iterationMaxExcess <= 0.0)
            break;

        for (size_t i = 0; i < cellCount; ++i)
            heights[i] += delta[i];

        ++metrics.ThermalIterationsRun;
    }
}

} // namespace

float64 ComputeTotalMass(const HeightfieldView& field)
{
    if (!field.IsValid())
        return 0.0;

    float64 sum = 0.0;
    for (float32 h : field.Heights)
        sum += static_cast<float64>(h);
    return sum;
}

float32 ComputeMaxSlope(const HeightfieldView& field, bool useDiagonalNeighbors)
{
    if (!field.IsValid())
        return 0.0f;

    Vector<float64> heights;
    CopyToDouble(field, heights);
    return ComputeMaxSlopeFromDouble(
        heights, field.Width, field.Height, static_cast<float64>(field.CellSpacing), useDiagonalNeighbors);
}

Mathematics::Vector2 ComputeHeightfieldGradient(const HeightfieldView& field,
                                                float32 gridX,
                                                float32 gridZ)
{
    if (!field.IsValid())
        return Mathematics::Vector2(0.0f, 0.0f);

    const float64 maxX = static_cast<float64>(field.Width - 1) - kBoundaryEpsilon;
    const float64 maxZ = static_cast<float64>(field.Height - 1) - kBoundaryEpsilon;
    const float64 clampedX = std::clamp(static_cast<float64>(gridX), 0.0, maxX);
    const float64 clampedZ = std::clamp(static_cast<float64>(gridZ), 0.0, maxZ);

    const uint32 nodeX = std::min(static_cast<uint32>(clampedX), field.Width - 2u);
    const uint32 nodeZ = std::min(static_cast<uint32>(clampedZ), field.Height - 2u);

    const float64 u = clampedX - static_cast<float64>(nodeX);
    const float64 v = clampedZ - static_cast<float64>(nodeZ);

    const float64 h00 = static_cast<float64>(field.Heights[CellIndex(field.Width, nodeX, nodeZ)]);
    const float64 h10 = static_cast<float64>(field.Heights[CellIndex(field.Width, nodeX + 1u, nodeZ)]);
    const float64 h01 = static_cast<float64>(field.Heights[CellIndex(field.Width, nodeX, nodeZ + 1u)]);
    const float64 h11 = static_cast<float64>(field.Heights[CellIndex(field.Width, nodeX + 1u, nodeZ + 1u)]);

    const float64 invSpacing = 1.0 / static_cast<float64>(field.CellSpacing);
    const float64 gradX = ((h10 - h00) * (1.0 - v) + (h11 - h01) * v) * invSpacing;
    const float64 gradZ = ((h01 - h00) * (1.0 - u) + (h11 - h10) * u) * invSpacing;

    return Mathematics::Vector2(static_cast<float32>(gradX), static_cast<float32>(gradZ));
}

ErosionMetrics ApplyHydraulicErosion(HeightfieldView& field,
                                     const HydraulicErosionParams& params,
                                     ErosionOutputMaps* outMaps)
{
    ErosionMetrics metrics{};
    if (!field.IsValid())
        return metrics;

    const uint32 width = field.Width;
    const uint32 height = field.Height;
    const size_t cellCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    const float64 cellSpacing = static_cast<float64>(field.CellSpacing);

    Vector<float64> heights;
    CopyToDouble(field, heights);

    metrics.TotalMassBefore = SumBuffer(heights);
    metrics.MaxSlopeBefore = ComputeMaxSlopeFromDouble(heights, width, height, cellSpacing, true);

    Vector<float64> flowAccum(outMaps ? cellCount : 0u, 0.0);
    Vector<float64> sedimentAccum(cellCount, 0.0);

    const Vector<BrushOffset> brush = BuildNormalizedBrush(params.ErosionRadius);
    const float64 inertia = std::clamp(static_cast<float64>(params.Inertia), 0.0, 1.0);
    const float64 capacityFactor = std::max(0.0, static_cast<float64>(params.SedimentCapacityFactor));
    const float64 minSlope = std::max(0.0, static_cast<float64>(params.MinSlope));
    const float64 erodeSpeed = std::clamp(static_cast<float64>(params.ErodeSpeed), 0.0, 1.0);
    const float64 depositSpeed = std::clamp(static_cast<float64>(params.DepositSpeed), 0.0, 1.0);
    const float64 evaporateSpeed = std::clamp(static_cast<float64>(params.EvaporateSpeed), 0.0, 1.0);
    const float64 gravity = std::max(0.0, static_cast<float64>(params.Gravity));
    const float64 initialWater = std::max(0.0, static_cast<float64>(params.InitialWater));
    const float64 initialSpeed = std::max(0.0, static_cast<float64>(params.InitialSpeed));
    const float64 maxSpeed = (params.MaxSpeed > 0.0f)
                                 ? std::max(static_cast<float64>(params.MaxSpeed), initialSpeed)
                                 : 0.0;

    const float64 maxGridX = static_cast<float64>(width - 1) - kBoundaryEpsilon;
    const float64 maxGridZ = static_cast<float64>(height - 1) - kBoundaryEpsilon;

    DeterministicRandom rng(static_cast<uint64>(params.Seed));

    for (uint32 droplet = 0; droplet < params.DropletCount; ++droplet)
    {
        float64 posX = rng.NextRange(0.0, maxGridX);
        float64 posZ = rng.NextRange(0.0, maxGridZ);
        float64 dirX = 0.0;
        float64 dirZ = 0.0;
        float64 speed = initialSpeed;
        float64 water = initialWater;
        float64 sediment = 0.0;

        for (uint32 step = 0; step < params.MaxLifetime; ++step)
        {
            if (water <= kMinWater)
                break;

            const int32 nodeX = static_cast<int32>(std::min(static_cast<uint32>(posX), width - 2u));
            const int32 nodeZ = static_cast<int32>(std::min(static_cast<uint32>(posZ), height - 2u));

            const HeightAndGradient currentSample =
                SampleHeightAndGradient(heights, width, height, cellSpacing, posX, posZ);

            // Blend previous direction with negative gradient (steepest descent).
            dirX = dirX * inertia - currentSample.GradX * (1.0 - inertia);
            dirZ = dirZ * inertia - currentSample.GradZ * (1.0 - inertia);

            const float64 dirLen = std::sqrt(dirX * dirX + dirZ * dirZ);
            if (dirLen <= kMinDirectionLength)
            {
                const float64 angle = rng.NextUnitFloat() * kTwoPi;
                dirX = std::cos(angle);
                dirZ = std::sin(angle);
            }
            else
            {
                const float64 invLen = 1.0 / dirLen;
                dirX *= invLen;
                dirZ *= invLen;
            }

            if (outMaps)
                AccumulateFlowBilinear(flowAccum, width, height, posX, posZ, water);

            float64 nextPosX = posX + dirX;
            float64 nextPosZ = posZ + dirZ;

            const bool hitBoundary =
                (nextPosX < 0.0 || nextPosX > maxGridX || nextPosZ < 0.0 || nextPosZ > maxGridZ);

            if (hitBoundary)
            {
                if (params.ClampToBounds)
                {
                    nextPosX = std::clamp(nextPosX, 0.0, maxGridX);
                    nextPosZ = std::clamp(nextPosZ, 0.0, maxGridZ);
                    posX = nextPosX;
                    posZ = nextPosZ;
                }
                break;
            }

            const HeightAndGradient nextSample =
                SampleHeightAndGradient(heights, width, height, cellSpacing, nextPosX, nextPosZ);
            const float64 deltaHeight = nextSample.Height - currentSample.Height;

            if (deltaHeight >= 0.0)
            {
                // Moving uphill or flat: fill depression without exceeding the destination height.
                const float64 amountToDeposit = std::min(sediment, deltaHeight);
                const float64 deposited =
                    DepositBilinear(heights, sedimentAccum, width, height, posX, posZ, amountToDeposit);
                sediment -= deposited;
                metrics.TotalSedimentDeposited += deposited;
            }
            else
            {
                const float64 slope = (-deltaHeight) / cellSpacing;
                const float64 capacity = std::max(slope, minSlope) * speed * water * capacityFactor;

                if (sediment > capacity)
                {
                    const float64 amountToDeposit = (sediment - capacity) * depositSpeed;
                    const float64 deposited =
                        DepositBilinear(heights, sedimentAccum, width, height, posX, posZ, amountToDeposit);
                    sediment -= deposited;
                    metrics.TotalSedimentDeposited += deposited;
                }
                else
                {
                    const float64 amountToErode =
                        std::min((capacity - sediment) * erodeSpeed, -deltaHeight);
                    const float64 eroded =
                        ErodeWithNormalizedBrush(heights, width, height, nodeX, nodeZ, brush, amountToErode);
                    sediment += eroded;
                    metrics.TotalMassEroded += eroded;
                }
            }

            const float64 speedSq = speed * speed + (-deltaHeight / cellSpacing) * gravity;
            speed = (speedSq > 0.0) ? std::sqrt(speedSq) : 0.0;
            if (maxSpeed > 0.0 && speed > maxSpeed)
                speed = maxSpeed;
            water *= (1.0 - evaporateSpeed);
            posX = nextPosX;
            posZ = nextPosZ;
        }

        if (params.DepositRemainingSediment && sediment > 0.0)
        {
            const float64 deposited =
                DepositBilinear(heights, sedimentAccum, width, height, posX, posZ, sediment);
            sediment -= deposited;
            metrics.TotalSedimentDeposited += deposited;
        }

        ++metrics.DropletsSimulated;
    }

    float64 peakSediment = 0.0;
    for (float64 s : sedimentAccum)
    {
        if (s > peakSediment)
            peakSediment = s;
    }
    metrics.PeakSedimentDeposited = static_cast<float32>(peakSediment);

    if (outMaps)
    {
        outMaps->FlowAccumulation.resize(cellCount);
        outMaps->SedimentDeposit.resize(cellCount);
        for (size_t i = 0; i < cellCount; ++i)
        {
            outMaps->FlowAccumulation[i] = static_cast<float32>(flowAccum[i]);
            outMaps->SedimentDeposit[i] = static_cast<float32>(sedimentAccum[i]);
        }
    }

    CopyFromDouble(heights, field);
    metrics.TotalMassAfter = ComputeTotalMass(field);
    metrics.TotalMassDelta = metrics.TotalMassAfter - metrics.TotalMassBefore;
    metrics.MaxSlopeAfter = ComputeMaxSlopeFromDouble(heights, width, height, cellSpacing, true);
    return metrics;
}

ErosionMetrics ApplyThermalErosion(HeightfieldView& field,
                                   const ThermalErosionParams& params)
{
    ErosionMetrics metrics{};
    if (!field.IsValid())
        return metrics;

    const float64 cellSpacing = static_cast<float64>(field.CellSpacing);
    Vector<float64> heights;
    CopyToDouble(field, heights);

    metrics.TotalMassBefore = SumBuffer(heights);
    metrics.MaxSlopeBefore = ComputeMaxSlopeFromDouble(
        heights, field.Width, field.Height, cellSpacing, params.UseDiagonalNeighbors);

    RunThermalRelaxation(heights, field.Width, field.Height, cellSpacing, params, metrics);

    CopyFromDouble(heights, field);
    metrics.TotalMassAfter = ComputeTotalMass(field);
    metrics.TotalMassDelta = metrics.TotalMassAfter - metrics.TotalMassBefore;
    metrics.MaxSlopeAfter = ComputeMaxSlopeFromDouble(
        heights, field.Width, field.Height, cellSpacing, params.UseDiagonalNeighbors);
    return metrics;
}

ErosionMetrics ApplyCombinedErosion(HeightfieldView& field,
                                    const HydraulicErosionParams& hydraulicParams,
                                    const ThermalErosionParams& thermalParams,
                                    ErosionOutputMaps* outMaps)
{
    if (!field.IsValid())
        return ErosionMetrics{};

    ErosionMetrics metrics = ApplyHydraulicErosion(field, hydraulicParams, outMaps);
    const ErosionMetrics thermalMetrics = ApplyThermalErosion(field, thermalParams);

    metrics.TotalMassAfter = thermalMetrics.TotalMassAfter;
    metrics.TotalMassDelta = metrics.TotalMassAfter - metrics.TotalMassBefore;
    metrics.MaxSlopeAfter = thermalMetrics.MaxSlopeAfter;
    metrics.ThermalIterationsRun = thermalMetrics.ThermalIterationsRun;
    return metrics;
}

} // namespace GameEngine::TerrainECS::Erosion
