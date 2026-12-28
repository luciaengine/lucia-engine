#include "Audio/AudioDiff.h"
#include "Audio/AudioMixerDsp.h"
#include "Audio/BinauralSpatializer.h"
#include "Audio/ReverbZone.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Audio;

namespace
{

constexpr uint32 kSampleRate = 48000u;

std::vector<float32> MakeSine(float32 freqHz, float32 amplitude, size_t frames)
{
    std::vector<float32> out(frames);
    for (size_t i = 0u; i < frames; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(kSampleRate);
        out[i] = amplitude * std::sin(2.0f * std::numbers::pi_v<float32> * freqHz * t);
    }
    return out;
}

std::vector<float32> MakeInterleavedStereo(std::span<const float32> mono)
{
    std::vector<float32> out(mono.size() * 2u);
    for (size_t i = 0u; i < mono.size(); ++i)
    {
        out[i * 2u] = mono[i];
        out[i * 2u + 1u] = mono[i];
    }
    return out;
}

std::pair<std::vector<float32>, std::vector<float32>> DeinterleaveStereo(
    std::span<const float32> stereo)
{
    const size_t frames = stereo.size() / 2u;
    std::vector<float32> left(frames);
    std::vector<float32> right(frames);
    for (size_t i = 0u; i < frames; ++i)
    {
        left[i] = stereo[i * 2u];
        right[i] = stereo[i * 2u + 1u];
    }
    return {left, right};
}

size_t FindPeakIndex(std::span<const float32> samples)
{
    size_t bestIdx = 0u;
    float32 bestAbs = -1.0f;
    for (size_t i = 0u; i < samples.size(); ++i)
    {
        const float32 a = std::fabs(samples[i]);
        if (a > bestAbs)
        {
            bestAbs = a;
            bestIdx = i;
        }
    }
    return bestIdx;
}

float32 LinearToDbTest(float32 linear)
{
    return 20.0f * std::log10(std::max(1.0e-6f, linear));
}

} // namespace

// ── BinauralSpatializer ────────────────────────────────────────────────────

TEST(BinauralSpatializerTest, WoodworthItdMatchesFormulaAndMedianPlaneIsSymmetric)
{
    BinauralConfig cfg{};
    cfg.SampleRate = kSampleRate;
    cfg.HeadRadiusMeters = 0.0875f;
    cfg.SpeedOfSoundMetersPerSecond = 343.0f;
    cfg.Interpolation = DelayInterpolationMode::Hermite;
    BinauralSpatializer spatializer(cfg);

    // Check Woodworth analytical formula across lateral angles.
    const std::array<float32, 5> anglesDeg{0.0f, 30.0f, 60.0f, 90.0f, -90.0f};
    for (float32 deg : anglesDeg)
    {
        const float32 rad = deg * (std::numbers::pi_v<float32> / 180.0f);
        const float32 expected =
            (cfg.HeadRadiusMeters / cfg.SpeedOfSoundMetersPerSecond) *
            (std::fabs(rad) + std::sin(std::fabs(rad)));
        const float32 actual = BinauralSpatializer::ComputeWoodworthItdSeconds(
            rad, cfg.HeadRadiusMeters, cfg.SpeedOfSoundMetersPerSecond);
        EXPECT_NEAR(expected, actual, 1.0e-7f);
    }

    // Left-handed basis check: +Z forward, +Y up puts +X at right ear (+localX).
    const Mathematics::Vector3 rightLocal = BinauralSpatializer::WorldOffsetToListenerLocal(
        {5.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f});
    EXPECT_NEAR(5.0f, rightLocal.x, 1.0e-5f);
    EXPECT_NEAR(0.0f, rightLocal.y, 1.0e-5f);
    EXPECT_NEAR(0.0f, rightLocal.z, 1.0e-5f);

    // Median plane symmetry (front and back).
    for (const Mathematics::Vector3& dir :
         {Mathematics::Vector3{0.0f, 0.0f, 1.0f}, Mathematics::Vector3{0.0f, 0.0f, -1.0f}})
    {
        const BinauralParameters p = spatializer.ComputeParameters(dir);
        EXPECT_FLOAT_EQ(0.0f, p.ItdSeconds);
        EXPECT_FLOAT_EQ(p.DelaySamplesL, p.DelaySamplesR);
        EXPECT_FLOAT_EQ(p.GainL, p.GainR);
        EXPECT_FLOAT_EQ(p.HeadShadowCutoffHzL, p.HeadShadowCutoffHzR);

        spatializer.Reset();
        spatializer.SetDirection(dir, true);
        const std::vector<float32> mono = MakeSine(1000.0f, 0.5f, 512u);
        std::vector<float32> left(mono.size());
        std::vector<float32> right(mono.size());
        spatializer.ProcessStereoBlock(mono, left, right);
        EXPECT_TRUE(ComparePcm(left, right, 1.0e-6f).Matches);
    }
}

