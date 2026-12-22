#include <gtest/gtest.h>

#include "Engine/Rendering/RaindropFxSimulator.h"

#include <cmath>
#include <vector>

using GameEngine::Engine::Renderer::CameraLensMotionInput;
using GameEngine::Engine::Renderer::RaindropFxParticle;
using GameEngine::Engine::Renderer::RaindropFxSimulator;

TEST(RaindropFxSimulatorTests, WindowModeDropsCollideMergeConservingMomentumAndWipeMist)
{
    RaindropFxSimulator sim;
    sim.Seed(42u);

    RaindropFxParticle a{};
    a.Position = {0.50f, 0.50f};
    a.Velocity = {0.02f, 0.15f};
    a.Mass = 0.0009f; // r = 0.03
    a.Id = 1u;

    RaindropFxParticle b{};
    b.Position = {0.51f, 0.50f};
    b.Velocity = {-0.01f, 0.05f};
    b.Mass = 0.0004f; // r = 0.02
    b.Id = 2u;

    const float expectedMass = a.Mass + b.Mass;
    const float expectedPx = a.Mass * a.Velocity.x + b.Mass * b.Velocity.x;
    const float expectedPy = a.Mass * a.Velocity.y + b.Mass * b.Velocity.y;

    sim.AddParticle(a);
    sim.AddParticle(b);
    sim.ResolveWindowCollisions();

    int alive = 0;
    RaindropFxParticle merged{};
    for (const auto& p : sim.Particles())
    {
        if (!p.Destroyed)
        {
            merged = p;
            ++alive;
        }
    }
    ASSERT_EQ(alive, 1);
    EXPECT_NEAR(merged.Mass, expectedMass, 1e-7f);
    EXPECT_NEAR(merged.Mass * merged.Velocity.x, expectedPx, 1e-7f);
    EXPECT_NEAR(merged.Mass * merged.Velocity.y, expectedPy, 1e-7f);

    std::vector<uint8_t> field;
    sim.BakeWindowFieldRGBA8(field, 64u, 64u, 1.0f / 60.0f);
    ASSERT_EQ(field.size(), size_t(64u * 64u * 4u));

    bool hasNonNeutralNormal = false;
    bool hasLiquid = false;
    bool wipedMist = false;
    for (size_t i = 0u; i < 64u * 64u; ++i)
    {
        const uint8_t r = field[i * 4u + 0u];
        const uint8_t g = field[i * 4u + 1u];
        const uint8_t liquid = field[i * 4u + 2u];
        const uint8_t mist = field[i * 4u + 3u];
        if (r != 128u || g != 128u)
            hasNonNeutralNormal = true;
        if (liquid > 0u)
            hasLiquid = true;
        if (mist < 180u)
            wipedMist = true;
    }
    EXPECT_TRUE(hasNonNeutralNormal);
    EXPECT_TRUE(hasLiquid);
    EXPECT_TRUE(wipedMist);
}

TEST(RaindropFxSimulatorTests, CameraLensGravityRotatesWithCameraRoll)
{
    RaindropFxSimulator sim;
    sim.Seed(101u);

    RaindropFxParticle d{};
    d.Position = {0.8f, 0.5f};
    d.LastTrailPos = d.Position;
    d.Mass = 0.0009f;
    d.Resistance = 0.0f;
    d.NextRandomTime = 100.0f;
    d.Id = 1u;
    sim.AddParticle(d);

    CameraLensMotionInput in{};
    in.GravityScreen = {1.0f, 0.0f}; // 90 deg rolled camera: world down points +X on screen.
    in.PitchUp = 0.0f;
    in.Intensity = 0.0f;
    in.AspectRatio = 16.0f / 9.0f;

    for (int i = 0; i < 20; ++i)
        sim.StepCameraLens(1.0f / 60.0f, in);

    ASSERT_GE(sim.Particles().size(), 1u);
    ASSERT_EQ(sim.Particles()[0].Id, 1u);
    EXPECT_GT(sim.Particles()[0].Velocity.x, 0.05f);
    EXPECT_LT(std::abs(sim.Particles()[0].Velocity.y), 0.03f);
    EXPECT_GT(sim.Particles()[0].Position.x, 0.8f);
    for (size_t i = 1u; i < sim.Particles().size(); ++i)
        EXPECT_TRUE(sim.Particles()[i].IsTrail);
}

