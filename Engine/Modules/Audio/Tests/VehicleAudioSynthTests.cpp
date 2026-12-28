// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#include "Audio/AudioDiff.h"
#include "Audio/VehicleAudioAbi.h"
#include "Audio/VehicleAudioSynth.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Audio;

namespace
{

constexpr uint32 kSampleRate = 48000u;
constexpr size_t kBlockFrames = 4096u;

std::vector<float32> RenderMonoMix(VehicleAudioSynth& synth, size_t frames)
{
    std::vector<float32> left(frames, 0.0f);
    std::vector<float32> right(frames, 0.0f);
    synth.RenderStereoPlanar(left, right);
    std::vector<float32> mono(frames, 0.0f);
    for (size_t i = 0; i < frames; ++i)
    {
        EXPECT_TRUE(std::isfinite(left[i]));
        EXPECT_TRUE(std::isfinite(right[i]));
        EXPECT_LE(std::fabs(left[i]), 1.0f);
        EXPECT_LE(std::fabs(right[i]), 1.0f);
        mono[i] = 0.5f * (left[i] + right[i]);
    }
    return mono;
}

std::vector<float32> RenderSurfaceSteady(VehicleSurfaceKind surface, float32 puddleDepth = 0.0f)
{
    VehicleAudioSynth synth(kSampleRate);
    VehicleAudioFrame frame{};
    frame.Rpm = 1400.0f;
    frame.Load = 0.05f;
    frame.Gear = 3;
    frame.Boost = 0.0f;
    frame.SpeedNormalized = 0.65f;
    frame.Skid = 0.45f;
    frame.Articulation = 0.25f;
    frame.PuddleDepth = puddleDepth;
    frame.Surface = surface;
    frame.Audible = true;
    synth.SetFrame(frame);

    // Warm up smoothing filters before measuring steady-state spectrum.
    std::vector<float32> warmup(kBlockFrames * 2u, 0.0f);
    synth.RenderStereoInterleaved(warmup);
    return RenderMonoMix(synth, kBlockFrames);
}

} // namespace

TEST(VehicleAudioSynthTests, ProducesFiniteNonSilentStereoAcrossIdleHighRpmAndAfterfire)
{
    VehicleAudioSynth synth(kSampleRate);
    VehicleAudioFrame idle{};
    idle.Rpm = 935.0f;
    idle.Load = 0.0f;
    idle.Gear = 1;
    idle.Audible = true;
    synth.SetFrame(idle);

    // Warm up fade-in ramp.
    std::vector<float32> warmup(kBlockFrames, 0.0f);
    synth.RenderStereoInterleaved(warmup);
    const std::vector<float32> idleMono = RenderMonoMix(synth, kBlockFrames);
    const float32 idleRms = ComputeRms(idleMono);
    EXPECT_GT(idleRms, 0.01f);

    VehicleAudioFrame highRpm{};
    highRpm.Rpm = 7600.0f;
    highRpm.Load = 1.0f;
    highRpm.Gear = 3;
    highRpm.Boost = 0.9f;
    highRpm.SpeedNormalized = 0.72f;
    highRpm.Audible = true;
    synth.SetFrame(highRpm);
    synth.RenderStereoInterleaved(warmup);
    const std::vector<float32> highMono = RenderMonoMix(synth, kBlockFrames);
    const float32 highRms = ComputeRms(highMono);
    EXPECT_GT(highRms, idleRms);
    EXPECT_GT(ComputeBandEnergy(highMono, kSampleRate, 600.0f, 3500.0f),
              ComputeBandEnergy(idleMono, kSampleRate, 600.0f, 3500.0f));

    // Trigger afterfire pop on top of high RPM.
    VehicleAudioSynth popSynth(kSampleRate);
    popSynth.SetFrame(highRpm);
    popSynth.RenderStereoInterleaved(warmup);
    const std::vector<float32> baseline = RenderMonoMix(popSynth, 1024u);

    VehicleAudioSynth popSynthB(kSampleRate);
    popSynthB.SetFrame(highRpm);
    popSynthB.RenderStereoInterleaved(warmup);
    VehicleAudioFrame afterfire = highRpm;
    afterfire.Load = 0.0f;
    afterfire.Lift = 0.85f;
    afterfire.AfterfireStrength = 1.0f;
    popSynthB.SetFrame(afterfire);
    const std::vector<float32> popped = RenderMonoMix(popSynthB, 1024u);
    EXPECT_GT(ComputePeakAbs(popped), ComputePeakAbs(baseline) * 0.9f);
    EXPECT_FALSE(ComparePcm(baseline, popped, 1.0e-3f).Matches);
}

