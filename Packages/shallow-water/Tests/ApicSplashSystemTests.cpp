#include "ApicSplashCouplingSystem.h"
#include "ApicSplashSystem.h"
#include "Ocean/ShallowWaterSimulation.h"

#include <cmath>
#include <numbers>

#include <gtest/gtest.h>

namespace GameEngine::ShallowWater
{
namespace
{

TEST(ApicSplashSystemTests, VerticalImpactCrownConservesVolumeMomentumAndAzimuthalSymmetry)
{
    SplashSystemParameters params{};
    params.DefaultCrownDropletCount = 16u;
    params.FluidDensity = 1000.0f;
    params.UpwardMomentumTransfer = 0.6f;
    params.HorizontalMomentumTransfer = 0.4f;

    ApicSplashSystem system(params);
    SplashImpactDesc impact{};
    impact.Position = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    impact.Velocity = Mathematics::Vector3{0.0f, -4.0f, 0.0f};
    impact.Mass = 2.0f;
    impact.Radius = 0.2f;
    impact.DisplacedVolume = 0.008f;
    impact.CrownAngleRad = 0.9f;

    const SplashImpactSummary summary = system.TriggerImpact(impact);
    ASSERT_EQ(summary.DropletsEmitted, 16u);
    EXPECT_NEAR(summary.EjectedVolume, impact.DisplacedVolume, 1.0e-6f);
    EXPECT_NEAR(summary.EjectedMass, params.FluidDensity * impact.DisplacedVolume, 1.0e-3f);
    EXPECT_NEAR(summary.EjectedMomentum.x, 0.0f, 1.0e-4f);
    EXPECT_NEAR(summary.EjectedMomentum.z, 0.0f, 1.0e-4f);
    EXPECT_NEAR(summary.EjectedMomentum.y, summary.TargetMomentum.y, 1.0e-3f);

    const auto& droplets = system.GetDroplets();
    ASSERT_EQ(droplets.size(), 16u);
    const float expectedRadialSpeed =
        std::hypot(droplets[0].Velocity.x, droplets[0].Velocity.z);
    for (std::size_t dropletIndex = 0u; dropletIndex < droplets.size(); ++dropletIndex)
    {
        const float radialSpeed = std::hypot(droplets[dropletIndex].Velocity.x, droplets[dropletIndex].Velocity.z);
        EXPECT_NEAR(radialSpeed, expectedRadialSpeed, 1.0e-4f);
        EXPECT_NEAR(droplets[dropletIndex].Velocity.y, droplets[0].Velocity.y, 1.0e-4f);
        const float expectedAzimuth =
            2.0f * std::numbers::pi_v<float> * (static_cast<float>(dropletIndex) / 16.0f);
        EXPECT_NEAR(droplets[dropletIndex].AzimuthRad, expectedAzimuth, 1.0e-5f);
    }
}

TEST(ApicSplashSystemTests, ObliqueImpactPreservesTransferredHorizontalMomentum)
{
    SplashSystemParameters params{};
    params.DefaultCrownDropletCount = 12u;
    ApicSplashSystem system(params);

    SplashImpactDesc impact{};
    impact.Position = Mathematics::Vector3{0.5f, 0.0f, -0.25f};
    impact.Velocity = Mathematics::Vector3{3.0f, -2.5f, -1.5f};
    impact.Mass = 1.5f;
    impact.DisplacedVolume = 0.005f;

    const SplashImpactSummary summary = system.TriggerImpact(impact);
    EXPECT_EQ(summary.DropletsEmitted, 12u);
    EXPECT_NEAR(summary.EjectedMomentum.x, summary.TargetMomentum.x, 1.0e-3f);
    EXPECT_NEAR(summary.EjectedMomentum.y, summary.TargetMomentum.y, 1.0e-3f);
    EXPECT_NEAR(summary.EjectedMomentum.z, summary.TargetMomentum.z, 1.0e-3f);
    EXPECT_GT(summary.EjectedMomentum.x, 0.0f);
    EXPECT_LT(summary.EjectedMomentum.z, 0.0f);
}

TEST(ApicSplashSystemTests, ApicCoherencePreservesLinearMomentumAcrossDroplets)
{
    SplashSystemParameters params{};
    params.GravityY = 0.0f;
    params.AirDrag = 0.0f;
    params.EnableApicCoherence = true;
    params.ApicCoherenceBlend = 0.5f;
    params.ApicCellSize = 0.2f;
    params.ApicGridResolution = 16;
    params.DefaultCrownDropletCount = 16u;

    ApicSplashSystem system(params);
    SplashImpactDesc impact{};
    impact.Position = Mathematics::Vector3{0.0f, 1.0f, 0.0f};
    impact.Velocity = Mathematics::Vector3{1.5f, -2.0f, -0.5f};
    impact.Radius = 0.15f;
    impact.DisplacedVolume = 0.004f;
    system.TriggerImpact(impact);

    const SplashDiagnostics before = system.ComputeDiagnostics();
    for (int step = 0; step < 5; ++step)
    {
        system.Step(0.01f);
    }
    const SplashDiagnostics after = system.ComputeDiagnostics();

    EXPECT_EQ(after.ActiveDropletCount, before.ActiveDropletCount);
    EXPECT_NEAR(after.AirborneMomentum.x, before.AirborneMomentum.x, 1.0e-3f);
    EXPECT_NEAR(after.AirborneMomentum.y, before.AirborneMomentum.y, 1.0e-3f);
    EXPECT_NEAR(after.AirborneMomentum.z, before.AirborneMomentum.z, 1.0e-3f);
}

TEST(ApicSplashSystemTests, WetFilmEvaporationDecaysMonotonicallyAndTracksVolume)
{
    SplashSystemParameters params{};
    params.WetnessWidth = 16;
    params.WetnessHeight = 16;
    params.WetnessCellSize = 0.25f;
    params.WetnessOriginXZ = Mathematics::Vector2{-2.0f, -2.0f};
    params.WetnessEvaporationRate = 0.5f;
    params.MaxWetness = 0.2f;

    ApicSplashSystem system(params);
    const float deposited = system.DepositWetness(Mathematics::Vector3{0.0f, 0.0f, 0.0f}, 0.02f, 0.4f);
    EXPECT_NEAR(deposited, 0.02f, 1.0e-5f);

    float prevVolume = system.ComputeDiagnostics().TotalWetnessVolume;
    EXPECT_NEAR(prevVolume, 0.02f, 1.0e-5f);

    for (int step = 0; step < 10; ++step)
    {
        system.DecayWetness(0.2f);
        const SplashDiagnostics diag = system.ComputeDiagnostics();
        EXPECT_LT(diag.TotalWetnessVolume, prevVolume);
        EXPECT_NEAR(diag.TotalWetnessVolume + diag.TotalEvaporatedVolume, deposited, 1.0e-5f);
        prevVolume = diag.TotalWetnessVolume;
    }

    const float expectedFinal = deposited * std::exp(-params.WetnessEvaporationRate * 2.0f);
    EXPECT_NEAR(prevVolume, expectedFinal, 1.0e-4f);
}

TEST(ApicSplashSystemTests, RivuletAdvectionFlowsDownhillConservesVolumeAndChannelsIntoWetStreak)
{
    SplashSystemParameters params{};
    params.WetnessWidth = 16;
    params.WetnessHeight = 16;
    params.WetnessCellSize = 0.25f;
    params.WetnessOriginXZ = Mathematics::Vector2{0.0f, 0.0f};
    params.WetnessEvaporationRate = 0.0f;
    params.RivuletFlowRate = 0.4f;
    params.RivuletChannelStrength = 10.0f;
    params.MaxWetness = 0.5f;

    ApicSplashSystem system(params);
    // Uniform downward slope along +X.
    for (int cellZ = 0; cellZ < params.WetnessHeight; ++cellZ)
    {
        for (int cellX = 0; cellX < params.WetnessWidth; ++cellX)
        {
            system.SetTerrainHeight(cellX, cellZ, 2.0f - 0.15f * static_cast<float>(cellX));
        }
    }

    const float deposited = system.DepositWetness(Mathematics::Vector3{0.625f, 0.0f, 2.0f}, 0.01f, 0.25f);
    ASSERT_NEAR(deposited, 0.01f, 1.0e-5f);

    auto computeCenterX = [&system, &params]() -> float {
        float weighted = 0.0f;
        float total = 0.0f;
        for (int cellZ = 0; cellZ < params.WetnessHeight; ++cellZ)
        {
            for (int cellX = 0; cellX < params.WetnessWidth; ++cellX)
            {
                const float wetness = system.GetWetness(cellX, cellZ);
                weighted += wetness * (static_cast<float>(cellX) + 0.5f) * params.WetnessCellSize;
                total += wetness;
            }
        }
        return (total > 0.0f) ? (weighted / total) : 0.0f;
    };

    const float startX = computeCenterX();
    const float startVolume = system.ComputeDiagnostics().TotalWetnessVolume;

    for (int step = 0; step < 20; ++step)
    {
        system.AdvectRivulets(1.0f / 60.0f);
    }

    const SplashDiagnostics diag = system.ComputeDiagnostics();
    EXPECT_GT(computeCenterX(), startX + 0.05f);
    EXPECT_NEAR(diag.TotalWetnessVolume, startVolume, 1.0e-5f);
    EXPECT_GT(system.GetFlowVelocity(2, 8).x, 0.0f);

    // Channeling preference: between two equally sloped downhill neighbors, the pre-wet cell draws more flux.
    ApicSplashSystem channelTest(params);
    for (int cellZ = 0; cellZ < params.WetnessHeight; ++cellZ)
    {
        for (int cellX = 0; cellX < params.WetnessWidth; ++cellX)
        {
            channelTest.SetTerrainHeight(cellX, cellZ, 1.0f);
        }
    }
    channelTest.SetTerrainHeight(4, 8, 2.0f);
    channelTest.DepositWetness(Mathematics::Vector3{1.125f, 0.0f, 2.125f}, 0.005f, 0.125f); // cell (4, 8)
    channelTest.DepositWetness(Mathematics::Vector3{1.125f, 0.0f, 1.875f}, 0.001f, 0.125f); // pre-wet (4, 7)
    const float preWetBefore = channelTest.GetWetness(4, 7);
    const float dryBefore = channelTest.GetWetness(4, 9);
    channelTest.AdvectRivulets(1.0f / 60.0f);
    const float preWetGain = channelTest.GetWetness(4, 7) - preWetBefore;
    const float dryGain = channelTest.GetWetness(4, 9) - dryBefore;
    EXPECT_GT(preWetGain, dryGain);
}

TEST(ApicSplashSystemTests, SplashDropletsCoupleIntoShallowWaterAndDepositOnEmergentTerrain)
{
    Ocean::ShallowWaterSimDesc simDesc{};
    simDesc.Shape = Components::ShallowWaterShape::Rectangle;
    simDesc.HalfExtents = Mathematics::Vector2{2.0f, 2.0f};
    simDesc.Resolution = 65u;
    simDesc.SwellAmplitude = 0.0f;

    Ocean::ShallowWaterSimulation pond;
    ASSERT_TRUE(pond.Configure(simDesc));

    SplashSystemParameters params{};
    params.WetnessWidth = 32;
    params.WetnessHeight = 32;
    params.WetnessCellSize = 0.25f;
    params.WetnessOriginXZ = Mathematics::Vector2{-4.0f, -4.0f};
    params.WaterLevelY = 0.0f;
    params.DefaultCrownDropletCount = 16u;
    params.WetnessEvaporationRate = 0.0f;
    params.MaxWetness = 0.2f;

    ApicSplashSystem system(params);
    // Raise emergent terrain bank on +X outside the pond footprint (x > 2.0).
    for (int cellZ = 0; cellZ < params.WetnessHeight; ++cellZ)
    {
        for (int cellX = 0; cellX < params.WetnessWidth; ++cellX)
        {
            const float worldX = params.WetnessOriginXZ.x + (static_cast<float>(cellX) + 0.5f) * params.WetnessCellSize;
            system.SetTerrainHeight(cellX, cellZ, (worldX > 2.0f) ? 0.05f : -0.5f);
        }
    }

    const Ocean::ShallowWaterImpact hit = pond.Impact(1.92f, 0.0f, 1.2f, 0.2f, 0.0f);
    system.TriggerImpactFromShallowWater(hit, pond, Mathematics::Vector3{});

    for (int step = 0; step < 120; ++step)
    {
        system.Step(1.0f / 60.0f, &pond, Mathematics::Vector3{});
        pond.StepTick(1.0f / 60.0f);
    }

    const SplashDiagnostics diag = system.ComputeDiagnostics();
    EXPECT_GT(diag.TotalReenteredVolume, 0.0f);
    EXPECT_GT(diag.TotalDepositedWetVolume, 0.0f);

    const float accountedVolume = diag.TotalAirborneVolume + diag.TotalReenteredVolume +
                                  diag.TotalDepositedWetVolume + diag.TotalEvaporatedVolume +
                                  diag.OverflowRunoffVolume;
    EXPECT_NEAR(accountedVolume, diag.TotalEmittedVolume, 1.0e-5f);

    // Droplet re-entry alone injects foam into an undisturbed pond.
    Ocean::ShallowWaterSimulation calmPond;
    ASSERT_TRUE(calmPond.Configure(simDesc));
    ASSERT_FLOAT_EQ(calmPond.PeakFoam(), 0.0f);
    ApicSplashSystem reentryTest(params);
    SplashImpactDesc dropImpact{};
    dropImpact.Position = Mathematics::Vector3{0.0f, 0.2f, 0.0f};
    dropImpact.Velocity = Mathematics::Vector3{0.0f, -3.0f, 0.0f};
    dropImpact.Radius = 0.2f;
    reentryTest.TriggerImpact(dropImpact);
    for (int step = 0; step < 60; ++step)
    {
        reentryTest.Step(1.0f / 60.0f, &calmPond, Mathematics::Vector3{});
        calmPond.StepTick(1.0f / 60.0f);
    }
    EXPECT_GT(reentryTest.ComputeDiagnostics().TotalReenteredVolume, 0.0f);
    EXPECT_GT(calmPond.PeakFoam(), 0.0f);
}

TEST(ApicSplashSystemTests, CouplingSystemAccumulatesFixedStepsTriggersImpactsOnceAndReenters)
{
    Ocean::ShallowWaterSimDesc simDesc{};
    simDesc.Shape = Components::ShallowWaterShape::Rectangle;
    simDesc.HalfExtents = Mathematics::Vector2{2.0f, 2.0f};
    simDesc.Resolution = 65u;
    simDesc.SwellAmplitude = 0.0f;

    Ocean::ShallowWaterSimulation pond;
    ASSERT_TRUE(pond.Configure(simDesc));

    ApicSplashCouplingConfig config{};
    config.SplashParams.WetnessWidth = 32;
    config.SplashParams.WetnessHeight = 32;
    config.SplashParams.WetnessCellSize = 0.25f;
    config.SplashParams.WetnessOriginXZ = Mathematics::Vector2{-4.0f, -4.0f};
    config.SplashParams.WaterLevelY = 0.0f;
    config.SplashParams.DefaultCrownDropletCount = 12u;
    config.SplashParams.WetnessEvaporationRate = 0.1f;
    config.FixedTimeStep = Ocean::ShallowWaterSimulation::kTickSeconds;
    config.MaxFrameDelta = 0.05f;
    config.MaxSubstepsPerTick = 4u;
    config.AutoTriggerShallowWaterImpacts = true;
    config.StepShallowWater = true;

    ApicSplashCouplingSystem coupling(config);
    coupling.BindShallowWater(&pond, Mathematics::Vector3{1.0f, 0.0f, -0.5f});

    // External shallow-water impact should trigger a splash crown exactly once.
    (void)pond.Impact(0.25f, -0.25f, 1.4f, 0.2f, 0.0f);

    const ApicSplashCouplingTickResult subTick = coupling.Tick(config.FixedTimeStep * 0.4f);
    EXPECT_EQ(subTick.Substeps, 0u);
    EXPECT_EQ(subTick.ImpactsTriggered, 0u);
    EXPECT_GT(coupling.GetAccumulator(), 0.0f);

    const ApicSplashCouplingTickResult firstTick = coupling.Tick(config.FixedTimeStep * 0.8f);
    EXPECT_EQ(firstTick.Substeps, 1u);
    EXPECT_EQ(firstTick.ImpactsTriggered, 1u);
    EXPECT_EQ(firstTick.DropletsEmitted, 12u);
    EXPECT_GT(firstTick.Diagnostics.ActiveDropletCount, 0u);

    // Subsequent ticks do not re-trigger the already tracked impact ID.
    const ApicSplashCouplingTickResult secondTick = coupling.Tick(config.FixedTimeStep);
    EXPECT_EQ(secondTick.Substeps, 1u);
    EXPECT_EQ(secondTick.ImpactsTriggered, 0u);

    // Direct coupled trigger injects into ShallowWater without double-spawning droplets on next tick.
    SplashImpactDesc directImpact{};
    directImpact.Position = Mathematics::Vector3{1.0f, 0.0f, -0.5f};
    directImpact.Velocity = Mathematics::Vector3{0.0f, -3.5f, 0.0f};
    directImpact.Mass = 1.5f;
    directImpact.Radius = 0.2f;
    const SplashImpactSummary directSummary = coupling.TriggerImpact(directImpact, true);
    EXPECT_EQ(directSummary.DropletsEmitted, 12u);

    const ApicSplashCouplingTickResult afterDirect = coupling.Tick(config.FixedTimeStep);
    EXPECT_EQ(afterDirect.ImpactsTriggered, 0u);

    for (int step = 0; step < 60; ++step)
        (void)coupling.Tick(config.FixedTimeStep);

    const SplashDiagnostics finalDiag = coupling.GetSplashSystem().ComputeDiagnostics();
    EXPECT_GT(finalDiag.TotalReenteredVolume, 0.0f);
    EXPECT_GT(pond.PeakFoam(), 0.0f);
}

} // namespace
} // namespace GameEngine::ShallowWater
