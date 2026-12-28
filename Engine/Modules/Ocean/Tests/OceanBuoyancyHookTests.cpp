#include "Ocean/OceanBuoyancyHook.h"

#include "Mathematics/Angle.h"

#include <cmath>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Ocean
{
namespace
{

constexpr float64 kWaterHeightMeters = 2.0;
constexpr float32 kFluidDensity = 1025.0f;
constexpr float32 kGravity = 9.81f;
constexpr float32 kFixedDt = 1.0f / 60.0f;

OceanBuoyancyWaterSample SampleFlatWater(const Mathematics::WorldPosition& /*queryPoint*/)
{
    OceanBuoyancyWaterSample sample{};
    sample.Valid = true;
    sample.HeightMeters = kWaterHeightMeters;
    return sample;
}

OceanBuoyancyBodyState IntegrateFloatingBox(OceanBuoyancyHook& hook,
                                            OceanBuoyancyBodyState state,
                                            int32 stepCount,
                                            const OceanWaterSampleCallback& sampler)
{
    const OceanBuoyancyHullDesc& hull = hook.GetHull();
    const float32 invMass = 1.0f / hull.MassKilograms;
    const float32 boxInertia = hull.MassKilograms * 0.5f;
    const float32 invInertia = 1.0f / boxInertia;

    for (int32 stepIndex = 0; stepIndex < stepCount; ++stepIndex)
    {
        const OceanBuoyancyStepResult step = hook.Step(state, kFixedDt, sampler);
        const Mathematics::Vector3 gravityForce(0.0f, -hull.MassKilograms * hull.GravityMetersPerSecondSquared, 0.0f);
        const Mathematics::Vector3 totalForce = step.NetForce + gravityForce;

        state.LinearVelocity = state.LinearVelocity + totalForce * (invMass * kFixedDt);
        state.AngularVelocity = state.AngularVelocity + step.NetTorque * (invInertia * kFixedDt);
        state.Position = state.Position + state.LinearVelocity * kFixedDt;

        const float32 angularSpeed = state.AngularVelocity.Length();
        if (angularSpeed > 1.0e-5f)
        {
            const Mathematics::Vector3 axis = state.AngularVelocity * (1.0f / angularSpeed);
            const Mathematics::Quaternion deltaRot =
                Mathematics::Quaternion::FromAxisAngle(axis, angularSpeed * kFixedDt);
            state.Orientation = (deltaRot * state.Orientation).Normalized();
        }
    }
    return state;
}

TEST(OceanBuoyancyHookTests, FloatingBoxSettlesAtArchimedesEquilibrium)
{
    const Mathematics::Vector3 halfExtents(1.0f, 0.5f, 1.0f);
    const float32 boxVolume = (2.0f * halfExtents.x) * (2.0f * halfExtents.y) * (2.0f * halfExtents.z);

    OceanBuoyancyHullDesc halfDensityHull{};
    halfDensityHull.DisplacedVolumeCubicMeters = boxVolume;
    halfDensityHull.FluidDensityKgPerM3 = kFluidDensity;
    halfDensityHull.GravityMetersPerSecondSquared = kGravity;
    halfDensityHull.MassKilograms = 0.5f * kFluidDensity * boxVolume;
    halfDensityHull.LinearDrag = 3.0f;
    halfDensityHull.AngularDrag = 3.0f;

    const std::vector<OceanBuoyancyProbe> probes = OceanBuoyancyHook::MakeBoxCornerProbes(halfExtents);
    OceanBuoyancyHook halfHook(halfDensityHull, probes);

    OceanBuoyancyBodyState start{};
    start.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters + 0.35, 0.0};
    const OceanBuoyancyBodyState settledHalf = IntegrateFloatingBox(halfHook, start, 600, SampleFlatWater);
    EXPECT_NEAR(settledHalf.Position.Y, kWaterHeightMeters, 0.01);
    EXPECT_NEAR(settledHalf.LinearVelocity.Length(), 0.0f, 0.02f);

    OceanBuoyancyHullDesc quarterDensityHull = halfDensityHull;
    quarterDensityHull.MassKilograms = 0.25f * kFluidDensity * boxVolume;
    OceanBuoyancyHook quarterHook(quarterDensityHull, probes);
    const OceanBuoyancyBodyState settledQuarter = IntegrateFloatingBox(quarterHook, start, 600, SampleFlatWater);
    EXPECT_NEAR(settledQuarter.Position.Y, kWaterHeightMeters + 0.25, 0.01);

    OceanBuoyancyHullDesc heavyHull = halfDensityHull;
    heavyHull.MassKilograms = 1.5f * kFluidDensity * boxVolume;
    OceanBuoyancyHook heavyHook(heavyHull, probes);
    const OceanBuoyancyBodyState sinking = IntegrateFloatingBox(heavyHook, start, 300, SampleFlatWater);
    EXPECT_LT(sinking.Position.Y, kWaterHeightMeters - 1.0);
}

TEST(OceanBuoyancyHookTests, TiltedBoxRightsItselfAndFarOriginStaysLevel)
{
    const Mathematics::Vector3 halfExtents(1.0f, 0.5f, 1.0f);
    const float32 boxVolume = 4.0f;
    OceanBuoyancyHullDesc hull{};
    hull.DisplacedVolumeCubicMeters = boxVolume;
    hull.FluidDensityKgPerM3 = kFluidDensity;
    hull.GravityMetersPerSecondSquared = kGravity;
    hull.MassKilograms = 0.5f * kFluidDensity * boxVolume;
    hull.LinearDrag = 3.0f;
    hull.AngularDrag = 4.0f;

    const std::vector<OceanBuoyancyProbe> probes = OceanBuoyancyHook::MakeBoxCornerProbes(halfExtents);
    OceanBuoyancyHook tiltedHook(hull, probes);

    OceanBuoyancyBodyState tilted{};
    tilted.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters, 0.0};
    tilted.Orientation =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), Mathematics::ToRadians(18.0f));
    const OceanBuoyancyBodyState righted = IntegrateFloatingBox(tiltedHook, tilted, 600, SampleFlatWater);
    const Mathematics::Vector3 upAxis = righted.Orientation.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    EXPECT_GT(upAxis.y, 0.999f);

    OceanBuoyancyHook farHook(hull, probes);
    OceanBuoyancyBodyState farState{};
    farState.Position = Mathematics::WorldPosition{300000.0155, kWaterHeightMeters, 300000.0155};
    const OceanBuoyancyStepResult farStep = farHook.Step(farState, kFixedDt, SampleFlatWater);
    EXPECT_NEAR(farStep.NetTorque.Length(), 0.0f, 1.0e-3f);
    EXPECT_NEAR(farStep.SubmergedFraction, 0.5f, 1.0e-4f);
}