TEST(BinauralSpatializerTest, ImpulseArrivalAndFrequencyDependentIldMirrorCorrectly)
{
    for (DelayInterpolationMode mode : {DelayInterpolationMode::Linear, DelayInterpolationMode::Hermite})
    {
        BinauralConfig cfg{};
        cfg.SampleRate = kSampleRate;
        cfg.Interpolation = mode;
        BinauralSpatializer spatializer(cfg);

        std::vector<float32> impulse(256u, 0.0f);
        impulse[10u] = 1.0f;

        // Hard right (+X): right ear leads by Woodworth max ITD (~31.5 samples at 48 kHz).
        spatializer.SetDirection({1.0f, 0.0f, 0.0f}, true);
        spatializer.Reset();
        std::vector<float32> rightCaseL(impulse.size());
        std::vector<float32> rightCaseR(impulse.size());
        spatializer.ProcessStereoBlock(impulse, rightCaseL, rightCaseR);

        const size_t peakR = FindPeakIndex(rightCaseR);
        const size_t peakL = FindPeakIndex(rightCaseL);
        EXPECT_LT(peakR, peakL);
        EXPECT_NEAR(31.5f, static_cast<float32>(peakL - peakR), 2.0f);

        // Hard left (-X): exact mirror.
        spatializer.SetDirection({-1.0f, 0.0f, 0.0f}, true);
        spatializer.Reset();
        std::vector<float32> leftCaseL(impulse.size());
        std::vector<float32> leftCaseR(impulse.size());
        spatializer.ProcessStereoBlock(impulse, leftCaseL, leftCaseR);
        EXPECT_TRUE(ComparePcm(rightCaseR, leftCaseL, 1.0e-5f).Matches);
        EXPECT_TRUE(ComparePcm(rightCaseL, leftCaseR, 1.0e-5f).Matches);

        // Frequency-dependent head shadow: 5 kHz drops much more in contralateral ear than 250 Hz.
        const std::vector<float32> lowTone = MakeSine(250.0f, 0.5f, 4096u);
        const std::vector<float32> highTone = MakeSine(5000.0f, 0.5f, 4096u);

        spatializer.SetDirection({1.0f, 0.0f, 0.0f}, true);
        spatializer.Reset();
        std::vector<float32> lowL(lowTone.size()), lowR(lowTone.size());
        spatializer.ProcessStereoBlock(lowTone, lowL, lowR);
        const float32 lowRatio =
            ComputeRms(std::span<const float32>(lowL.data() + 1024u, 3072u)) /
            ComputeRms(std::span<const float32>(lowR.data() + 1024u, 3072u));

        spatializer.Reset();
        std::vector<float32> highL(highTone.size()), highR(highTone.size());
        spatializer.ProcessStereoBlock(highTone, highL, highR);
        const float32 highRatio =
            ComputeRms(std::span<const float32>(highL.data() + 1024u, 3072u)) /
            ComputeRms(std::span<const float32>(highR.data() + 1024u, 3072u));

        EXPECT_LT(lowRatio, 0.7f);
        EXPECT_LT(highRatio, lowRatio * 0.55f);
    }

    // Continuous pan slew stays finite and artifact-free.
    BinauralSpatializer panner;
    panner.SetDirection({-1.0f, 0.0f, 0.0f}, true);
    const std::vector<float32> tone = MakeSine(440.0f, 0.4f, 4096u);
    std::vector<float32> stereo = MakeInterleavedStereo(tone);
    for (size_t offset = 0u; offset < tone.size(); offset += 128u)
    {
        const float32 frac = static_cast<float32>(offset) / static_cast<float32>(tone.size());
        panner.SetDirection({-1.0f + 2.0f * frac, 0.0f, 0.25f}, false);
        panner.ProcessInterleavedStereo(
            std::span<float32>(stereo.data() + offset * 2u, 256u), 2u);
    }
    for (float32 s : stereo)
    {
        ASSERT_TRUE(std::isfinite(s));
        EXPECT_LT(std::fabs(s), 1.5f);
    }
}

