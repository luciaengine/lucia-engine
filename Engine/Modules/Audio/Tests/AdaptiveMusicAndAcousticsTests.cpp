#include "Audio/AcousticPropagation.h"
#include "Audio/AdaptiveMusic.h"
#include "Audio/MusicalPattern.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Audio;

namespace
{

// Axis-aligned enclosed box room raycast callback for deterministic propagation tests.
AcousticRaycastCallback MakeBoxRoomRaycast(const Mathematics::Vector3& halfExtents,
                                           const AcousticMaterial& material)
{
    return [halfExtents, material](const Mathematics::Vector3& origin,
                                   const Mathematics::Vector3& direction,
                                   float32 maxDistance) -> AcousticRayHit {
        float32 bestT = maxDistance;
        Mathematics::Vector3 bestNormal{};
        bool hitAny = false;

        for (size_t axis = 0u; axis < 3u; ++axis)
        {
            const float32 d = direction[axis];
            if (std::fabs(d) < 1.0e-6f)
                continue;

            const float32 o = origin[axis];
            const float32 bound = halfExtents[axis];

            for (float32 sign : {-1.0f, 1.0f})
            {
                const float32 plane = sign * bound;
                const float32 t = (plane - o) / d;
                if (t <= 1.0e-4f || t >= bestT)
                    continue;

                const Mathematics::Vector3 p = origin + direction * t;
                const size_t axisA = (axis + 1u) % 3u;
                const size_t axisB = (axis + 2u) % 3u;
                if (std::fabs(p[axisA]) <= halfExtents[axisA] + 1.0e-3f &&
                    std::fabs(p[axisB]) <= halfExtents[axisB] + 1.0e-3f)
                {
                    bestT = t;
                    bestNormal = Mathematics::Vector3{};
                    bestNormal[axis] = -sign;
                    hitAny = true;
                }
            }
        }

        AcousticRayHit hit{};
        if (hitAny)
        {
            hit.Hit = true;
            hit.Distance = bestT;
            hit.Position = origin + direction * bestT;
            hit.Normal = bestNormal;
            hit.Material = material;
        }
        return hit;
    };
}

// Single solid vertical barrier at z = barrierZ covering [-halfWidth, halfWidth] x [-halfHeight, halfHeight].
AcousticRaycastCallback MakeSingleWallRaycast(float32 barrierZ,
                                              float32 halfWidth,
                                              float32 halfHeight,
                                              const AcousticMaterial& material)
{
    return [barrierZ, halfWidth, halfHeight, material](const Mathematics::Vector3& origin,
                                                       const Mathematics::Vector3& direction,
                                                       float32 maxDistance) -> AcousticRayHit {
        AcousticRayHit hit{};
        if (std::fabs(direction.z) < 1.0e-6f)
            return hit;
        const float32 t = (barrierZ - origin.z) / direction.z;
        if (t <= 1.0e-4f || t >= maxDistance)
            return hit;
        const Mathematics::Vector3 p = origin + direction * t;
        if (std::fabs(p.x) <= halfWidth && std::fabs(p.y) <= halfHeight)
        {
            hit.Hit = true;
            hit.Distance = t;
            hit.Position = p;
            hit.Normal = Mathematics::Vector3{0.0f, 0.0f, direction.z > 0.0f ? -1.0f : 1.0f};
            hit.Material = material;
        }
        return hit;
    };
}

} // namespace

// ── AcousticPropagation ────────────────────────────────────────────────────

