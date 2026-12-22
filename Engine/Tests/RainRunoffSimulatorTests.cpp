#include "Engine/Weather/RainRunoffSimulator.h"

#include <gtest/gtest.h>

#include <cmath>
#include <optional>

namespace
{
using GameEngine::Engine::Weather::ComputeRainOpticalDefocusPx;
using GameEngine::Engine::Weather::RunoffConfig;
using GameEngine::Engine::Weather::RunoffDrop;
using GameEngine::Engine::Weather::RunoffSurfacePatch;
using GameEngine::Engine::Weather::RunoffWeatherInput;
using GameEngine::Engine::Weather::SurfaceRunoffSimulator;
using GameEngine::Mathematics::Vector3;

RunoffSurfacePatch MakeTiltedLeaf(float baseY, float slopeDrop)
{
    RunoffSurfacePatch patch;
    patch.Visibility = 1.0f;
    patch.Surface = [baseY, slopeDrop](float u, float v) -> Vector3
    {
        const float width = 0.08f;
        return Vector3{(u - 0.5f) * width, baseY - slopeDrop * v, 0.22f * v};
    };
    return patch;
}
} // namespace

TEST(SurfaceRunoffSimulatorTests, RoofAtBlocksDirectRainWhileExposedCollects)
{
    RunoffConfig cfg{};
    cfg.Seed = 11u;
    cfg.Capacity = 64u;
    cfg.RoofAt = [](float x, float z) -> std::optional<float>
    {
        if (std::abs(x) < 1.0f && std::abs(z) < 1.0f)
            return 3.0f;
        return std::nullopt;
    };

    SurfaceRunoffSimulator sheltered({MakeTiltedLeaf(1.0f, 0.14f)}, cfg);
    RunoffConfig exposedCfg = cfg;
    exposedCfg.RoofAt = [](float, float) -> std::optional<float> { return std::nullopt; };
    SurfaceRunoffSimulator exposed({MakeTiltedLeaf(1.0f, 0.14f)}, exposedCfg);

    RunoffWeatherInput rain{};
    rain.Rain = 1.0f;
    rain.SurfaceWater = 1.0f;
    for (int i = 0; i < 40; ++i)
    {
        sheltered.Update(rain, 0.1f);
        exposed.Update(rain, 0.1f);
    }

    EXPECT_EQ(sheltered.GetStats().Spawned, 0u);
    EXPECT_GT(exposed.GetStats().Spawned, 0u);
}

TEST(SurfaceRunoffSimulatorTests, DropsSlideCoalesceHangAtEdgeAndDripToGroundAt)
{
    int landedCount = 0;
    RunoffConfig cfg{};
    cfg.Seed = 37u;
    cfg.Capacity = 64u;
    cfg.DirectRain = false;
    cfg.GroundAt = [](float, float) -> std::optional<float> { return 0.0f; };
    cfg.OnImpact = [&](const RunoffDrop&, int surfaceIndex)
    {
        if (surfaceIndex == -1)
            ++landedCount;
    };

    SurfaceRunoffSimulator sim({MakeTiltedLeaf(1.0f, 0.16f)}, cfg);
    RunoffDrop* d0 = sim.AddDrop(0, 0.5f, 0.5f, 0.0022f);
    RunoffDrop* d1 = sim.AddDrop(0, 0.5f, 0.51f, 0.0020f);
    ASSERT_NE(d0, nullptr);
    ASSERT_NE(d1, nullptr);

    RunoffWeatherInput rain{};
    rain.Rain = 1.0f;
    rain.SurfaceWater = 1.0f;
    for (int i = 0; i < 60; ++i)
        sim.Update(rain, 0.05f);

    EXPECT_GT(sim.GetStats().Merged, 0u);
    EXPECT_GT(sim.GetStats().Dripped, 0u);
    EXPECT_GT(sim.GetStats().Landed, 0u);
    EXPECT_EQ(sim.GetStats().Landed, static_cast<uint32_t>(landedCount));
}

TEST(SurfaceRunoffSimulatorTests, WindCouplesBallisticDripDriftAndLowerSurfaceCatch)
{
    int caughtCount = 0;
    RunoffConfig cfg{};
    cfg.Seed = 5u;
    cfg.Capacity = 16u;
    cfg.DirectRain = false;
    cfg.GroundAt = [](float, float) -> std::optional<float> { return 0.0f; };
    cfg.OnImpact = [&](const RunoffDrop&, int surfaceIndex)
    {
        if (surfaceIndex == 1)
            ++caughtCount;
    };

    RunoffSurfacePatch upper = MakeTiltedLeaf(1.0f, 0.12f);
    RunoffSurfacePatch lowerCatcher;
    lowerCatcher.Visibility = 1.0f;
    lowerCatcher.Surface = [](float u, float v) -> Vector3
    {
        // Offset along +X so a drop drifting in positive windX lands on this lower surface.
        return Vector3{0.05f + (u - 0.5f) * 0.45f, 0.45f, -0.1f + 0.6f * v};
    };

    SurfaceRunoffSimulator sim({upper, lowerCatcher}, cfg);
    RunoffDrop* d = sim.AddDrop(0, 0.5f, 0.96f, 0.0032f);
    ASSERT_NE(d, nullptr);

    RunoffWeatherInput windyRain{};
    windyRain.Rain = 1.0f;
    windyRain.SurfaceWater = 1.0f;
    windyRain.WindX = 3.5f;
    windyRain.WindZ = 0.0f;
    for (int i = 0; i < 40; ++i)
        sim.Update(windyRain, 0.05f);

    EXPECT_GT(sim.GetStats().Dripped, 0u);
    EXPECT_GT(sim.GetStats().Caught, 0u);
    EXPECT_EQ(caughtCount, static_cast<int>(sim.GetStats().Caught));
}

TEST(SurfaceRunoffSimulatorTests, OpticalDefocusZeroAtFocusPlaneAndMonotonicOutOfFocus)
{
    const float focalPx = 720.0f;
    const float focusM = 5.0f;
    const float apertureM = 0.025f;
    const float maxRadiusPx = 18.0f;

    EXPECT_NEAR(ComputeRainOpticalDefocusPx(focusM, focusM, apertureM, maxRadiusPx, focalPx), 0.0f, 1e-4f);
    const float near1 = ComputeRainOpticalDefocusPx(3.0f, focusM, apertureM, maxRadiusPx, focalPx);
    const float near2 = ComputeRainOpticalDefocusPx(1.5f, focusM, apertureM, maxRadiusPx, focalPx);
    const float far1 = ComputeRainOpticalDefocusPx(10.0f, focusM, apertureM, maxRadiusPx, focalPx);
    const float far2 = ComputeRainOpticalDefocusPx(30.0f, focusM, apertureM, maxRadiusPx, focalPx);

    EXPECT_GT(near1, 0.0f);
    EXPECT_GT(near2, near1);
    EXPECT_GT(far1, 0.0f);
    EXPECT_GT(far2, far1);
    EXPECT_LE(far2, 2.0f * maxRadiusPx + 1e-3f);
    EXPECT_FLOAT_EQ(ComputeRainOpticalDefocusPx(focusM, focusM, 0.0f, maxRadiusPx, focalPx), 0.0f);
}
