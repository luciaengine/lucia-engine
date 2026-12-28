#include "Ocean/OceanSurfaceDetail.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Ocean
{
namespace
{

TEST(OceanSurfaceDetailTests, NormalVarianceIsZeroAtUnitLengthAndIncreasesMonotonically)
{
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(1.0f), 0.0f);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(1.25f), 0.0f);

    const std::vector<float32> lengths = {1.0f, 0.99f, 0.95f, 0.85f, 0.70f, 0.50f, 0.25f, 0.05f, 0.0f};
    float32 previousVariance = -1.0f;
    for (float32 normalLength : lengths)
    {
        const float32 variance = OceanSurfaceDetail::ComputeNormalVariance(normalLength);
        ASSERT_TRUE(std::isfinite(variance));
        EXPECT_GE(variance, 0.0f);
        EXPECT_GE(variance, previousVariance);
        previousVariance = variance;
    }

    EXPECT_GT(OceanSurfaceDetail::ComputeNormalVariance(0.5f), OceanSurfaceDetail::ComputeNormalVariance(0.9f));
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(-0.5f), OceanSurfaceDetail::ComputeNormalVariance(0.0f));
}

TEST(OceanSurfaceDetailTests, NormalVarianceGuardsNonFiniteAndNonPositiveScale)
{
    const float32 nanValue = std::numeric_limits<float32>::quiet_NaN();
    const float32 infValue = std::numeric_limits<float32>::infinity();

    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(nanValue), 0.0f);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(infValue), 0.0f);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(0.75f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(0.75f, -2.0f), 0.0f);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ComputeNormalVariance(0.75f, nanValue), 0.0f);
}

TEST(OceanSurfaceDetailTests, ApplyVarianceToRoughnessIsMonotonicAndClamped)
{
    constexpr float32 kBaseRoughness = 0.04f;
    constexpr float32 kMaxRoughness = 0.92f;

    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ApplyVarianceToRoughness(kBaseRoughness, 0.0f, kMaxRoughness), kBaseRoughness);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ApplyVarianceToRoughness(kBaseRoughness, -0.5f, kMaxRoughness),
                    kBaseRoughness);

    const std::vector<float32> variances = {0.0f, 0.005f, 0.02f, 0.1f, 0.35f, 0.8f, 2.5f, 100.0f};
    float32 previousRoughness = -1.0f;
    for (float32 variance : variances)
    {
        const float32 roughness = OceanSurfaceDetail::ApplyVarianceToRoughness(kBaseRoughness, variance, kMaxRoughness);
        ASSERT_TRUE(std::isfinite(roughness));
        EXPECT_GE(roughness, kBaseRoughness);
        EXPECT_LE(roughness, kMaxRoughness);
        EXPECT_GE(roughness, previousRoughness);
        previousRoughness = roughness;
    }

    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ApplyVarianceToRoughness(kBaseRoughness, 100.0f, kMaxRoughness), kMaxRoughness);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::ApplyVarianceToRoughness(0.6f, 0.0f, 0.2f), 0.6f);
}

TEST(OceanSurfaceDetailTests, EvaluateBroadensRoughnessAtDistanceAndGrazingAngles)
{
    OceanSurfaceDetailParams params{};
    const Mathematics::Vector2 worldXZ(24.0f, -18.0f);
    const Mathematics::Vector2 windDir(1.0f, 0.25f);

    const OceanSurfaceDetailSample nearOverhead =
        OceanSurfaceDetail::Evaluate(0.95f, 0.0f, 1.0f, worldXZ, windDir, 2.0f, params);
    const OceanSurfaceDetailSample farOverhead =
        OceanSurfaceDetail::Evaluate(0.95f, 200.0f, 1.0f, worldXZ, windDir, 2.0f, params);
    const OceanSurfaceDetailSample farGrazing =
        OceanSurfaceDetail::Evaluate(0.95f, 200.0f, 0.05f, worldXZ, windDir, 2.0f, params);

    EXPECT_GE(farOverhead.Roughness, nearOverhead.Roughness);
    EXPECT_GT(farGrazing.Roughness, farOverhead.Roughness);
    EXPECT_GE(nearOverhead.Roughness, params.BaseRoughness);
    EXPECT_LE(farGrazing.Roughness, params.MaxRoughness);
}

TEST(OceanSurfaceDetailTests, GustSheetsAndMultiplierStayWithinConfiguredBounds)
{
    OceanSurfaceDetailParams params{};
    params.GustBaseGain = 0.68f;
    params.GustPeakGain = 1.42f;

    const std::vector<Mathematics::Vector2> winds = {
        Mathematics::Vector2(1.0f, 0.0f),
        Mathematics::Vector2(-0.6f, 0.8f),
        Mathematics::Vector2(0.0f, 0.0f),
    };

    float32 minObserved = 10.0f;
    float32 maxObserved = -10.0f;
    for (const Mathematics::Vector2& windDir : winds)
    {
        for (int32 timeStep = 0; timeStep < 12; ++timeStep)
        {
            const float32 timeSeconds = static_cast<float32>(timeStep) * 0.65f;
            for (int32 gridStep = -4; gridStep <= 4; ++gridStep)
            {
                const Mathematics::Vector2 worldXZ(static_cast<float32>(gridStep) * 11.0f,
                                                   static_cast<float32>(-gridStep) * 7.5f);
                const Mathematics::Vector3 sheets =
                    OceanSurfaceDetail::EvaluateGustSheets(worldXZ, windDir, timeSeconds, params);
                EXPECT_GE(sheets.x, 0.0f);
                EXPECT_LE(sheets.x, 1.0f);
                EXPECT_GE(sheets.y, 0.0f);
                EXPECT_LE(sheets.y, 1.0f);
                EXPECT_GE(sheets.z, 0.0f);
                EXPECT_LE(sheets.z, 1.0f);

                const float32 gain = OceanSurfaceDetail::EvaluateGustMultiplier(sheets, params);
                ASSERT_TRUE(std::isfinite(gain));
                EXPECT_GE(gain, params.GustBaseGain);
                EXPECT_LE(gain, params.GustPeakGain);
                minObserved = std::min(minObserved, gain);
                maxObserved = std::max(maxObserved, gain);
            }
        }
    }

    EXPECT_GT(maxObserved - minObserved, 0.2f);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::EvaluateGustMultiplier(Mathematics::Vector3(0.0f, 0.0f, 0.0f), params),
                    params.GustBaseGain);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::EvaluateGustMultiplier(Mathematics::Vector3(1.0f, 1.0f, 1.0f), params),
                    params.GustPeakGain);

    OceanSurfaceDetailParams swapped = params;
    swapped.GustBaseGain = 1.4f;
    swapped.GustPeakGain = 0.6f;
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::EvaluateGustMultiplier(Mathematics::Vector3(0.0f, 0.0f, 0.0f), swapped),
                    0.6f);
    EXPECT_FLOAT_EQ(OceanSurfaceDetail::EvaluateGustMultiplier(Mathematics::Vector3(1.0f, 1.0f, 1.0f), swapped),
                    1.4f);
}

} // namespace
} // namespace GameEngine::Ocean
