#pragma once

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"

namespace GameEngine::Rendering
{

/// Smoothly attenuates sky-miss contribution for probes below @p ceilingHeightWS
/// so open-air sky light does not leak along underground passages beyond probe bounds.
/// Mirrors GE_DDGIUndergroundSkyFactor in Shaders/Includes/ddgi_common.glsl.
inline float EvaluateDDGIUndergroundSkyFactor(
    float probeHeightWS,
    float ceilingHeightWS,
    float transitionMeters,
    float suppressStrength) noexcept
{
    const float strength = Math::Clamp01(suppressStrength);
    if (strength <= 0.0f || probeHeightWS >= ceilingHeightWS)
    {
        return 1.0f;
    }
    const float width = transitionMeters > 1e-4f ? transitionMeters : 1e-4f;
    const float depthRatio = Math::Clamp01((ceilingHeightWS - probeHeightWS) / width);
    const float blend = Math::SmoothStep(0.0f, 1.0f, depthRatio);
    return 1.0f - strength * blend;
}

/// Blends direct hit radiance with transmitted sky/sun radiance for thin foliage
/// surfaces so tree canopies do not extinguish light beneath crowns.
/// Mirrors GE_DDGIApplyThinFoliageTransmission in Shaders/Includes/ddgi_common.glsl.
inline Mathematics::Vector3 ApplyDDGIThinFoliageTransmission(
    const Mathematics::Vector3& hitRadiance,
    const Mathematics::Vector3& transmittedRadiance,
    float transmittance) noexcept
{
    const float t = Math::Clamp01(transmittance);
    return Mathematics::Vector3(
        Math::Lerp(hitRadiance.x, transmittedRadiance.x, t),
        Math::Lerp(hitRadiance.y, transmittedRadiance.y, t),
        Math::Lerp(hitRadiance.z, transmittedRadiance.z, t));
}

} // namespace GameEngine::Rendering
