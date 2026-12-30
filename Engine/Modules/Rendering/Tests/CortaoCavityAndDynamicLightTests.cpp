#include "Rendering/Lighting/DynamicLightEffects.h"
#include "Rendering/PostProcess/CavityConfig.h"
#include "Rendering/PostProcess/CortaoConfig.h"

#include <gtest/gtest.h>

using namespace GameEngine::Rendering;
using GameEngine::ColorLinear;
using GameEngine::Mathematics::Vector3;

TEST(CortaoAndCavityTests, CortaoLutAndReverseZUniforms)
{
    const auto packed = Cortao::BuildPackedOccluderLutRg8();
    EXPECT_EQ(packed.size(), Cortao::kLutTotalEntries * 2u);

    Cortao::CortaoSettings s{};
    s.Enabled = true;
    s.Quality = Cortao::CortaoQuality::High;
    const auto highU = Cortao::PackUniforms(s, 2);
    EXPECT_EQ(highU.DiskCount, 16u);
    EXPECT_FLOAT_EQ(highU.ClearFar, ReverseZ::kClearFar);

    const auto lowU = Cortao::PackUniforms(s, 0);
    EXPECT_EQ(lowU.DiskCount, 8u);

    EXPECT_FLOAT_EQ(Cortao::ComposeVisibility(0.6f, 0.6f, Cortao::AoComposeMode::Multiply), 0.36f);
    EXPECT_FLOAT_EQ(Cortao::ComposeVisibility(0.6f, 0.6f, Cortao::AoComposeMode::Minimum), 0.6f);

    CavitySettings cav{};
    cav.Mode = CavityMode::Both;
    cav.ScreenRadiusPx = 1.5f;
    const auto c1080 = PackCavityUniforms(cav, 1080.0f);
    const auto c4k = PackCavityUniforms(cav, 2160.0f);
    EXPECT_NEAR(c4k.ScreenRadiusPx, c1080.ScreenRadiusPx * 2.0f, 1e-4f);
}

TEST(DynamicLightEffectsTests, EffectsPresetsPatternsAndMixedBakeRoundTrip)
{
    using namespace DynamicLighting;
    EXPECT_EQ(GetLightPresets().size(), 23u);
    ASSERT_NE(FindLightPreset("candle"), nullptr);
    ASSERT_NE(FindLightPreset("disco"), nullptr);

    LightEffectParams p{};
    p.Speed = 1.0f;
    p.Minimum = 0.2f;
    const float v1 = EvaluateLightEffect(LightEffect::Candle, p, 123u, 1.5);
    const float v2 = EvaluateLightEffect(LightEffect::Candle, p, 123u, 1.5);
    EXPECT_FLOAT_EQ(v1, v2);
    EXPECT_GE(v1, 0.2f);
    EXPECT_LE(v1, 1.0f);

    LightPatternFrame frame{Vector3(0, 0, 0), Vector3(0, 0, 1), Vector3(0, 1, 0), 10.0f};
    const float pat = EvaluateLightPattern(LightPattern::Caustics, 1.0f, 1.0f, 2.0f, frame, Vector3(1, 0, 2));
    EXPECT_GE(pat, 0.0f);
    EXPECT_LE(pat, 1.0f);

    const auto lit = BakeMixedLightSample(
        1, 0, Vector3(0, 4, 0), Vector3(0, 0, 0), Vector3(0, 1, 0),
        ColorLinear{0.8f, 0.8f, 0.8f, 1.0f},
        [](const Vector3&, const Vector3&, float) { return false; });
    EXPECT_FLOAT_EQ(lit.ShadowMask, 1.0f);
    EXPECT_GT(lit.BounceRadiance.r, 0.0f);

    const auto shadowed = BakeMixedLightSample(
        1, 1, Vector3(0, 4, 0), Vector3(0, 0, 0), Vector3(0, 1, 0),
        ColorLinear{0.8f, 0.8f, 0.8f, 1.0f},
        [](const Vector3&, const Vector3&, float) { return true; });
    EXPECT_FLOAT_EQ(shadowed.ShadowMask, 0.0f);
    EXPECT_FLOAT_EQ(shadowed.BounceRadiance.r, 0.0f);

    MixedLightBakeData bake{};
    bake.SceneStateHash = 0xCAFEBABEULL;
    bake.LightCount = 1;
    bake.Samples = {lit, shadowed};

    MixedLightBakeData loaded{};
    ASSERT_TRUE(MixedLightBakeData::DeserializeBinary(bake.SerializeBinary(), loaded));
    EXPECT_FALSE(loaded.IsStale(0xCAFEBABEULL));
    EXPECT_TRUE(loaded.IsStale(0xDEADULL));
    ASSERT_EQ(loaded.Samples.size(), 2u);
}
