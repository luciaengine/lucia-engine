#ifndef GE_SURFACE_DEFORMATION_ABI_H
#define GE_SURFACE_DEFORMATION_ABI_H

/*
 * Flat C-ABI for the unified multi-surface deformation, ripple, snow, grass wear,
 * tire/boot carry-over, skid-mark pool, and surface-matched FX pipeline.
 * Designed for native FFI and future WebAssembly runtime reuse.
 *
 * Track/rut/dust/spray models adapted from diffusionstudio/fuji-drift
 * (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).
 * See THIRD_PARTY_NOTICES.md.
 */

#include <stdint.h>

#if defined(_WIN32)
#if defined(GE_SURFACE_ABI_EXPORTS) || defined(ENGINE_EXPORTS)
#define GE_SURFACE_API __declspec(dllexport)
#else
#define GE_SURFACE_API
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define GE_SURFACE_API __attribute__((visibility("default")))
#else
#define GE_SURFACE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define GE_SURFACE_ABI_VERSION 1u
#define GE_SURFACE_STATE_COUNT 11u

typedef struct GeSurfaceFieldHandle GeSurfaceFieldHandle;

typedef struct GeSurfaceRgb
{
    float r;
    float g;
    float b;
} GeSurfaceRgb;

typedef struct GeSurfaceRgba
{
    float r;
    float g;
    float b;
    float a;
} GeSurfaceRgba;

typedef enum GeSurfaceState
{
    GE_SURFACE_DRY_ASPHALT = 0,
    GE_SURFACE_DRY_DIRT_GRAVEL = 1,
    GE_SURFACE_WET_PUDDLE = 2,
    GE_SURFACE_MUD = 3,
    GE_SURFACE_SNOW = 4,
    GE_SURFACE_SLUSH = 5,
    GE_SURFACE_ICE = 6,
    GE_SURFACE_DRY_SAND = 7,
    GE_SURFACE_WET_SAND = 8,
    GE_SURFACE_GRASS_FOLIAGE = 9,
    GE_SURFACE_SHALLOW_WATER = 10,
} GeSurfaceState;

typedef enum GeSurfaceFxKind
{
    GE_SURFACE_FX_NONE = 0,
    GE_SURFACE_FX_DUST_PLUME = 1,
    GE_SURFACE_FX_GRAVEL_SPRAY = 2,
    GE_SURFACE_FX_WATER_SPLASH = 3,
    GE_SURFACE_FX_MUD_SPLATTER = 4,
    GE_SURFACE_FX_SNOW_ROOSTER_TAIL = 5,
    GE_SURFACE_FX_SAND_PUFF = 6,
    GE_SURFACE_FX_RUBBER_SKID = 7,
    GE_SURFACE_FX_ICE_SCRAPE = 8,
    GE_SURFACE_FX_GRASS_BITS = 9,
} GeSurfaceFxKind;

typedef struct GeSurfaceConfig
{
    uint32_t resolution;
    float worldExtentMeters;
    uint32_t snowResolution;
    float snowWorldSizeMeters;
    uint32_t maxSkidMarks;
    uint32_t maxFxEvents;
    uint32_t maxCarryOverDeposits;
    float defaultCarryDecayMeters;
    float skidMarkLifetimeSeconds;
    float carryDepositLifetimeSeconds;
    uint32_t autoExpandWetMask;
} GeSurfaceConfig;

typedef struct GeSurfaceWeatherInput
{
    int32_t baseSurface;
    float hollowDepth01;
    float wetness01;
    float rain01;
    float snow01;
    float snowDepthMeters;
    float temperatureCelsius;
    float shorelineMoisture01;
    float trampleWear01;
    float waterDepthMeters;
    float windDirX;
    float windDirZ;
    float windSpeedMps;
} GeSurfaceWeatherInput;

typedef struct GeSurfaceWheelContact
{
    float startX, startY, startZ;
    float endX, endY, endZ;
    float halfWidth;
    float wheelRadius;
    float loadScale;
    float slip01;
    float speedMps;
    uint64_t actorId;
    uint32_t hasWeatherOverride;
    GeSurfaceWeatherInput weatherOverride;
} GeSurfaceWheelContact;

typedef struct GeSurfaceFootprintContact
{
    float centerX, centerY, centerZ;
    float yawRadians;
    float halfWidth;
    float halfLength;
    float loadScale;
    float speedMps;
    uint32_t leftFoot;
    uint64_t actorId;
    uint32_t hasWeatherOverride;
    GeSurfaceWeatherInput weatherOverride;
} GeSurfaceFootprintContact;

typedef struct GeSurfaceSphereContact
{
    float startX, startY, startZ;
    float endX, endY, endZ;
    float radius;
    float penetrationDepth;
    float loadScale;
    float slip01;
    float speedMps;
    uint64_t actorId;
    uint32_t hasWeatherOverride;
    GeSurfaceWeatherInput weatherOverride;
} GeSurfaceSphereContact;

typedef struct GeSurfaceContactResult
{
    int32_t resolvedState;
    uint32_t groundStamped;
    uint32_t snowStamped;
    uint32_t rippleDisturbed;
    uint32_t grassStamped;
    uint32_t skidEmitted;
    uint32_t carryOverDeposited;
    uint32_t fxEmittedCount;
    float appliedDepth;
    float rollingDrag;
    float friction;
    int32_t carrySourceState;
    float carryCoating01;
    float carryWetness01;
} GeSurfaceContactResult;

