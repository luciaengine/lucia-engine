#include <gtest/gtest.h>

#include "Platform/AdaptiveThermalGovernor.h"

#include <cmath>
#include <cstdint>
#include <limits>

using GameEngine::Platform::AdaptiveThermalGovernor;
using GameEngine::Platform::SamplePlatformThermal;
using GameEngine::Platform::ThermalGovernorConfig;
using GameEngine::Platform::ThermalLevel;
using GameEngine::Platform::ThermalRecommendation;
using GameEngine::Platform::ThermalSample;

namespace
{

ThermalSample MakeHeadroomSample(double timestampSeconds, std::uint32_t generation, float headroom)
{
    ThermalSample sample;
    sample.TimestampSeconds = timestampSeconds;
    sample.Generation = generation;
    sample.ThermalHeadroom = headroom;
    sample.HasThermalHeadroom = true;
    return sample;
}

ThermalSample MakeDiscreteSample(double timestampSeconds,
                                 std::uint32_t generation,
                                 ThermalLevel status)
{
    ThermalSample sample;
    sample.TimestampSeconds = timestampSeconds;
    sample.Generation = generation;
    sample.OsThermalStatus = status;
    sample.HasOsThermalStatus = true;
    return sample;
}

} // namespace

TEST(AdaptiveThermalGovernorTests, SingleSampleColdStartSpikeAndCachedGenerationAreRejected)
{
    AdaptiveThermalGovernor governor;

    const ThermalRecommendation first = governor.Update(MakeHeadroomSample(0.0, 1u, 1.05f));
    EXPECT_EQ(first.Level, ThermalLevel::Nominal);
    EXPECT_FLOAT_EQ(first.RenderScaleCap, 1.0f);
    EXPECT_EQ(first.FpsCap, 0u);

    // Repeating the same generation simulates an OS API returning a cached reading across polls.
    const ThermalRecommendation cached = governor.Update(MakeHeadroomSample(10.0, 1u, 1.05f));
    EXPECT_EQ(cached.Level, ThermalLevel::Nominal);

    // A discrete single-sample cold-start spike must also stay Nominal.
    const ThermalRecommendation discreteSpike =
        governor.Update(MakeDiscreteSample(12.0, 2u, ThermalLevel::Emergency));
    EXPECT_EQ(discreteSpike.Level, ThermalLevel::Nominal);
}

TEST(AdaptiveThermalGovernorTests, MultiGenerationEscalationAppliesRecommendedCaps)
{
    AdaptiveThermalGovernor governor;

    EXPECT_EQ(governor.Update(MakeHeadroomSample(0.0, 1u, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(1.0, 2u, 0.90f)).Level, ThermalLevel::Nominal);

    const ThermalRecommendation escalated = governor.Update(MakeHeadroomSample(2.0, 3u, 0.90f));
    EXPECT_EQ(escalated.Level, ThermalLevel::High);
    EXPECT_FLOAT_EQ(escalated.RenderScaleCap, governor.GetConfig().HighPolicy.RenderScaleCap);
    EXPECT_EQ(escalated.FpsCap, governor.GetConfig().HighPolicy.FpsCap);
    EXPECT_TRUE(escalated.PredictiveChannelTriggered);
    EXPECT_FALSE(escalated.DiscreteChannelTriggered);
}

TEST(AdaptiveThermalGovernorTests, HysteresisBandHoldsLevelUntilCooledAcrossCooldownDwell)
{
    ThermalGovernorConfig config;
    config.HeadroomHighThreshold = 0.88f;
    config.HeadroomHysteresis = 0.08f;
    config.PredictiveConfirmGenerations = 2u;
    config.PredictiveEscalationDwellSeconds = 1.0;
    config.CooldownConfirmGenerations = 3u;
    config.CooldownDwellSeconds = 4.0;

    AdaptiveThermalGovernor governor(config);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(0.0, 1u, 0.92f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(1.0, 2u, 0.92f)).Level, ThermalLevel::High);

    // Inside hysteresis band (0.80 < 0.84 < 0.88): must remain High indefinitely.
    EXPECT_EQ(governor.Update(MakeHeadroomSample(3.0, 3u, 0.84f)).Level, ThermalLevel::High);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(6.0, 4u, 0.84f)).Level, ThermalLevel::High);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(9.0, 5u, 0.84f)).Level, ThermalLevel::High);

    // Below hysteresis band (<= 0.80): still requires multi-generation dwell and steps down one level.
    EXPECT_EQ(governor.Update(MakeHeadroomSample(10.0, 6u, 0.75f)).Level, ThermalLevel::High);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(12.0, 7u, 0.75f)).Level, ThermalLevel::High);
    const ThermalRecommendation cooledOneStep = governor.Update(MakeHeadroomSample(14.0, 8u, 0.75f));
    EXPECT_EQ(cooledOneStep.Level, ThermalLevel::Elevated);
}

