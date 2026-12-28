#include "Assets/AssetManager.h"
#include "Audio/AudioDiff.h"
#include "Audio/AudioMixerDsp.h"
#include "Audio/AudioSystem.h"
#include "Audio/AudioTypes.h"
#include "Audio/BinauralSpatializer.h"
#include "Audio/ReverbZone.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <numbers>
#include <thread>
#include <vector>

using GameEngine::AssetManager;
namespace Audio = GameEngine::Audio;
namespace Math = GameEngine::Mathematics;

namespace
{

constexpr float kDt = 1.0f / 60.0f;
constexpr std::uint32_t kSampleRate = 48000u;

std::vector<float> MakeTone(float freqHz, float amplitude, std::uint32_t frames)
{
    std::vector<float> samples(frames);
    for (std::uint32_t i = 0u; i < frames; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        samples[i] = amplitude * std::sin(2.0f * std::numbers::pi_v<float> * freqHz * t);
    }
    return samples;
}

void WaitForBlocks(Audio::AudioSystem& audio,
                   std::atomic<std::uint64_t>& blocks,
                   std::uint64_t targetDelta)
{
    const std::uint64_t start = blocks.load(std::memory_order_acquire);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (blocks.load(std::memory_order_acquire) - start < targetDelta &&
           std::chrono::steady_clock::now() < deadline)
    {
        audio.Update(kDt);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

} // namespace

TEST(AudioSystemAaaTests, VoiceVirtualizationPromotesDemotesPreservesCursorAndReapsOneShots)
{
    AssetManager assets;
    Audio::AudioSystem audio(assets);

    Audio::AudioSystemConfig cfg{};
    cfg.maxVoices = 16;
    cfg.maxPhysicalVoices = 2;
    cfg.maxVirtualVoices = 16;
    cfg.enableVoiceVirtualization = true;
    cfg.mixSampleRate = kSampleRate;
    cfg.output = Audio::AudioOutput::Silent;
    ASSERT_TRUE(audio.Initialize(cfg));

    const Audio::AudioClipHandle longClip = audio.CreatePcmClip(MakeTone(440.0f, 0.2f, kSampleRate * 2u), kSampleRate, 1u);
    const Audio::AudioClipHandle shortClip = audio.CreatePcmClip(MakeTone(880.0f, 0.2f, kSampleRate / 10u), kSampleRate, 1u);
    ASSERT_TRUE(longClip.IsValid());
    ASSERT_TRUE(shortClip.IsValid());

    Audio::PlayOptions lowOpts{};
    lowOpts.loop = true;
    lowOpts.priority = 50;
    lowOpts.volume = 0.5f;

    Audio::PlayOptions midOpts{};
    midOpts.loop = true;
    midOpts.priority = 100;
    midOpts.volume = 0.8f;

    Audio::PlayOptions highOpts{};
    highOpts.loop = true;
    highOpts.priority = 200;
    highOpts.volume = 0.9f;

    const auto v1 = audio.Play2D(longClip, midOpts);
    const auto v2 = audio.Play2D(longClip, highOpts);
    const auto v3 = audio.Play2D(longClip, lowOpts);

    EXPECT_EQ(audio.GetAliveVoiceCount(), 3u);
    EXPECT_EQ(audio.GetPhysicalVoiceCount(), 2u);
    EXPECT_EQ(audio.GetVirtualVoiceCount(), 1u);
    EXPECT_TRUE(audio.IsPlaying(v1));
    EXPECT_TRUE(audio.IsPlaying(v2));
    EXPECT_TRUE(audio.IsVirtual(v3));
    EXPECT_FALSE(audio.IsPlaying(v3));

    // Advance virtual clock on v3 and ensure cursor progresses without a mixer slot.
    for (int i = 0; i < 30; ++i)
        audio.Update(kDt);
    const std::uint64_t virtualCursorBeforePromote = audio.GetVoiceCursorFrames(v3);
    EXPECT_GT(virtualCursorBeforePromote, kSampleRate / 4u);

    // Promote v3 above v1 via priority bump; v1 demotes cleanly preserving its slot.
    audio.SetPriority(v3, 250u);
    audio.Update(kDt);
    EXPECT_TRUE(audio.IsPlaying(v3));
    EXPECT_FALSE(audio.IsVirtual(v3));
    EXPECT_TRUE(audio.IsVirtual(v1));
    EXPECT_TRUE(audio.IsAlive(v1));
    EXPECT_GE(audio.GetVoiceCursorFrames(v3), virtualCursorBeforePromote);

    // Non-virtualizable voice stays pinned physically even when exceeding physical cap.
    Audio::PlayOptions pinnedOpts = midOpts;
    pinnedOpts.priority = 10;
    pinnedOpts.allowVirtualization = false;
    const auto pinned = audio.Play2D(longClip, pinnedOpts);
    EXPECT_TRUE(audio.IsPlaying(pinned));
    EXPECT_FALSE(audio.IsVirtual(pinned));

    // Virtual one-shot advances and is reaped when reaching clip end.
    Audio::PlayOptions oneShotOpts{};
    oneShotOpts.loop = false;
    oneShotOpts.priority = 1;
    const auto virtualOneShot = audio.Play2D(shortClip, oneShotOpts);
    EXPECT_TRUE(audio.IsVirtual(virtualOneShot));
    for (int i = 0; i < 15; ++i)
        audio.Update(kDt);
    EXPECT_FALSE(audio.IsAlive(virtualOneShot));

    audio.StopAllVoices();
    audio.ReleaseClip(shortClip);
    audio.ReleaseClip(longClip);
    audio.Shutdown();
}

TEST(AudioSystemAaaTests, BinauralSpatializationModePansAndShadowsLiveOutput)
{
    AssetManager assets;
    Audio::AudioSystem audio(assets);

    Audio::AudioSystemConfig cfg{};
    cfg.maxVoices = 8;
    cfg.mixSampleRate = kSampleRate;
    cfg.output = Audio::AudioOutput::Silent;
    cfg.spatializationMode = Audio::SpatializationMode::Binaural;
    ASSERT_TRUE(audio.Initialize(cfg));

    std::atomic<std::uint64_t> blocks{0u};
    std::mutex captureMutex;
    std::vector<float> leftSamples;
    std::vector<float> rightSamples;

    audio.SetOutputCaptureCallback(
        [&](const float* samples, std::uint32_t frames, std::uint32_t channels, std::uint32_t)
        {
            if (channels >= 2u)
            {
                std::lock_guard<std::mutex> lock(captureMutex);
                for (std::uint32_t f = 0u; f < frames; ++f)
                {
                    leftSamples.push_back(samples[static_cast<std::size_t>(f) * channels]);
                    rightSamples.push_back(samples[static_cast<std::size_t>(f) * channels + 1u]);
                }
            }
            blocks.fetch_add(1u, std::memory_order_release);
        });

    Audio::ListenerState listener{};
    listener.Position = Math::WorldPosition{0.0, 0.0, 0.0};
    listener.Forward = Math::Vector3{0.0f, 0.0f, 1.0f};
    listener.Up = Math::Vector3{0.0f, 1.0f, 0.0f};
    audio.SetListener(0u, 0u, listener);

    const Audio::AudioClipHandle clip =
        audio.CreatePcmClip(MakeTone(2500.0f, 0.45f, kSampleRate / 2u), kSampleRate, 1u);
    ASSERT_TRUE(clip.IsValid());

    Audio::PlayOptions opts{};
    opts.loop = true;
    opts.volume = 0.8f;
    opts.falloff.minDistance = 10.0f;
    const auto voice = audio.Play3D(clip, 0u, Math::WorldPosition{4.0, 0.0, 0.0}, {}, opts);
    ASSERT_TRUE(voice.IsValid());

    WaitForBlocks(audio, blocks, 4u);
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        leftSamples.clear();
        rightSamples.clear();
    }
    WaitForBlocks(audio, blocks, 8u);

    float rightSideL = 0.0f;
    float rightSideR = 0.0f;
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        rightSideL = Audio::ComputeRms(leftSamples);
        rightSideR = Audio::ComputeRms(rightSamples);
    }
    EXPECT_GT(rightSideR, rightSideL * 1.8f);