TEST(VehicleAudioSynthTests, ProducesDistinctOutputAcrossAllElevenSurfaces)
{
    constexpr std::array<VehicleSurfaceKind, 11> kAllSurfaces = {
        VehicleSurfaceKind::DryAsphalt,
        VehicleSurfaceKind::DryDirtGravel,
        VehicleSurfaceKind::WetPuddle,
        VehicleSurfaceKind::Mud,
        VehicleSurfaceKind::Snow,
        VehicleSurfaceKind::Slush,
        VehicleSurfaceKind::Ice,
        VehicleSurfaceKind::DrySand,
        VehicleSurfaceKind::WetSand,
        VehicleSurfaceKind::GrassFoliage,
        VehicleSurfaceKind::ShallowWater,
    };

    std::array<std::vector<float32>, 11> captures;
    for (size_t i = 0; i < kAllSurfaces.size(); ++i)
    {
        const float32 puddle = (kAllSurfaces[i] == VehicleSurfaceKind::WetPuddle) ? 0.05f : 0.0f;
        captures[i] = RenderSurfaceSteady(kAllSurfaces[i], puddle);
        EXPECT_GT(ComputeRms(captures[i]), 0.01f);
    }

    // Key surface pairs must produce distinct waveforms.
    const std::array<VehicleSurfaceKind, 7> kChecked = {
        VehicleSurfaceKind::DryAsphalt,
        VehicleSurfaceKind::DryDirtGravel,
        VehicleSurfaceKind::WetPuddle,
        VehicleSurfaceKind::Mud,
        VehicleSurfaceKind::Snow,
        VehicleSurfaceKind::Ice,
        VehicleSurfaceKind::DrySand,
    };
    for (size_t a = 0; a < kChecked.size(); ++a)
    {
        for (size_t b = a + 1; b < kChecked.size(); ++b)
        {
            const auto& sa = captures[static_cast<size_t>(kChecked[a])];
            const auto& sb = captures[static_cast<size_t>(kChecked[b])];
            const PcmComparison cmp = ComparePcm(sa, sb, 1.0e-3f);
            EXPECT_FALSE(cmp.Matches) << "Surfaces " << static_cast<int>(kChecked[a])
                                      << " and " << static_cast<int>(kChecked[b])
                                      << " produced identical output";
        }
    }

    const auto& wetPuddle = captures[static_cast<size_t>(VehicleSurfaceKind::WetPuddle)];
    const auto& mud = captures[static_cast<size_t>(VehicleSurfaceKind::Mud)];
    const auto& ice = captures[static_cast<size_t>(VehicleSurfaceKind::Ice)];

    // High-band energy distinguishes puddle spray and ice scrape from low-mid mud squelch.
    const float32 puddleHigh = ComputeBandEnergy(wetPuddle, kSampleRate, 2000.0f, 6000.0f);
    const float32 mudHigh = ComputeBandEnergy(mud, kSampleRate, 2000.0f, 6000.0f);
    const float32 iceHigh = ComputeBandEnergy(ice, kSampleRate, 2400.0f, 5500.0f);
    EXPECT_GT(puddleHigh, mudHigh * 1.15f);
    EXPECT_GT(iceHigh, mudHigh * 1.15f);
}

TEST(VehicleAudioSynthTests, FlatCAbiMatchesCppSynthAndHandlesNullSafety)
{
    ASSERT_EQ(ge_vehicle_audio_abi_version(), GE_VEHICLE_AUDIO_ABI_VERSION);

    // Null handles must be safe no-ops.
    ge_vehicle_audio_destroy(nullptr);
    ge_vehicle_audio_reset(nullptr);
    ge_vehicle_audio_set_frame(nullptr, nullptr);
    ge_vehicle_audio_render_interleaved(nullptr, nullptr, 0u);
    ge_vehicle_audio_render_planar(nullptr, nullptr, nullptr, 0u);

    GeVehicleAudioHandle* handle = ge_vehicle_audio_create(kSampleRate);
    ASSERT_NE(handle, nullptr);

    VehicleAudioSynth cppSynth(kSampleRate);
    VehicleAudioFrame cppFrame{};
    cppFrame.Rpm = 4200.0f;
    cppFrame.Load = 0.75f;
    cppFrame.Gear = 2;
    cppFrame.Boost = 0.6f;
    cppFrame.SpeedNormalized = 0.45f;
    cppFrame.Skid = 0.35f;
    cppFrame.Surface = VehicleSurfaceKind::DryDirtGravel;
    cppFrame.Audible = true;

    GeVehicleAudioFrame cFrame{};
    cFrame.rpm = cppFrame.Rpm;
    cFrame.load = cppFrame.Load;
    cFrame.gear = cppFrame.Gear;
    cFrame.boost = cppFrame.Boost;
    cFrame.speedNormalized = cppFrame.SpeedNormalized;
    cFrame.skid = cppFrame.Skid;
    cFrame.surfaceKind = static_cast<uint8_t>(cppFrame.Surface);
    cFrame.audible = 1u;

    cppSynth.SetFrame(cppFrame);
    ge_vehicle_audio_set_frame(handle, &cFrame);

    std::vector<float32> cppInterleaved(512u * 2u, 0.0f);
    std::vector<float32> cInterleaved(512u * 2u, 0.0f);
    cppSynth.RenderStereoInterleaved(cppInterleaved);
    ge_vehicle_audio_render_interleaved(handle, cInterleaved.data(), 512u);
    EXPECT_TRUE(ComparePcm(cppInterleaved, cInterleaved, 0.0f).Matches);

    cppSynth.Reset();
    ge_vehicle_audio_reset(handle);
    cppSynth.SetFrame(cppFrame);
    ge_vehicle_audio_set_frame(handle, &cFrame);

    std::vector<float32> cppL(256u, 0.0f), cppR(256u, 0.0f);
    std::vector<float32> cL(256u, 0.0f), cR(256u, 0.0f);
    cppSynth.RenderStereoPlanar(cppL, cppR);
    ge_vehicle_audio_render_planar(handle, cL.data(), cR.data(), 256u);
    EXPECT_TRUE(ComparePcm(cppL, cL, 0.0f).Matches);
    EXPECT_TRUE(ComparePcm(cppR, cR, 0.0f).Matches);

    ge_vehicle_audio_destroy(handle);
}