TEST(AdaptiveThermalGovernorTests, DiscreteOsStatusDoesNotInheritPredictiveDwell)
{
    ThermalGovernorConfig config;
    config.PredictiveConfirmGenerations = 2u;
    config.PredictiveEscalationDwellSeconds = 1.0;
    config.DiscreteConfirmGenerations = 2u;
    config.DiscreteEscalationDwellSeconds = 1.0;

    AdaptiveThermalGovernor governor(config);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(0.0, 1u, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(2.0, 2u, 0.90f)).Level, ThermalLevel::High);

    // First discrete Emergency sample must not inherit predictive channel's generations or dwell.
    ThermalSample mixed = MakeHeadroomSample(3.0, 3u, 0.90f);
    mixed.OsThermalStatus = ThermalLevel::Emergency;
    mixed.HasOsThermalStatus = true;
    EXPECT_EQ(governor.Update(mixed).Level, ThermalLevel::High);

    // Confirming discrete Emergency across its own generation and dwell advances to Emergency.
    ThermalSample mixedConfirm = MakeHeadroomSample(4.5, 4u, 0.90f);
    mixedConfirm.OsThermalStatus = ThermalLevel::Emergency;
    mixedConfirm.HasOsThermalStatus = true;
    const ThermalRecommendation emergency = governor.Update(mixedConfirm);
    EXPECT_EQ(emergency.Level, ThermalLevel::Emergency);
    EXPECT_TRUE(emergency.DiscreteChannelTriggered);
}

TEST(AdaptiveThermalGovernorTests, ClockRollbackResetsPendingDwellAndPreservesCurrentLevel)
{
    ThermalGovernorConfig config;
    config.PredictiveConfirmGenerations = 2u;
    config.PredictiveEscalationDwellSeconds = 1.0;

    AdaptiveThermalGovernor governor(config);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(10.0, 1u, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(11.0, 2u, 0.90f)).Level, ThermalLevel::High);

    // Start cooldown then roll back the clock.
    EXPECT_EQ(governor.Update(MakeHeadroomSample(12.0, 3u, 0.10f)).Level, ThermalLevel::High);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(8.0, 4u, 0.10f)).Level, ThermalLevel::High);
    EXPECT_EQ(governor.GetClockRollbackCount(), 1u);

    // After rollback, confirmation restarts from the new baseline rather than using negative dt.
    EXPECT_EQ(governor.Update(MakeHeadroomSample(9.0, 5u, 0.10f)).Level, ThermalLevel::High);
}

TEST(AdaptiveThermalGovernorTests, NonFiniteInputsAreIgnoredWithoutPoisoningState)
{
    ThermalGovernorConfig config;
    config.PredictiveConfirmGenerations = 2u;
    config.PredictiveEscalationDwellSeconds = 1.0;

    AdaptiveThermalGovernor governor(config);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(0.0, 1u, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(1.0, 2u, 0.90f)).Level, ThermalLevel::High);

    const float nanValue = std::numeric_limits<float>::quiet_NaN();
    const float infValue = std::numeric_limits<float>::infinity();

    ThermalSample nanTimestamp = MakeHeadroomSample(nanValue, 3u, 0.0f);
    EXPECT_EQ(governor.Update(nanTimestamp).Level, ThermalLevel::High);

    ThermalSample nanHeadroom = MakeHeadroomSample(2.0, 4u, nanValue);
    EXPECT_EQ(governor.Update(nanHeadroom).Level, ThermalLevel::High);

    ThermalSample infHeadroom = MakeHeadroomSample(3.0, 5u, infValue);
    infHeadroom.GpuDriftRatio = -infValue;
    infHeadroom.HasGpuDriftRatio = true;
    infHeadroom.SocTemperatureCelsius = nanValue;
    infHeadroom.HasSocTemperature = true;
    EXPECT_EQ(governor.Update(infHeadroom).Level, ThermalLevel::High);

    EXPECT_GE(governor.GetInvalidSampleCount(), 5u);
}

