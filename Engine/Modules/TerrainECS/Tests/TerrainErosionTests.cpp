// SPDX-License-Identifier: MIT

#include "TerrainECS/Erosion/HydraulicErosion.h"
#include "TerrainECS/TerrainDisplacementBuffer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <utility>

namespace
{

using GameEngine::float32;
using GameEngine::float64;
using GameEngine::int64;
using GameEngine::uint32;
using GameEngine::uint64;
using GameEngine::Vector;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;
using GameEngine::TerrainECS::TerrainDisplacementBuffer;
using GameEngine::TerrainECS::TerrainDisplacementBufferConfig;
using GameEngine::TerrainECS::TerrainDisplacementRingUpdate;
using GameEngine::TerrainECS::TerrainDisplacementSample;
using GameEngine::TerrainECS::TerrainDisplacementUpdateReport;
using GameEngine::TerrainECS::Erosion::ApplyCombinedErosion;
using GameEngine::TerrainECS::Erosion::ApplyHydraulicErosion;
using GameEngine::TerrainECS::Erosion::ApplyThermalErosion;
using GameEngine::TerrainECS::Erosion::ComputeHeightfieldGradient;
using GameEngine::TerrainECS::Erosion::ComputeMaxSlope;
using GameEngine::TerrainECS::Erosion::ComputeTotalMass;
using GameEngine::TerrainECS::Erosion::ErosionMetrics;
using GameEngine::TerrainECS::Erosion::ErosionOutputMaps;
using GameEngine::TerrainECS::Erosion::HeightfieldView;
using GameEngine::TerrainECS::Erosion::HydraulicErosionParams;
using GameEngine::TerrainECS::Erosion::ThermalErosionParams;

Vector<float32> MakeVValleyHeightfield(uint32 width, uint32 height)
{
    Vector<float32> data(static_cast<size_t>(width) * static_cast<size_t>(height), 0.0f);
    const float32 centerX = static_cast<float32>(width - 1u) * 0.5f;
    for (uint32 z = 0; z < height; ++z)
    {
        const float32 downstreamSlope = static_cast<float32>(height - 1u - z) * 0.45f;
        for (uint32 x = 0; x < width; ++x)
        {
            const float32 distFromCenter = std::abs(static_cast<float32>(x) - centerX);
            const float32 ridgeHeight = distFromCenter * 0.55f;
            data[static_cast<size_t>(z) * width + x] = downstreamSlope + ridgeHeight;
        }
    }
    return data;
}

float32 ComputeMeanColumnFlow(const Vector<float32>& flowMap,
                              uint32 width,
                              uint32 xStart,
                              uint32 xEnd,
                              uint32 zStart,
                              uint32 zEnd)
{
    float64 sum = 0.0;
    uint64 count = 0u;
    for (uint32 z = zStart; z < zEnd; ++z)
    {
        for (uint32 x = xStart; x < xEnd; ++x)
        {
            sum += static_cast<float64>(flowMap[static_cast<size_t>(z) * width + x]);
            ++count;
        }
    }
    return (count > 0u) ? static_cast<float32>(sum / static_cast<float64>(count)) : 0.0f;
}

TEST(HydraulicErosionTests, CarvesChannelsAndConservesMass)
{
    constexpr uint32 kWidth = 64u;
    constexpr uint32 kHeight = 64u;
    Vector<float32> original = MakeVValleyHeightfield(kWidth, kHeight);
    Vector<float32> eroded = original;

    HeightfieldView field{ eroded, kWidth, kHeight, 1.0f };
    HydraulicErosionParams params{};
    params.Seed = 424242u;
    params.DropletCount = 15000u;
    params.MaxLifetime = 64u;
    params.ErosionRadius = 3u;
    params.Inertia = 0.08f;
    params.SedimentCapacityFactor = 4.0f;
    params.ErodeSpeed = 0.35f;
    params.DepositSpeed = 0.3f;
    params.EvaporateSpeed = 0.02f;
    params.ClampToBounds = true;
    params.DepositRemainingSediment = true;

    const float64 massBefore = ComputeTotalMass(field);
    ErosionOutputMaps maps{};
    const ErosionMetrics metrics = ApplyHydraulicErosion(field, params, &maps);
    const float64 massAfter = ComputeTotalMass(field);

    EXPECT_EQ(metrics.DropletsSimulated, params.DropletCount);
    EXPECT_GT(metrics.TotalMassEroded, 0.0);
    EXPECT_GT(metrics.TotalSedimentDeposited, 0.0);
    EXPECT_GT(metrics.PeakSedimentDeposited, 0.0f);

    // Measure actual channel carving along the terrain.
    float32 maxDelta = 0.0f;
    for (size_t i = 0; i < eroded.size(); ++i)
        maxDelta = std::max(maxDelta, std::abs(eroded[i] - original[i]));
    EXPECT_GT(maxDelta, 0.25f);

    // Verify net terrain mass conservation (tight tolerance for float64->float32 storage rounding).
    const float64 relativeMassError = std::abs(massAfter - massBefore) / std::max(1.0, std::abs(massBefore));
    EXPECT_LT(relativeMassError, 1e-6);
    EXPECT_NEAR(metrics.TotalMassDelta, massAfter - massBefore, 1e-6);
    EXPECT_NEAR(metrics.TotalMassEroded, metrics.TotalSedimentDeposited, 1e-3);
}

TEST(HydraulicErosionTests, SameSeedProducesBitIdenticalHeightfields)
{
    constexpr uint32 kWidth = 48u;
    constexpr uint32 kHeight = 48u;
    Vector<float32> fieldA = MakeVValleyHeightfield(kWidth, kHeight);
    Vector<float32> fieldB = fieldA;

    HeightfieldView viewA{ fieldA, kWidth, kHeight, 1.0f };
    HeightfieldView viewB{ fieldB, kWidth, kHeight, 1.0f };

    HydraulicErosionParams params{};
    params.Seed = 987654321u;
    params.DropletCount = 4000u;
    params.ErosionRadius = 2u;

    ErosionOutputMaps mapsA{};
    ErosionOutputMaps mapsB{};
    const ErosionMetrics metricsA = ApplyHydraulicErosion(viewA, params, &mapsA);
    const ErosionMetrics metricsB = ApplyHydraulicErosion(viewB, params, &mapsB);

    ASSERT_EQ(fieldA.size(), fieldB.size());
    EXPECT_EQ(std::memcmp(fieldA.data(), fieldB.data(), fieldA.size() * sizeof(float32)), 0);
    EXPECT_EQ(std::memcmp(mapsA.FlowAccumulation.data(),
                          mapsB.FlowAccumulation.data(),
                          mapsA.FlowAccumulation.size() * sizeof(float32)),
              0);
    EXPECT_EQ(std::memcmp(mapsA.SedimentDeposit.data(),
                          mapsB.SedimentDeposit.data(),
                          mapsA.SedimentDeposit.size() * sizeof(float32)),
              0);
    EXPECT_EQ(metricsA.TotalMassDelta, metricsB.TotalMassDelta);
    EXPECT_EQ(metricsA.PeakSedimentDeposited, metricsB.PeakSedimentDeposited);
}

TEST(HydraulicErosionTests, FlowAccumulationConcentratesAlongValleyBottom)
{
    constexpr uint32 kWidth = 65u;
    constexpr uint32 kHeight = 65u;
    Vector<float32> terrain = MakeVValleyHeightfield(kWidth, kHeight);

    HeightfieldView field{ terrain, kWidth, kHeight, 1.0f };
    HydraulicErosionParams params{};
    params.Seed = 2026u;
    params.DropletCount = 12000u;
    params.MaxLifetime = 80u;
    params.ErosionRadius = 2u;
    params.EvaporateSpeed = 0.01f;

    ErosionOutputMaps maps{};
    ApplyHydraulicErosion(field, params, &maps);

    ASSERT_EQ(maps.FlowAccumulation.size(), static_cast<size_t>(kWidth) * kHeight);
    ASSERT_EQ(maps.SedimentDeposit.size(), static_cast<size_t>(kWidth) * kHeight);

    // Compare mid-slope to lower-slope valley floor (center columns) against side ridges.
    const float32 valleyFlow = ComputeMeanColumnFlow(maps.FlowAccumulation, kWidth, 30u, 35u, 24u, 60u);
    const float32 leftRidgeFlow = ComputeMeanColumnFlow(maps.FlowAccumulation, kWidth, 2u, 10u, 24u, 60u);
    const float32 rightRidgeFlow = ComputeMeanColumnFlow(maps.FlowAccumulation, kWidth, 55u, 63u, 24u, 60u);

    EXPECT_GT(valleyFlow, leftRidgeFlow * 2.5f);
    EXPECT_GT(valleyFlow, rightRidgeFlow * 2.5f);
}

TEST(HydraulicErosionTests, FlatTerrainProducesNoNaNsAndZeroMassDrift)
{
    constexpr uint32 kWidth = 32u;
    constexpr uint32 kHeight = 32u;
    Vector<float32> flat(static_cast<size_t>(kWidth) * kHeight, 10.0f);
    HeightfieldView field{ flat, kWidth, kHeight, 2.0f };

    HydraulicErosionParams params{};
    params.Seed = 77u;
    params.DropletCount = 1000u;

    const ErosionMetrics metrics = ApplyHydraulicErosion(field, params, nullptr);
    EXPECT_EQ(metrics.DropletsSimulated, params.DropletCount);
    EXPECT_NEAR(metrics.TotalMassDelta, 0.0, 1e-4);

    for (float32 h : flat)
        EXPECT_TRUE(std::isfinite(h));

    const Vector2 grad = ComputeHeightfieldGradient(field, 10.5f, 10.5f);
    EXPECT_NEAR(grad.x, 0.0f, 1e-5f);
    EXPECT_NEAR(grad.y, 0.0f, 1e-5f);
}

TEST(ThermalErosionTests, ReducesSteepSlopesTowardTalusAngleAndConservesVolume)
{
    constexpr uint32 kWidth = 41u;
    constexpr uint32 kHeight = 41u;
    Vector<float32> data(static_cast<size_t>(kWidth) * kHeight, 0.0f);

    // Steep central plateau spire far exceeding talus repose angle.
    for (uint32 z = 16u; z <= 24u; ++z)
    {
        for (uint32 x = 16u; x <= 24u; ++x)
            data[static_cast<size_t>(z) * kWidth + x] = 14.0f;
    }

    HeightfieldView field{ data, kWidth, kHeight, 1.0f };
    const float64 massBefore = ComputeTotalMass(field);

    ThermalErosionParams params{};
    params.Iterations = 400u;
    params.TalusAngleDegrees = 35.0f;
    params.Strength = 0.8f;
    params.UseDiagonalNeighbors = true;

    const float32 talusSlope = std::tan(35.0f * (3.14159265358979323846f / 180.0f));
    const ErosionMetrics metrics = ApplyThermalErosion(field, params);
    const float64 massAfter = ComputeTotalMass(field);

    EXPECT_GT(metrics.MaxSlopeBefore, talusSlope * 10.0f);
    EXPECT_LT(metrics.MaxSlopeAfter, metrics.MaxSlopeBefore);
    EXPECT_LE(metrics.MaxSlopeAfter, talusSlope + 0.08f);
    EXPECT_GT(metrics.ThermalIterationsRun, 0u);

    const float64 relativeMassError = std::abs(massAfter - massBefore) / std::max(1.0, std::abs(massBefore));
    EXPECT_LT(relativeMassError, 1e-5);
    EXPECT_NEAR(ComputeMaxSlope(field, true), metrics.MaxSlopeAfter, 1e-5f);
}

TEST(ThermalErosionTests, CombinedPassReportsBothHydraulicAndThermalMetrics)
{
    constexpr uint32 kWidth = 40u;
    constexpr uint32 kHeight = 40u;
    Vector<float32> data = MakeVValleyHeightfield(kWidth, kHeight);
    // Add a sharp ridge spire to guarantee thermal relaxation runs.
    data[static_cast<size_t>(20u) * kWidth + 5u] += 20.0f;

    HeightfieldView field{ data, kWidth, kHeight, 1.0f };
    const float64 massBefore = ComputeTotalMass(field);

    HydraulicErosionParams hydraulic{};
    hydraulic.Seed = 555u;
    hydraulic.DropletCount = 3000u;

    ThermalErosionParams thermal{};
    thermal.Iterations = 100u;
    thermal.TalusAngleDegrees = 35.0f;
    thermal.Strength = 0.5f;

    ErosionOutputMaps maps{};
    const ErosionMetrics metrics = ApplyCombinedErosion(field, hydraulic, thermal, &maps);
    const float64 massAfter = ComputeTotalMass(field);

    EXPECT_EQ(metrics.DropletsSimulated, hydraulic.DropletCount);
    EXPECT_GT(metrics.ThermalIterationsRun, 0u);
    EXPECT_GT(metrics.MaxSlopeBefore, metrics.MaxSlopeAfter);
    EXPECT_EQ(maps.FlowAccumulation.size(), data.size());

    const float64 relativeMassError = std::abs(massAfter - massBefore) / std::max(1.0, std::abs(massBefore));
    EXPECT_LT(relativeMassError, 1e-5);
}

TEST(TerrainDisplacementBufferTests, InitialUpdateBakesAllRingsAndSubsequentSubTexelMoveIsNoOp)
{
    TerrainDisplacementBufferConfig config{};
    config.RingResolution = 16u;
    config.RingCount = 3u;
    config.FinestTexelSize = 0.5f;
    config.RingScaleFactor = 2.0f;

    TerrainDisplacementBuffer buffer(config);
    uint64 bakeCalls = 0u;
    auto bakeFn = [&bakeCalls](uint32 ringIndex, const Vector2& worldXZ, float32 /*texelSize*/) -> Vector3
    {
        ++bakeCalls;
        return Vector3(worldXZ.x, static_cast<float32>(ringIndex), worldXZ.y);
    };

    const TerrainDisplacementUpdateReport first = buffer.Update(Vector2(0.0f, 0.0f), bakeFn);
    const uint64 expectedAll = 3u * 16u * 16u;
    EXPECT_EQ(first.FullResetRingCount, 3u);
    EXPECT_EQ(first.TotalDirtyTexels, expectedAll);
    EXPECT_EQ(bakeCalls, expectedAll);

    // Move by less than half a finest texel (no origin change in any ring).
    bakeCalls = 0u;
    const TerrainDisplacementUpdateReport tiny = buffer.Update(Vector2(0.1f, -0.1f), bakeFn);
    EXPECT_EQ(tiny.FullResetRingCount, 0u);
    EXPECT_EQ(tiny.ShiftedRingCount, 0u);
    EXPECT_EQ(tiny.TotalDirtyTexels, 0u);
    EXPECT_EQ(bakeCalls, 0u);
}

TEST(TerrainDisplacementBufferTests, SmallMoveOnlyDirtiesExposedBorderStripsWithoutOverlap)
{
    TerrainDisplacementBufferConfig config{};
    config.RingResolution = 16u;
    config.RingCount = 2u;
    config.FinestTexelSize = 1.0f;
    config.RingScaleFactor = 2.0f;

    TerrainDisplacementBuffer buffer(config);
    auto bakeFn = [](uint32 ringIndex, const Vector2& worldXZ, float32 /*texelSize*/) -> Vector3
    {
        return Vector3(worldXZ.x, static_cast<float32>(ringIndex) * 10.0f, worldXZ.y);
    };
    buffer.Update(Vector2(0.0f, 0.0f), bakeFn);

    // Shift by (+2, +3) texels in ring 0 (texelSize=1) and (+1, +2) texels in ring 1 (texelSize=2).
    // For ring 1: floor(2.0 / 2.0 + 0.5) = 1, floor(3.0 / 2.0 + 0.5) = 2.
    std::set<std::pair<int64, int64>> ring0BakedTexels;
    uint64 bakeCalls = 0u;
    auto trackedBake = [&ring0BakedTexels, &bakeCalls](uint32 ringIndex,
                                                       const Vector2& worldXZ,
                                                       float32 /*texelSize*/) -> Vector3
    {
        ++bakeCalls;
        if (ringIndex == 0u)
        {
            const auto key = std::make_pair(static_cast<int64>(std::llround(worldXZ.x)),
                                            static_cast<int64>(std::llround(worldXZ.y)));
            EXPECT_TRUE(ring0BakedTexels.insert(key).second) << "Duplicate texel bake detected";
        }
        return Vector3(worldXZ.x, static_cast<float32>(ringIndex) * 10.0f, worldXZ.y);
    };

    const TerrainDisplacementUpdateReport report = buffer.Update(Vector2(2.0f, 3.0f), trackedBake);

    ASSERT_EQ(report.Rings.size(), 2u);
    const TerrainDisplacementRingUpdate& r0 = report.Rings[0];
    EXPECT_FALSE(r0.FullReset);
    EXPECT_EQ(r0.DeltaTexelX, 2);
    EXPECT_EQ(r0.DeltaTexelZ, 3);
    EXPECT_EQ(r0.DirtyRectCount, 2u);
    // Exact border strip count: 16*16 - (16-2)*(16-3) = 256 - 182 = 74.
    EXPECT_EQ(r0.DirtyTexelCount, 74u);
    EXPECT_EQ(ring0BakedTexels.size(), 74u);

    const TerrainDisplacementRingUpdate& r1 = report.Rings[1];
    EXPECT_FALSE(r1.FullReset);
    EXPECT_EQ(r1.DeltaTexelX, 1);
    EXPECT_EQ(r1.DeltaTexelZ, 2);
    // Exact border strip count: 256 - (16-1)*(16-2) = 256 - 210 = 46.
    EXPECT_EQ(r1.DirtyTexelCount, 46u);

    EXPECT_EQ(report.FullResetRingCount, 0u);
    EXPECT_EQ(report.ShiftedRingCount, 2u);
    EXPECT_EQ(report.TotalDirtyTexels, 120u);
    EXPECT_EQ(bakeCalls, 120u);

    // Interior texel preserved seamlessly at its exact original value.
    const Vector3 interior = buffer.GetTexel(0u, 0, 0);
    EXPECT_FLOAT_EQ(interior.x, 0.0f);
    EXPECT_FLOAT_EQ(interior.y, 0.0f);
    EXPECT_FLOAT_EQ(interior.z, 0.0f);

    // Newly exposed border texel baked accurately.
    const Vector3 exposed = buffer.GetTexel(0u, 9, 10);
    EXPECT_FLOAT_EQ(exposed.x, 9.0f);
    EXPECT_FLOAT_EQ(exposed.y, 0.0f);
    EXPECT_FLOAT_EQ(exposed.z, 10.0f);
}

TEST(TerrainDisplacementBufferTests, TeleportCleanlyResetsAndClearsStaleData)
{
    TerrainDisplacementBufferConfig config{};
    config.RingResolution = 16u;
    config.RingCount = 3u;
    config.FinestTexelSize = 1.0f;
    config.RingScaleFactor = 2.0f;

    TerrainDisplacementBuffer buffer(config);
    auto bakeFn = [](uint32 ringIndex, const Vector2& worldXZ, float32 /*texelSize*/) -> Vector3
    {
        return TerrainDisplacementBuffer::MakeNormalDisplacement(
            Vector3(0.0f, 1.0f, 0.0f),
            worldXZ.x + worldXZ.y + static_cast<float32>(ringIndex));
    };

    buffer.Update(Vector2(0.0f, 0.0f), bakeFn);

    // Teleport far beyond every ring's world extent (coarsest ring extent is 16 * 4 = 64m).
    const TerrainDisplacementUpdateReport report = buffer.Update(Vector2(500.0f, -500.0f), bakeFn);

    EXPECT_EQ(report.FullResetRingCount, 3u);
    EXPECT_EQ(report.TotalDirtyTexels, 3u * 16u * 16u);

    // Old origin is no longer covered.
    const TerrainDisplacementSample oldSample = buffer.Sample(Vector2(0.0f, 0.0f), 1.0f);
    EXPECT_FALSE(oldSample.Found);
    EXPECT_EQ(oldSample.RingIndex, TerrainDisplacementBuffer::kInvalidRing);

    // New location returns exact fresh displacement.
    const TerrainDisplacementSample newSample = buffer.Sample(Vector2(500.0f, -500.0f), 1.0f);
    EXPECT_TRUE(newSample.Found);
    EXPECT_EQ(newSample.RingIndex, 0u);
    EXPECT_NEAR(newSample.Displacement.y, 0.0f, 1e-4f);
}

TEST(TerrainDisplacementBufferTests, SelectRingAndBilinearSampleMatchDensityAndInterpolation)
{
    TerrainDisplacementBufferConfig config{};
    config.RingResolution = 16u;
    config.RingCount = 4u;
    config.FinestTexelSize = 0.25f; // Ring sizes: 0.25, 0.5, 1.0, 2.0
    config.RingScaleFactor = 2.0f;

    TerrainDisplacementBuffer buffer(config);
    // Linear field along normal (0, 2, 0) normalized -> (0, 1, 0): bilinear sampling is exact!
    auto bakeFn = [](uint32 ringIndex, const Vector2& worldXZ, float32 /*texelSize*/) -> Vector3
    {
        return TerrainDisplacementBuffer::MakeNormalDisplacement(
            Vector3(0.0f, 2.0f, 0.0f),
            worldXZ.x * 2.0f + worldXZ.y * 3.0f + static_cast<float32>(ringIndex) * 100.0f);
    };

    buffer.Update(Vector2(0.0f, 0.0f), bakeFn);

    // Vertex grid step selects matching density ring.
    EXPECT_EQ(buffer.SelectRing(Vector2(0.0f, 0.0f), 0.25f), 0u);
    EXPECT_EQ(buffer.SelectRing(Vector2(0.0f, 0.0f), 0.50f), 1u);
    EXPECT_EQ(buffer.SelectRing(Vector2(0.0f, 0.0f), 1.00f), 2u);
    EXPECT_EQ(buffer.SelectRing(Vector2(0.0f, 0.0f), 2.00f), 3u);
    EXPECT_EQ(buffer.SelectRing(Vector2(0.0f, 0.0f), 8.00f), 3u);

    // Outside ring 0 (extent ~4m, half ~2m) but inside ring 1 falls back to ring 1.
    EXPECT_EQ(buffer.SelectRing(Vector2(3.0f, 0.0f), 0.25f), 1u);

    // Bilinear sample midway between texels matches exact linear interpolation.
    const Vector2 probe(0.375f, 0.625f);
    const TerrainDisplacementSample sample0 = buffer.Sample(probe, 0.25f);
    ASSERT_TRUE(sample0.Found);
    EXPECT_EQ(sample0.RingIndex, 0u);
    EXPECT_NEAR(sample0.Displacement.x, 0.0f, 1e-5f);
    EXPECT_NEAR(sample0.Displacement.y, 0.375f * 2.0f + 0.625f * 3.0f, 1e-4f);
    EXPECT_NEAR(sample0.Displacement.z, 0.0f, 1e-5f);

    const TerrainDisplacementSample sample2 = buffer.Sample(probe, 1.0f);
    ASSERT_TRUE(sample2.Found);
    EXPECT_EQ(sample2.RingIndex, 2u);
    EXPECT_NEAR(sample2.Displacement.y, 0.375f * 2.0f + 0.625f * 3.0f + 200.0f, 1e-4f);
}

} // namespace
