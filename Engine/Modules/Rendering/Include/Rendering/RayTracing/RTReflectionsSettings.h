#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

namespace GameEngine
{
namespace Rendering
{

enum class ReflectionMode : uint32
{
    ScreenSpace = 0,
    RayTraced = 1,
    Hybrid = 2
};

struct RTReflectionsConfig
{
    ReflectionMode Mode = ReflectionMode::ScreenSpace;
    float32 RoughnessCutoff = 0.45f;
    float32 MaxRayDistanceMeters = 120.0f;
    uint32 SamplesPerPixel = 1u;
    bool EnableEnvMapFallback = true;
};

struct RTReflectionsAdaptiveConfig
{
    uint32 MinSamples = 1u;
    uint32 MaxSamples = 4u;
    float32 LowRoughnessThreshold = 0.08f;
    float32 HighRoughnessThreshold = 0.45f;
    float32 EdgeBoostThreshold = 0.25f;
};

/// Resolves requested reflection mode with safe fallback to ScreenSpace when RT hardware is unavailable.
ReflectionMode ResolveEffectiveReflectionMode(ReflectionMode requested, bool deviceSupportsRayTracing);

/// True when a surface with `roughness` qualifies for tracing an RT reflection ray.
bool ShouldTraceReflectionRay(float32 roughness, const RTReflectionsConfig& config);

/// Heitz GGX VNDF importance-sampled reflection direction given unit `viewDirWS` (surface->eye) and `normalWS`.
Mathematics::Vector3 SampleGGXVndfReflectionDir(const Mathematics::Vector3& viewDirWS,
                                               const Mathematics::Vector3& normalWS,
                                               float32 roughness,
                                               float32 u1,
                                               float32 u2);

/// Owen-scrambled 2D Sobol sample in [0, 1)^2 using Laine-Karras hashing.
Mathematics::Vector2 SampleOwenSobol2D(uint32 index, uint32 seed);

/// Selects an adaptive reflection ray count bounded by `config.MinSamples..config.MaxSamples`.
uint32 SelectAdaptiveReflectionRayCount(float32 roughness,
                                        float32 depthEdgeFactor,
                                        uint32 frameSamples,
                                        const RTReflectionsAdaptiveConfig& config);

/// True when a screen-space reflection hit is valid, confident, and smooth enough to reuse.
bool CanReuseScreenSpaceHit(bool screenHitValid,
                            float32 screenConfidence,
                            float32 minConfidence,
                            float32 roughness,
                            float32 maxReuseRoughness);

/// Energy-conserving multi-scattering compensation factor (>= 1.0) for rough dielectrics.
float32 EvaluateDielectricMultiScatterAlbedo(float32 f0,
                                             float32 directionalAlbedo,
                                             float32 roughness);

} // namespace Rendering
} // namespace GameEngine