TEST(AdaptiveThermalGovernorTests, BatteryAndBatterySaverBiasLowerEscalationThresholds)
{
    ThermalGovernorConfig config;
    config.HeadroomElevatedThreshold = 0.72f;
    config.BatteryHeadroomBias = 0.05f;
    config.BatterySaverHeadroomBias = 0.08f;
    config.PredictiveConfirmGenerations = 2u;
    config.PredictiveEscalationDwellSeconds = 1.0;

    AdaptiveThermalGovernor governor(config);

    // On AC power, 0.68 sits below the 0.72 Elevated threshold.
    EXPECT_EQ(governor.Update(MakeHeadroomSample(0.0, 1u, 0.68f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(2.0, 2u, 0.68f)).Level, ThermalLevel::Nominal);

    // On battery, threshold drops to 0.67 so 0.68 escalates to Elevated.
    ThermalSample batteryOne = MakeHeadroomSample(3.0, 3u, 0.68f);
    batteryOne.OnBattery = true;
    ThermalSample batteryTwo = MakeHeadroomSample(4.5, 4u, 0.68f);
    batteryTwo.OnBattery = true;
    EXPECT_EQ(governor.Update(batteryOne).Level, ThermalLevel::Nominal);
    const ThermalRecommendation onBatteryRec = governor.Update(batteryTwo);
    EXPECT_EQ(onBatteryRec.Level, ThermalLevel::Elevated);
    EXPECT_TRUE(onBatteryRec.BatteryBiasActive);

    // Battery saver shifts the threshold down further (0.72 - 0.05 - 0.08 = 0.59).
    governor.Reset();
    ThermalSample saverOne = MakeHeadroomSample(0.0, 1u, 0.60f);
    saverOne.OnBattery = true;
    saverOne.BatterySaverEnabled = true;
    ThermalSample saverTwo = MakeHeadroomSample(1.5, 2u, 0.60f);
    saverTwo.OnBattery = true;
    saverTwo.BatterySaverEnabled = true;
    EXPECT_EQ(governor.Update(saverOne).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(saverTwo).Level, ThermalLevel::Elevated);
}

TEST(AdaptiveThermalGovernorTests, GenerationWraparoundAcrossUint32MaxAdvancesConfirmation)
{
    ThermalGovernorConfig config;
    config.PredictiveConfirmGenerations = 3u;
    config.PredictiveEscalationDwellSeconds = 2.0;

    AdaptiveThermalGovernor governor(config);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(0.0, 0xFFFFFFFEu, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(1.0, 0xFFFFFFFFu, 0.90f)).Level, ThermalLevel::Nominal);

    // Wrapping from 0xFFFFFFFE -> 0xFFFFFFFF -> 0x00000000 confirms escalation across uint32_t max.
    const ThermalRecommendation wrapped = governor.Update(MakeHeadroomSample(2.0, 0x00000000u, 0.90f));
    EXPECT_EQ(wrapped.Level, ThermalLevel::High);

    // Replaying an older generation (0xFFFFFFFF) after wrapping to 0x00000000 must not advance confirmation.
    governor.Reset();
    EXPECT_EQ(governor.Update(MakeHeadroomSample(0.0, 0xFFFFFFFEu, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(1.0, 0x00000000u, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(3.0, 0xFFFFFFFFu, 0.90f)).Level, ThermalLevel::Nominal);
    EXPECT_EQ(governor.Update(MakeHeadroomSample(4.0, 0x00000001u, 0.90f)).Level, ThermalLevel::High);
}

TEST(AdaptiveThermalGovernorTests, PlatformSamplerPopulatesFiniteTimestampWhenSupported)
{
    ThermalSample sample;
    const bool sampled = SamplePlatformThermal(sample);
    EXPECT_TRUE(std::isfinite(sample.TimestampSeconds));
    if (sampled)
        EXPECT_GT(sample.Generation, 0u);
}
