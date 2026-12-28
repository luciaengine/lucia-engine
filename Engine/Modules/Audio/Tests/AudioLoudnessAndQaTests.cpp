#include "Audio/AudioQaGate.h"
#include "Audio/BeatGridSync.h"
#include "Audio/DialogueDucker.h"
#include "Audio/LoudnessMeter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Audio;

namespace
{

constexpr uint32 kDefaultSampleRate = 48000u;

float32 DbToLinearFloat(float32 decibels)
{
    return std::pow(10.0f, decibels * 0.05f);
}

std::vector<float32> MakeSineMono(float64 frequencyHz,
                                  float64 amplitude,
                                  size_t frameCount,
                                  uint32 sampleRate,
                                  float64 phaseRadians = 0.0)
{
    std::vector<float32> samples(frameCount, 0.0f);
    const float64 twoPi = 2.0 * std::numbers::pi_v<float64>;
    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        const float64 timeSeconds = static_cast<float64>(frameIndex) / static_cast<float64>(sampleRate);
        samples[frameIndex] = static_cast<float32>(amplitude * std::sin(twoPi * frequencyHz * timeSeconds + phaseRadians));
    }
    return samples;
}

std::vector<float32> MakeInterleavedStereoFromMono(const std::vector<float32>& mono)
{
    std::vector<float32> stereo(mono.size() * 2u, 0.0f);
    for (size_t frameIndex = 0u; frameIndex < mono.size(); ++frameIndex)
    {
        stereo[frameIndex * 2u] = mono[frameIndex];
        stereo[frameIndex * 2u + 1u] = mono[frameIndex];
    }
    return stereo;
}

void AppendSineSegmentStereo(std::vector<float32>& outStereo,
                             float64 frequencyHz,
                             float64 rmsDbFs,
                             float64 durationSeconds,
                             uint32 sampleRate)
{
    const size_t frameCount = static_cast<size_t>(std::llround(durationSeconds * static_cast<float64>(sampleRate)));
    const float64 perChannelAmplitude = std::pow(10.0, rmsDbFs * 0.05);
    const std::vector<float32> mono = MakeSineMono(frequencyHz, perChannelAmplitude, frameCount, sampleRate);
    const std::vector<float32> stereo = MakeInterleavedStereoFromMono(mono);
    outStereo.insert(outStereo.end(), stereo.begin(), stereo.end());
}

} // namespace

// ── LoudnessMeter & TruePeakDetector ───────────────────────────────────────

TEST(LoudnessMeterTest, Calibrates1kHzMinus23LufsAcrossSampleRates)
{
    // A mono 1 kHz sine at -23 dBFS RMS (amplitude = sqrt(2) * 10^(-23/20)) reads -23 LUFS.
    const float64 monoAmplitude = std::numbers::sqrt2_v<float64> * std::pow(10.0, -23.0 * 0.05);
    for (uint32 sampleRate : {44100u, 48000u, 96000u})
    {
        const size_t frameCount = static_cast<size_t>(sampleRate) * 4u;
        const std::vector<float32> sine = MakeSineMono(1000.0, monoAmplitude, frameCount, sampleRate);

        LoudnessMeterConfig config{};
        config.SampleRate = sampleRate;
        config.Channels = 1u;
        LoudnessMeter meter(config);
        meter.ProcessInterleaved(sine, 1u);

        EXPECT_TRUE(meter.HasMomentaryWindow());
        EXPECT_TRUE(meter.HasShortTermWindow());
        EXPECT_NEAR(-23.0, meter.GetMomentaryLufs(), 0.15) << "sampleRate=" << sampleRate;
        EXPECT_NEAR(-23.0, meter.GetShortTermLufs(), 0.15) << "sampleRate=" << sampleRate;
        EXPECT_NEAR(-23.0, meter.GetIntegratedLufs(), 0.15) << "sampleRate=" << sampleRate;
    }

    // Dual-mono stereo 1 kHz sine at -23 dBFS peak (summed energy = -23 dBFS RMS) reads -23 LUFS.
    const float64 stereoPeakAmplitude = std::pow(10.0, -23.0 * 0.05);
    const std::vector<float32> stereoMono =
        MakeSineMono(1000.0, stereoPeakAmplitude, static_cast<size_t>(kDefaultSampleRate) * 4u, kDefaultSampleRate);
    const std::vector<float32> stereo = MakeInterleavedStereoFromMono(stereoMono);
    LoudnessMeter stereoMeter(LoudnessMeterConfig{kDefaultSampleRate, 2u, 10.0});
    stereoMeter.ProcessInterleaved(stereo, 2u);
    EXPECT_NEAR(-23.0, stereoMeter.GetIntegratedLufs(), 0.15);
}

