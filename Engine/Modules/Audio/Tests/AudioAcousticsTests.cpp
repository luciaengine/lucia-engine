#include "Audio/AcousticScene.h"
#include "Audio/AudioDiff.h"
#include "Audio/PhysicsAudioRouter.h"
#include "Audio/ProceduralAudioSynth.h"
#include "Audio/SurfaceAudioProfile.h"
#include "Engine/Audio/PhysicsAudioBridge.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Audio;

namespace
{

void ExpectFiniteAndAudible(const AudioClipBuffer& clip, float32 minRms = 1.0e-3f)
{
    ASSERT_FALSE(clip.Empty());
    EXPECT_EQ(kProceduralSynthSampleRate, clip.SampleRate);
    for (float32 s : clip.Samples)
        ASSERT_TRUE(std::isfinite(s));
    EXPECT_GT(ComputeRms(clip.Samples), minRms);
}

} // namespace

TEST(ProceduralAudioSynthTest, AllSixGeneratorsAreDeterministicAudibleAndLoopSafe)
{
    SurfaceAudioProfile metal{1.0f, 1.0f, 0.92f, 0.25f, 520.0f, 0.45f, "metal"};
    SurfaceAudioProfile wood{0.9f, 1.0f, 0.45f, 0.65f, 220.0f, 0.25f, "wood"};

    const AudioClipBuffer impactA = SynthesizeImpact(metal, 123u);
    const AudioClipBuffer impactB = SynthesizeImpact(metal, 123u);
    ExpectFiniteAndAudible(impactA);
    EXPECT_TRUE(ComparePcm(impactA.Samples, impactB.Samples, 0.0f).Matches);

    const AudioClipBuffer scrape = SynthesizeScrape(wood, 45u);
    const AudioClipBuffer roll = SynthesizeRoll(wood, 67u);
    const AudioClipBuffer splashSmall = SynthesizeSplash(0.10f, 89u);
    const AudioClipBuffer splashLarge = SynthesizeSplash(1.10f, 89u);
    const AudioClipBuffer slosh = SynthesizeSlosh(11u);
    const AudioClipBuffer underwater = SynthesizeUnderwater(22u);

    ExpectFiniteAndAudible(scrape);
    ExpectFiniteAndAudible(roll);
    ExpectFiniteAndAudible(splashSmall);
    ExpectFiniteAndAudible(splashLarge);
    ExpectFiniteAndAudible(slosh);
    ExpectFiniteAndAudible(underwater);

    EXPECT_GT(splashLarge.DurationSeconds(), splashSmall.DurationSeconds());
    // Loop-boundary discontinuity on roll/scrape should be smooth.
    EXPECT_LT(std::fabs(roll.Samples.front() - roll.Samples.back()), 0.2f);
    EXPECT_LT(std::fabs(slosh.Samples.front() - slosh.Samples.back()), 0.2f);
}

