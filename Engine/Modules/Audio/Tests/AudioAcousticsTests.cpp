#include "Audio/AcousticPropagation.h"
#include "Audio/AcousticScene.h"
#include "Audio/AudioDiff.h"
#include "Audio/PhysicsAudioRouter.h"
#include "Audio/ProceduralAudioSynth.h"
#include "Audio/SurfaceAudioProfile.h"
#include "Engine/Audio/PhysicsAudioBridge.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <random>
#include <span>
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

namespace
{

struct BruteTri
{
    Mathematics::Vector3 V0{};
    Mathematics::Vector3 V1{};
    Mathematics::Vector3 V2{};
    AcousticMaterial Mat{};
};

bool BruteRayTriangle(const Mathematics::Vector3& origin,
                      const Mathematics::Vector3& dir,
                      float32 maxT,
                      const BruteTri& tri,
                      float32& outT)
{
    const Mathematics::Vector3 e1 = tri.V1 - tri.V0;
    const Mathematics::Vector3 e2 = tri.V2 - tri.V0;
    const Mathematics::Vector3 pvec = Mathematics::Vector3::Cross(dir, e2);
    const float32 det = Mathematics::Vector3::Dot(e1, pvec);
    if (std::fabs(det) < 1.0e-8f)
        return false;
    const float32 invDet = 1.0f / det;
    const Mathematics::Vector3 tvec = origin - tri.V0;
    const float32 u = Mathematics::Vector3::Dot(tvec, pvec) * invDet;
    if (u < 0.0f || u > 1.0f)
        return false;
    const Mathematics::Vector3 qvec = Mathematics::Vector3::Cross(tvec, e1);
    const float32 v = Mathematics::Vector3::Dot(dir, qvec) * invDet;
    if (v < 0.0f || u + v > 1.0f)
        return false;
    const float32 t = Mathematics::Vector3::Dot(e2, qvec) * invDet;
    if (t <= 1.0e-4f || t >= maxT - 1.0e-4f)
        return false;
    outT = t;
    return true;
}

void BruteBuildBasis(const Mathematics::Vector3& forward,
                     Mathematics::Vector3& outRight,
                     Mathematics::Vector3& outUp)
{
    const Mathematics::Vector3 ref =
        std::fabs(forward.y) < 0.9f ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
                                    : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outRight = Mathematics::Vector3::Cross(ref, forward)
                   .NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    outUp = Mathematics::Vector3::Cross(forward, outRight)
                .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

DirectAcousticPath BruteEvaluateDirectPath(const std::vector<BruteTri>& tris,
                                           const Mathematics::Vector3& source,
                                           const Mathematics::Vector3& listener,
                                           float32 sourceRadius,
                                           uint32 rayCount)
{
    DirectAcousticPath path{};
    const Mathematics::Vector3 delta = source - listener;
    const float32 distSq = Mathematics::Vector3::Dot(delta, delta);
    if (distSq <= 1.0e-8f)
        return path;
    path.Distance = std::sqrt(distSq);
    path.AirAbsorption.x = std::exp(-0.0002f * path.Distance);
    path.AirAbsorption.y = std::exp(-0.0012f * path.Distance);
    path.AirAbsorption.z = std::exp(-0.0055f * path.Distance);
    if (tris.empty() || rayCount == 0u)
        return path;

    const Mathematics::Vector3 mainDir = delta * (1.0f / path.Distance);
    Mathematics::Vector3 right{};
    Mathematics::Vector3 up{};
    BruteBuildBasis(mainDir, right, up);

    const uint32 samples = std::clamp(rayCount, 1u, 64u);
    uint32 unoccluded = 0u;
    Mathematics::Vector3 transSum{};
    constexpr float32 kGoldenAngle = 2.39996323f;

    for (uint32 i = 0u; i < samples; ++i)
    {
        Mathematics::Vector3 target = source;
        if (i > 0u && sourceRadius > 0.0f)
        {
            const float32 r =
                sourceRadius * std::sqrt((static_cast<float32>(i) + 0.5f) / static_cast<float32>(samples));
            const float32 theta = static_cast<float32>(i) * kGoldenAngle;
            target = source + right * (r * std::cos(theta)) + up * (r * std::sin(theta));
        }
        const Mathematics::Vector3 rayDelta = target - listener;
        const float32 rayDist = rayDelta.Length();
        if (rayDist <= 1.0e-6f)
        {
            ++unoccluded;
            transSum = transSum + Mathematics::Vector3(1.0f, 1.0f, 1.0f);
            continue;
        }
        const Mathematics::Vector3 rayDir = rayDelta * (1.0f / rayDist);
        float32 bestT = rayDist;
        int32 hitIdx = -1;
        for (size_t ti = 0u; ti < tris.size(); ++ti)
        {
            float32 t = 0.0f;
            if (BruteRayTriangle(listener, rayDir, bestT, tris[ti], t))
            {
                bestT = t;
                hitIdx = static_cast<int32>(ti);
            }
        }
        if (hitIdx < 0)
        {
            ++unoccluded;
            transSum = transSum + Mathematics::Vector3(1.0f, 1.0f, 1.0f);
        }
        else
        {
            const AcousticMaterial& m = tris[static_cast<size_t>(hitIdx)].Mat;
            transSum.x += std::clamp(m.TransmissionLow, 0.0f, 1.0f);
            transSum.y += std::clamp(m.TransmissionMid, 0.0f, 1.0f);
            transSum.z += std::clamp(m.TransmissionHigh, 0.0f, 1.0f);
        }
    }
    const float32 inv = 1.0f / static_cast<float32>(samples);
    path.Occlusion = static_cast<float32>(unoccluded) * inv;
    path.Transmission = transSum * inv;
    return path;
}

RoomReverbEstimate BruteEvaluateRoomReverb(const std::vector<BruteTri>& tris,
                                           const Mathematics::Vector3& listenerPos,
                                           uint32 rayCount,
                                           float32 maxRayDistance)
{
    RoomReverbEstimate est{};
    if (tris.empty() || rayCount == 0u || maxRayDistance <= 0.0f)
        return est;
    const uint32 samples = std::clamp(rayCount, 4u, 64u);
    constexpr float32 kGoldenAngle = 2.39996323f;
    uint32 hitCount = 0u;
    float32 distanceSum = 0.0f;
    float32 absorptionSum = 0.0f;
    for (uint32 i = 0u; i < samples; ++i)
    {
        const float32 y = 1.0f - (2.0f * (static_cast<float32>(i) + 0.5f) / static_cast<float32>(samples));
        const float32 radiusAtY = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float32 theta = kGoldenAngle * static_cast<float32>(i);
        const Mathematics::Vector3 dir{std::cos(theta) * radiusAtY, y, std::sin(theta) * radiusAtY};

        float32 bestT = maxRayDistance;
        int32 hitIdx = -1;
        for (size_t ti = 0u; ti < tris.size(); ++ti)
        {
            float32 t = 0.0f;
            if (BruteRayTriangle(listenerPos, dir, bestT, tris[ti], t))
            {
                bestT = t;
                hitIdx = static_cast<int32>(ti);
            }
        }
        if (hitIdx >= 0)
        {
            ++hitCount;
            distanceSum += bestT;
            absorptionSum += std::clamp(tris[static_cast<size_t>(hitIdx)].Mat.Absorption, 0.0f, 1.0f);
        }
    }
    if (hitCount == 0u)
        return est;
    est.EnclosureRatio = static_cast<float32>(hitCount) / static_cast<float32>(samples);
    est.MeanFreePathMeters = distanceSum / static_cast<float32>(hitCount);
    const float32 meanAbs = absorptionSum / static_cast<float32>(hitCount);
    const float32 sizeNorm = std::clamp(est.MeanFreePathMeters / std::max(4.0f, maxRayDistance * 0.75f), 0.0f, 1.0f);
    est.RoomSize = 0.15f + 0.80f * sizeNorm;
    est.Damping = std::clamp(0.15f + meanAbs * 0.75f, 0.10f, 0.90f);
    est.WetMix = std::clamp(est.EnclosureRatio * (0.18f + 0.37f * (1.0f - meanAbs * 0.5f)), 0.0f, 1.0f);
    return est;
}

} // namespace

TEST(AcousticSceneTest, BvhBuildsLazilyAndMatchesBruteForceExactly)
{
    AcousticScene scene;
    std::vector<BruteTri> brute;
    std::mt19937 rng(0xBADC0DEu);
    std::uniform_real_distribution<float32> posDist(-18.0f, 18.0f);
    std::uniform_real_distribution<float32> triOffset(-2.5f, 2.5f);
    std::uniform_real_distribution<float32> matDist(0.05f, 0.85f);

    // Add an axis-aligned thin wall to exercise zero-thickness AABB slabs.
    const std::vector<Mathematics::Vector3> wallVerts{
        {-5.0f, -3.0f, 4.0f}, {5.0f, -3.0f, 4.0f}, {5.0f, 3.0f, 4.0f}, {-5.0f, 3.0f, 4.0f},
    };
    const std::vector<uint32> wallIdx{0u, 1u, 2u, 0u, 2u, 3u};
    const AcousticMaterial wallMat{0.15f, 0.06f, 0.02f, 0.35f};
    // Add 240 randomized triangles across 12 material batches (skewed sizes and angles).
    scene.AddMesh(wallVerts, wallIdx, wallMat);
    brute.push_back(BruteTri{wallVerts[0], wallVerts[1], wallVerts[2], wallMat});
    brute.push_back(BruteTri{wallVerts[0], wallVerts[2], wallVerts[3], wallMat});

    for (uint32 batch = 0u; batch < 12u; ++batch)
    {
        const AcousticMaterial mat{matDist(rng), matDist(rng) * 0.5f, matDist(rng) * 0.25f, matDist(rng)};
        std::vector<Mathematics::Vector3> verts;
        std::vector<uint32> indices;
        for (uint32 i = 0u; i < 20u; ++i)
        {
            const Mathematics::Vector3 base{posDist(rng), posDist(rng), posDist(rng)};
            const Mathematics::Vector3 v0 = base;
            const Mathematics::Vector3 v1 = base + Mathematics::Vector3{triOffset(rng), triOffset(rng), triOffset(rng)};
            const Mathematics::Vector3 v2 = base + Mathematics::Vector3{triOffset(rng), triOffset(rng), triOffset(rng)};
            const uint32 baseIdx = static_cast<uint32>(verts.size());
            verts.push_back(v0);
            verts.push_back(v1);
            verts.push_back(v2);
            indices.push_back(baseIdx);
            indices.push_back(baseIdx + 1u);
            indices.push_back(baseIdx + 2u);
            brute.push_back(BruteTri{v0, v1, v2, mat});
        }
        scene.AddMesh(verts, indices, mat);
    }

    // BVH must stay empty until first query (lazy build).
    EXPECT_EQ(0u, scene.BvhNodeCount());
    EXPECT_EQ(brute.size(), scene.TriangleCount());

    for (uint32 q = 0u; q < 24u; ++q)
    {
        const Mathematics::Vector3 listener{posDist(rng) * 0.5f, posDist(rng) * 0.5f, posDist(rng) * 0.5f};
        const Mathematics::Vector3 source{posDist(rng) * 0.5f, posDist(rng) * 0.5f, posDist(rng) * 0.5f};

        const DirectAcousticPath bvhPath = scene.EvaluateDirectPath(source, listener, 0.4f, 16u);
        const DirectAcousticPath refPath = BruteEvaluateDirectPath(brute, source, listener, 0.4f, 16u);
        EXPECT_NEAR(refPath.Distance, bvhPath.Distance, 1.0e-4f);
        EXPECT_NEAR(refPath.Occlusion, bvhPath.Occlusion, 1.0e-5f);
        EXPECT_NEAR(refPath.Transmission.x, bvhPath.Transmission.x, 1.0e-5f);
        EXPECT_NEAR(refPath.Transmission.y, bvhPath.Transmission.y, 1.0e-5f);
        EXPECT_NEAR(refPath.Transmission.z, bvhPath.Transmission.z, 1.0e-5f);

        const RoomReverbEstimate bvhReverb = scene.EvaluateRoomReverb(listener, 24u, 35.0f);
        const RoomReverbEstimate refReverb = BruteEvaluateRoomReverb(brute, listener, 24u, 35.0f);
        EXPECT_NEAR(refReverb.EnclosureRatio, bvhReverb.EnclosureRatio, 1.0e-5f);
        EXPECT_NEAR(refReverb.MeanFreePathMeters, bvhReverb.MeanFreePathMeters, 1.0e-4f);
        EXPECT_NEAR(refReverb.RoomSize, bvhReverb.RoomSize, 1.0e-5f);
        EXPECT_NEAR(refReverb.Damping, bvhReverb.Damping, 1.0e-5f);
        EXPECT_NEAR(refReverb.WetMix, bvhReverb.WetMix, 1.0e-5f);
    }
    EXPECT_GT(scene.BvhNodeCount(), 1u);

    // Closest-hit Raycast matches brute-force distance and faces the incoming ray.
    const Mathematics::Vector3 rayOrigin{0.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 rayDir{0.0f, 0.0f, 1.0f};
    const AcousticRayHit hit = scene.Raycast(rayOrigin, rayDir, 50.0f);
    float32 bruteBestT = 50.0f;
    bool bruteHitAny = false;
    for (const BruteTri& tri : brute)
    {
        float32 t = 0.0f;
        if (BruteRayTriangle(rayOrigin, rayDir, bruteBestT, tri, t))
        {
            bruteBestT = t;
            bruteHitAny = true;
        }
    }
    EXPECT_EQ(bruteHitAny, hit.Hit);
    if (bruteHitAny)
    {
        EXPECT_NEAR(bruteBestT, hit.Distance, 1.0e-4f);
        EXPECT_LE(Mathematics::Vector3::Dot(hit.Normal, rayDir), 1.0e-5f);
    }

    // ClearGeometry invalidates BVH nodes immediately.
    scene.ClearGeometry();
    EXPECT_EQ(0u, scene.BvhNodeCount());
    EXPECT_EQ(0u, scene.TriangleCount());
}

TEST(AcousticSceneTest, AutoEdgeDiffractionDetectsWallEdgeAndSealedEnclosure)
{
    AcousticScene scene;
    const Mathematics::Vector3 listener{0.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 source{0.0f, 0.0f, 10.0f};

    // Unobstructed path returns full gain and 20 kHz cutoff.
    const DiffractionResult open = scene.EvaluateAutoEdgeDiffraction(listener, source);
    EXPECT_FALSE(open.IsBlocked);
    EXPECT_FLOAT_EQ(1.0f, open.BroadbandGain);
    EXPECT_FLOAT_EQ(20000.0f, open.SuggestedLowPassCutoffHz);

    // Finite barrier at z = 5 covering [-3, 3] x [-3, 3].
    const std::vector<Mathematics::Vector3> wallVerts{
        {-3.0f, -3.0f, 5.0f}, {3.0f, -3.0f, 5.0f}, {3.0f, 3.0f, 5.0f}, {-3.0f, 3.0f, 5.0f},
    };
    const std::vector<uint32> wallIdx{0u, 1u, 2u, 0u, 2u, 3u};
    scene.AddMesh(wallVerts, wallIdx, AcousticMaterial{0.10f, 0.04f, 0.01f, 0.3f});

    Mathematics::Vector3 edge{};
    ASSERT_TRUE(scene.FindDiffractionEdge(listener, source, edge));
    const float32 lateralOffset = std::max(std::fabs(edge.x), std::fabs(edge.y));
    EXPECT_GE(lateralOffset, 2.95f);
    EXPECT_LT(lateralOffset, 3.7f);

    const DiffractionResult blocked = scene.EvaluateAutoEdgeDiffraction(listener, source);
    EXPECT_TRUE(blocked.IsBlocked);
    EXPECT_GT(blocked.DetourDistanceMeters, blocked.DirectDistanceMeters);
    EXPECT_GT(blocked.AttenuationLow, blocked.AttenuationMid);
    EXPECT_GT(blocked.AttenuationMid, blocked.AttenuationHigh);
    EXPECT_LT(blocked.BroadbandGain, 0.5f);
    EXPECT_LT(blocked.SuggestedLowPassCutoffHz, 12000.0f);

    // Sealed enclosure around the listener leaves no silhouette detour.
    scene.ClearGeometry();
    const std::vector<Mathematics::Vector3> boxVerts{
        {-2.0f, -2.0f, -2.0f}, {2.0f, -2.0f, -2.0f}, {2.0f, -2.0f, 2.0f}, {-2.0f, -2.0f, 2.0f},
        {-2.0f,  2.0f, -2.0f}, {2.0f,  2.0f, -2.0f}, {2.0f,  2.0f, 2.0f}, {-2.0f,  2.0f, 2.0f},
    };
    const std::vector<uint32> boxIdx{
        0, 1, 2, 0, 2, 3,
        4, 6, 5, 4, 7, 6,
        0, 4, 5, 0, 5, 1,
        2, 6, 7, 2, 7, 3,
        0, 3, 7, 0, 7, 4,
        1, 5, 6, 1, 6, 2,
    };
    scene.AddMesh(boxVerts, boxIdx, AcousticMaterial{0.10f, 0.04f, 0.01f, 0.3f});
    const DiffractionResult sealed = scene.EvaluateAutoEdgeDiffraction(listener, source);
    EXPECT_TRUE(sealed.IsBlocked);
    EXPECT_FLOAT_EQ(0.0f, sealed.BroadbandGain);
    EXPECT_FLOAT_EQ(300.0f, sealed.SuggestedLowPassCutoffHz);
}