// ── AudioMixerDsp ──────────────────────────────────────────────────────────

TEST(AudioMixerDspTest, ParametricEqBoostsAndCutsExpectedBandsAndBypassesCleanly)
{
    const std::vector<float32> lowTone = MakeSine(100.0f, 0.2f, 4800u);
    const std::vector<float32> midTone = MakeSine(1200.0f, 0.2f, 4800u);
    const std::vector<float32> highTone = MakeSine(8000.0f, 0.2f, 4800u);

    // Disabled rack is bit-exact passthrough.
    BusDspRack rack(kSampleRate);
    std::vector<float32> bypassed = MakeInterleavedStereo(midTone);
    const std::vector<float32> original = bypassed;
    rack.ProcessInterleaved(bypassed, 2u);
    EXPECT_TRUE(ComparePcm(original, bypassed, 0.0f).Matches);

    // Configure +9 dB low shelf @ 200 Hz, +9 dB mid peak @ 1.2 kHz, -12 dB high shelf @ 6 kHz.
    BusDspSettings settings{};
    settings.Eq.Enabled = true;
    settings.Eq.LowFreqHz = 200.0f;
    settings.Eq.LowGainDb = 9.0f;
    settings.Eq.MidFreqHz = 1200.0f;
    settings.Eq.MidGainDb = 9.0f;
    settings.Eq.MidQ = 2.0f;
    settings.Eq.HighFreqHz = 6000.0f;
    settings.Eq.HighGainDb = -12.0f;
    rack.SetSettings(settings);

    auto measureGainDb = [&](const std::vector<float32>& mono) -> float32 {
        rack.Reset();
        std::vector<float32> buf = MakeInterleavedStereo(mono);
        rack.ProcessInterleaved(buf, 2u);
        const auto [l, r] = DeinterleaveStereo(buf);
        const float32 inRms = ComputeRms(std::span<const float32>(mono.data() + 1200u, 3600u));
        const float32 outRms = ComputeRms(std::span<const float32>(l.data() + 1200u, 3600u));
        EXPECT_TRUE(ComparePcm(l, r, 1.0e-5f).Matches);
        return LinearToDbTest(outRms / inRms);
    };

    const float32 lowDb = measureGainDb(lowTone);
    const float32 midDb = measureGainDb(midTone);
    const float32 highDb = measureGainDb(highTone);
    EXPECT_GT(lowDb, 6.0f);
    EXPECT_GT(midDb, 6.5f);
    EXPECT_LT(highDb, -6.0f);
}

