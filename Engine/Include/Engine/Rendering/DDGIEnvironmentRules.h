#pragma once

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"

namespace GameEngine::Rendering
{

/// CPU mirror helpers matching the GLSL underground sky-miss suppression and
/// thin-foliage transmission rules in Shaders/Includes/ddgi_common.glsl.
struct DDGIEnvironmentRules
{
    static float EvaluateUndergroundSkyFactor(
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

    static Mathematics::Vector3 ApplyThinFoliageTransmission(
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
};

} // namespace GameEngine::Rendering