TEST(RaindropFxSimulatorTests, CameraLensPitchControlsRainExposure)
{
    auto countAfter = [](float pitchUp) -> size_t
    {
        RaindropFxSimulator sim;
        sim.Seed(77u);
        CameraLensMotionInput in{};
        in.PitchUp = pitchUp;
        in.Intensity = 0.8f;
        in.AspectRatio = 16.0f / 9.0f;
        for (int i = 0; i < 45; ++i)
            sim.StepCameraLens(1.0f / 60.0f, in);
        return sim.Particles().size();
    };

    const size_t lookingUp = countAfter(0.9f);
    const size_t level = countAfter(0.0f);
    const size_t lookingDown = countAfter(-0.9f);
    EXPECT_GT(lookingUp, level * 2u);
    EXPECT_GT(lookingUp, lookingDown * 3u);
}

TEST(RaindropFxSimulatorTests, CameraLensForwardMotionPushesDropsRadiallyOutward)
{
    RaindropFxSimulator sim;
    sim.Seed(55u);
    const float aspect = 16.0f / 9.0f;
    const float cx = aspect * 0.5f;
    const float cy = 0.5f;

    const float offsets[4][2] = {{0.25f, 0.0f}, {-0.25f, 0.0f}, {0.0f, 0.2f}, {0.0f, -0.2f}};
    for (int i = 0; i < 4; ++i)
    {
        RaindropFxParticle d{};
        d.Position = {cx + offsets[i][0], cy + offsets[i][1]};
        d.LastTrailPos = d.Position;
        d.Mass = 0.0009f;
        d.Resistance = 0.0f;
        d.Shifting = 0.0f;
        d.NextRandomTime = 100.0f;
        d.Id = static_cast<uint32_t>(i + 1);
        sim.AddParticle(d);
    }

    CameraLensMotionInput in{};
    in.GravityScreen = {0.0f, 0.0f};
    in.ForwardSpeed = 20.0f;
    in.Intensity = 0.0f;
    in.AspectRatio = aspect;

    for (int i = 0; i < 15; ++i)
        sim.StepCameraLens(1.0f / 60.0f, in);

    ASSERT_GE(sim.Particles().size(), 4u);
    for (int i = 0; i < 4; ++i)
    {
        const auto& p = sim.Particles()[i];
        EXPECT_EQ(p.Id, static_cast<uint32_t>(i + 1));
        const float dotOut = (p.Position.x - cx) * offsets[i][0] + (p.Position.y - cy) * offsets[i][1];
        const float initialDot = offsets[i][0] * offsets[i][0] + offsets[i][1] * offsets[i][1];
        EXPECT_GT(dotOut, initialDot);
    }
    for (size_t i = 4u; i < sim.Particles().size(); ++i)
        EXPECT_TRUE(sim.Particles()[i].IsTrail);
}

TEST(RaindropFxSimulatorTests, CameraLensRotationalWhipDeflectsDroplets)
{
    RaindropFxSimulator sim;
    sim.Seed(99u);

    RaindropFxParticle d{};
    d.Position = {0.8f, 0.5f};
    d.LastTrailPos = d.Position;
    d.Mass = 0.0009f;
    d.Resistance = 0.0f;
    d.Shifting = 0.0f;
    d.NextRandomTime = 100.0f;
    d.Id = 1u;
    sim.AddParticle(d);

    CameraLensMotionInput in{};
    in.GravityScreen = {0.0f, 0.0f};
    in.RotationalKick = {8.0f, 0.0f};
    in.Intensity = 0.0f;
    in.AspectRatio = 16.0f / 9.0f;

    sim.StepCameraLens(1.0f / 60.0f, in);
    ASSERT_EQ(sim.Particles().size(), 1u);
    EXPECT_GT(sim.Particles()[0].Velocity.x, 0.05f);
}