TEST(AudioMixerDspTest, CompressorLimiterAndSidechainDuckingRespondAccurately)
{
    BusCompressor comp(kSampleRate);
    CompressorParams params{};
    params.Enabled = true;
    params.ThresholdDb = -12.0f;
    params.Ratio = 4.0f;
    params.AttackMs = 1.0f;
    params.ReleaseMs = 20.0f;
    params.KneeDb = 0.0f;
    params.MakeupGainDb = 0.0f;
    comp.SetParameters(params);

    // 1. Below threshold (-24 dBFS peak = ~0.063) -> near 0 dB gain reduction.
    const std::vector<float32> quiet = MakeSine(1000.0f, 0.063f, 4800u);
    std::vector<float32> quietStereo = MakeInterleavedStereo(quiet);
    comp.ProcessInterleaved(quietStereo, 2u);
    EXPECT_LT(comp.GetGainReductionDb(), 0.1f);

    // 2. Full-scale 0 dBFS peak (+12 dB over -12 dB threshold, 4:1 ratio -> ~9 dB GR).
    comp.Reset();
    const std::vector<float32> loud = MakeSine(1000.0f, 1.0f, 9600u);
    std::vector<float32> loudStereo = MakeInterleavedStereo(loud);
    comp.ProcessInterleaved(loudStereo, 2u);
    EXPECT_NEAR(9.0f, comp.GetGainReductionDb(), 1.0f);

    // 3. Limiter clamps hot transient strictly at or below ceiling (-3 dB ≈ 0.7079).
    comp.Reset();
    CompressorParams limParams{};
    limParams.Enabled = false;
    limParams.LimiterEnabled = true;
    limParams.LimiterCeilingDb = -3.0f;
    comp.SetParameters(limParams);
    const float32 ceilingLin = std::pow(10.0f, -3.0f / 20.0f);
    std::vector<float32> hot(1024u, 2.5f);
    comp.ProcessInterleaved(hot, 2u);
    for (float32 s : hot)
        EXPECT_LE(std::fabs(s), ceilingLin + 1.0e-5f);
    EXPECT_GT(comp.GetGainReductionDb(), 6.0f);

    // 4. Sidechain ducking: quiet bus (0.1) ducks under strong external key (0.9) and recovers.
    comp.Reset();
    CompressorParams scParams{};
    scParams.Enabled = true;
    scParams.ThresholdDb = -18.0f;
    scParams.Ratio = 8.0f;
    scParams.AttackMs = 2.0f;
    scParams.ReleaseMs = 25.0f;
    scParams.KneeDb = 0.0f;
    scParams.SidechainSourceBus = 4u;
    scParams.SidechainSensitivity = 1.0f;
    comp.SetParameters(scParams);

    const std::vector<float32> bed = MakeSine(330.0f, 0.1f, 9600u);
    std::vector<float32> duckedBuf = MakeInterleavedStereo(bed);
    comp.ProcessInterleaved(duckedBuf, 2u, 0.9f);
    const float32 duckedGr = comp.GetGainReductionDb();
    const auto [duckL, duckR] = DeinterleaveStereo(duckedBuf);
    (void)duckR;
    EXPECT_GT(duckedGr, 10.0f);

    std::vector<float32> recoveredBuf = MakeInterleavedStereo(bed);
    comp.ProcessInterleaved(recoveredBuf, 2u, 0.0f);
    const auto [recL, recR] = DeinterleaveStereo(recoveredBuf);
    (void)recR;
    EXPECT_GT(ComputeRms(std::span<const float32>(recL.data() + 4800u, 4800u)),
              ComputeRms(std::span<const float32>(duckL.data() + 4800u, 4800u)) * 2.5f);
}