    // Move source straight ahead (+Z): L and R should converge symmetrically.
    audio.SetEmitter3D(voice, 0u, Math::WorldPosition{0.0, 0.0, 4.0}, {});
    WaitForBlocks(audio, blocks, 6u);
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        leftSamples.clear();
        rightSamples.clear();
    }
    WaitForBlocks(audio, blocks, 8u);

    float centerL = 0.0f;
    float centerR = 0.0f;
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        centerL = Audio::ComputeRms(leftSamples);
        centerR = Audio::ComputeRms(rightSamples);
    }
    EXPECT_GT(centerL, 0.05f);
    EXPECT_NEAR(centerL, centerR, std::max(centerL, centerR) * 0.15f);

    audio.Stop(voice);
    audio.ReleaseClip(clip);
    audio.SetOutputCaptureCallback(nullptr);
    audio.Shutdown();
}

TEST(AudioSystemAaaTests, MixerSnapshotsAndReverbZonesDriveLiveAudioSystem)
{
    AssetManager assets;
    Audio::AudioSystem audio(assets);

    Audio::AudioSystemConfig cfg{};
    cfg.maxVoices = 8;
    cfg.mixSampleRate = kSampleRate;
    cfg.output = Audio::AudioOutput::Silent;
    ASSERT_TRUE(audio.Initialize(cfg));

    // Configure per-bus DSP rack on Music (bus 1) with sidechain source VO (bus 4).
    Audio::BusDspSettings musicDsp{};
    musicDsp.Volume = 0.9f;
    musicDsp.Eq.Enabled = true;
    musicDsp.Eq.LowGainDb = 6.0f;
    musicDsp.Compressor.Enabled = true;
    musicDsp.Compressor.ThresholdDb = -18.0f;
    musicDsp.Compressor.Ratio = 6.0f;
    musicDsp.Compressor.SidechainSourceBus = 4u;
    audio.SetBusVolume(1u, 0.9f);
    audio.SetBusDspSettings(1u, musicDsp);
    EXPECT_FLOAT_EQ(6.0f, audio.GetBusDspSettings(1u).Eq.LowGainDb);

    const Audio::MixerSnapshot baseSnap = audio.CaptureMixerSnapshot("Base");
    Audio::MixerSnapshot duckSnap = baseSnap;
    duckSnap.Name = "Paused";
    duckSnap.Buses[1].Volume = 0.1f;
    duckSnap.ReverbWetMix = 0.6f;

    audio.SaveMixerSnapshot(baseSnap);
    audio.SaveMixerSnapshot(duckSnap);

    ASSERT_TRUE(audio.TransitionToMixerSnapshot("Paused", 1.0f));
    audio.Update(0.5f);
    EXPECT_NEAR(0.5f, audio.GetBusVolume(1u), 0.05f);
    audio.Update(0.6f);
    EXPECT_NEAR(0.1f, audio.GetBusVolume(1u), 0.01f);

    // Register a spherical reverb zone and verify listener position blends reverb parameters.
    Audio::ReverbZone zone{};
    zone.Id = 7u;
    zone.Shape = Audio::ReverbZoneShape::Sphere;
    zone.Center = {10.0f, 0.0f, 0.0f};
    zone.InnerRadius = 4.0f;
    zone.OuterRadius = 10.0f;
    zone.Parameters = {0.9f, 0.25f, 0.7f, 3.5f, 1.0f};
    audio.GetReverbZoneManager().AddOrUpdateZone(zone);

    Audio::ReverbZoneParameters outdoor{0.2f, 0.5f, 0.05f, 0.3f, 1.0f};
    audio.UpdateReverbFromZones({10.0f, 0.0f, 0.0f}, outdoor);
    float room = 0.0f, damp = 0.0f, wet = 0.0f;
    audio.GetReverbParameters(room, damp, wet);
    EXPECT_NEAR(0.7f, wet, 1.0e-3f);
    EXPECT_NEAR(0.25f, damp, 1.0e-3f);

    audio.UpdateReverbFromZones({50.0f, 0.0f, 0.0f}, outdoor);
    audio.GetReverbParameters(room, damp, wet);
    EXPECT_NEAR(0.05f, wet, 1.0e-3f);

    audio.Shutdown();
}