TEST(OceanBuoyancyHookTests, SplashEventsEmitOnceOnFastWaterEntryAndRespectCooldown)
{
    const Mathematics::Vector3 halfExtents(1.0f, 0.5f, 1.0f);
    OceanBuoyancyHullDesc hull{};
    hull.MassKilograms = 400.0f;
    hull.DisplacedVolumeCubicMeters = 4.0f;
    hull.SplashSpeedThreshold = 2.0f;
    hull.SplashCooldownSeconds = 0.3f;
    hull.MaxSplashImpulse = 1000.0f;

    const std::vector<OceanBuoyancyProbe> probes = OceanBuoyancyHook::MakeBoxCornerProbes(halfExtents);
    OceanBuoyancyHook hook(hull, probes);

    // Prime all probes above the water surface.
    OceanBuoyancyBodyState aboveWater{};
    aboveWater.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters + 2.0, 0.0};
    aboveWater.LinearVelocity = Mathematics::Vector3(0.0f, -6.0f, 0.0f);
    const OceanBuoyancyStepResult dryResult = hook.Step(aboveWater, kFixedDt, SampleFlatWater);
    EXPECT_TRUE(dryResult.SplashEvents.empty());

    // Enter water above speed threshold: all four corner probes emit deterministic splash events.
    OceanBuoyancyBodyState entering = aboveWater;
    entering.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters + 0.4, 0.0};
    const OceanBuoyancyStepResult entryResult = hook.Step(entering, kFixedDt, SampleFlatWater);
    ASSERT_EQ(entryResult.SplashEvents.size(), 4u);
    for (uint32 index = 0u; index < 4u; ++index)
    {
        const OceanSplashEvent& splashEvent = entryResult.SplashEvents[index];
        EXPECT_EQ(splashEvent.ProbeIndex, index);
        EXPECT_DOUBLE_EQ(splashEvent.Position.Y, kWaterHeightMeters);
        EXPECT_GT(splashEvent.Impulse, 0.0f);
        EXPECT_LE(splashEvent.Impulse, hull.MaxSplashImpulse);
        EXPECT_GE(splashEvent.RadiusMeters, halfExtents.y);
        EXPECT_FLOAT_EQ(splashEvent.SpeedMetersPerSecond, 6.0f);
    }

    // Remaining submerged emits no repeat splash.
    const OceanBuoyancyStepResult submergedResult = hook.Step(entering, kFixedDt, SampleFlatWater);
    EXPECT_TRUE(submergedResult.SplashEvents.empty());

    // Re-entering before cooldown expires stays suppressed.
    hook.Step(aboveWater, 0.05f, SampleFlatWater);
    const OceanBuoyancyStepResult earlyReentry = hook.Step(entering, 0.05f, SampleFlatWater);
    EXPECT_TRUE(earlyReentry.SplashEvents.empty());

    // Re-entering after cooldown expires emits again.
    hook.Step(aboveWater, 0.35f, SampleFlatWater);
    const OceanBuoyancyStepResult lateReentry = hook.Step(entering, 0.05f, SampleFlatWater);
    EXPECT_EQ(lateReentry.SplashEvents.size(), 4u);
}

