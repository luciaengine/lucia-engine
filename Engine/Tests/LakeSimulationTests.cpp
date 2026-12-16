#include "Components/Rendering/Lake.h"
#include "Ocean/LakeSimulationMath.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Ocean;

TEST(LakeSimulationTests, SurfaceAtlasIsTileableAndHasVariedSlopesAndFoamCells)
{
    constexpr uint32_t kSize = 256u;
    const std::vector<uint8_t> atlas = GenerateLakeSurfaceAtlas(kSize);
    ASSERT_EQ(atlas.size(), static_cast<size_t>(kSize) * kSize * 4u);

    uint8_t minR = 255, maxR = 0;
    uint8_t minA = 255, maxA = 0;
    double sumR = 0.0;
    double sumG = 0.0;
    for (size_t i = 0; i < static_cast<size_t>(kSize) * kSize; ++i)
    {
        const uint8_t r = atlas[4u * i + 0u];
        const uint8_t g = atlas[4u * i + 1u];
        const uint8_t a = atlas[4u * i + 3u];
        minR = std::min(minR, r);
        maxR = std::max(maxR, r);
        minA = std::min(minA, a);
        maxA = std::max(maxA, a);
        sumR += static_cast<double>(r);
        sumG += static_cast<double>(g);
    }

    // Slope channels should oscillate around neutral ~127.5 with non-trivial variance.
    EXPECT_GT(maxR - minR, 40);
    EXPECT_GT(maxA - minA, 120);
    const double meanR = sumR / static_cast<double>(kSize * kSize);
    const double meanG = sumG / static_cast<double>(kSize * kSize);
    EXPECT_NEAR(meanR, 127.5, 4.0);
    EXPECT_NEAR(meanG, 127.5, 4.0);

    // Opposite borders should match smoothly because heights wrap periodically.
    int maxEdgeJump = 0;
    for (uint32_t y = 0; y < kSize; ++y)
    {
        const uint8_t hLeft = atlas[(static_cast<size_t>(y) * kSize + 0u) * 4u + 2u];
        const uint8_t hRight = atlas[(static_cast<size_t>(y) * kSize + (kSize - 1u)) * 4u + 2u];
        maxEdgeJump = std::max(maxEdgeJump, std::abs(static_cast<int>(hLeft) - static_cast<int>(hRight)));
    }
    EXPECT_LT(maxEdgeJump, 40);
}

TEST(LakeSimulationTests, ClearWaterSpectralAbsorptionAttenuatesRedFastestAndScalesWithClarity)
{
    const Mathematics::Vector3 lakeAbsorption{0.298f, 0.058f, 0.044f};
    const Mathematics::Vector3 tShallow = EvaluateLakeTransmission(0.5f, 0.6f, 0.4f, 1.0f, lakeAbsorption);
    const Mathematics::Vector3 tDeep = EvaluateLakeTransmission(4.0f, 4.8f, 3.2f, 1.0f, lakeAbsorption);

    EXPECT_GT(tShallow.z, tShallow.y);
    EXPECT_GT(tShallow.y, tShallow.x);
    EXPECT_GT(tDeep.z, tDeep.x);
    EXPECT_LT(tDeep.x, tShallow.x);
    EXPECT_LT(tDeep.z, tShallow.z);

    const Mathematics::Vector3 tHighClarity = EvaluateLakeTransmission(4.0f, 4.8f, 3.2f, 2.5f, lakeAbsorption);
    EXPECT_GT(tHighClarity.x, tDeep.x);
    EXPECT_GT(tHighClarity.y, tDeep.y);
    EXPECT_GT(tHighClarity.z, tDeep.z);
}

TEST(LakeSimulationTests, DielectricFresnelMatchesWaterIorAndPolarizingFilterAttenuatesBrewsterGlare)
{
    const float fNormal = EvaluateLakeFresnel(1.0f, false, 2.0f);
    const float fGrazing = EvaluateLakeFresnel(0.05f, false, 2.0f);
    // Air-water IOR 1.333 gives F0 ~= 0.0204 at normal incidence.
    EXPECT_NEAR(fNormal, 0.0204f, 0.002f);
    EXPECT_GT(fGrazing, 0.6f);

    // At Brewster's angle (~53.1 deg -> cos(theta) ~= 0.60), s-polarized light with low s2
    // sees substantially suppressed reflection relative to unpolarized light.
    const float fUnpolBrewster = EvaluateLakeFresnel(0.60f, false, 2.0f, 0.05f);
    const float fPolBrewster = EvaluateLakeFresnel(0.60f, true, 2.0f, 0.05f);
    EXPECT_LT(fPolBrewster, fUnpolBrewster);

    // Shallow zero-path shore fade reduces Fresnel continuously toward 43% of deep value.
    const float fShoreZero = EvaluateLakeFresnel(0.60f, false, 0.0f);
    EXPECT_NEAR(fShoreZero, fUnpolBrewster * 0.43f, 1e-4f);
}

TEST(LakeSimulationTests, WhirlpoolDrawdownPeaksAtCoreAndDecaysMonotonically)
{
    EXPECT_FLOAT_EQ(EvaluateLakeWhirlpoolDrop(0.0f, 2.5f, 1.8f, 0.0f), 0.0f);

    const float d0 = EvaluateLakeWhirlpoolDrop(0.0f, 2.5f, 1.8f, 1.0f);
    const float dMid = EvaluateLakeWhirlpoolDrop(2.5f, 2.5f, 1.8f, 1.0f);
    const float dFar = EvaluateLakeWhirlpoolDrop(12.0f, 2.5f, 1.8f, 1.0f);
    const float dOut = EvaluateLakeWhirlpoolDrop(55.0f, 2.5f, 1.8f, 1.0f);

    EXPECT_NEAR(d0, -1.8f, 1e-3f);
    EXPECT_LT(d0, dMid);
    EXPECT_LT(dMid, dFar);
    EXPECT_FLOAT_EQ(dOut, 0.0f);
}

TEST(LakeSimulationTests, LakeSwellModesDampAtShorelineAndPreserveDefaults)
{
    const float hOpen = EvaluateLakeSwellHeight(2.0f, -3.0f, 1.25f, 0.43f, 1.0f, 1.0f, 1.0f);
    const float hMid = EvaluateLakeSwellHeight(2.0f, -3.0f, 1.25f, 0.43f, 1.0f, 1.0f, 0.5f);
    const float hShore = EvaluateLakeSwellHeight(2.0f, -3.0f, 1.25f, 0.43f, 1.0f, 1.0f, 0.0f);

    EXPECT_NEAR(hMid, hOpen * 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(hShore, 0.0f);

    const Components::LakeSurface defaults{};
    EXPECT_EQ(defaults.Shape, Components::LakeShape::Ellipse);
    EXPECT_GT(defaults.HalfExtents.x, 1.0f);
    EXPECT_GT(defaults.Clarity, 0.1f);
}