TEST(AudioMixerDspTest, MixerSnapshotsCrossfadeInterruptAndSnapImmediately)
{
    MixerSnapshotManager mgr;

    MixerSnapshot explore{};
    explore.Name = "Explore";
    explore.Buses[1].Volume = 0.8f;
    explore.Buses[1].Eq.Enabled = false;
    explore.Buses[1].Eq.LowGainDb = 0.0f;
    explore.ReverbWetMix = 0.15f;

    MixerSnapshot combat{};
    combat.Name = "Combat";
    combat.Buses[1].Volume = 0.2f;
    combat.Buses[1].Eq.Enabled = true;
    combat.Buses[1].Eq.LowGainDb = 8.0f;
    combat.ReverbWetMix = 0.55f;

    MixerSnapshot menu{};
    menu.Name = "Menu";
    menu.Buses[1].Volume = 1.0f;
    menu.ReverbWetMix = 0.0f;

    mgr.SaveSnapshot(explore);
    mgr.SaveSnapshot(combat);
    mgr.SaveSnapshot(menu);
    EXPECT_EQ(3u, mgr.GetSnapshotCount());
    ASSERT_NE(nullptr, mgr.FindSnapshot("Combat"));
    EXPECT_FALSE(mgr.TransitionTo("Nonexistent", 1.0f, explore));

    ASSERT_TRUE(mgr.TransitionTo("Combat", 1.0f, explore));
    EXPECT_TRUE(mgr.IsTransitioning());
    EXPECT_EQ("Combat", mgr.GetActiveSnapshotName());

    MixerSnapshot blended{};
    ASSERT_TRUE(mgr.Advance(0.5f, blended));
    EXPECT_NEAR(0.5f, mgr.GetTransitionProgress(), 1.0e-5f);
    EXPECT_NEAR(0.5f, blended.Buses[1].Volume, 1.0e-4f);
    EXPECT_NEAR(4.0f, blended.Buses[1].Eq.LowGainDb, 1.0e-3f);
    EXPECT_NEAR(0.35f, blended.ReverbWetMix, 1.0e-4f);

    // Interrupt mid-transition toward Menu starting seamlessly from current blended state.
    ASSERT_TRUE(mgr.TransitionTo("Menu", 1.0f, blended));
    MixerSnapshot retargeted{};
    ASSERT_TRUE(mgr.Advance(0.0f, retargeted));
    EXPECT_NEAR(0.5f, retargeted.Buses[1].Volume, 1.0e-4f);
    ASSERT_TRUE(mgr.Advance(1.0f, retargeted));
    EXPECT_FALSE(mgr.IsTransitioning());
    EXPECT_NEAR(1.0f, retargeted.Buses[1].Volume, 1.0e-5f);
    EXPECT_NEAR(0.0f, retargeted.ReverbWetMix, 1.0e-5f);

    // Duration 0 snaps immediately.
    ASSERT_TRUE(mgr.TransitionTo("Combat", 0.0f, retargeted));
    EXPECT_FALSE(mgr.IsTransitioning());
    MixerSnapshot snapped{};
    ASSERT_TRUE(mgr.Advance(0.0f, snapped));
    EXPECT_NEAR(0.2f, snapped.Buses[1].Volume, 1.0e-5f);
    EXPECT_TRUE(mgr.RemoveSnapshot("Menu"));
    EXPECT_EQ(2u, mgr.GetSnapshotCount());
}

// ── ReverbZone ─────────────────────────────────────────────────────────────

