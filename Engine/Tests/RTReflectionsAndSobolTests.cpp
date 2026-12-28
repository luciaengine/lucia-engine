#include "Rendering/RayTracing/RTReflectionsSettings.h"

#include "SssrShaderSource.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;

namespace
{

constexpr uint32 kStratifiedGridSide = 16u;
constexpr uint32 kStratifiedSampleCount = kStratifiedGridSide * kStratifiedGridSide;

} // namespace

TEST(RTReflectionsAndSobolTests, OwenSobolIsDeterministicBoundedAndDecorrelatedAcrossSeeds)
{
    constexpr uint32 kSeedA = 1337u;
    constexpr uint32 kSeedB = 424242u;
    uint32 differingSamples = 0u;

    for (uint32 sampleIndex = 0u; sampleIndex < kStratifiedSampleCount; ++sampleIndex)
    {
        const Mathematics::Vector2 first = Rendering::SampleOwenSobol2D(sampleIndex, kSeedA);
        const Mathematics::Vector2 repeat = Rendering::SampleOwenSobol2D(sampleIndex, kSeedA);
        const Mathematics::Vector2 other = Rendering::SampleOwenSobol2D(sampleIndex, kSeedB);

        EXPECT_EQ(first.x, repeat.x);
        EXPECT_EQ(first.y, repeat.y);
        EXPECT_GE(first.x, 0.0f);
        EXPECT_LT(first.x, 1.0f);
        EXPECT_GE(first.y, 0.0f);
        EXPECT_LT(first.y, 1.0f);
        EXPECT_TRUE(std::isfinite(first.x));
        EXPECT_TRUE(std::isfinite(first.y));

        if (std::abs(first.x - other.x) > 1.0e-5f || std::abs(first.y - other.y) > 1.0e-5f)
        {
            ++differingSamples;
        }
    }

    EXPECT_GT(differingSamples, kStratifiedSampleCount - 4u);
}

TEST(RTReflectionsAndSobolTests, OwenSobolStratifies256SamplesExactlyOn16x16Grid)
{
    for (uint32 seed : {0u, 17u, 0x9e3779b9u})
    {
        std::vector<uint32> cellCounts(kStratifiedSampleCount, 0u);
        for (uint32 sampleIndex = 0u; sampleIndex < kStratifiedSampleCount; ++sampleIndex)
        {
            const Mathematics::Vector2 sample = Rendering::SampleOwenSobol2D(sampleIndex, seed);
            ASSERT_GE(sample.x, 0.0f);
            ASSERT_LT(sample.x, 1.0f);
            ASSERT_GE(sample.y, 0.0f);
            ASSERT_LT(sample.y, 1.0f);

            const uint32 cellX = std::min(static_cast<uint32>(sample.x * kStratifiedGridSide), kStratifiedGridSide - 1u);
            const uint32 cellY = std::min(static_cast<uint32>(sample.y * kStratifiedGridSide), kStratifiedGridSide - 1u);
            ++cellCounts[cellY * kStratifiedGridSide + cellX];
        }

        uint32 occupiedCells = 0u;
        for (uint32 count : cellCounts)
        {
            if (count == 1u)
            {
                ++occupiedCells;
            }
        }
        EXPECT_EQ(occupiedCells, kStratifiedSampleCount) << "seed=" << seed;
    }
}

TEST(RTReflectionsAndSobolTests, AdaptiveRayCountRespectsBoundsRoughnessAndEdges)
{
    Rendering::RTReflectionsAdaptiveConfig config{};
    config.MinSamples = 1u;
    config.MaxSamples = 4u;
    config.LowRoughnessThreshold = 0.08f;
    config.HighRoughnessThreshold = 0.45f;
    config.EdgeBoostThreshold = 0.25f;

    const uint32 mirrorCount = Rendering::SelectAdaptiveReflectionRayCount(0.02f, 0.0f, 1u, config);
    const uint32 midCount = Rendering::SelectAdaptiveReflectionRayCount(0.265f, 0.0f, 1u, config);
    const uint32 roughCount = Rendering::SelectAdaptiveReflectionRayCount(0.60f, 0.0f, 1u, config);
    const uint32 edgeCount = Rendering::SelectAdaptiveReflectionRayCount(0.20f, 0.90f, 1u, config);
    const uint32 flatCount = Rendering::SelectAdaptiveReflectionRayCount(0.20f, 0.0f, 1u, config);
    const uint32 cappedCount = Rendering::SelectAdaptiveReflectionRayCount(0.95f, 1.0f, 8u, config);
    const uint32 mirrorWithHighFrame = Rendering::SelectAdaptiveReflectionRayCount(0.02f, 0.0f, 4u, config);

    EXPECT_EQ(mirrorCount, 1u);
    EXPECT_EQ(mirrorWithHighFrame, 1u);
    EXPECT_GE(midCount, mirrorCount);
    EXPECT_LE(midCount, roughCount);
    EXPECT_EQ(roughCount, 4u);
    EXPECT_GE(edgeCount, flatCount);
    EXPECT_EQ(cappedCount, 4u);

    const uint32 nanCount = Rendering::SelectAdaptiveReflectionRayCount(
        std::numeric_limits<float32>::quiet_NaN(), 0.5f, 2u, config);
    EXPECT_GE(nanCount, config.MinSamples);
    EXPECT_LE(nanCount, config.MaxSamples);
}