TEST(LoudnessMeterTest, AppliesBs1770AbsoluteAndRelativeGating)
{
    LoudnessMeter meter(LoudnessMeterConfig{kDefaultSampleRate, 2u, 30.0});

    // Program: 2 s at -20 LUFS followed by 2 s at -75 LUFS (below absolute gate -70 LUFS).
    std::vector<float32> absProgram;
    AppendSineSegmentStereo(absProgram, 1000.0, -20.0, 2.0, kDefaultSampleRate);
    AppendSineSegmentStereo(absProgram, 1000.0, -75.0, 2.0, kDefaultSampleRate);
    meter.ProcessInterleaved(absProgram, 2u);
    // 17 full -20 LUFS blocks + 3 overlapping 400 ms/100 ms-hop tail blocks (0.75, 0.50, 0.25 power):
    // 10 * log10(18.5 / 20) - 20.0 = -20.3386 LUFS (all 3 tail blocks exceed -70 LUFS and -30 LUFS gates).
    EXPECT_NEAR(-20.339, meter.GetIntegratedLufs(), 0.05);

    // Program: 2 s at -20 LUFS followed by 2 s at -35 LUFS (below -30 LUFS relative gate).
    meter.Reset();
    std::vector<float32> relGatedProgram;
    AppendSineSegmentStereo(relGatedProgram, 1000.0, -20.0, 2.0, kDefaultSampleRate);
    AppendSineSegmentStereo(relGatedProgram, 1000.0, -35.0, 2.0, kDefaultSampleRate);
    meter.ProcessInterleaved(relGatedProgram, 2u);
    EXPECT_NEAR(-20.0, meter.GetIntegratedLufs(), 0.35);

    // Program: 2 s at -20 LUFS followed by 2 s at -25 LUFS (within 10 LU relative gate -> included).
    meter.Reset();
    std::vector<float32> ungatedProgram;
    AppendSineSegmentStereo(ungatedProgram, 1000.0, -20.0, 2.0, kDefaultSampleRate);
    AppendSineSegmentStereo(ungatedProgram, 1000.0, -25.0, 2.0, kDefaultSampleRate);
    meter.ProcessInterleaved(ungatedProgram, 2u);
    EXPECT_LT(meter.GetIntegratedLufs(), -21.0);
    EXPECT_GT(meter.GetIntegratedLufs(), -23.0);

    // Pure sub-threshold silence returns floor.
    meter.Reset();
    std::vector<float32> quiet(static_cast<size_t>(kDefaultSampleRate) * 2u, 0.0f);
    meter.ProcessInterleaved(quiet, 2u);
    EXPECT_DOUBLE_EQ(kMinLoudnessLufs, meter.GetIntegratedLufs());
}