TEST(RaindropFxSimulatorTests, CameraLensRotationBreaksStictionAndSlidesMediumDrops)
{
    RaindropFxSimulator sim;
    sim.Seed(404u);

    RaindropFxParticle d{};
    d.Position = {0.8f, 0.5f};
    d.LastTrailPos = d.Position;
    d.Mass = 0.007f * 0.007f;
    d.Resistance = 0.0006f; // High enough to keep the drop stuck without rotational stiction break.
    d.Shifting = 0.0f;
    d.NextRandomTime = 100.0f;
    d.Id = 1u;
    sim.AddParticle(d);

    CameraLensMotionInput in{};
    in.GravityScreen = {0.0f, 0.0f};
    in.RotationalKick = {-4.0f, 0.0f};
    in.Intensity = 0.0f;
    in.AspectRatio = 16.0f / 9.0f;

    for (int i = 0; i < 15; ++i)
        sim.StepCameraLens(1.0f / 60.0f, in);

    ASSERT_GE(sim.Particles().size(), 1u);
    ASSERT_EQ(sim.Particles()[0].Id, 1u);
    EXPECT_LT(sim.Particles()[0].Velocity.x, -0.10f);
    EXPECT_LT(sim.Particles()[0].Position.x, 0.78f);
}

TEST(RaindropFxSimulatorTests, CameraLensOpticalScaleRespondsToFocalLengthAndFilmSize)
{
    using GameEngine::Engine::Renderer::ComputeCameraLensRainOpticalScale;

    const float base = ComputeCameraLensRainOpticalScale(20.7846f, 24.0f);
    EXPECT_NEAR(base, 1.0f, 1e-3f);

    const float tele = ComputeCameraLensRainOpticalScale(85.0f, 24.0f);
    const float wide = ComputeCameraLensRainOpticalScale(16.0f, 24.0f);
    const float ultraWide10 = ComputeCameraLensRainOpticalScale(10.0f, 24.0f);
    const float ultraWide8 = ComputeCameraLensRainOpticalScale(8.0f, 24.0f);
    EXPECT_GT(tele, base);
    EXPECT_LT(wide, base);
    EXPECT_GT(ultraWide10, wide);
    EXPECT_GT(ultraWide8, base);

    const float largeFilm = ComputeCameraLensRainOpticalScale(35.0f, 48.0f);
    const float fullFrame = ComputeCameraLensRainOpticalScale(35.0f, 24.0f);
    const float cropFilm = ComputeCameraLensRainOpticalScale(35.0f, 12.0f);
    EXPECT_LT(largeFilm, fullFrame);
    EXPECT_GT(cropFilm, fullFrame);

    RaindropFxSimulator sim;
    sim.Seed(505u);
    RaindropFxParticle d{};
    d.Position = {0.8f, 0.5f};
    d.LastTrailPos = d.Position;
    d.Mass = 0.006f * 0.006f;
    d.Resistance = 1.0f;
    d.NextRandomTime = 100.0f;
    d.Id = 1u;
    sim.AddParticle(d);

    CameraLensMotionInput in{};
    in.GravityScreen = {0.0f, 0.0f};
    in.Intensity = 0.0f;
    in.AspectRatio = 16.0f / 9.0f;

    std::vector<GameEngine::Engine::Renderer::GpuLensRaindrop> gpuBase;
    std::vector<GameEngine::Engine::Renderer::GpuLensRaindrop> gpuTele;

    in.OpticalScale = 1.0f;
    sim.StepCameraLens(1.0f / 60.0f, in);
    sim.PackGpuLensDrops(gpuBase, 4u);
    ASSERT_EQ(gpuBase.size(), 1u);

    in.OpticalScale = tele;
    sim.StepCameraLens(1.0f / 60.0f, in);
    sim.PackGpuLensDrops(gpuTele, 4u);
    ASSERT_EQ(gpuTele.size(), 1u);
    EXPECT_GT(gpuTele[0].RadiusX, gpuBase[0].RadiusX * 1.5f);
    EXPECT_GT(gpuTele[0].RadiusY, gpuBase[0].RadiusY * 1.5f);

    // Turning the toggle off restores OpticalScale = 1.0f immediately.
    in.OpticalScale = 1.0f;
    sim.StepCameraLens(1.0f / 60.0f, in);
    sim.PackGpuLensDrops(gpuBase, 4u);
    ASSERT_EQ(gpuBase.size(), 1u);
    EXPECT_LT(gpuBase[0].RadiusX, gpuTele[0].RadiusX * 0.7f);
}

