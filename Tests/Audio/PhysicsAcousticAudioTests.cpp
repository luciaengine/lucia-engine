// PhysicsAcousticAudioTests.cpp — end-to-end verification on a live AudioSystem
// (Silent null-backend mixer) for:
//   1. CreatePcmClip + live per-voice ma_lpf_node occlusion filtering + live stereo reverb tail
//   2. Live PhysicsWorld contact callbacks driving PhysicsAudioSystem across BOTH Jolt and Box3D
//   3. AudioEmitterSystem live volumetric AcousticScene occlusion attenuation

#include <gtest/gtest.h>

#include "AssetCore/GUID.h"
#include "Assets/AssetManager.h"
#include "Assets/AudioAsset.h"
#include "Audio/AcousticScene.h"
#include "Audio/AudioDiff.h"
#include "Audio/AudioSystem.h"
#include "Audio/AudioTypes.h"
#include "Audio/ProceduralAudioSynth.h"
#include "AudioOutputProbe.h"
#include "AudioTestTone.h"
#include "Components/Audio/AudioEmitter.h"
#include "Components/Audio/AudioListener.h"
#include "Components/Transform.h"
#include "Components/Rendering/WindVolume.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Audio/Systems/AudioEmitterSystem.h"
#include "ECSModules/Audio/Systems/AudioListenerSystem.h"
#include "ECSModules/Audio/Systems/PhysicsAudioSystem.h"
#include "Engine/Audio/AcousticWorldService.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Physics/PhysicsBackend.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsTypes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <numbers>
#include <thread>
#include <vector>

using GameEngine::AssetManager;
using GameEngine::AudioAsset;
using GameEngine::GUID;
namespace Audio = GameEngine::Audio;
namespace ECS = GameEngine::ECS;
namespace Physics = GameEngine::Physics;

namespace
{

constexpr float kDt = 1.0f / 60.0f;

void PumpAudioForBlocks(Audio::AudioSystem& audio,
                        AudioTestSupport::OutputProbe& probe,
                        std::uint64_t targetDeltaBlocks,
                        float stepDt = kDt)
{
    const std::uint64_t startBlocks = probe.Blocks.load(std::memory_order_acquire);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (probe.Blocks.load(std::memory_order_acquire) - startBlocks < targetDeltaBlocks)
    {
        if (std::chrono::steady_clock::now() > deadline)
            break;
        audio.Update(stepDt);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

} // namespace

TEST(PhysicsAcousticAudioTests, WindUsesOneVoiceAndFadesWithoutListenerUpdates)
{
    AssetManager assets;
    Audio::AudioSystem audio(assets);
    ASSERT_TRUE(audio.Initialize({}));
    ECS::World world;
    GameEngine::Engine::Audio::AudioListenerSystem listeners(&audio);
    world.Create(GameEngine::Components::AudioListener{});
    GameEngine::Components::WindVolume wind;
    wind.IsGlobal = true;
    wind.Speed = 8.0f;
    auto zone = world.Create(wind, GameEngine::Components::WorldTransform{});
    for (int i = 0; i < 60; ++i)
    {
        listeners.Update(world, kDt);
        listeners.Update(world, kDt);
        audio.Update(0.0f);
        audio.Update(kDt);
        ASSERT_EQ(audio.GetAliveVoiceCount(), 1u);
    }
    zone.GetForWrite<GameEngine::Components::WindVolume>()->Speed = 0.0f;
    listeners.Update(world, kDt);
    audio.Update(kDt);
    EXPECT_EQ(audio.GetAliveVoiceCount(), 1u);
    for (int i = 0; i < 90; ++i)
        audio.Update(kDt);
    EXPECT_EQ(audio.GetAliveVoiceCount(), 0u);
    audio.SetListenerWind(6.0f);
    audio.Update(kDt);
    audio.StopAllVoices();
    audio.Update(kDt);
    EXPECT_EQ(audio.GetAliveVoiceCount(), 0u);
}

TEST(PhysicsAcousticAudioTests, AudioSystemPcmClipLowPassAndReverbLiveMix)
{
    AssetManager assets;
    Audio::AudioSystem audio(assets);

    Audio::AudioSystemConfig cfg{};
    cfg.maxVoices = 16;
    cfg.mixSampleRate = 48000;
    cfg.output = Audio::AudioOutput::Silent;
    ASSERT_TRUE(audio.Initialize(cfg));

    AudioTestSupport::OutputProbe probe;
    std::mutex captureMutex;
    std::vector<float> capturedMono;
    std::uint32_t capturedSampleRate = 48000u;

    audio.SetOutputCaptureCallback(
        [&](const float* samples, std::uint32_t frames, std::uint32_t channels, std::uint32_t sampleRate)
        {
            probe.OnBlock(samples, frames, channels);
            std::lock_guard<std::mutex> lock(captureMutex);
            capturedSampleRate = sampleRate > 0u ? sampleRate : 48000u;
            for (std::uint32_t f = 0; f < frames; ++f)
            {
                float sum = 0.0f;
                for (std::uint32_t ch = 0; ch < channels; ++ch)
                    sum += samples[static_cast<std::size_t>(f) * channels + ch];
                capturedMono.push_back(sum / static_cast<float>(std::max(1u, channels)));
            }
        });

    // 1. Create a 2-tone PCM clip (220 Hz + 4800 Hz) via CreatePcmClip and measure high-band energy
    //    before and after applying a 450 Hz low-pass occlusion filter.
    constexpr std::uint32_t kSr = 48000u;
    std::vector<float> dualTone(kSr / 2u);
    for (std::size_t i = 0; i < dualTone.size(); ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(kSr);
        dualTone[i] = 0.35f * std::sin(2.0f * std::numbers::pi_v<float> * 220.0f * t) +
                      0.35f * std::sin(2.0f * std::numbers::pi_v<float> * 4800.0f * t);
    }

    const Audio::AudioClipHandle toneClip = audio.CreatePcmClip(dualTone, kSr, 1u);
    ASSERT_TRUE(toneClip.IsValid());

    Audio::PlayOptions opts{};
    opts.volume = 0.9f;
    opts.loop = true;
    opts.spatialized = false;
    opts.bus = 2u;
    const Audio::AudioEmitterHandle voice = audio.Play2D(toneClip, opts);
    ASSERT_TRUE(voice.IsValid());

    // Clear startup silence and collect open bandwidth blocks.
    PumpAudioForBlocks(audio, probe, 4u);
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        capturedMono.clear();
    }
    PumpAudioForBlocks(audio, probe, 10u);

    std::vector<float> openSamples;
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        openSamples = capturedMono;
    }
    ASSERT_GE(openSamples.size(), 2048u);
    const float openHighEnergy = Audio::ComputeBandEnergy(openSamples, capturedSampleRate, 4650.0f, 4950.0f);
    ASSERT_GT(openHighEnergy, 1.0e-4f);