TEST(LoudnessMeterTest, Respects51ChannelWeightsAndShortWindowFlags)
{
    const size_t frameCount = static_cast<size_t>(kDefaultSampleRate);
    const float64 amplitude = std::numbers::sqrt2_v<float64> * std::pow(10.0, -23.0 * 0.05);
    const std::vector<float32> tone = MakeSineMono(1000.0, amplitude, frameCount, kDefaultSampleRate);

    // LFE channel (index 3 in 5.1) carries zero weight.
    std::vector<float32> lfeOnly(frameCount * 6u, 0.0f);
    std::vector<float32> surroundOnly(frameCount * 6u, 0.0f);
    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        lfeOnly[frameIndex * 6u + 3u] = tone[frameIndex];
        surroundOnly[frameIndex * 6u + 4u] = tone[frameIndex];
    }

    LoudnessMeter meter(LoudnessMeterConfig{kDefaultSampleRate, 6u, 5.0});
    meter.ProcessInterleaved(lfeOnly, 6u);
    EXPECT_TRUE(meter.HasMomentaryWindow());
    EXPECT_FALSE(meter.HasShortTermWindow());
    EXPECT_DOUBLE_EQ(kMinLoudnessLufs, meter.GetIntegratedLufs());

    // Surround channel weight is 1.41 (+1.49 dB over front channel).
    meter.Reset();
    meter.ProcessInterleaved(surroundOnly, 6u);
    EXPECT_NEAR(-23.0 + 10.0 * std::log10(1.41), meter.GetIntegratedLufs(), 0.2);

    // Buffer shorter than 400 ms has no momentary window yet.
    meter.Reset();
    std::vector<float32> shortClip(static_cast<size_t>(kDefaultSampleRate / 5u), 0.1f);
    meter.ProcessInterleaved(shortClip, 1u);
    EXPECT_FALSE(meter.HasMomentaryWindow());
    EXPECT_EQ(0u, meter.GetGatingBlockCount());
}

TEST(LoudnessMeterTest, DetectsInterSampleTruePeakOvershootAndLimitsCleanly)
{
    // fs/4 sine shifted by pi/4: sample peak is 0.7071 (-3.01 dBFS), true peak is 1.0 (0.0 dBTP).
    const std::vector<float32> quarterFs = MakeSineMono(
        static_cast<float64>(kDefaultSampleRate) * 0.25,
        1.0,
        2048u,
        kDefaultSampleRate,
        std::numbers::pi_v<float64> * 0.25);

    float32 maxSamplePeak = 0.0f;
    for (float32 sample : quarterFs)
        maxSamplePeak = std::max(maxSamplePeak, std::fabs(sample));
    EXPECT_NEAR(1.0 / std::numbers::sqrt2_v<float64>, maxSamplePeak, 1.0e-5);

    TruePeakDetector detector;
    detector.ProcessInterleaved(quarterFs, 1u);
    detector.FlushTail(1u);
    EXPECT_NEAR(0.0, detector.GetMaxTruePeakDbTp(), 0.15);

    // Boost signal by +3 dB so true peak is +3.0 dBTP while sample peak is still 0 dBFS.
    std::vector<float32> hotStereo = MakeInterleavedStereoFromMono(quarterFs);
    const float32 hotGain = DbToLinearFloat(3.0f);
    for (float32& sample : hotStereo)
        sample *= hotGain;

    TruePeakLimiterConfig limiterConfig{};
    limiterConfig.CeilingDbTp = -1.0f;
    limiterConfig.LookaheadMs = 5.0f;
    limiterConfig.ReleaseMs = 40.0f;

    TruePeakLimiter limiter(kDefaultSampleRate, 2u, limiterConfig);
    std::vector<float32> limited = hotStereo;
    limiter.ProcessInterleaved(limited, 2u);
    const float32 limiterGainReductionDb = limiter.GetGainReductionDb();
    std::vector<float32> tail(static_cast<size_t>(limiter.GetLatencyFrames()) * 2u, 0.0f);
    limiter.Flush(tail, 2u);
    limited.insert(limited.end(), tail.begin(), tail.end());

    EXPECT_GT(limiterGainReductionDb, 3.0f);
    TruePeakDetector postDetector;
    postDetector.ProcessInterleaved(limited, 2u);
    postDetector.FlushTail(2u);
    EXPECT_LE(postDetector.GetMaxTruePeakDbTp(), -0.85);
}

