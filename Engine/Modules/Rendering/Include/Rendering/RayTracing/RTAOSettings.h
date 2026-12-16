#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

enum class EffectiveAOMode : uint32
{
    GTAO = 0,
    RayTraced = 1
};

struct RTAOConfig
{
    EffectiveAOMode Mode = EffectiveAOMode::GTAO;
    float32 Intensity = 1.0f;
    float32 RadiusMeters = 1.5f;
    float32 RayBiasMeters = 0.01f;
    uint32 SamplesPerPixel = 2u;
};

/// Resolves requested AO mode (0 = GTAO, 1 = RayTraced) with safe fallback to GTAO on non-RT devices.
EffectiveAOMode ResolveEffectiveAOMode(uint32 requestedMode, bool deviceSupportsRayTracing);

/// Generates normalized cosine-weighted hemisphere ray directions oriented around unit `normalWS`.
std::vector<Mathematics::Vector3> GenerateCosineHemisphereSamples(const Mathematics::Vector3& normalWS,
                                                                  uint32 sampleCount,
                                                                  uint32 frameSeed);

/// Evaluates RTAO visibility in [0, 1] (1 = unoccluded) from ray hit distances (< 0 = miss).
float32 ComputeRTAOVisibility(std::span<const float32> hitDistances,
                              float32 maxRadiusMeters,
                              float32 intensity = 1.0f);

} // namespace Rendering
} // namespace GameEngine