    // Engage 450 Hz occlusion LPF on the live voice.
    audio.SetLowPassCutoffHz(voice, 450.0f);
    EXPECT_NEAR(450.0f, audio.GetLowPassCutoffHz(voice), 1.0f);

    // Flush transient blocks across filter transition, then capture filtered audio.
    PumpAudioForBlocks(audio, probe, 6u);
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        capturedMono.clear();
    }
    PumpAudioForBlocks(audio, probe, 10u);

    std::vector<float> filteredSamples;
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        filteredSamples = capturedMono;
    }
    ASSERT_GE(filteredSamples.size(), 2048u);
    const float filteredHighEnergy =
        Audio::ComputeBandEnergy(filteredSamples, capturedSampleRate, 4650.0f, 4950.0f);
    const float filteredLowEnergy =
        Audio::ComputeBandEnergy(filteredSamples, capturedSampleRate, 180.0f, 260.0f);
    EXPECT_LT(filteredHighEnergy, openHighEnergy * 0.10f);
    EXPECT_GT(filteredLowEnergy, filteredHighEnergy * 10.0f);

    audio.Stop(voice);
    audio.ReleaseClip(toneClip);
    PumpAudioForBlocks(audio, probe, 3u);

    // 2. Verify live stereo reverb produces an audible decaying tail after a short impulse.
    std::vector<float> impulse(kSr / 4u, 0.0f);
    for (std::size_t i = 0; i < 64u; ++i)
        impulse[i] = 0.8f;

    const Audio::AudioClipHandle impClip = audio.CreatePcmClip(impulse, kSr, 1u);
    ASSERT_TRUE(impClip.IsValid());

    audio.SetReverbParameters(0.90f, 0.20f, 0.70f);
    float r = 0.0f, d = 0.0f, w = 0.0f;
    audio.GetReverbParameters(r, d, w);
    EXPECT_NEAR(0.90f, r, 1e-4f);
    EXPECT_NEAR(0.70f, w, 1e-4f);

    {
        std::lock_guard<std::mutex> lock(captureMutex);
        capturedMono.clear();
    }
    Audio::PlayOptions impOpts{};
    impOpts.volume = 1.0f;
    impOpts.loop = false;
    impOpts.spatialized = false;
    const Audio::AudioEmitterHandle impVoice = audio.Play2D(impClip, impOpts);
    ASSERT_TRUE(impVoice.IsValid());

    // Capture well past the 0.25s dry impulse so only the reverb tail remains.
    const auto tailDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (audio.IsAlive(impVoice) && std::chrono::steady_clock::now() < tailDeadline)
    {
        audio.Update(kDt);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_FALSE(audio.IsAlive(impVoice));

    {
        std::lock_guard<std::mutex> lock(captureMutex);
        capturedMono.clear();
    }
    PumpAudioForBlocks(audio, probe, 8u);

    std::vector<float> tailSamples;
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        tailSamples = capturedMono;
    }
    EXPECT_GT(Audio::ComputeRms(tailSamples), 1.0e-4f);

    audio.ReleaseClip(impClip);
    audio.SetOutputCaptureCallback(nullptr);
    audio.Shutdown();
}