TEST(LoudnessMeterTest, MasteringGainStageNormalizesToTargetLufsWithinBounds)
{
    std::vector<float32> quietStereo;
    AppendSineSegmentStereo(quietStereo, 1000.0, -30.0, 2.0, kDefaultSampleRate);

    MasteringGainStage stage{};
    stage.TargetLufs = -14.0;
    stage.MaxBoostDb = 24.0;
    stage.MaxCutDb = 24.0;
    stage.LimiterConfig = TruePeakLimiterConfig{-1.0f, 5.0f, 50.0f};

    const MasteringResult result = stage.NormalizeBuffer(quietStereo, 2u, kDefaultSampleRate);
    ASSERT_TRUE(result.Valid);
    EXPECT_NEAR(-30.0, result.InputIntegratedLufs, 0.25);
    EXPECT_NEAR(16.0, result.AppliedGainDb, 0.3);
    EXPECT_NEAR(-14.0, result.OutputIntegratedLufs, 0.35);
    EXPECT_LE(result.OutputMaxTruePeakDbTp, -0.85);

    // Clamp boost when input is far below target.
    std::vector<float32> veryQuietStereo;
    AppendSineSegmentStereo(veryQuietStereo, 1000.0, -50.0, 2.0, kDefaultSampleRate);
    stage.MaxBoostDb = 12.0;
    const MasteringResult clamped = stage.NormalizeBuffer(veryQuietStereo, 2u, kDefaultSampleRate);
    ASSERT_TRUE(clamped.Valid);
    EXPECT_NEAR(12.0, clamped.AppliedGainDb, 0.01);
}

// ── DialogueDucker ─────────────────────────────────────────────────────────

TEST(DialogueDuckerTest, TracksRmsAttackHoldReleaseAndMaxReductionFloor)
{
    DialogueDuckerConfig config{};
    config.ThresholdDb = -30.0f;
    config.Ratio = 10.0f;
    config.MaxReductionDb = 12.0f;
    config.AttackMs = 10.0f;
    config.HoldMs = 50.0f;
    config.ReleaseMs = 80.0f;
    config.RmsWindowMs = 5.0f;

    DialogueDucker ducker(kDefaultSampleRate, config);

    // Quiet sidechain below threshold leaves music untouched at unity.
    const std::vector<float32> quietVoice =
        MakeSineMono(400.0, DbToLinearFloat(-50.0f), 4800u, kDefaultSampleRate);
    std::vector<float32> music(4800u * 2u, 0.5f);
    ducker.ProcessBus(quietVoice, 1u, music, 2u);
    EXPECT_FLOAT_EQ(0.0f, ducker.GetCurrentGainReductionDb());
    EXPECT_FLOAT_EQ(1.0f, ducker.GetCurrentGainLinear());
    EXPECT_FLOAT_EQ(0.5f, music.back());

    // Strong dialogue engages smooth attack and clamps at MaxReductionDb = 12 dB.
    const std::vector<float32> loudVoice =
        MakeSineMono(400.0, 0.9, 9600u, kDefaultSampleRate);
    std::vector<float32> gains(loudVoice.size(), 1.0f);
    ducker.AnalyzeSidechain(loudVoice, 1u, gains);
    EXPECT_GT(gains[240u], gains[2400u]); // Attack descends smoothly instead of stepping instantly.
    EXPECT_NEAR(12.0f, ducker.GetCurrentGainReductionDb(), 0.25f);
    EXPECT_NEAR(DbToLinearFloat(-12.0f), ducker.GetCurrentGainLinear(), 0.02f);

    // Hold window keeps reduction flat right after speech stops.
    const size_t holdCheckFrames = 1440u; // 30 ms (< 50 ms hold, > 5 ms RMS window).
    const std::vector<float32> shortSilence(holdCheckFrames, 0.0f);
    std::vector<float32> holdGains(holdCheckFrames, 0.0f);
    ducker.AnalyzeSidechain(shortSilence, 1u, holdGains);
    EXPECT_TRUE(ducker.IsHolding());
    EXPECT_NEAR(12.0f, ducker.GetCurrentGainReductionDb(), 0.3f);

    // After hold expires, release recovers gain back toward 0 dB.
    const std::vector<float32> longSilence(static_cast<size_t>(kDefaultSampleRate), 0.0f);
    std::vector<float32> musicTail(longSilence.size() * 2u, 1.0f);
    ducker.ProcessBus(longSilence, 1u, musicTail, 2u);
    EXPECT_FALSE(ducker.IsHolding());
    EXPECT_LT(ducker.GetCurrentGainReductionDb(), 0.2f);
    EXPECT_GT(musicTail.back(), 0.97f);

    // ApplyBusGain multiplies stereo music uniformly by frame gains.
    std::vector<float32> bus{1.0f, -1.0f, 0.5f, -0.5f};
    const std::array<float32, 2> testGains{0.5f, 0.25f};
    DialogueDucker::ApplyBusGain(bus, 2u, testGains);
    EXPECT_FLOAT_EQ(0.5f, bus[0]);
    EXPECT_FLOAT_EQ(-0.5f, bus[1]);
    EXPECT_FLOAT_EQ(0.125f, bus[2]);
    EXPECT_FLOAT_EQ(-0.125f, bus[3]);
}