typedef struct GeSurfaceSample
{
    int32_t state;
    float groundDepth;
    float groundRim;
    float groundHeight;
    float groundCompaction;
    float snowHeightDelta;
    float snowCompaction;
    float rippleHeight;
    float grassTrampleStrength;
    float grassWear01;
    float carryOverCoating01;
    float carryOverWetness01;
    int32_t carryOverSourceState;
    float normalX, normalY, normalZ;
    float friction;
    float rollingDrag;
} GeSurfaceSample;

typedef struct GeSurfaceFxEvent
{
    int32_t kind;
    int32_t surface;
    float posX, posY, posZ;
    float velX, velY, velZ;
    float tintR, tintG, tintB;
    float emissionScale;
    float radius;
    float intensity;
    float wetness;
    float slip;
} GeSurfaceFxEvent;

typedef struct GeSurfaceSkidMarkSegment
{
    float startX, startY, startZ;
    float endX, endY, endZ;
    float normalX, normalY, normalZ;
    float lateralX, lateralY, lateralZ;
    float colorR, colorG, colorB;
    float ridgeR, ridgeG, ridgeB;
    float halfWidth;
    float opacity;
    float initialOpacity;
    float heat01;
    float slip01;
    float wetness01;
    float carryOver01;
    float ageSeconds;
    float lifetimeSeconds;
    int32_t surface;
    int32_t carrySource;
    uint64_t actorId;
} GeSurfaceSkidMarkSegment;

typedef struct GeSurfaceSnapshot
{
    uint64_t revision;
    float focusX;
    float focusZ;
    uint32_t groundResolution;
    float worldExtentMeters;
    uint32_t snowResolution;
    float snowWorldSizeMeters;
    float ripplePeakAmplitude;
    uint32_t activeSkidMarkCount;
    uint32_t activeCarryDepositCount;
    uint32_t pendingFxEventCount;
    int32_t defaultResolvedState;
    uint32_t stateContactCounts[GE_SURFACE_STATE_COUNT];
} GeSurfaceSnapshot;

GE_SURFACE_API uint32_t ge_surface_abi_version(void);
GE_SURFACE_API GeSurfaceConfig ge_surface_default_config(void);
GE_SURFACE_API GeSurfaceFieldHandle* ge_surface_create(const GeSurfaceConfig* config);
GE_SURFACE_API void ge_surface_destroy(GeSurfaceFieldHandle* handle);

GE_SURFACE_API void ge_surface_reset(GeSurfaceFieldHandle* handle, float focusX, float focusZ);
GE_SURFACE_API void ge_surface_set_focus(GeSurfaceFieldHandle* handle, float focusX, float focusZ);
GE_SURFACE_API void ge_surface_set_weather(GeSurfaceFieldHandle* handle, const GeSurfaceWeatherInput* weather);
GE_SURFACE_API int32_t ge_surface_resolve_state(const GeSurfaceWeatherInput* weather);

GE_SURFACE_API int32_t ge_surface_stamp_wheel(GeSurfaceFieldHandle* handle,
                                              const GeSurfaceWheelContact* contact,
                                              GeSurfaceContactResult* outResult);
GE_SURFACE_API int32_t ge_surface_stamp_footprint(GeSurfaceFieldHandle* handle,
                                                  const GeSurfaceFootprintContact* contact,
                                                  GeSurfaceContactResult* outResult);
GE_SURFACE_API int32_t ge_surface_stamp_sphere(GeSurfaceFieldHandle* handle,
                                               const GeSurfaceSphereContact* contact,
                                               GeSurfaceContactResult* outResult);

GE_SURFACE_API void ge_surface_step(GeSurfaceFieldHandle* handle, float deltaSeconds);
GE_SURFACE_API int32_t ge_surface_query(const GeSurfaceFieldHandle* handle,
                                        float worldX,
                                        float worldZ,
                                        GeSurfaceSample* outSample);

GE_SURFACE_API uint32_t ge_surface_drain_fx(GeSurfaceFieldHandle* handle,
                                            GeSurfaceFxEvent* outEvents,
                                            uint32_t maxEvents);
GE_SURFACE_API uint32_t ge_surface_copy_skid_marks(const GeSurfaceFieldHandle* handle,
                                                   GeSurfaceSkidMarkSegment* outMarks,
                                                   uint32_t maxMarks);
GE_SURFACE_API uint32_t ge_surface_drain_skid_marks(GeSurfaceFieldHandle* handle,
                                                    GeSurfaceSkidMarkSegment* outMarks,
                                                    uint32_t maxMarks);
GE_SURFACE_API int32_t ge_surface_get_dust_tint(int32_t stateId, GeSurfaceRgb* outRgb, float* outEmission);
GE_SURFACE_API int32_t ge_surface_get_skid_tint(int32_t stateId, GeSurfaceRgb* outRgb, GeSurfaceRgb* outRidgeRgb);

GE_SURFACE_API int32_t ge_surface_get_snapshot(const GeSurfaceFieldHandle* handle,
                                               GeSurfaceSnapshot* outSnapshot);
GE_SURFACE_API uint32_t ge_surface_copy_ground_texels(const GeSurfaceFieldHandle* handle,
                                                      GeSurfaceRgba* outRgba32f,
                                                      uint32_t maxTexels);
GE_SURFACE_API uint32_t ge_surface_copy_ripple_rgba8(const GeSurfaceFieldHandle* handle,
                                                     uint8_t* outRgba8,
                                                     uint32_t maxBytes);

#ifdef __cplusplus
}
#endif

#endif /* GE_SURFACE_DEFORMATION_ABI_H */
