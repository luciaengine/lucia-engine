// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GE_VEHICLE_AUDIO_ABI_VERSION 1u

// Flat C-ABI mirror of GameEngine::Audio::VehicleAudioFrame for C#, native plugins, and WASM hosts.
typedef struct GeVehicleAudioFrame
{
    float rpm;
    float load;
    int32_t gear;
    float boost;
    float nitro;
    float lift;
    float afterfireStrength;
    float speedNormalized;
    float skid;
    float articulation;
    float impact;
    float ambientEnclosure;
    float puddleDepth;
    float rumbleLow;
    float rumbleHigh;
    uint8_t surfaceKind;
    uint8_t audible;
    uint8_t reserved0;
    uint8_t reserved1;
} GeVehicleAudioFrame;

typedef struct GeVehicleAudioHandle GeVehicleAudioHandle;

uint32_t ge_vehicle_audio_abi_version(void);
GeVehicleAudioHandle* ge_vehicle_audio_create(uint32_t sampleRate);
void ge_vehicle_audio_destroy(GeVehicleAudioHandle* handle);
void ge_vehicle_audio_reset(GeVehicleAudioHandle* handle);
void ge_vehicle_audio_set_frame(GeVehicleAudioHandle* handle, const GeVehicleAudioFrame* frame);
// PCM sample output buffers for the C ABI (length = 2 * frameCount interleaved, or frameCount each planar).
void ge_vehicle_audio_render_interleaved(GeVehicleAudioHandle* handle,
                                         float* outSamples,
                                         uint32_t frameCount);
// Planar stereo PCM output buffers (channel0 = left, channel1 = right).
void ge_vehicle_audio_render_planar(GeVehicleAudioHandle* handle,
                                    float* channel0,
                                    float* channel1,
                                    uint32_t frameCount);

#ifdef __cplusplus
} // extern "C"
#endif