TEST(RTReflectionsAndSobolTests, ScreenFirstHitReuseEnforcesValidityConfidenceAndRoughness)
{
    EXPECT_TRUE(Rendering::CanReuseScreenSpaceHit(true, 0.85f, 0.5f, 0.2f, 0.6f));
    EXPECT_TRUE(Rendering::CanReuseScreenSpaceHit(true, 0.5f, 0.5f, 0.6f, 0.6f));
    EXPECT_FALSE(Rendering::CanReuseScreenSpaceHit(false, 1.0f, 0.5f, 0.1f, 0.6f));
    EXPECT_FALSE(Rendering::CanReuseScreenSpaceHit(true, 0.49f, 0.5f, 0.1f, 0.6f));
    EXPECT_FALSE(Rendering::CanReuseScreenSpaceHit(true, 0.95f, 0.5f, 0.61f, 0.6f));
    EXPECT_FALSE(Rendering::CanReuseScreenSpaceHit(true, 0.0f, 0.0f, 0.1f, 0.6f));
    EXPECT_FALSE(Rendering::CanReuseScreenSpaceHit(
        true, std::numeric_limits<float32>::quiet_NaN(), 0.5f, 0.1f, 0.6f));
}

TEST(RTReflectionsAndSobolTests, DielectricMultiScatterCompensationConservesEnergy)
{
    const float32 smoothFactor = Rendering::EvaluateDielectricMultiScatterAlbedo(0.04f, 0.6f, 0.0f);
    const float32 unitAlbedoFactor = Rendering::EvaluateDielectricMultiScatterAlbedo(0.04f, 1.0f, 0.9f);
    const float32 midRoughFactor = Rendering::EvaluateDielectricMultiScatterAlbedo(0.04f, 0.5f, 0.5f);
    const float32 highRoughFactor = Rendering::EvaluateDielectricMultiScatterAlbedo(0.04f, 0.5f, 1.0f);
    const float32 lowAlbedoFactor = Rendering::EvaluateDielectricMultiScatterAlbedo(0.04f, 0.2f, 1.0f);
    const float32 nanFactor = Rendering::EvaluateDielectricMultiScatterAlbedo(
        std::numeric_limits<float32>::quiet_NaN(), 0.5f, 0.8f);

    EXPECT_NEAR(smoothFactor, 1.0f, 1.0e-5f);
    EXPECT_NEAR(unitAlbedoFactor, 1.0f, 1.0e-5f);
    EXPECT_NEAR(nanFactor, 1.0f, 1.0e-5f);

    EXPECT_GE(midRoughFactor, smoothFactor);
    EXPECT_GE(highRoughFactor, midRoughFactor);
    EXPECT_GT(highRoughFactor, 1.0f);
    EXPECT_GT(lowAlbedoFactor, highRoughFactor);

    for (float32 rough : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
    {
        for (float32 albedo : {0.05f, 0.2f, 0.5f, 0.85f, 1.0f})
        {
            const float32 factor = Rendering::EvaluateDielectricMultiScatterAlbedo(0.04f, albedo, rough);
            EXPECT_TRUE(std::isfinite(factor));
            EXPECT_GE(factor, 1.0f);
            EXPECT_LE(albedo * factor, 1.0001f);
        }
    }
}

TEST(RTReflectionsAndSobolTests, ShadersWireOwenSobolAndPreservePushConstants)
{
    const std::string owenSobol = GE::Tests::ReadSssrShaderSource("Includes/owen_sobol.glsl");
    const std::string rtTrace = GE::Tests::ReadSssrShaderSource("ScreenSpaceReflections/rt_reflections_trace.comp");
    const std::string pathCore = GE::Tests::ReadSssrShaderSource("Includes/path_trace_core.glsl");
    const std::string sssrNode = GE::Tests::ReadSssrNodeSource();

    ASSERT_FALSE(owenSobol.empty());
    ASSERT_FALSE(rtTrace.empty());
    ASSERT_FALSE(pathCore.empty());
    ASSERT_FALSE(sssrNode.empty());

    EXPECT_NE(owenSobol.find("GE_LaineKarrasPermutation"), std::string::npos);
    EXPECT_NE(owenSobol.find("GE_SampleOwenSobol2D"), std::string::npos);

    EXPECT_NE(rtTrace.find("#include \"Includes/owen_sobol.glsl\""), std::string::npos);
    EXPECT_NE(rtTrace.find("GE_SampleOwenSobol2D"), std::string::npos);
    EXPECT_NE(rtTrace.find("GE_CanReuseScreenSpaceHit"), std::string::npos);
    EXPECT_NE(rtTrace.find("GE_SelectAdaptiveReflectionSampleCount"), std::string::npos);

    EXPECT_NE(pathCore.find("#include \"Includes/owen_sobol.glsl\""), std::string::npos);
    EXPECT_NE(pathCore.find("PtDielectricMultiScatterCompensation"), std::string::npos);

    EXPECT_NE(sssrNode.find("static_assert(sizeof(RtReflectPushConstantsCPU) == 64u"), std::string::npos);
}
