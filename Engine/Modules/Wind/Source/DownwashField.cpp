#include "Wind/DownwashField.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Wind
{

Mathematics::Vector3 EvaluateRotorDownwashVelocity(const RotorDownwashSource& source,
                                                   const Mathematics::Vector3& samplePos)
{
    if (!source.Active || source.RotorRadiusMeters <= 0.01f || source.InducedVelocityMps <= 0.0f ||
        source.MaxRangeMeters <= 0.01f)
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    const Mathematics::Vector3 axis = source.ThrustAxis.NormalizeOr({0.0f, -1.0f, 0.0f});
    const Mathematics::Vector3 rel = samplePos - source.HubPosition;
    const float32 axialDist = Mathematics::Vector3::Dot(rel, axis);
    if (axialDist < -0.5f * source.RotorRadiusMeters || axialDist > source.MaxRangeMeters)
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    const Mathematics::Vector3 radialVec = rel - axis * axialDist;
    const float32 r = radialVec.Length();
    const float32 clampedAxial = std::max(axialDist, 0.0f);

    // Slipstream contracts toward 0.707*R over ~1 rotor radius, then expands slightly farther down.
    const float32 R = source.RotorRadiusMeters;
    const float32 contractT = std::min(clampedAxial / R, 1.0f);
    const float32 jetRadius = R * (1.0f - 0.293f * contractT) + 0.12f * std::max(0.0f, clampedAxial - R);

    // Ground-effect radial outwash zone when close to GroundY.
    const float32 hubAboveGround = std::max(source.HubPosition.y - source.GroundY, 0.1f);
    const float32 sampleAboveGround = std::max(samplePos.y - source.GroundY, 0.0f);
    const float32 groundEffectBand = std::min(1.8f * R, hubAboveGround);
    const float32 groundBlend =
        (samplePos.y >= source.GroundY - 0.5f && sampleAboveGround < groundEffectBand && groundEffectBand > 1.0e-3f)
            ? Math::Clamp01(1.0f - sampleAboveGround / groundEffectBand)
            : 0.0f;

    // Effective outwash core widens near the ground.
    const float32 effectiveRadius = jetRadius + groundBlend * 2.2f * R;
    const float32 normR = r / std::max(effectiveRadius, 0.05f);
    const float32 radialProfile = std::exp(-1.5f * normR * normR);

    // Momentum-theory acceleration: v(s) increases from v_i at disc toward 2*v_i in contracted wake, then decays.
    const float32 momentumGain = 1.0f + 0.9f * (1.0f - std::exp(-clampedAxial / std::max(0.5f * R, 0.1f)));
    const float32 areaAttenuation = (R * R) / std::max(jetRadius * jetRadius, R * R * 0.5f);
    const float32 rangeFade = std::max(0.0f, 1.0f - clampedAxial / source.MaxRangeMeters);
    const float32 axialFactor = (axialDist < 0.0f) ? (1.0f + axialDist / (0.5f * R)) : 1.0f;

    const float32 speed = source.InducedVelocityMps * momentumGain *
                          std::clamp(areaAttenuation, 0.2f, 2.0f) * rangeFade *
                          Math::Clamp01(axialFactor) * radialProfile;

    Mathematics::Vector3 radialDir{0.0f, 0.0f, 0.0f};
    if (r > 1.0e-4f)
    {
        radialDir = radialVec * (1.0f / r);
    }
    const Mathematics::Vector3 blendedDir =
        (axis * (1.0f - 0.85f * groundBlend) + radialDir * (1.15f * groundBlend))
            .NormalizeOr(axis);

    return blendedDir * speed;
}

Mathematics::Vector3 EvaluateCombinedDownwashVelocity(std::span<const RotorDownwashSource> sources,
                                                      const Mathematics::Vector3& samplePos)
{
    Mathematics::Vector3 total{0.0f, 0.0f, 0.0f};
    for (const RotorDownwashSource& src : sources)
    {
        total = total + EvaluateRotorDownwashVelocity(src, samplePos);
    }
    return total;
}

} // namespace GameEngine::Wind