TEST(RaindropFxSimulatorTests, CameraLensUpsideDownGravityAcceleratesAndOrientsUpward)
{
    RaindropFxSimulator sim;
    sim.Seed(123u);

    RaindropFxParticle d{};
    d.Position = {0.8f, 0.5f};
    d.LastTrailPos = d.Position;
    d.Mass = 0.0009f;
    d.Resistance = 0.0f;
    d.Shifting = 0.0f;
    d.NextRandomTime = 100.0f;
    d.Id = 1u;
    sim.AddParticle(d);

    CameraLensMotionInput in{};
    in.GravityScreen = {0.0f, -1.0f}; // Upside-down camera: world down points -Y on screen.
    in.PitchUp = 0.0f;
    in.Intensity = 0.0f;
    in.AspectRatio = 16.0f / 9.0f;

    // Step once to verify stationary drop sag direction before velocity exceeds 0.015.
    sim.StepCameraLens(1.0f / 60.0f, in);
    std::vector<GameEngine::Engine::Renderer::GpuLensRaindrop> gpuDrops;
    sim.PackGpuLensDrops(gpuDrops, 8u);
    ASSERT_EQ(gpuDrops.size(), 1u);
    EXPECT_NEAR(gpuDrops[0].DirX, 0.0f, 1e-4f);
    EXPECT_NEAR(gpuDrops[0].DirY, -1.0f, 1e-4f);

    for (int i = 0; i < 20; ++i)
        sim.StepCameraLens(1.0f / 60.0f, in);
    ASSERT_GE(sim.Particles().size(), 1u);
    ASSERT_EQ(sim.Particles()[0].Id, 1u);
    EXPECT_LT(sim.Particles()[0].Velocity.y, -0.05f);
    EXPECT_LT(sim.Particles()[0].Position.y, 0.5f);
    for (size_t i = 1u; i < sim.Particles().size(); ++i)
        EXPECT_TRUE(sim.Particles()[i].IsTrail);
}

TEST(RaindropFxSimulatorTests, CameraLensLookingUpSpawnsRadialImpactSplashes)
{
    auto countSplashes = [](float pitchUp, float gravY) -> size_t
    {
        RaindropFxSimulator sim;
        sim.Seed(303u);
        CameraLensMotionInput in{};
        in.PitchUp = pitchUp;
        in.Intensity = 0.9f;
        in.GravityScreen = {0.0f, gravY};
        in.AspectRatio = 16.0f / 9.0f;
        for (int i = 0; i < 40; ++i)
            sim.StepCameraLens(1.0f / 60.0f, in);
        size_t count = 0u;
        for (const auto& p : sim.Particles())
        {
            if (p.IsTrail)
                ++count;
        }
        return count;
    };

    EXPECT_GT(countSplashes(0.9f, 0.2f), 10u);
    EXPECT_EQ(countSplashes(0.0f, 0.0f), 0u);
}

TEST(RaindropFxSimulatorTests, LensRainDefocusIncreasesWithFocalLengthAndWiderAperture)
{
    using GameEngine::Engine::Renderer::ComputeCameraLensRainDefocus;

    EXPECT_NEAR(ComputeCameraLensRainDefocus(20.7846f, 24.0f, 16.0f), 0.0f, 1e-4f);

    const float d35 = ComputeCameraLensRainDefocus(35.0f, 24.0f, 8.0f);
    const float d50 = ComputeCameraLensRainDefocus(50.0f, 24.0f, 8.0f);
    const float d85 = ComputeCameraLensRainDefocus(85.0f, 24.0f, 8.0f);
    const float d135 = ComputeCameraLensRainDefocus(135.0f, 24.0f, 8.0f);
    const float d200 = ComputeCameraLensRainDefocus(200.0f, 24.0f, 8.0f);
    EXPECT_LT(d35, d50);
    EXPECT_LT(d50, d85);
    EXPECT_LT(d85, d135);
    EXPECT_LE(d135, d200);

    const float wideOpen = ComputeCameraLensRainDefocus(85.0f, 24.0f, 2.0f);
    const float stoppedDown = ComputeCameraLensRainDefocus(85.0f, 24.0f, 16.0f);
    EXPECT_GT(wideOpen, stoppedDown);

    const float crop = ComputeCameraLensRainDefocus(50.0f, 16.0f, 8.0f);
    const float large = ComputeCameraLensRainDefocus(50.0f, 36.0f, 8.0f);
    EXPECT_GT(crop, large);

    const float extreme = ComputeCameraLensRainDefocus(400.0f, 24.0f, 1.4f);
    EXPECT_GE(extreme, 0.0f);
    EXPECT_LE(extreme, 1.0f);
}