TEST(PhysicsAudioRouterTest, ReducedMassCooldownCapAndLoopTransitions)
{
    PhysicsAudioRouter router;
    const Mathematics::Vector3 listener(0.0f, 0.0f, 0.0f);
    SurfaceAudioProfile metal{1.0f, 1.0f, 0.9f, 0.2f, 500.0f, 0.4f, "metal"};
    SurfaceAudioProfile stone{1.0f, 1.0f, 0.8f, 0.7f, 250.0f, 0.3f, "stone"};

    // 1. Sub-threshold & out-of-range impacts are culled; top-8 cap applies; cooldown blocks repeats.
    std::vector<PhysicsImpactEvent> impacts;
    impacts.push_back(PhysicsImpactEvent{1u, {0.0f, 0.0f, 2.0f}, 0.1f, 5.0f, 5.0f, metal, stone}); // too slow
    impacts.push_back(PhysicsImpactEvent{2u, {0.0f, 0.0f, 95.0f}, 4.0f, 5.0f, 5.0f, metal, stone}); // too far
    for (uint64 i = 10u; i < 22u; ++i)
    {
        impacts.push_back(PhysicsImpactEvent{i, {1.0f, 0.0f, 0.0f},
                                             0.5f + static_cast<float32>(i - 10u) * 0.4f,
                                             4.0f, 8.0f, metal, stone});
    }
    const auto cmds1 = router.Step(1.0f / 60.0f, listener, impacts, {});
    // Top 8 impacts * 2 sides = 16 commands.
    EXPECT_EQ(16u, cmds1.size());

    // Cooldown (< 0.06s) suppresses immediate repeat on the same pairId.
    const std::vector<PhysicsImpactEvent> repeat{
        PhysicsImpactEvent{21u, {1.0f, 0.0f, 0.0f}, 4.0f, 4.0f, 8.0f, metal, stone},
    };
    EXPECT_TRUE(router.Step(0.02f, listener, repeat, {}).empty());
    // After 0.06s total elapsed, same pair fires again.
    EXPECT_EQ(2u, router.Step(0.05f, listener, repeat, {}).size());

    // 2. Continuous scrape -> roll crossfade -> release fadeout.
    const std::vector<PhysicsContactMotionEvent> scrape{
        PhysicsContactMotionEvent{99u, {2.0f, 0.0f, 0.0f}, 2.0f, 0.0f, 30.0f, 3.0f, metal, stone},
    };
    const auto scrapeCmds = router.Step(0.016f, listener, {}, scrape);
    ASSERT_EQ(1u, scrapeCmds.size());
    EXPECT_EQ(PhysicsAudioKind::Scrape, scrapeCmds[0].Kind);
    EXPECT_GT(scrapeCmds[0].Gain, 0.0f);

    const std::vector<PhysicsContactMotionEvent> roll{
        PhysicsContactMotionEvent{99u, {2.0f, 0.0f, 0.0f}, 0.0f, 2.5f, 30.0f, 3.0f, metal, stone},
    };
    const auto rollCmds = router.Step(0.016f, listener, {}, roll);
    ASSERT_EQ(1u, rollCmds.size());
    EXPECT_EQ(PhysicsAudioKind::Roll, rollCmds[0].Kind);

    // Release over 0.15s should emit fade then StopLoop.
    const auto fadeCmds = router.Step(0.06f, listener, {}, {});
    ASSERT_EQ(1u, fadeCmds.size());
    EXPECT_FALSE(fadeCmds[0].StopLoop);
    const auto stopCmds = router.Step(0.08f, listener, {}, {});
    ASSERT_EQ(1u, stopCmds.size());
    EXPECT_TRUE(stopCmds[0].StopLoop);
    EXPECT_EQ(0u, router.ActiveLoopCount());
}

