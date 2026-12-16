#include "Ocean/VesselWash.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Ocean
{

VesselWashSample EvaluateVesselWash(const VesselWashSource& vessel,
                                    const Mathematics::Vector2& samplePosXZ,
                                    float32 timeSeconds)
{
    VesselWashSample out{};
    if (!vessel.Active || vessel.SpeedMps <= 0.1f || vessel.WakeDecayDistanceMeters <= 0.1f)
    {
        return out;
    }

    const Mathematics::Vector2 forward = vessel.HeadingXZ.Normalize();
    const Mathematics::Vector2 right(forward.y, -forward.x);
    const Mathematics::Vector2 rel = samplePosXZ - vessel.PositionXZ;

    const float32 along = Mathematics::Vector2::Dot(rel, forward);
    const float32 side = Mathematics::Vector2::Dot(rel, right);

    const float32 sternOffset = -0.5f * vessel.LengthMeters;
    const float32 bowOffset = 0.5f * vessel.LengthMeters;
    if (along > bowOffset + 0.5f * vessel.BeamMeters)
    {
        return out; // Ahead of bow wave
    }

    const float32 distBehindBow = std::max(0.0f, bowOffset - along);
    if (distBehindBow > vessel.WakeDecayDistanceMeters)
    {
        return out;
    }

    // Classic Kelvin wake half-angle: alpha = arcsin(1/3) ~= 19.4712 deg -> tan(alpha) = 1 / sqrt(8).
    constexpr float32 kTanKelvinHalfAngle = 0.35355339f;
    const float32 halfWedgeWidth = 0.5f * vessel.BeamMeters + distBehindBow * kTanKelvinHalfAngle;
    const float32 absSide = std::abs(side);
    if (absSide > halfWedgeWidth)
    {
        return out;
    }

    const float32 speedFactor = std::min(vessel.SpeedMps / 10.0f, 2.0f);
    const float32 decay = std::exp(-2.5f * (distBehindBow / vessel.WakeDecayDistanceMeters));

    // Divergent + cusp Kelvin waves peak along the outer edge of the Kelvin wedge.
    const float32 radialRatio = absSide / std::max(halfWedgeWidth, 0.1f);
    const float32 cuspEnvelope = 0.4f + 0.6f * std::exp(-8.0f * (radialRatio - 0.85f) * (radialRatio - 0.85f));
    const float32 waveLength = std::max(2.0f, 0.5f * vessel.LengthMeters);
    const float32 phase =
        (2.0f * std::numbers::pi_v<float32> / waveLength) * (distBehindBow - absSide * 1.414f) -
        timeSeconds * vessel.SpeedMps * 0.5f;

    out.HeightOffsetMeters = 0.35f * vessel.BeamMeters * 0.15f * speedFactor * decay * cuspEnvelope * std::cos(phase);

    // Stern turbulent foam narrows down the inner centerline wake behind sternOffset.
    if (along <= sternOffset + 0.1f * vessel.LengthMeters)
    {
        const float32 sternDist = std::max(0.0f, sternOffset - along);
        const float32 foamHalfWidth = 0.55f * vessel.BeamMeters + sternDist * 0.12f;
        if (absSide < foamHalfWidth)
        {
            const float32 crossProfile = 1.0f - (absSide / foamHalfWidth);
            const float32 sternDecay = std::exp(-3.5f * sternDist / vessel.WakeDecayDistanceMeters);
            out.FoamIntensity = Math::Clamp01(speedFactor * crossProfile * crossProfile * sternDecay);
        }
    }
    // Add slight breaking foam along cusp edges near the vessel.
    out.FoamIntensity = Math::Clamp01(
        std::max(out.FoamIntensity, 0.45f * speedFactor * decay * std::max(0.0f, cuspEnvelope - 0.6f)));

    const float32 sideSign = (side >= 0.0f) ? 1.0f : -1.0f;
    const Mathematics::Vector2 washDir = (right * sideSign * 0.7f - forward * 0.5f).Normalize();
    out.VelocityOffsetXZ = washDir * (0.4f * vessel.SpeedMps * decay * (0.5f + 0.5f * cuspEnvelope));
    return out;
}

VesselWashSample EvaluateCombinedVesselWash(std::span<const VesselWashSource> vessels,
                                            const Mathematics::Vector2& samplePosXZ,
                                            float32 timeSeconds)
{
    VesselWashSample total{};
    for (const VesselWashSource& v : vessels)
    {
        const VesselWashSample s = EvaluateVesselWash(v, samplePosXZ, timeSeconds);
        total.HeightOffsetMeters += s.HeightOffsetMeters;
        total.FoamIntensity = std::max(total.FoamIntensity, s.FoamIntensity);
        total.VelocityOffsetXZ = total.VelocityOffsetXZ + s.VelocityOffsetXZ;
    }
    return total;
}

} // namespace GameEngine::Ocean
