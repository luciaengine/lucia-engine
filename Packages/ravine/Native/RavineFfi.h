// C ABI declarations for Packages/ravine/Rust/ravine-ffi (MIT License).
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RavineHandle RavineHandle;

typedef struct RavineNativeOutputC
{
    void* Device;
    void* Queue;
    void* HdrTexture;
    void* DepthTexture;
    uint32_t Width;
    uint32_t Height;
} RavineNativeOutputC;

typedef struct RavineCameraParamsC
{
    float Eye[3];
    float Forward[3];
    float Up[3];
    float Velocity[3];
    float FovYRad;
    float DtSeconds;
    uint8_t IncludeSky;
    uint8_t UpstreamFilmic;
    uint8_t RenderPreview;
    float ExposureScale;
} RavineCameraParamsC;

typedef void (*RavineProgressFn)(uint8_t percent, const char* stage, void* user);

RavineHandle* ravine_create(uint32_t width,
                            uint32_t height,
                            RavineProgressFn progressCb,
                            void* progressUser,
                            char* outError,
                            size_t outErrorCap);
void ravine_destroy(RavineHandle* handle);
void ravine_resize(RavineHandle* handle, uint32_t width, uint32_t height);
void ravine_reset_temporal(RavineHandle* handle, float timeSeconds);
uint8_t ravine_render_frame(RavineHandle* handle,
                            const RavineCameraParamsC* params,
                            RavineNativeOutputC* outNative);
void ravine_wait_idle(RavineHandle* handle);
uint8_t ravine_readback_hdr_and_depth(RavineHandle* handle,
                                      uint8_t* outHdrRgba16f,
                                      size_t hdrBytes,
                                      uint8_t* outDepthR32f,
                                      size_t depthBytes);
uint8_t ravine_readback_rgba8(RavineHandle* handle,
                              uint8_t* outRgba8,
                              size_t outBytes);
void ravine_size(const RavineHandle* handle, uint32_t* outW, uint32_t* outH);
float ravine_latency_ms(const RavineHandle* handle);
float ravine_bed_height(const RavineHandle* handle, float x, float z);
float ravine_stone_sdf(const RavineHandle* handle, float x, float y, float z);
const char* ravine_last_error(const RavineHandle* handle);

#ifdef __cplusplus
} // extern "C"
#endif