TEST(OceanBuoyancyHookTests, GentleEntryInitialSubmergedAndInvalidSamplesDoNotSplash)
{
    const Mathematics::Vector3 halfExtents(1.0f, 0.5f, 1.0f);
    OceanBuoyancyHullDesc hull{};
    hull.SplashSpeedThreshold = 2.0f;
    const std::vector<OceanBuoyancyProbe> probes = OceanBuoyancyHook::MakeBoxCornerProbes(halfExtents);

    OceanBuoyancyHook gentleHook(hull, probes);
    OceanBuoyancyBodyState dryState{};
    dryState.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters + 2.0, 0.0};
    dryState.LinearVelocity = Mathematics::Vector3(0.0f, -0.5f, 0.0f);
    gentleHook.Step(dryState, kFixedDt, SampleFlatWater);
    OceanBuoyancyBodyState gentleEntry = dryState;
    gentleEntry.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters + 0.4, 0.0};
    EXPECT_TRUE(gentleHook.Step(gentleEntry, kFixedDt, SampleFlatWater).SplashEvents.empty());

    OceanBuoyancyHook preSubmergedHook(hull, probes);
    OceanBuoyancyBodyState submerged{};
    submerged.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters, 0.0};
    submerged.LinearVelocity = Mathematics::Vector3(0.0f, -8.0f, 0.0f);
    EXPECT_TRUE(preSubmergedHook.Step(submerged, kFixedDt, SampleFlatWater).SplashEvents.empty());

    auto sampleInvalid = [](const Mathematics::WorldPosition& /*queryPoint*/)
    {
        OceanBuoyancyWaterSample invalid{};
        invalid.Valid = false;
        return invalid;
    };
    const OceanBuoyancyStepResult invalidResult = preSubmergedHook.Step(submerged, kFixedDt, sampleInvalid);
    EXPECT_FLOAT_EQ(invalidResult.SubmergedFraction, 0.0f);
    EXPECT_FLOAT_EQ(invalidResult.NetForce.Length(), 0.0f);
    EXPECT_FLOAT_EQ(invalidResult.NetTorque.Length(), 0.0f);
    EXPECT_TRUE(invalidResult.SplashEvents.empty());
}

TEST(OceanBuoyancyHookTests, CurrentVelocityAppliesHorizontalDragForce)
{
    const Mathematics::Vector3 halfExtents(1.0f, 0.5f, 1.0f);
    OceanBuoyancyHullDesc hull{};
    hull.MassKilograms = 500.0f;
    hull.DisplacedVolumeCubicMeters = 4.0f;
    hull.LinearDrag = 2.0f;
    OceanBuoyancyHook hook(hull, OceanBuoyancyHook::MakeBoxCornerProbes(halfExtents));

    auto sampleFlow = [](const Mathematics::WorldPosition& /*queryPoint*/)
    {
        OceanBuoyancyWaterSample sample{};
        sample.Valid = true;
        sample.HeightMeters = kWaterHeightMeters;
        sample.VelocityMetersPerSecond = Mathematics::Vector3(3.0f, 0.0f, 0.0f);
        return sample;
    };

    OceanBuoyancyBodyState stationary{};
    stationary.Position = Mathematics::WorldPosition{0.0, kWaterHeightMeters, 0.0};
    const OceanBuoyancyStepResult flowResult = hook.Step(stationary, kFixedDt, sampleFlow);
    EXPECT_GT(flowResult.NetForce.x, 0.0f);
    EXPECT_NEAR(flowResult.NetForce.z, 0.0f, 1.0e-4f);
}

} // namespace
} // namespace GameEngine::Ocean