// ── BeatGridSync ───────────────────────────────────────────────────────────

TEST(BeatGridSyncTest, ResolvesMultiSegmentTempoMapAndQuantization)
{
    BeatGridSync grid(kDefaultSampleRate);
    const std::array<TempoMapEntry, 4> map{{
        {0.0, 120.0, TimeSignature{4u, 4u}},  // 0.5 s/beat -> beat 4 at 2.0 s (96000)
        {4.0, 140.0, TimeSignature{3u, 4u}},  // overwritten by duplicate below
        {4.0, 150.0, TimeSignature{3u, 4u}},  // 0.4 s/beat -> beat 10 at 4.4 s (211200)
        {10.0, 90.0, TimeSignature{6u, 8u}},  // 0.6667 s/beat
    }};
    grid.SetTempoMap(map);
    EXPECT_EQ(3u, grid.GetSegmentCount());

    EXPECT_EQ(0u, grid.BeatToSample(0.0));
    EXPECT_EQ(48000u, grid.BeatToSample(2.0));
    EXPECT_EQ(96000u, grid.BeatToSample(4.0));
    EXPECT_EQ(211200u, grid.BeatToSample(10.0));
    EXPECT_NEAR(4.0, grid.SampleToBeat(96000u), 1.0e-9);
    EXPECT_NEAR(10.0, grid.SampleToBeat(211200u), 1.0e-9);

    const BeatGridPosition segOneStart = grid.GetPositionAtSample(96000u);
    EXPECT_EQ(1u, segOneStart.SegmentIndex);
    EXPECT_EQ(1u, segOneStart.Bar);
    EXPECT_EQ(0u, segOneStart.BeatInBar);
    EXPECT_DOUBLE_EQ(150.0, segOneStart.Bpm);
    EXPECT_EQ(3u, segOneStart.Meter.BeatsPerBar);
    EXPECT_NEAR(0.0, segOneStart.PhaseInBeat, 1.0e-9);

    // Beat 11 is 1 beat into segment 2 (90 BPM, 6/8 -> bar 3, beat 1).
    const uint64 beat11Sample = grid.BeatToSample(11.0);
    EXPECT_EQ(243200u, beat11Sample);
    const BeatGridPosition segTwoPos = grid.GetPositionAtSample(beat11Sample);
    EXPECT_EQ(2u, segTwoPos.SegmentIndex);
    EXPECT_EQ(3u, segTwoPos.Bar);
    EXPECT_EQ(1u, segTwoPos.BeatInBar);
    EXPECT_EQ(6u, segTwoPos.Meter.BeatsPerBar);
    EXPECT_EQ(8u, segTwoPos.Meter.BeatUnit);

    // Quantization: exact boundary respects includeCurrent; mid-beat snaps forward.
    EXPECT_EQ(48000u, grid.QuantizeToNextBeat(48000u, true));
    EXPECT_EQ(72000u, grid.QuantizeToNextBeat(48000u, false));
    EXPECT_EQ(72000u, grid.QuantizeToNextBeat(50000u, true));

    // Next bar from beat 1.5 (sample 36000) is bar 1 at beat 4 (sample 96000).
    EXPECT_EQ(96000u, grid.QuantizeToNextBar(36000u, true));
    // Next 16th subdivision (4 per beat) from slightly past beat 0 is 0.25 beat (6000 samples).
    EXPECT_EQ(6000u, grid.QuantizeToNextSubdivision(100u, 4u, true));

    // Meter change clamping: beat 1..3 in 4/4 ending at beat 2 clamps NextBar to beat 2.
    const std::array<TempoMapEntry, 2> earlyChange{{
        {0.0, 120.0, TimeSignature{4u, 4u}},
        {2.0, 120.0, TimeSignature{3u, 4u}},
    }};
    grid.SetTempoMap(earlyChange);
    EXPECT_EQ(48000u, grid.QuantizeToNextBar(24000u, true));
}

