#pragma once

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

} // namespace Rendering
} // namespace GameEngine