TEST(RaindropFxSimulatorTests, LensRainRealOpticsRespondsToApertureFocusDistanceAndPupilCoverage)
{
    using GameEngine::Engine::Renderer::ComputeCameraLensRainOptics;

    // Default wide lens (20.78 mm f/16) keeps crisp teardrops, trail beads, and wiped streaks.
    const auto wide = ComputeCameraLensRainOptics(20.7846f, 24.0f, 16.0f, 10.0f);
    EXPECT_NEAR(wide.Defocus, 0.0f, 1e-4f);
    EXPECT_NEAR(wide.CocRadius, 0.0f, 1e-4f);
    EXPECT_NEAR(wide.OpacityRetention, 1.0f, 1e-4f);
    EXPECT_NEAR(wide.MicroSprayVisibility, 1.0f, 1e-4f);
    EXPECT_NEAR(wide.CatsEyeStrength, 0.0f, 1e-4f);

    const auto f2 = ComputeCameraLensRainOptics(85.0f, 24.0f, 2.0f, 10.0f);
    const auto f8 = ComputeCameraLensRainOptics(85.0f, 24.0f, 8.0f, 10.0f);
    const auto f16 = ComputeCameraLensRainOptics(85.0f, 24.0f, 16.0f, 10.0f);
    EXPECT_GT(f2.Defocus, f8.Defocus);
    EXPECT_GT(f8.Defocus, f16.Defocus);
    EXPECT_LT(f2.OpacityRetention, f8.OpacityRetention);
    EXPECT_LT(f8.OpacityRetention, f16.OpacityRetention);
    EXPECT_LT(f2.MicroSprayVisibility, f8.MicroSprayVisibility);
    EXPECT_LT(f2.MicroSprayVisibility, f2.OpacityRetention);
    EXPECT_GT(f2.VeilHaze, f16.VeilHaze);
    EXPECT_GT(f2.CatsEyeStrength, 0.0f);
    EXPECT_NEAR(f16.CatsEyeStrength, 0.0f, 1e-4f);

    // Racking focus close onto the front glass sharpens drops back up.
    const auto focusGlass = ComputeCameraLensRainOptics(85.0f, 24.0f, 2.8f, 0.08f);
    const auto focusFar = ComputeCameraLensRainOptics(85.0f, 24.0f, 2.8f, 10.0f);
    EXPECT_NEAR(focusGlass.Defocus, 0.0f, 1e-4f);
    EXPECT_NEAR(focusGlass.CocRadius, 0.0f, 1e-4f);
    EXPECT_NEAR(focusGlass.OpacityRetention, 1.0f, 1e-4f);
    EXPECT_LT(focusGlass.Defocus, focusFar.Defocus);

    // Ultra-wide rectilinear corner stretch grows below ~22 mm eq. and disappears on normal/telephoto lenses.
    const auto ultraWide = ComputeCameraLensRainOptics(12.0f, 24.0f, 8.0f, 10.0f);
    const auto normal = ComputeCameraLensRainOptics(35.0f, 24.0f, 8.0f, 10.0f);
    EXPECT_GT(ultraWide.WideCornerStretch, wide.WideCornerStretch);
    EXPECT_NEAR(normal.WideCornerStretch, 0.0f, 1e-4f);
}