TEST(AcousticPropagationTest, EnclosedRoomProducesSortedEarlyReflectionsAndPhysicalRt60)
{
    const AcousticMaterial concrete{0.10f, 0.05f, 0.02f, 0.15f};
    const AcousticMaterial carpet{0.40f, 0.30f, 0.20f, 0.65f};

    const auto concreteRoom = MakeBoxRoomRaycast({6.0f, 3.0f, 6.0f}, concrete);
    const auto carpetRoom = MakeBoxRoomRaycast({6.0f, 3.0f, 6.0f}, carpet);

    PropagationConfig config{};
    config.RayCount = 96u;
    config.MaxBounces = 3u;
    config.MaxRayDistanceMeters = 30.0f;
    config.SourceCaptureRadiusMeters = 2.0f;
    config.MaxEarlyReflectionTaps = 12u;

    const Mathematics::Vector3 listener{0.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 source{2.0f, 0.0f, 0.0f};

    const PropagationEstimate concreteEst =
        AcousticPropagation::EstimatePropagation(listener, source, concreteRoom, config);
    const PropagationEstimate carpetEst =
        AcousticPropagation::EstimatePropagation(listener, source, carpetRoom, config);

    EXPECT_TRUE(concreteEst.DirectLineOfSight);
    EXPECT_NEAR(2.0f, concreteEst.DirectDistanceMeters, 1.0e-4f);
    EXPECT_GT(concreteEst.EnclosureRatio, 0.95f);
    EXPECT_GT(concreteEst.MeanFreePathMeters, 2.0f);
    EXPECT_GT(concreteEst.EstimatedRoomVolumeCubicMeters, 50.0f);
    EXPECT_NEAR(0.15f, concreteEst.AverageAbsorption, 1.0e-4f);
    EXPECT_GT(concreteEst.EstimatedRt60Seconds, carpetEst.EstimatedRt60Seconds);
    EXPECT_GT(concreteEst.EarlyEnergy, carpetEst.EarlyEnergy);

    ASSERT_FALSE(concreteEst.EarlyReflections.empty());
    EXPECT_LE(concreteEst.EarlyReflections.size(), config.MaxEarlyReflectionTaps);

    for (size_t i = 0u; i < concreteEst.EarlyReflections.size(); ++i)
    {
        const EarlyReflectionTap& tap = concreteEst.EarlyReflections[i];
        EXPECT_GT(tap.PathLengthMeters, concreteEst.DirectDistanceMeters);
        EXPECT_NEAR(tap.PathLengthMeters / kSpeedOfSoundMetersPerSecond, tap.DelaySeconds, 1.0e-5f);
        EXPECT_GT(tap.Gain, 0.0f);
        EXPECT_LE(tap.Gain, 1.0f);
        EXPECT_GE(tap.BounceOrder, 1u);
        EXPECT_LE(tap.BounceOrder, config.MaxBounces);
        EXPECT_NEAR(1.0f, tap.DirectionFromListener.Length(), 1.0e-3f);
        if (i > 0u)
            EXPECT_GE(tap.DelaySeconds, concreteEst.EarlyReflections[i - 1u].DelaySeconds);
    }

    // Eyring RT60 formula sanity checks.
    EXPECT_FLOAT_EQ(0.0f, AcousticPropagation::EstimateRt60Seconds(0.0f, 0.2f));
    EXPECT_FLOAT_EQ(0.0f, AcousticPropagation::EstimateRt60Seconds(5.0f, 1.0f));
    const float32 rt60Live = AcousticPropagation::EstimateRt60Seconds(4.444f, 0.2f);
    const float32 rt60Dead = AcousticPropagation::EstimateRt60Seconds(4.444f, 0.8f);
    EXPECT_NEAR(0.802f, rt60Live, 0.05f);
    EXPECT_LT(rt60Dead, rt60Live * 0.2f);
}

TEST(AcousticPropagationTest, EmptySpaceAndNullCallbackReturnZeroEnclosure)
{
    auto openSpace = [](const Mathematics::Vector3&, const Mathematics::Vector3&, float32) {
        return AcousticRayHit{};
    };
    const PropagationEstimate estOpen = AcousticPropagation::EstimatePropagation(
        {0.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, openSpace);
    EXPECT_TRUE(estOpen.DirectLineOfSight);
    EXPECT_FLOAT_EQ(0.0f, estOpen.EnclosureRatio);
    EXPECT_FLOAT_EQ(0.0f, estOpen.EstimatedRt60Seconds);
    EXPECT_TRUE(estOpen.EarlyReflections.empty());

    const PropagationEstimate estNull = AcousticPropagation::EstimatePropagation(
        {0.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, nullptr);
    EXPECT_NEAR(5.0f, estNull.DirectDistanceMeters, 1.0e-4f);
    EXPECT_TRUE(estNull.EarlyReflections.empty());
}

TEST(AcousticPropagationTest, EdgeDiffractionAttenuatesHighFrequenciesMoreThanLow)
{
    const Mathematics::Vector3 listener{0.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 source{0.0f, 0.0f, 10.0f};
    const Mathematics::Vector3 nearEdge{0.5f, 0.0f, 5.0f};
    const Mathematics::Vector3 farEdge{6.0f, 0.0f, 5.0f};

    const DiffractionResult unblocked =
        AcousticPropagation::ComputeEdgeDiffraction(listener, source, farEdge, false);
    EXPECT_FALSE(unblocked.IsBlocked);
    EXPECT_FLOAT_EQ(1.0f, unblocked.BroadbandGain);
    EXPECT_FLOAT_EQ(20000.0f, unblocked.SuggestedLowPassCutoffHz);

    const DiffractionResult shallow =
        AcousticPropagation::ComputeEdgeDiffraction(listener, source, nearEdge, true);
    const DiffractionResult deep =
        AcousticPropagation::ComputeEdgeDiffraction(listener, source, farEdge, true);

    EXPECT_TRUE(shallow.IsBlocked);
    EXPECT_TRUE(deep.IsBlocked);
    EXPECT_GT(deep.PathDifferenceMeters, shallow.PathDifferenceMeters);
    EXPECT_GT(deep.AttenuationLow, deep.AttenuationMid);
    EXPECT_GT(deep.AttenuationMid, deep.AttenuationHigh);
    EXPECT_LT(deep.BroadbandGain, shallow.BroadbandGain);
    EXPECT_LT(deep.SuggestedLowPassCutoffHz, shallow.SuggestedLowPassCutoffHz);

    // EvaluateEdgeDiffraction auto-detects occlusion using the raycast callback.
    const auto wall = MakeSingleWallRaycast(5.0f, 4.0f, 4.0f, AcousticMaterial{});
    const DiffractionResult wallResult = AcousticPropagation::EvaluateEdgeDiffraction(
        listener, source, {4.0f, 0.0f, 5.0f}, wall);
    EXPECT_TRUE(wallResult.IsBlocked);
    EXPECT_LT(wallResult.BroadbandGain, 0.7f);
    EXPECT_NEAR(1.0f, wallResult.ApparentDirection.Length(), 1.0e-4f);
    EXPECT_GT(wallResult.ApparentDirection.x, 0.5f);
}

// ── AdaptiveMusic ──────────────────────────────────────────────────────────

TEST(AdaptiveMusicTest, BeatClockTracksBarBeatSubBeatAndSampleAccurateStepping)
{
    BeatClock clock(120.0, TimeSignature{4u, 4u}, 4u, 2u); // 0.5s/beat, 2.0s/bar, 4.0s/loop

    // Advance exactly 1 bar (2.0s) in one shot: 16 sub-beats, 4 beats, 1 bar.
    const auto events = clock.Advance(2.0);
    ASSERT_EQ(16u, events.size());

    uint32 beatCount = 0u;
    uint32 barCount = 0u;
    uint32 loopCount = 0u;
    for (const BeatBoundaryEvent& ev : events)
    {
        if (ev.IsBeat)
            ++beatCount;
        if (ev.IsBar)
            ++barCount;
        if (ev.IsLoop)
            ++loopCount;
    }
    EXPECT_EQ(4u, beatCount);
    EXPECT_EQ(1u, barCount);
    EXPECT_EQ(0u, loopCount); // loop is 2 bars
    EXPECT_NEAR(2.0, events.back().ExactTimeSeconds, 1.0e-9);
    EXPECT_TRUE(events.back().IsBar);

    const MusicalPosition pos1 = clock.GetPosition();
    EXPECT_EQ(1u, pos1.Bar);
    EXPECT_EQ(0u, pos1.BeatInBar);
    EXPECT_EQ(0u, pos1.SubBeat);
    EXPECT_NEAR(0.0, pos1.PhaseInBeat, 1.0e-9);
    EXPECT_NEAR(0.5, pos1.PhaseInLoop, 1.0e-9);

    // Advance another bar using 48 kHz sample-accurate chunks (96000 frames = 2.0s).
    uint32 loopHitsInSampleMode = 0u;
    uint64 remaining = 96000u;
    while (remaining > 0u)
    {
        const uint64 chunk = std::min<uint64>(remaining, 256u);
        const auto chunkEvents = clock.AdvanceSamples(chunk, 48000u);
        for (const BeatBoundaryEvent& ev : chunkEvents)
        {
            if (ev.IsLoop)
            {
                ++loopHitsInSampleMode;
                EXPECT_NEAR(4.0, ev.ExactTimeSeconds, 1.0e-6);
            }
        }
        remaining -= chunk;
    }
    EXPECT_EQ(1u, loopHitsInSampleMode);
    EXPECT_EQ(2u, clock.GetPosition().Bar);
    EXPECT_NEAR(4.0, clock.GetElapsedSeconds(), 1.0e-9);

    // Invalid delta values are ignored.
    EXPECT_TRUE(clock.Advance(0.0).empty());
    EXPECT_TRUE(clock.Advance(-1.0).empty());
    EXPECT_TRUE(clock.Advance(std::numeric_limits<float64>::quiet_NaN()).empty());
}

TEST(AdaptiveMusicTest, TransitionSchedulerQuantizesToBeatBarLoopAndImmediate)
{
    BeatClock clock(120.0, TimeSignature{4u, 4u}, 4u, 2u);
    TransitionScheduler scheduler;
    scheduler.SetActiveSegment(1u);

    // Immediate switch executes synchronously.
    const auto imm = scheduler.RequestTransition(2u, MusicQuantization::Immediate, clock);
    ASSERT_TRUE(imm.has_value());
    EXPECT_EQ(1u, imm->FromSegmentId);
    EXPECT_EQ(2u, imm->ToSegmentId);
    EXPECT_EQ(2u, scheduler.GetActiveSegment());
    EXPECT_FALSE(scheduler.HasPendingTransition());

    // Request NextBeat transition at t=0.1s -> fires at t=0.5s (beat 1).
    EXPECT_TRUE(clock.Advance(0.1).empty());
    EXPECT_FALSE(scheduler.RequestTransition(3u, MusicQuantization::NextBeat, clock).has_value());
    EXPECT_TRUE(scheduler.HasPendingTransition());

    const auto subBeatBoundary = clock.Advance(0.15); // t=0.25s (sub-beat 2, not a beat)
    EXPECT_TRUE(scheduler.ProcessBoundaries(subBeatBoundary).empty());
    EXPECT_EQ(2u, scheduler.GetActiveSegment());

    const auto beatBoundary = clock.Advance(0.3); // t=0.55s (crosses beat 1 at 0.5s)
    const auto beatTransitions = scheduler.ProcessBoundaries(beatBoundary);
    ASSERT_EQ(1u, beatTransitions.size());
    EXPECT_EQ(2u, beatTransitions[0].FromSegmentId);
    EXPECT_EQ(3u, beatTransitions[0].ToSegmentId);
    EXPECT_NEAR(0.5, beatTransitions[0].TriggerTimeSeconds, 1.0e-9);
    EXPECT_EQ(3u, scheduler.GetActiveSegment());

    // Request NextBar -> fires at t=2.0s (bar 1, beat 0).
    EXPECT_FALSE(scheduler.RequestTransition(4u, MusicQuantization::NextBar, clock).has_value());
    const auto toBar = clock.Advance(1.5); // t=2.05s
    const auto barTransitions = scheduler.ProcessBoundaries(toBar);
    ASSERT_EQ(1u, barTransitions.size());
    EXPECT_EQ(4u, barTransitions[0].ToSegmentId);
    EXPECT_EQ(1u, barTransitions[0].Bar);
    EXPECT_EQ(0u, barTransitions[0].BeatInBar);
    EXPECT_NEAR(2.0, barTransitions[0].TriggerTimeSeconds, 1.0e-9);

    // Request NextLoop -> fires at t=4.0s (bar 2, loop length 2).
    EXPECT_FALSE(scheduler.RequestTransition(5u, MusicQuantization::NextLoop, clock).has_value());
    const auto toLoop = clock.Advance(2.0); // t=4.05s
    const auto loopTransitions = scheduler.ProcessBoundaries(toLoop);
    ASSERT_EQ(1u, loopTransitions.size());
    EXPECT_EQ(5u, loopTransitions[0].ToSegmentId);
    EXPECT_EQ(2u, loopTransitions[0].Bar);
    EXPECT_NEAR(4.0, loopTransitions[0].TriggerTimeSeconds, 1.0e-9);
}

TEST(AdaptiveMusicTest, StemMixerHandlesIntensityCurvesMuteSoloAndDbConversion)
{
    EXPECT_NEAR(0.0f, StemMixer::LinearToDecibels(1.0f), 1.0e-4f);
    EXPECT_NEAR(-6.0206f, StemMixer::LinearToDecibels(0.5f), 0.01f);
    EXPECT_NEAR(0.5f, StemMixer::DecibelsToLinear(StemMixer::LinearToDecibels(0.5f)), 1.0e-4f);
    EXPECT_FLOAT_EQ(0.0f, StemMixer::DecibelsToLinear(-120.0f));

    StemMixer mixer;
    StemConfig pad{};
    pad.Id = 1u;
    pad.Name = "Pad";
    pad.IntensityMin = 0.0f;
    pad.IntensityFull = 0.0f;
    pad.FadeInSeconds = 0.2f;
    pad.FadeOutSeconds = 0.4f;
    pad.Curve = StemFadeCurve::Linear;

    StemConfig drums{};
    drums.Id = 2u;
    drums.Name = "Drums";
    drums.IntensityMin = 0.3f;
    drums.IntensityFull = 0.8f;
    drums.FadeInSeconds = 0.5f;
    drums.FadeOutSeconds = 0.5f;
    drums.Curve = StemFadeCurve::EqualPower;

    StemConfig synth{};
    synth.Id = 3u;
    synth.Name = "Synth";
    synth.IntensityMin = 0.5f;
    synth.IntensityFull = 1.0f;
    synth.FadeInSeconds = 0.5f;
    synth.FadeOutSeconds = 0.5f;
    synth.Curve = StemFadeCurve::LogarithmicDb;

    ASSERT_TRUE(mixer.AddStem(pad));
    ASSERT_TRUE(mixer.AddStem(drums));
    ASSERT_TRUE(mixer.AddStem(synth));
    EXPECT_FALSE(mixer.AddStem(pad)); // duplicate ID rejected

    mixer.SetIntensity(0.0f);
    mixer.SnapToTargets();
    EXPECT_FLOAT_EQ(1.0f, mixer.GetStemGain(1u));
    EXPECT_FLOAT_EQ(0.0f, mixer.GetStemGain(2u));
    EXPECT_FLOAT_EQ(0.0f, mixer.GetStemGain(3u));

    // Raise intensity to 1.0 and verify smooth fade-in rather than instantaneous jump.
    mixer.SetIntensity(1.0f);
    mixer.Advance(0.25f);
    EXPECT_GT(mixer.GetStemGain(2u), 0.1f);
    EXPECT_LT(mixer.GetStemGain(2u), 0.9f);
    EXPECT_GT(mixer.GetStemGain(3u), 0.0f);
    EXPECT_LT(mixer.GetStemGain(3u), 0.5f);

    mixer.Advance(1.0f);
    EXPECT_NEAR(1.0f, mixer.GetStemGain(2u), 1.0e-4f);
    EXPECT_NEAR(1.0f, mixer.GetStemGain(3u), 1.0e-4f);

    // Mute and solo rules.
    mixer.SetStemMuted(1u, true);
    EXPECT_FLOAT_EQ(0.0f, mixer.GetStemGain(1u));
    EXPECT_NEAR(1.0f, mixer.GetStemGain(2u), 1.0e-4f);

    mixer.SetStemSolo(3u, true);
    EXPECT_FLOAT_EQ(0.0f, mixer.GetStemGain(2u));
    EXPECT_NEAR(1.0f, mixer.GetStemGain(3u), 1.0e-4f);

    // Muting a soloed stem still silences it.
    mixer.SetStemMuted(3u, true);
    EXPECT_FLOAT_EQ(0.0f, mixer.GetStemGain(3u));
}

// ── MusicalPattern ─────────────────────────────────────────────────────────

TEST(MusicalPatternTest, ParsesRestsGroupsRepeatsPitchesAndRejectsInvalidSyntax)
{
    EXPECT_EQ(std::optional<uint8>(static_cast<uint8>(60)), MusicalPattern::ParsePitchName("C4"));
    EXPECT_EQ(std::optional<uint8>(static_cast<uint8>(69)), MusicalPattern::ParsePitchName("A4"));
    EXPECT_EQ(std::optional<uint8>(static_cast<uint8>(51)), MusicalPattern::ParsePitchName("D#3"));
    EXPECT_EQ(std::optional<uint8>(static_cast<uint8>(51)), MusicalPattern::ParsePitchName("Eb3"));
    EXPECT_EQ(std::optional<uint8>(static_cast<uint8>(0)), MusicalPattern::ParsePitchName("C-1"));
    EXPECT_EQ(std::optional<uint8>(static_cast<uint8>(127)), MusicalPattern::ParsePitchName("G9"));
    EXPECT_FALSE(MusicalPattern::ParsePitchName("G#9").has_value());
    EXPECT_FALSE(MusicalPattern::ParsePitchName("H4").has_value());
    EXPECT_NEAR(440.0f, MusicalPattern::MidiNoteToFrequencyHz(69u), 1.0e-3f);
    EXPECT_NEAR(261.6256f, MusicalPattern::MidiNoteToFrequencyHz(60u), 1.0e-2f);

    const PatternCompileResult compiled = MusicalPattern::Compile("x . [x x] ~");
    ASSERT_TRUE(compiled.Succeeded()) << compiled.Error;
    const auto events = compiled.Pattern->Query(0.0, 1.0);
    ASSERT_EQ(3u, events.size());
    EXPECT_NEAR(0.0, events[0].CycleStart, 1.0e-12);
    EXPECT_NEAR(0.25, events[0].CycleEnd, 1.0e-12);
    EXPECT_NEAR(0.5, events[1].CycleStart, 1.0e-12);
    EXPECT_NEAR(0.625, events[1].CycleEnd, 1.0e-12);
    EXPECT_NEAR(0.625, events[2].CycleStart, 1.0e-12);
    EXPECT_NEAR(0.75, events[2].CycleEnd, 1.0e-12);

    const PatternCompileResult pitched = MusicalPattern::Compile("C4 D#3*2 [A4 .]");
    ASSERT_TRUE(pitched.Succeeded()) << pitched.Error;
    const auto pitchEvents = pitched.Pattern->Query(0.0, 1.0);
    ASSERT_EQ(4u, pitchEvents.size());
    EXPECT_EQ(60u, pitchEvents[0].MidiNote);
    EXPECT_EQ(51u, pitchEvents[1].MidiNote);
    EXPECT_EQ(51u, pitchEvents[2].MidiNote);
    EXPECT_EQ(69u, pitchEvents[3].MidiNote);

    // Invalid inputs report compile errors cleanly without throwing.
    EXPECT_FALSE(MusicalPattern::Compile("[x x").Succeeded());
    EXPECT_FALSE(MusicalPattern::Compile("x x]").Succeeded());
    EXPECT_FALSE(MusicalPattern::Compile("[]").Succeeded());
    EXPECT_FALSE(MusicalPattern::Compile("x*0").Succeeded());
    EXPECT_FALSE(MusicalPattern::Compile("x?1.5").Succeeded());
    EXPECT_FALSE(MusicalPattern::Compile("*2").Succeeded());
    EXPECT_FALSE(MusicalPattern::Compile("badtoken").Succeeded());
}

TEST(MusicalPatternTest, QueryIsDeterministicAndSliceInvariantWithProbability)
{
    const PatternCompileResult compiled =
        MusicalPattern::Compile("[x?0.6 C4?0.4]*2 [D#3?0.5 ~ X?0.7] A4?.");
    ASSERT_TRUE(compiled.Succeeded()) << compiled.Error;

    constexpr uint64 kSeed = 0xC0FFEE123456ULL;
    const auto whole = compiled.Pattern->Query(-1.0, 4.0, kSeed);
    EXPECT_GT(whole.size(), 5u);

    // Partition [-1.0, 4.0) at arbitrary irregular fractional boundaries.
    const std::vector<float64> cuts{
        -1.0, -0.73, -0.25, 0.0, 0.111, 0.333333333, 0.5, 0.777, 1.0,
        1.19, 1.625, 2.0,   2.4, 2.875, 3.0,         3.5, 3.99, 4.0,
    };
    std::vector<NoteEvent> stitched;
    for (size_t i = 0u; i + 1u < cuts.size(); ++i)
    {
        const auto slice = compiled.Pattern->Query(cuts[i], cuts[i + 1u], kSeed);
        stitched.insert(stitched.end(), slice.begin(), slice.end());
    }

    EXPECT_EQ(whole, stitched);

    // Probability 0 emits nothing, probability 1 emits everything, different seeds diverge.
    const PatternCompileResult zeroProb = MusicalPattern::Compile("x?0 x?0 x?0 x?0");
    ASSERT_TRUE(zeroProb.Succeeded());
    EXPECT_TRUE(zeroProb.Pattern->Query(0.0, 4.0, kSeed).empty());

    const PatternCompileResult oneProb = MusicalPattern::Compile("x?1 C4?1");
    ASSERT_TRUE(oneProb.Succeeded());
    EXPECT_EQ(8u, oneProb.Pattern->Query(0.0, 4.0, kSeed).size());

    // Probability outside repeat (x*8?0.5) gates all 8 repeats together (0 or 8 per cycle).
    const PatternCompileResult groupProb = MusicalPattern::Compile("x*8?0.5");
    ASSERT_TRUE(groupProb.Succeeded());
    for (int64 cycle = 0; cycle < 16; ++cycle)
    {
        const size_t count =
            groupProb.Pattern->Query(static_cast<float64>(cycle), static_cast<float64>(cycle + 1), kSeed)
                .size();
        EXPECT_TRUE(count == 0u || count == 8u);
    }

    // Probability inside repeat (x?0.5*8) flips each hit independently.
    const PatternCompileResult indepProb = MusicalPattern::Compile("x?0.5*8");
    ASSERT_TRUE(indepProb.Succeeded());
    const auto seedA = indepProb.Pattern->Query(0.0, 8.0, 1u);
    const auto seedB = indepProb.Pattern->Query(0.0, 8.0, 2u);
    EXPECT_GT(seedA.size(), 0u);
    EXPECT_LT(seedA.size(), 64u);
    EXPECT_NE(seedA, seedB);
}