TEST(ReverbZoneTest, SphereAndBoxWeightsBlendByDistanceAndPriority)
{
    ReverbZoneParameters base{0.2f, 0.4f, 0.05f, 0.3f, 1.0f};

    ReverbZone cavern{};
    cavern.Id = 1u;
    cavern.Shape = ReverbZoneShape::Sphere;
    cavern.Center = {0.0f, 0.0f, 0.0f};
    cavern.InnerRadius = 10.0f;
    cavern.OuterRadius = 20.0f;
    cavern.Priority = 0;
    cavern.Parameters = {0.9f, 0.2f, 0.65f, 4.0f, 1.2f};

    ReverbZone sideRoom{};
    sideRoom.Id = 2u;
    sideRoom.Shape = ReverbZoneShape::Box;
    sideRoom.Center = {2.0f, 0.0f, 0.0f};
    sideRoom.BoxHalfExtents = {3.0f, 3.0f, 3.0f};
    sideRoom.BoxFadeDistance = 2.0f;
    sideRoom.Priority = 10;
    sideRoom.Parameters = {0.35f, 0.75f, 0.30f, 0.6f, 0.9f};

    ReverbZoneManager mgr;
    mgr.AddOrUpdateZone(cavern);
    mgr.AddOrUpdateZone(sideRoom);
    EXPECT_EQ(2u, mgr.ZoneCount());

    // Outside all zones -> exact base parameters.
    const ReverbZoneParameters outside = mgr.Evaluate({30.0f, 0.0f, 0.0f}, base);
    EXPECT_NEAR(base.WetMix, outside.WetMix, 1.0e-5f);
    EXPECT_NEAR(base.Rt60Seconds, outside.Rt60Seconds, 1.0e-5f);

    // Inside cavern fade margin (distance 15 m, halfway between 10 m and 20 m -> smooth weight 0.5).
    const ReverbZoneParameters fade = mgr.Evaluate({15.0f, 0.0f, 0.0f}, base);
    EXPECT_NEAR(0.5f * (base.WetMix + cavern.Parameters.WetMix), fade.WetMix, 1.0e-4f);
    EXPECT_NEAR(0.5f * (base.Rt60Seconds + cavern.Parameters.Rt60Seconds), fade.Rt60Seconds, 1.0e-4f);

    // Inside cavern core but outside side room -> exact cavern parameters.
    const ReverbZoneParameters inCavern = mgr.Evaluate({-8.0f, 0.0f, 0.0f}, base);
    EXPECT_NEAR(cavern.Parameters.WetMix, inCavern.WetMix, 1.0e-5f);
    EXPECT_NEAR(cavern.Parameters.Rt60Seconds, inCavern.Rt60Seconds, 1.0e-5f);

    // Inside higher-priority nested box room -> overrides cavern completely.
    const ReverbZoneParameters inRoom = mgr.Evaluate({2.0f, 0.0f, 0.0f}, base);
    EXPECT_NEAR(sideRoom.Parameters.WetMix, inRoom.WetMix, 1.0e-5f);
    EXPECT_NEAR(sideRoom.Parameters.Damping, inRoom.Damping, 1.0e-5f);

    // Halfway across box fade (x = 6.0 -> outsideDist = 1.0 of 2.0 fade -> weight 0.5).
    const ReverbZoneParameters boxFade = mgr.Evaluate({6.0f, 0.0f, 0.0f}, base);
    EXPECT_NEAR(0.5f * (cavern.Parameters.WetMix + sideRoom.Parameters.WetMix), boxFade.WetMix, 1.0e-4f);

    // Equal-priority overlapping zones produce normalized weighted average.
    ReverbZone secondCavern = cavern;
    secondCavern.Id = 3u;
    secondCavern.Parameters = {0.5f, 0.6f, 0.25f, 1.5f, 1.0f};
    mgr.AddOrUpdateZone(secondCavern);
    const ReverbZoneParameters overlap = mgr.Evaluate({-8.0f, 0.0f, 0.0f}, base);
    EXPECT_NEAR(0.45f, overlap.WetMix, 1.0e-4f);
    EXPECT_NEAR(2.75f, overlap.Rt60Seconds, 1.0e-4f);

    // Effective room size increases with RT60 and DecayScale.
    EXPECT_GT(cavern.Parameters.ComputeEffectiveRoomSize(), sideRoom.Parameters.ComputeEffectiveRoomSize());

    // Disabled zone is ignored.
    sideRoom.Enabled = false;
    mgr.AddOrUpdateZone(sideRoom);
    EXPECT_FLOAT_EQ(0.0f, mgr.FindZone(2u)->ComputeWeight({2.0f, 0.0f, 0.0f}));
    EXPECT_TRUE(mgr.RemoveZone(3u));
    EXPECT_EQ(2u, mgr.ZoneCount());
}