TEST(AcousticSceneTest, OcclusionWallBlocksDirectPathAndReverbProducesTail)
{
    AcousticScene scene;
    EXPECT_FALSE(scene.TryLoadSteamAudio("/nonexistent/path/libphonon.missing"));
    EXPECT_FALSE(scene.IsSteamAudioLoaded());

    const Mathematics::Vector3 listener(0.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 source(0.0f, 0.0f, 10.0f);
    const DirectAcousticPath openPath = scene.EvaluateDirectPath(source, listener, 0.25f, 16u);
    EXPECT_FLOAT_EQ(1.0f, openPath.Occlusion);
    EXPECT_NEAR(10.0f, openPath.Distance, 1.0e-4f);

    // Place a solid wall at z = 5 covering [-4, 4] x [-4, 4].
    const std::vector<Mathematics::Vector3> wallVerts{
        {-4.0f, -4.0f, 5.0f}, {4.0f, -4.0f, 5.0f}, {4.0f, 4.0f, 5.0f}, {-4.0f, 4.0f, 5.0f},
    };
    const std::vector<uint32> wallIdx{0u, 1u, 2u, 0u, 2u, 3u};
    const uint64 fpEmpty = scene.GeometryFingerprint();
    scene.AddMesh(wallVerts, wallIdx, AcousticMaterial{0.12f, 0.04f, 0.01f, 0.3f});
    EXPECT_NE(fpEmpty, scene.GeometryFingerprint());

    const DirectAcousticPath occluded = scene.EvaluateDirectPath(source, listener, 0.25f, 16u);
    EXPECT_LT(occluded.Occlusion, 0.1f);
    EXPECT_LT(occluded.Transmission.z, occluded.Transmission.x);

    // Reverb impulse tail check.
    ReverbProcessor reverb(48000u);
    std::vector<float32> input(4800u, 0.0f);
    input[0] = 1.0f;
    std::vector<float32> left(4800u, 0.0f);
    std::vector<float32> right(4800u, 0.0f);
    reverb.ProcessStereoBlock(input, left, right);
    const float32 tailRms = ComputeRms(std::span<const float32>(left.data() + 1200u, 3600u));
    EXPECT_GT(tailRms, 1.0e-4f);
}

TEST(AudioDiffTest, ToneDetectionAndWavRoundtrip)
{
    std::vector<float32> tone(4800u);
    for (size_t i = 0; i < tone.size(); ++i)
    {
        const float32 t = static_cast<float32>(i) / 48000.0f;
        tone[i] = 0.5f * std::sin(2.0f * std::numbers::pi_v<float32> * 440.0f * t);
    }
    EXPECT_NEAR(440.0f, EstimateDominantFrequency(tone, 48000u), 15.0f);
    EXPECT_GT(ComputeBandEnergy(tone, 48000u, 400.0f, 500.0f),
              ComputeBandEnergy(tone, 48000u, 2000.0f, 3000.0f) * 10.0f);

    const std::filesystem::path wavPath =
        std::filesystem::temp_directory_path() / "lucia_audio_diff_test.wav";
    ASSERT_TRUE(WriteWavPcm16(wavPath, tone, 48000u));
    std::vector<float32> loaded;
    uint32 sr = 0u;
    ASSERT_TRUE(ReadWavPcm16(wavPath, loaded, sr));
    std::filesystem::remove(wavPath);
    EXPECT_EQ(48000u, sr);
    EXPECT_TRUE(ComparePcm(tone, loaded, 1.0e-3f).Matches);
}

TEST(PhysicsAudioBridgeTest, TranslatesBeginAndPersistContactsAndAcousticAttenuation)
{
    PhysicsAudioBridge bridge;
    const Mathematics::Vector3 listener(0.0f, 0.0f, 0.0f);
    const Physics::BodyHandle bodyA(1u, 1u);
    const Physics::BodyHandle bodyB(2u, 1u);

    auto lookup = [&](Physics::BodyHandle h, uint64) -> BodyAudioProperties {
        BodyAudioProperties props;
        if (h == bodyA)
        {
            props.Mass = 4.0f;
            props.LinearVelocity = {3.5f, -4.0f, 0.0f};
            props.Surface = {1.0f, 1.0f, 0.9f, 0.2f, 500.0f, 0.4f, "metal"};
        }
        else
        {
            props.Mass = 12.0f;
            props.Surface = {1.0f, 1.0f, 0.7f, 0.6f, 240.0f, 0.3f, "stone"};
        }
        return props;
    };

    Physics::ContactEvent beginEv;
    beginEv.bodyA = bodyA;
    beginEv.bodyB = bodyB;
    beginEv.state = Physics::ContactState::Begin;
    beginEv.point = Physics::WorldPosition{1.5, 0.0, 0.0};
    beginEv.normal = {0.0f, 1.0f, 0.0f};
    beginEv.impulse = 12.0f;

    const auto impactCmds =
        bridge.ProcessContactEvents(1.0f / 60.0f, listener, std::span{&beginEv, 1u}, lookup);
    ASSERT_EQ(2u, impactCmds.size());
    EXPECT_EQ(PhysicsAudioKind::Impact, impactCmds[0].Kind);
    EXPECT_GT(impactCmds[0].Gain, 0.0f);

    Physics::ContactEvent persistEv = beginEv;
    persistEv.state = Physics::ContactState::Persist;
    persistEv.impulse = 1.0f;
    const auto loopCmds =
        bridge.ProcessContactEvents(1.0f / 60.0f, listener, std::span{&persistEv, 1u}, lookup);
    ASSERT_EQ(1u, loopCmds.size());
    EXPECT_EQ(PhysicsAudioKind::Scrape, loopCmds[0].Kind);
    EXPECT_EQ(1u, bridge.ActiveLoopCount());

    // Acoustic attenuation drops sharply when a solid wall sits between source and listener.
    AcousticScene scene;
    const AcousticEmitterAttenuation openAttn =
        PhysicsAudioBridge::ComputeAcousticAttenuation(scene, {0.0f, 0.0f, 8.0f}, listener);
    EXPECT_GT(openAttn.DirectGain, 0.85f);
    EXPECT_GT(openAttn.LowPassCutoffHz, 15000.0f);

    const std::vector<Mathematics::Vector3> wallVerts{
        {-4.0f, -4.0f, 4.0f}, {4.0f, -4.0f, 4.0f}, {4.0f, 4.0f, 4.0f}, {-4.0f, 4.0f, 4.0f},
    };
    const std::vector<uint32> wallIdx{0u, 1u, 2u, 0u, 2u, 3u};
    scene.AddMesh(wallVerts, wallIdx, AcousticMaterial{0.10f, 0.04f, 0.01f, 0.3f});

    const AcousticEmitterAttenuation blockedAttn =
        PhysicsAudioBridge::ComputeAcousticAttenuation(scene, {0.0f, 0.0f, 8.0f}, listener);
    EXPECT_LT(blockedAttn.DirectGain, openAttn.DirectGain * 0.25f);
    EXPECT_LT(blockedAttn.LowPassCutoffHz, openAttn.LowPassCutoffHz * 0.25f);
    EXPECT_GT(blockedAttn.ReverbSend, openAttn.ReverbSend);
}

TEST(AcousticSceneTest, RoomReverbEstimatesEnclosedVsOpenSpace)
{
    AcousticScene scene;
    const Mathematics::Vector3 listener(0.0f, 1.5f, 0.0f);
    const RoomReverbEstimate openEst = scene.EvaluateRoomReverb(listener, 24u, 30.0f);
    EXPECT_FLOAT_EQ(0.0f, openEst.EnclosureRatio);
    EXPECT_FLOAT_EQ(0.0f, openEst.WetMix);

    // Enclose the listener inside a reflective box [-6, 6] x [0, 5] x [-6, 6].
    const std::vector<Mathematics::Vector3> roomVerts{
        {-6.0f, 0.0f, -6.0f}, {6.0f, 0.0f, -6.0f}, {6.0f, 0.0f, 6.0f}, {-6.0f, 0.0f, 6.0f},
        {-6.0f, 5.0f, -6.0f}, {6.0f, 5.0f, -6.0f}, {6.0f, 5.0f, 6.0f}, {-6.0f, 5.0f, 6.0f},
    };
    const std::vector<uint32> roomIdx{
        0, 1, 2, 0, 2, 3, // floor
        4, 6, 5, 4, 7, 6, // ceiling
        0, 4, 5, 0, 5, 1, // -Z wall
        2, 6, 7, 2, 7, 3, // +Z wall
        0, 3, 7, 0, 7, 4, // -X wall
        1, 5, 6, 1, 6, 2, // +X wall
    };
    scene.AddMesh(roomVerts, roomIdx, AcousticMaterial{0.10f, 0.05f, 0.02f, 0.15f});

    const RoomReverbEstimate closedEst = scene.EvaluateRoomReverb(listener, 24u, 30.0f);
    EXPECT_GT(closedEst.EnclosureRatio, 0.9f);
    EXPECT_GT(closedEst.WetMix, 0.3f);
    EXPECT_GT(closedEst.MeanFreePathMeters, 1.0f);
    EXPECT_GT(closedEst.RoomSize, 0.15f);
}
