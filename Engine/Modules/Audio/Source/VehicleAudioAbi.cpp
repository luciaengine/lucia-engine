// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#include "Audio/VehicleAudioAbi.h"
#include "Audio/VehicleAudioSynth.h"

#include <algorithm>
#include <memory>
#include <span>

using namespace GameEngine::Audio;

struct GeVehicleAudioHandle
{
    VehicleAudioSynth Synth;

    explicit GeVehicleAudioHandle(uint32_t sampleRate)
        : Synth(sampleRate > 0u ? sampleRate : kProceduralSynthSampleRate)
    {
    }
};

extern "C" {

uint32_t ge_vehicle_audio_abi_version(void)
{
    return GE_VEHICLE_AUDIO_ABI_VERSION;
}

GeVehicleAudioHandle* ge_vehicle_audio_create(uint32_t sampleRate)
{
    return std::make_unique<GeVehicleAudioHandle>(sampleRate).release();
}

void ge_vehicle_audio_destroy(GeVehicleAudioHandle* handle)
{
    std::unique_ptr<GeVehicleAudioHandle> owner(handle);
}

void ge_vehicle_audio_reset(GeVehicleAudioHandle* handle)
{
    if (handle)
        handle->Synth.Reset();
}

void ge_vehicle_audio_set_frame(GeVehicleAudioHandle* handle, const GeVehicleAudioFrame* frame)
{
    if (!handle || !frame)
        return;

    VehicleAudioFrame dst{};
    dst.Rpm = frame->rpm;
    dst.Load = frame->load;
    dst.Gear = frame->gear;
    dst.Boost = frame->boost;
    dst.Nitro = frame->nitro;
    dst.Lift = frame->lift;
    dst.AfterfireStrength = frame->afterfireStrength;
    dst.SpeedNormalized = frame->speedNormalized;
    dst.Skid = frame->skid;
    dst.Articulation = frame->articulation;
    dst.Impact = frame->impact;
    dst.AmbientEnclosure = frame->ambientEnclosure;
    dst.PuddleDepth = frame->puddleDepth;
    dst.RumbleLow = frame->rumbleLow;
    dst.RumbleHigh = frame->rumbleHigh;
    const uint8_t kind = std::min<uint8_t>(
        frame->surfaceKind, static_cast<uint8_t>(VehicleSurfaceKind::Count) - 1u);
    dst.Surface = static_cast<VehicleSurfaceKind>(kind);
    dst.Audible = (frame->audible != 0u);
    handle->Synth.SetFrame(dst);
}

void ge_vehicle_audio_render_interleaved(GeVehicleAudioHandle* handle,
                                         float* outSamples,
                                         uint32_t frameCount)
{
    if (!handle || !outSamples || frameCount == 0u)
        return;
    handle->Synth.RenderStereoInterleaved(
        std::span<float>(outSamples, static_cast<size_t>(frameCount) * 2u));
}

void ge_vehicle_audio_render_planar(GeVehicleAudioHandle* handle,
                                    float* channel0,
                                    float* channel1,
                                    uint32_t frameCount)
{
    if (!handle || !channel0 || !channel1 || frameCount == 0u)
        return;
    handle->Synth.RenderStereoPlanar(
        std::span<float>(channel0, static_cast<size_t>(frameCount)),
        std::span<float>(channel1, static_cast<size_t>(frameCount)));
}

} // extern "C"
