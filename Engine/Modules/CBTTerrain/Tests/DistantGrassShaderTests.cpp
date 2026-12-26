// Behavioural and contract tests for the screen-density-locked distant grass surface shader
// (Includes/terrain_distant_grass.glsl). Compiles the shipped GLSL math block verbatim through
// GlslShim.h so every invariant executes the exact shader code.

#include <gtest/gtest.h>

#include "GlslShim.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace GameEngine::GlslShim::Shader
{
// Mirror of Includes/integer_hash.glsl (PCG RXS-M-XS) for host execution.
uint GE_HashU32(uint key)
{
    uint state = key * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float GE_HashUnit(uint key)
{
    return static_cast<float>(GE_HashU32(key) >> 8u) / 16777216.0f;
}

#include "DistantGrassExtracted.h"
} // namespace GameEngine::GlslShim::Shader

namespace
{
using GameEngine::GlslShim::vec2;
using GameEngine::GlslShim::vec3;
namespace Shader = GameEngine::GlslShim::Shader;

std::string ReadText(const std::filesystem::path& path)
{
    std::ifstream file(path);
    if (!file.good())
        return {};
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

TEST(DistantGrassShader, OctaveScaleClampsToMinimumPixelFloor)
{
    constexpr float kBladeWidth = 0.025f;
    for (float footprint : {0.001f, 0.02f, 0.08f, 0.25f, 1.0f, 4.0f, 16.0f})
    {
        const auto octave = Shader::DistantGrassSelectOctave(footprint, kBladeWidth);
        const float scale0 = octave.Scale0;
        const float baseCell = octave.BaseCell;
        const float octBlend = octave.OctBlend;
        const float scale1 = scale0 * 2.0f;
        const float requiredMin = std::max(baseCell, footprint * Shader::kDistantGrassMinPixels);
        EXPECT_GE(scale0, requiredMin * 0.5f - 1e-5f) << "footprint=" << footprint;
        EXPECT_GE(scale1, requiredMin - 1e-5f) << "footprint=" << footprint;
        EXPECT_GE(octBlend, 0.0f);
        EXPECT_LE(octBlend, 1.0f);
    }
}

TEST(DistantGrassShader, OctaveBlendIsContinuousAcrossPowerOfTwoBoundaries)
{
    const vec2 worldPos{123.4f, -87.2f};
    constexpr float kBladeWidth = 0.02f;

    float prevTip = Shader::DistantGrassSampleField(worldPos, 0.08f, kBladeWidth).BladeTip;
    float maxJump = 0.0f;
    for (int step = 1; step <= 240; ++step)
    {
        const float footprint = 0.08f * std::pow(2.0f, static_cast<float>(step) / 40.0f);
        const auto field = Shader::DistantGrassSampleField(worldPos, footprint, kBladeWidth);
        EXPECT_TRUE(std::isfinite(field.BladeTip));
        EXPECT_TRUE(std::isfinite(field.Clump));
        EXPECT_GE(field.BladeTip, 0.0f);
        EXPECT_LE(field.BladeTip, 1.0f);
        maxJump = std::max(maxJump, std::fabs(field.BladeTip - prevTip));
        prevTip = field.BladeTip;
    }
    EXPECT_LT(maxJump, 0.25f) << "Octave transition jumped sharply across a power-of-2 boundary";
}

TEST(DistantGrassShader, HandoffTransitionsSmoothlyAndPersistsToHorizon)
{
    constexpr float kRange = 80.0f;
    constexpr float kBladeHeight = 0.35f;

    EXPECT_FLOAT_EQ(Shader::DistantGrassHandoffWeight(0.0f, kRange, kBladeHeight, 0.5f), 0.0f);
    EXPECT_FLOAT_EQ(Shader::DistantGrassHandoffWeight(15.0f, kRange, kBladeHeight, 0.5f), 0.0f);

    float prev = 0.0f;
    for (int d = 20; d <= 120; ++d)
    {
        const float w = Shader::DistantGrassHandoffWeight(static_cast<float>(d), kRange, kBladeHeight, 0.5f);
        EXPECT_GE(w, prev - 1e-6f) << "dist=" << d;
        EXPECT_GE(w, 0.0f);
        EXPECT_LE(w, 1.0f);
        prev = w;
    }

    EXPECT_FLOAT_EQ(Shader::DistantGrassHandoffWeight(100.0f, kRange, kBladeHeight, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(Shader::DistantGrassHandoffWeight(5000.0f, kRange, kBladeHeight, 0.0f), 1.0f);
    EXPECT_FLOAT_EQ(Shader::DistantGrassHandoffWeight(5000.0f, kRange, kBladeHeight, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(Shader::DistantGrassHandoffWeight(50.0f, 0.0f, kBladeHeight, 0.5f), 0.0f);

    // Clump jitter shifts the transition band organically so the handoff is not a hard ring.
    const float wLow = Shader::DistantGrassHandoffWeight(48.0f, kRange, kBladeHeight, 0.0f);
    const float wHigh = Shader::DistantGrassHandoffWeight(48.0f, kRange, kBladeHeight, 1.0f);
    EXPECT_GT(wLow, wHigh);
}

TEST(DistantGrassShader, FarFieldAttenuatesHighContrastVarianceToPreventSpots)
{
    constexpr float kBladeWidth = 0.024f;
    float nearMin = 1.0f, nearMax = 0.0f;
    float farMin = 1.0f, farMax = 0.0f;
    for (int i = 0; i < 64; ++i)
    {
        const vec2 p{10.0f + static_cast<float>(i) * 0.73f, -25.0f + static_cast<float>(i) * 1.19f};
        const float nearVal = Shader::DistantGrassSampleField(p, 0.05f, kBladeWidth).BladeTip;
        const float farVal = Shader::DistantGrassSampleField(p, 2.5f, kBladeWidth).BladeTip;
        nearMin = std::min(nearMin, nearVal);
        nearMax = std::max(nearMax, nearVal);
        farMin = std::min(farMin, farVal);
        farMax = std::max(farMax, farVal);
    }
    EXPECT_GT(nearMax - nearMin, 0.45f);
    EXPECT_LT(farMax - farMin, (nearMax - nearMin) * 0.5f);
}

TEST(DistantGrassShader, WindGustIsStaticAtZeroStrengthAndAnimatedWhenEnabled)
{
    const vec2 pos{42.0f, -18.5f};
    const float stillA = Shader::DistantGrassWindGust(pos, 0.5f, 1.2f, 0.08f, 0.0f, 3.0f, 0.0f);
    const float stillB = Shader::DistantGrassWindGust(pos, 0.5f, 1.2f, 0.08f, 0.0f, 3.0f, 17.5f);
    EXPECT_FLOAT_EQ(stillA, 0.5f);
    EXPECT_FLOAT_EQ(stillB, 0.5f);

    const float wave0 = Shader::DistantGrassWindGust(pos, 0.5f, 1.2f, 0.08f, 1.0f, 3.0f, 0.0f);
    const float wave1 = Shader::DistantGrassWindGust(pos, 0.5f, 1.2f, 0.08f, 1.0f, 3.0f, 4.0f);
    EXPECT_GE(wave0, 0.0f);
    EXPECT_LE(wave0, 1.0f);
    EXPECT_GE(wave1, 0.0f);
    EXPECT_LE(wave1, 1.0f);
    EXPECT_GT(std::fabs(wave1 - wave0), 0.01f);
}

TEST(DistantGrassShader, BacklightPeaksTowardLowSunAndVanishesWhenOffOrBelowHorizon)
{
    const vec3 viewTowardSun = GameEngine::GlslShim::normalize(vec3{0.0f, 0.10f, -0.99f});
    const vec3 lowSun = GameEngine::GlslShim::normalize(vec3{0.0f, 0.15f, 0.99f});
    const vec3 highSun = GameEngine::GlslShim::normalize(vec3{0.0f, 0.92f, 0.39f});
    const vec3 belowHorizon = GameEngine::GlslShim::normalize(vec3{0.0f, -0.20f, 0.98f});

    EXPECT_FLOAT_EQ(Shader::DistantGrassBacklightFactor(viewTowardSun, lowSun, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(Shader::DistantGrassBacklightFactor(viewTowardSun, belowHorizon, 0.8f), 0.0f);
    // Sun behind camera (dot(-V, L) < 0) gives zero forward scatter.
    EXPECT_FLOAT_EQ(Shader::DistantGrassBacklightFactor(lowSun, lowSun, 0.8f), 0.0f);

    const float lowBacklit = Shader::DistantGrassBacklightFactor(viewTowardSun, lowSun, 0.8f);
    const float highBacklit = Shader::DistantGrassBacklightFactor(viewTowardSun, highSun, 0.8f);
    EXPECT_GT(lowBacklit, 0.5f);
    EXPECT_GT(lowBacklit, highBacklit);
}

TEST(DistantGrassShader, CbtSurfaceWiresDistantGrassBeyondGrassRangeInRelativeFrame)
{
#if defined(CBT_SHADER_SOURCE_DIR)
    const std::string src = ReadText(std::filesystem::path(CBT_SHADER_SOURCE_DIR) / "cbt_surface.glsl");
    ASSERT_FALSE(src.empty());
    EXPECT_NE(src.find("Includes/terrain_distant_grass.glsl"), std::string::npos);
    EXPECT_NE(src.find("DistantGrassSampleField("), std::string::npos);
    EXPECT_NE(src.find("(tp.GrassEnabled & 65u) == 65u"), std::string::npos);
    EXPECT_NE(src.find("max(tp.GrassRange * 0.12, 4.0)"), std::string::npos);
    EXPECT_EQ(src.find("DistantGrassSampleField(sIn.positionWS.xz, sIn.viewDirWS.xz"), std::string::npos);
    EXPECT_NE(src.find("DistantGrassHandoffWeight("), std::string::npos);
    EXPECT_NE(src.find("DistantGrassWindGust("), std::string::npos);
    EXPECT_NE(src.find("DistantGrassBacklightFactor("), std::string::npos);
    EXPECT_NE(src.find("pixelFootprintWS"), std::string::npos);
    EXPECT_EQ(src.find("fwidth(sIn.positionWS)"), std::string::npos);
#else
    GTEST_SKIP() << "CBT_SHADER_SOURCE_DIR not defined";
#endif
}

TEST(DistantGrassShader, FieldIsAnchoredInWorldSpaceAndHandoffUnclipped)
{
#if defined(RENDERING_SHADER_INCLUDES_DIR)
    const std::string src = ReadText(std::filesystem::path(RENDERING_SHADER_INCLUDES_DIR) / "terrain_distant_grass.glsl");
    ASSERT_FALSE(src.empty());
    EXPECT_EQ(src.find("viewHorizDir"), std::string::npos);
    EXPECT_EQ(src.find("kDistantGrassAlongViewScale"), std::string::npos);
#else
    GTEST_SKIP() << "RENDERING_SHADER_INCLUDES_DIR not defined";
#endif
}

TEST(DistantGrassShader, LawnImpostorUsesStochasticHexTilingWithoutPlainGrid)
{
#if defined(RENDERING_SHADER_INCLUDES_DIR)
    const std::string src = ReadText(std::filesystem::path(RENDERING_SHADER_INCLUDES_DIR) / "terrain_lawn_impostor.glsl");
    ASSERT_FALSE(src.empty());
    EXPECT_NE(src.find("Includes/integer_hash.glsl"), std::string::npos);
    EXPECT_NE(src.find("kLawnHexCellMeters"), std::string::npos);
    EXPECT_NE(src.find("LawnRot90("), std::string::npos);
    EXPECT_NE(src.find("LawnInvRot90("), std::string::npos);
    EXPECT_NE(src.find("GE_HashU32("), std::string::npos);
    EXPECT_EQ(src.find("worldXZ / kLawnTileWorldMeters + trueHoriz"), std::string::npos);
#else
    GTEST_SKIP() << "RENDERING_SHADER_INCLUDES_DIR not defined";
#endif
}

} // namespace