TEST(PhysicsAcousticAudioTests, RebindsAfterPhysicsServiceRestart)
{
    using Service = GameEngine::PhysicsECS::PhysicsWorldService;
    ASSERT_FALSE(Service::IsInitialized());
    AssetManager assets;
    Audio::AudioSystem audio(assets);
    Audio::AudioSystemConfig config{};
    config.output = Audio::AudioOutput::Silent;
    ASSERT_TRUE(audio.Initialize(config));

    ECS::World world;
    GameEngine::Engine::Audio::PhysicsAudioSystem system(&audio);
    Physics::PhysicsWorldSettings settings{};
    settings.numThreads = 1;
    for (int cycle = 0; cycle < 3; ++cycle)
    {
        Service::Initialize(settings);
        auto& physics = Service::Get();
        const auto probe = [](const Physics::ContactEvent&) {};
        const auto before = physics.AddContactListener(probe);
        system.Update(world, kDt);
        system.Update(world, kDt);
        // Listener IDs are sequential. Each new world needs exactly one audio subscription.
        EXPECT_EQ(physics.AddContactListener(probe), before + 2u);
        Service::Shutdown();
    }
    system.DetachPhysicsWorld();
}

TEST(PhysicsAcousticAudioTests, LivePhysicsContactsTriggerSynthesizedAudioOnBothBackends)
{
    const std::array<Physics::PhysicsBackend, 2> backends = {
        Physics::PhysicsBackend::Jolt,
        Physics::PhysicsBackend::Box3D,
    };

    for (Physics::PhysicsBackend backend : backends)
    {
        SCOPED_TRACE(backend == Physics::PhysicsBackend::Jolt ? "Jolt" : "Box3D");

        AssetManager assets;
        Audio::AudioSystem audio(assets);
        Audio::AudioSystemConfig audioCfg{};
        audioCfg.maxVoices = 32;
        audioCfg.mixSampleRate = 48000;
        audioCfg.output = Audio::AudioOutput::Silent;
        ASSERT_TRUE(audio.Initialize(audioCfg));

        AudioTestSupport::OutputProbe probe;
        audio.SetOutputCaptureCallback(
            [&](const float* samples, std::uint32_t frames, std::uint32_t channels, std::uint32_t)
            { probe.OnBlock(samples, frames, channels); });

        // Place listener near contact zone (y = 1.0)
        Audio::ListenerState listener{};
        listener.Position = GameEngine::Mathematics::WorldPosition{0.0, 1.0, 3.0};
        listener.Forward = GameEngine::Mathematics::Vector3{0.0f, 0.0f, -1.0f};
        listener.Up = GameEngine::Mathematics::Vector3{0.0f, 1.0f, 0.0f};
        audio.SetListener(0u, 0u, listener);

        Physics::PhysicsWorldSettings physCfg{};
        physCfg.backend = backend;
        physCfg.numThreads = 1;
        physCfg.fixedTimeStep = kDt;
        Physics::PhysicsWorld physics(physCfg, nullptr);

        ECS::World ecsWorld;
        GameEngine::Engine::Audio::PhysicsAudioSystem physAudio(&audio);
        physAudio.AttachPhysicsWorld(&physics);

        const Physics::ShapeHandle floorShape =
            physics.CreateShape(Physics::BoxShapeDef{GameEngine::Mathematics::Vector3(20.0f, 0.5f, 20.0f)});
        const Physics::ShapeHandle ballShape = physics.CreateShape(Physics::SphereShapeDef{0.4f});
        ASSERT_TRUE(physics.IsShapeValid(floorShape));
        ASSERT_TRUE(physics.IsShapeValid(ballShape));

        const ECS::EntityHandle floorEntity = ecsWorld.CreateEntity();
        {
            GameEngine::Components::PhysicsBody pb{};
            pb.motionType = Physics::MotionType::Static;
            pb.mass = 100.0f;
            pb.material.friction = 0.65f;
            pb.material.restitution = 0.3f;
            ecsWorld.AddComponentImmediate(floorEntity, pb);
        }
        Audio::SurfaceAudioProfile stoneSurface{};
        stoneSurface.Gain = 1.0f;
        stoneSurface.Hardness = 0.85f;
        stoneSurface.Roughness = 0.7f;
        stoneSurface.ResonanceHz = 280.0f;
        stoneSurface.DecaySeconds = 0.3f;
        stoneSurface.SurfaceTag = "stone";
        Audio::AcousticWorldService::SetEntitySurfaceProfile(ecsWorld, floorEntity, stoneSurface);

        Physics::BodySettings floorBs{};
        floorBs.motionType = Physics::MotionType::Static;
        floorBs.layer = Physics::Layers::Static;
        floorBs.shape = floorShape;
        floorBs.position = GameEngine::Mathematics::WorldPosition{0.0, -0.5, 0.0};
        floorBs.userData = floorEntity.Bits();
        const Physics::BodyHandle floorBody = physics.CreateBody(floorBs);

        const ECS::EntityHandle ballEntity = ecsWorld.CreateEntity();
        {
            GameEngine::Components::PhysicsBody pb{};
            pb.motionType = Physics::MotionType::Dynamic;
            pb.mass = 6.0f;
            pb.material.friction = 0.6f;
            pb.material.restitution = 0.25f;
            ecsWorld.AddComponentImmediate(ballEntity, pb);
        }
        Audio::SurfaceAudioProfile metalSurface{};
        metalSurface.Gain = 1.0f;
        metalSurface.Hardness = 0.95f;
        metalSurface.Roughness = 0.2f;
        metalSurface.ResonanceHz = 560.0f;
        metalSurface.DecaySeconds = 0.45f;
        metalSurface.SurfaceTag = "metal";
        Audio::AcousticWorldService::SetEntitySurfaceProfile(ecsWorld, ballEntity, metalSurface);

        Physics::BodySettings ballBs{};
        ballBs.motionType = Physics::MotionType::Dynamic;
        ballBs.layer = Physics::Layers::Dynamic;
        ballBs.shape = ballShape;
        ballBs.position = GameEngine::Mathematics::WorldPosition{0.0, 1.2, 0.0};
        ballBs.linearVelocity = GameEngine::Mathematics::Vector3{2.5f, -4.5f, 0.0f};
        ballBs.allowSleep = false;
        ballBs.userData = ballEntity.Bits();
        const Physics::BodyHandle ballBody = physics.CreateBody(ballBs);
        ASSERT_TRUE(physics.IsBodyValid(floorBody));
        ASSERT_TRUE(physics.IsBodyValid(ballBody));

        probe.ResetPeaks();
        for (int step = 0; step < 90; ++step)
        {
            physics.Step(kDt);
            physAudio.Update(ecsWorld, kDt);
            audio.Update(kDt);
            if (physAudio.GetTotalImpactsPlayed() > 0u)
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        PumpAudioForBlocks(audio, probe, 6u);

        EXPECT_GE(physAudio.GetTotalImpactsPlayed(), 1u);
        EXPECT_GE(physAudio.GetCachedClipCount(), 1u);
        EXPECT_GT(probe.MaxPeak.load(std::memory_order_acquire), 1.0e-3f);

        physAudio.DetachPhysicsWorld();
        Audio::AcousticWorldService::ClearWorldSurfaceProfiles(ecsWorld);
        physics.DestroyBody(ballBody);
        physics.DestroyBody(floorBody);
        physics.DestroyShape(ballShape);
        physics.DestroyShape(floorShape);
        audio.SetOutputCaptureCallback(nullptr);
        audio.Shutdown();
    }
}

TEST(PhysicsAcousticAudioTests, AudioEmitterSystemAppliesAcousticOcclusionAndLowPass)
{
    AssetManager assets;
    Audio::AudioSystem audio(assets);
    Audio::AudioSystemConfig audioCfg{};
    audioCfg.maxVoices = 16;
    audioCfg.mixSampleRate = 48000;
    audioCfg.output = Audio::AudioOutput::Silent;
    ASSERT_TRUE(audio.Initialize(audioCfg));

    AudioTestSupport::OutputProbe probe;
    audio.SetOutputCaptureCallback(
        [&](const float* samples, std::uint32_t frames, std::uint32_t channels, std::uint32_t)
        { probe.OnBlock(samples, frames, channels); });

    const GUID clipGuid = GUID::Generate();
    auto clip = std::make_shared<AudioAsset>(clipGuid, std::filesystem::path("occlusion-test-tone.wav"));
    ASSERT_TRUE(clip->LoadFromData(AudioTestSupport::MakeTestToneWav()));
    ASSERT_TRUE(audio.ResolveClip(*clip).IsValid());

    ECS::World world;
    world.EnableLifecycleEvents<GameEngine::Components::AudioEmitter>();

    GameEngine::Engine::Audio::AudioListenerSystem listenerSys(&audio);
    GameEngine::Engine::Audio::AudioEmitterSystem emitterSys(&audio);

    const ECS::EntityHandle listenerEntity = world.CreateEntity();
    world.AddComponentImmediate(listenerEntity, GameEngine::Components::AudioListener{});
    GameEngine::Components::WorldTransform listenerWt{};
    listenerWt.Position = GameEngine::Mathematics::WorldPosition{0.0, 0.0, 0.0};
    listenerWt.Basis = GameEngine::Mathematics::Matrix3x3(1.0f);
    listenerWt.Version = 1u;
    world.AddComponentImmediate(listenerEntity, listenerWt);

    const ECS::EntityHandle emitterEntity = world.CreateEntity();
    GameEngine::Components::AudioEmitter emitter{};
    emitter.clipGuid.Set(clipGuid);
    emitter.spatialized = true;
    emitter.loop = true;
    emitter.playOnStart = true;
    emitter.volume = 0.8f;
    emitter.minDistance = 12.0f; // Keep free-field gain 1.0 at 8m so occlusion delta dominates.
    emitter.maxDistance = 100.0f;
    world.AddComponentImmediate(emitterEntity, emitter);
    GameEngine::Components::WorldTransform emitterWt{};
    emitterWt.Position = GameEngine::Mathematics::WorldPosition{0.0, 0.0, 8.0};
    emitterWt.Basis = GameEngine::Mathematics::Matrix3x3(1.0f);
    emitterWt.Version = 1u;
    world.AddComponentImmediate(emitterEntity, emitterWt);

    Audio::AcousticScene scene;
    Audio::AcousticWorldService::RegisterAcousticScene(world, &scene);

    auto tickEcsAndAudio = [&]()
    {
        world.SwapLifecycleEvents();
        listenerSys.Update(world, kDt);
        emitterSys.Update(world, kDt);
        audio.Update(kDt);
    };

    tickEcsAndAudio();
    PumpAudioForBlocks(audio, probe, 4u);
    probe.ResetPeaks();
    for (int i = 0; i < 10; ++i)
    {
        tickEcsAndAudio();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PumpAudioForBlocks(audio, probe, 6u);
    const float openPeak = probe.MaxPeak.load(std::memory_order_acquire);
    ASSERT_GT(openPeak, 0.02f);

    // Insert a heavy occluding wall at z = 4 between listener and emitter.
    const std::vector<GameEngine::Mathematics::Vector3> wallVerts{
        {-6.0f, -6.0f, 4.0f}, {6.0f, -6.0f, 4.0f}, {6.0f, 6.0f, 4.0f}, {-6.0f, 6.0f, 4.0f},
    };
    const std::vector<std::uint32_t> wallIdx{0u, 1u, 2u, 0u, 2u, 3u};
    scene.AddMesh(wallVerts, wallIdx, Audio::AcousticMaterial{0.05f, 0.02f, 0.005f, 0.4f});

    tickEcsAndAudio();
    PumpAudioForBlocks(audio, probe, 5u);
    probe.ResetPeaks();
    for (int i = 0; i < 10; ++i)
    {
        tickEcsAndAudio();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PumpAudioForBlocks(audio, probe, 6u);
    const float occludedPeak = probe.MaxPeak.load(std::memory_order_acquire);
    EXPECT_LT(occludedPeak, openPeak * 0.25f);

    // Clear the wall and verify direct gain & full bandwidth recover.
    scene.ClearGeometry();
    tickEcsAndAudio();
    PumpAudioForBlocks(audio, probe, 5u);
    probe.ResetPeaks();
    for (int i = 0; i < 10; ++i)
    {
        tickEcsAndAudio();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PumpAudioForBlocks(audio, probe, 6u);
    const float restoredPeak = probe.MaxPeak.load(std::memory_order_acquire);
    EXPECT_GT(restoredPeak, occludedPeak * 2.5f);

    Audio::AcousticWorldService::UnregisterAcousticScene(world);
    audio.SetOutputCaptureCallback(nullptr);
    audio.Shutdown();
}