// ── AudioQaGate ────────────────────────────────────────────────────────────

TEST(AudioQaGateTest, PassesCleanProgramAndFlagsEveryDefectCategory)
{
    AudioQaThresholds thresholds{};
    thresholds.ClippingSampleThreshold = 0.9999f;
    thresholds.MinClippingRunFrames = 3u;
    thresholds.MaxTruePeakDbTp = -1.0f;
    thresholds.SilenceThresholdDb = -60.0f;
    thresholds.MinSilenceDropoutMs = 250.0f;
    thresholds.MaxAbsDcOffset = 0.005f;
    thresholds.CheckLoudnessWindow = true;
    thresholds.TargetMinLufs = -24.0;
    thresholds.TargetMaxLufs = -14.0;
    AudioQaGate gate(thresholds);

    // 1. Clean -18 LUFS stereo 1 kHz sine passes with zero findings.
    std::vector<float32> clean;
    AppendSineSegmentStereo(clean, 1000.0, -18.0, 2.0, kDefaultSampleRate);
    const AudioQaReport cleanReport = gate.AnalyzeInterleaved(clean, 2u, kDefaultSampleRate);
    EXPECT_TRUE(cleanReport.Passed);
    EXPECT_TRUE(cleanReport.Findings.empty());
    EXPECT_NEAR(-18.0, cleanReport.IntegratedLufs, 0.2);

    // 2. Clipping run (>= 3 consecutive full-scale frames) is flagged; 2-frame spike is ignored.
    std::vector<float32> twoFrameSpike = clean;
    twoFrameSpike[2000u] = 1.0f;
    twoFrameSpike[2002u] = 1.0f;
    EXPECT_EQ(0u, gate.AnalyzeInterleaved(twoFrameSpike, 2u, kDefaultSampleRate).CountByType(AudioQaIssueType::DigitalClipping));

    std::vector<float32> clipped = clean;
    for (size_t offset = 0u; offset < 5u; ++offset)
        clipped[(1000u + offset) * 2u] = 1.0f;
    const AudioQaReport clipReport = gate.AnalyzeInterleaved(clipped, 2u, kDefaultSampleRate);
    EXPECT_FALSE(clipReport.Passed);
    EXPECT_EQ(1u, clipReport.CountByType(AudioQaIssueType::DigitalClipping));

    // 3. Inter-sample true-peak violation caught even when sample peak is below -1.0 dBFS.
    const std::vector<float32> interSampleMono = MakeSineMono(
        static_cast<float64>(kDefaultSampleRate) * 0.25,
        DbToLinearFloat(1.5f),
        static_cast<size_t>(kDefaultSampleRate),
        kDefaultSampleRate,
        std::numbers::pi_v<float64> * 0.25);
    const std::vector<float32> interSampleStereo = MakeInterleavedStereoFromMono(interSampleMono);
    AudioQaThresholds tpOnly = thresholds;
    tpOnly.CheckLoudnessWindow = false;
    const AudioQaReport tpReport = AudioQaGate(tpOnly).AnalyzeInterleaved(interSampleStereo, 2u, kDefaultSampleRate);
    EXPECT_FALSE(tpReport.Passed);
    EXPECT_LT(tpReport.MaxSamplePeakLinear, DbToLinearFloat(-1.0f));
    EXPECT_GT(tpReport.MaxTruePeakDbTp, 1.0);
    EXPECT_GE(tpReport.CountByType(AudioQaIssueType::TruePeakExceeded), 1u);

    // 4. Silence dropout of 300 ms triggers SilenceDropout.
    std::vector<float32> withDropout = clean;
    const size_t dropoutFrames = static_cast<size_t>(kDefaultSampleRate * 0.3);
    std::fill_n(withDropout.begin() + static_cast<std::ptrdiff_t>(kDefaultSampleRate), dropoutFrames * 2u, 0.0f);
    const AudioQaReport dropoutReport = gate.AnalyzeInterleaved(withDropout, 2u, kDefaultSampleRate);
    EXPECT_FALSE(dropoutReport.Passed);
    EXPECT_EQ(1u, dropoutReport.CountByType(AudioQaIssueType::SilenceDropout));

    // 5. DC offset on channel 1 only is reported on channel 1.
    std::vector<float32> withDc = clean;
    for (size_t frameIndex = 0u; frameIndex < withDc.size() / 2u; ++frameIndex)
        withDc[frameIndex * 2u + 1u] += 0.05f;
    const AudioQaReport dcReport = gate.AnalyzeInterleaved(withDc, 2u, kDefaultSampleRate);
    EXPECT_FALSE(dcReport.Passed);
    EXPECT_EQ(1u, dcReport.CountByType(AudioQaIssueType::DcOffsetExceeded));
    ASSERT_EQ(2u, dcReport.ChannelDcOffsets.size());
    EXPECT_NEAR(0.05, dcReport.ChannelDcOffsets[1], 0.002);

    // 6. Loudness out of window (both too quiet and too loud).
    std::vector<float32> tooQuiet;
    AppendSineSegmentStereo(tooQuiet, 1000.0, -35.0, 2.0, kDefaultSampleRate);
    const AudioQaReport quietReport = gate.AnalyzeInterleaved(tooQuiet, 2u, kDefaultSampleRate);
    EXPECT_FALSE(quietReport.Passed);
    EXPECT_EQ(1u, quietReport.CountByType(AudioQaIssueType::LoudnessOutOfWindow));

    std::vector<float32> tooLoud;
    AppendSineSegmentStereo(tooLoud, 1000.0, -8.0, 2.0, kDefaultSampleRate);
    const AudioQaReport loudReport = gate.AnalyzeInterleaved(tooLoud, 2u, kDefaultSampleRate);
    EXPECT_FALSE(loudReport.Passed);
    EXPECT_EQ(1u, loudReport.CountByType(AudioQaIssueType::LoudnessOutOfWindow));

    // 7. Non-finite sample triggers NonFiniteSample.
    std::vector<float32> withNan = clean;
    withNan[500u] = std::numeric_limits<float32>::quiet_NaN();
    const AudioQaReport nanReport = gate.AnalyzeInterleaved(withNan, 2u, kDefaultSampleRate);
    EXPECT_FALSE(nanReport.Passed);
    EXPECT_EQ(1u, nanReport.CountByType(AudioQaIssueType::NonFiniteSample));
}