TEST(RaindropFxSimulatorTests, LensDropSizeScaleResizesExistingDropsImmediately)
{
    GameEngine::Engine::Renderer::RaindropFxSimulator sim;
    sim.Seed(777u);
    GameEngine::Engine::Renderer::RaindropFxParticle p{};
    p.Position = {0.8f, 0.5f};
    p.Mass = 0.008f * 0.008f;
    p.Density = 1.0f;
    p.Spread = {0.0f, 0.0f};
    p.Resistance = 10.0f;
    p.NextRandomTime = 100.0f;
    sim.AddParticle(p);

    GameEngine::Engine::Renderer::CameraLensMotionInput in{};
    in.Intensity = 0.0f;
    in.OpticalScale = 1.0f;
    in.DropSizeScale = 1.0f;
    sim.StepCameraLens(1.0f / 60.0f, in);
    std::vector<GameEngine::Engine::Renderer::GpuLensRaindrop> gpuDefault;
    sim.PackGpuLensDrops(gpuDefault, 8u);
    ASSERT_EQ(gpuDefault.size(), 1u);

    in.DropSizeScale = 0.25f;
    sim.StepCameraLens(1.0f / 60.0f, in);
    std::vector<GameEngine::Engine::Renderer::GpuLensRaindrop> gpuSmall;
    sim.PackGpuLensDrops(gpuSmall, 8u);
    ASSERT_EQ(gpuSmall.size(), 1u);

    in.DropSizeScale = 2.0f;
    sim.StepCameraLens(1.0f / 60.0f, in);
    std::vector<GameEngine::Engine::Renderer::GpuLensRaindrop> gpuLarge;
    sim.PackGpuLensDrops(gpuLarge, 8u);
    ASSERT_EQ(gpuLarge.size(), 1u);

    EXPECT_LT(gpuSmall[0].RadiusX, gpuDefault[0].RadiusX * 0.30f);
    EXPECT_GT(gpuLarge[0].RadiusX, gpuDefault[0].RadiusX * 1.90f);
}

TEST(RaindropFxSimulatorTests, WindowZeroSpeedFreezesSimulationAndPreservesDrops)
{
    GameEngine::Engine::Renderer::RaindropFxSimulator sim;
    sim.Seed(321u);
    for (int i = 0; i < 30; ++i)
        sim.StepWindow(1.0f / 60.0f, 0.9f, 1.0f, 1.0f);
    ASSERT_FALSE(sim.Particles().empty());

    const auto before = sim.Particles();
    for (int i = 0; i < 10; ++i)
        sim.StepWindow(1.0f / 60.0f, 0.9f, 0.0f, 1.0f);
    const auto& after = sim.Particles();

    ASSERT_EQ(after.size(), before.size());
    for (size_t i = 0u; i < before.size(); ++i)
    {
        EXPECT_FLOAT_EQ(after[i].Position.x, before[i].Position.x);
        EXPECT_FLOAT_EQ(after[i].Position.y, before[i].Position.y);
        EXPECT_FLOAT_EQ(after[i].Age, before[i].Age);
    }
}

TEST(RaindropFxSimulatorTests, FisheyeCurvedDomeIncreasesRadialShedding)
{
    auto runDrop = [](float fisheyeStrength) {
        GameEngine::Engine::Renderer::RaindropFxSimulator sim;
        sim.Seed(55u);
        GameEngine::Engine::Renderer::RaindropFxParticle p{};
        p.Position = {1.35f, 0.5f};
        p.Mass = 0.010f * 0.010f;
        p.Density = 1.0f;
        p.Resistance = 0.0f;
        p.NextRandomTime = 100.0f;
        sim.AddParticle(p);

        GameEngine::Engine::Renderer::CameraLensMotionInput in{};
        in.AspectRatio = 16.0f / 9.0f;
        in.GravityScreen = {0.0f, 0.0f};
        in.Intensity = 0.0f;
        in.FisheyeStrength = fisheyeStrength;
        for (int i = 0; i < 20; ++i)
            sim.StepCameraLens(1.0f / 60.0f, in);
        EXPECT_EQ(sim.Particles().size(), 1u);
        return sim.Particles().front().Position.x;
    };

    const float flatX = runDrop(0.0f);
    const float fisheyeX = runDrop(1.0f);
    EXPECT_GT(fisheyeX, flatX);
}
