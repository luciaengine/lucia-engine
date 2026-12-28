#include "Physics/OceanBuoyancy.h"

#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsWorld.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Physics
{
namespace
{
constexpr float32 kMinGravityLength = 1.0e-5f;
constexpr float32 kMinProbeRadius = 1.0e-4f;
constexpr float32 kMinSpeedEpsilon = 1.0e-6f;

Vector3 SafeNormalize(const Vector3& v, const Vector3& fallback)
{
    const float32 lenSq = v.LengthSquared();
    if (!std::isfinite(lenSq) || lenSq <= kMinGravityLength * kMinGravityLength)
        return fallback;
    const float32 invLen = 1.0f / std::sqrt(lenSq);
    return Vector3(v.x * invLen, v.y * invLen, v.z * invLen);
}

Vector3 ClampMagnitude(const Vector3& v, float32 maxLen)
{
    if (!(maxLen > 0.0f))
        return {};
    const float32 lenSq = v.LengthSquared();
    if (lenSq <= maxLen * maxLen)
        return v;
    const float32 scale = maxLen / std::sqrt(lenSq);
    return v * scale;
}
} // namespace

UniformWaterPlaneSampler::UniformWaterPlaneSampler(float64 height,
                                                   const Vector3& velocity,
                                                   float32 density,
                                                   const Vector3& normal)
    : m_Height(height)
    , m_Velocity(velocity)
    , m_Density(density)
    , m_Normal(SafeNormalize(normal, Vector3(0.0f, 1.0f, 0.0f)))
{
}

void UniformWaterPlaneSampler::SetNormal(const Vector3& normal)
{
    m_Normal = SafeNormalize(normal, Vector3(0.0f, 1.0f, 0.0f));
}

void UniformWaterPlaneSampler::SampleWaterSurfaces(std::span<const WorldPosition> worldPositions,
                                                   std::span<WaterSurfaceSample> outSamples) const
{
    const size_t count = std::min(worldPositions.size(), outSamples.size());
    for (size_t i = 0u; i < count; ++i)
    {
        WaterSurfaceSample& sample = outSamples[i];
        sample.Height = m_Height;
        sample.Normal = m_Normal;
        sample.Velocity = m_Velocity;
        sample.Density = m_Density;
        sample.Valid = true;
    }
}

std::vector<BuoyancyProbe> GenerateBoxBuoyancyProbes(const Vector3& halfExtents,
                                                     uint32 countX,
                                                     uint32 countY,
                                                     uint32 countZ,
                                                     float32 totalVolume)
{
    const uint32 nx = std::max(1u, countX);
    const uint32 ny = std::max(1u, countY);
    const uint32 nz = std::max(1u, countZ);

    const float32 hx = std::max(0.01f, halfExtents.x);
    const float32 hy = std::max(0.01f, halfExtents.y);
    const float32 hz = std::max(0.01f, halfExtents.z);

    const float32 cellHalfX = hx / static_cast<float32>(nx);
    const float32 cellHalfY = hy / static_cast<float32>(ny);
    const float32 cellHalfZ = hz / static_cast<float32>(nz);

    const uint32 probeCount = nx * ny * nz;
    const float32 volume = (totalVolume > 0.0f) ? totalVolume : (8.0f * hx * hy * hz);
    const float32 perProbeVolume = volume / static_cast<float32>(probeCount);

    std::vector<BuoyancyProbe> probes;
    probes.reserve(probeCount);

    for (uint32 iy = 0u; iy < ny; ++iy)
    {
        const float32 ly = -hy + (2.0f * static_cast<float32>(iy) + 1.0f) * cellHalfY;
        for (uint32 iz = 0u; iz < nz; ++iz)
        {
            const float32 lz = -hz + (2.0f * static_cast<float32>(iz) + 1.0f) * cellHalfZ;
            for (uint32 ix = 0u; ix < nx; ++ix)
            {
                const float32 lx = -hx + (2.0f * static_cast<float32>(ix) + 1.0f) * cellHalfX;
                BuoyancyProbe probe{};
                probe.LocalOffset = Vector3(lx, ly, lz);
                probe.Radius = std::max(kMinProbeRadius, cellHalfY);
                probe.Volume = perProbeVolume;
                probe.DragScale = 1.0f;
                probes.push_back(probe);
            }
        }
    }

    return probes;
}

OceanBuoyancyResult EvaluateOceanBuoyancy(const Transform& bodyTransform,
                                          const WorldPosition& centerOfMassWorld,
                                          const Vector3& linearVelocity,
                                          const Vector3& angularVelocity,
                                          float32 bodyMass,
                                          const OceanBuoyancyConfig& config,
                                          std::span<const WorldPosition> probeWorldPositions,
                                          std::span<const WaterSurfaceSample> samples,
                                          const Vector3& gravity,
                                          float32 deltaTime)
{
    OceanBuoyancyResult result{};
    if (!config.Enabled || config.Probes.empty())
        return result;

    const size_t probeCount = std::min({config.Probes.size(), probeWorldPositions.size(), samples.size()});
    if (probeCount == 0u)
        return result;

    result.ProbeForces.resize(probeCount);

    const float32 gravityMag = gravity.Length();
    const Vector3 upDir = (gravityMag > kMinGravityLength)
                              ? (gravity * (-1.0f / gravityMag))
                              : Vector3(0.0f, 1.0f, 0.0f);
    const Vector3 buoyantUnitDir = upDir;

    float32 totalVolume = 0.0f;
    float32 weightedDensitySum = 0.0f;
    Vector3 waveNormalSum{};
    float32 waveNormalWeight = 0.0f;

    // First pass: count active submerged probes so the passivity drag clamp distributes fairly.
    uint32 submergedCount = 0u;
    for (size_t i = 0u; i < probeCount; ++i)
    {
        const BuoyancyProbe& probe = config.Probes[i];
        const float32 probeVol = std::max(0.0f, probe.Volume);
        totalVolume += probeVol;

        const WaterSurfaceSample& sample = samples[i];
        if (!sample.Valid || probeVol <= 0.0f || probe.Radius <= 0.0f)
            continue;

        const float32 radius = std::max(kMinProbeRadius, probe.Radius);
        const float32 depth = static_cast<float32>(sample.Height - probeWorldPositions[i].Y);
        const float32 fraction = Math::SmoothStep(-radius, radius, depth);
        if (fraction > 0.0f)
            ++submergedCount;
    }

    if (submergedCount == 0u || totalVolume <= 0.0f)
        return result;

    const float32 invSubmergedCount = 1.0f / static_cast<float32>(submergedCount);
    const float32 maxForce = (config.MaxForcePerProbe > 0.0f) ? config.MaxForcePerProbe : 1.0e6f;

    for (size_t i = 0u; i < probeCount; ++i)
    {
        const BuoyancyProbe& probe = config.Probes[i];
        const WaterSurfaceSample& sample = samples[i];
        BuoyancyProbeForce& outProbe = result.ProbeForces[i];
        outProbe.WorldPoint = probeWorldPositions[i];

        const float32 probeVol = std::max(0.0f, probe.Volume);
        if (!sample.Valid || probeVol <= 0.0f || probe.Radius <= 0.0f)
            continue;

        const float32 radius = std::max(kMinProbeRadius, probe.Radius);
        const float32 depth = static_cast<float32>(sample.Height - probeWorldPositions[i].Y);
        const float32 submergeFraction = Math::SmoothStep(-radius, radius, depth);
        if (submergeFraction <= 0.0f)
            continue;

        const float32 density = (sample.Density > 0.0f) ? sample.Density : std::max(0.0f, config.WaterDensity);
        const float32 displacedVolume = probeVol * submergeFraction;
        const float32 liftMagnitude = density * displacedVolume * gravityMag * std::max(0.0f, config.BuoyancyMultiplier);
        const Vector3 liftForce = buoyantUnitDir * liftMagnitude;

        const Vector3 lever = probeWorldPositions[i] - centerOfMassWorld;
        const Vector3 pointVel = linearVelocity + Vector3::Cross(angularVelocity, lever);
        const Vector3 relVel = pointVel - sample.Velocity;
        const float32 relSpeed = relVel.Length();

        Vector3 dragForce{};
        if (relSpeed > kMinSpeedEpsilon && probe.DragScale > 0.0f)
        {
            const float32 refArea = std::pow(probeVol, 2.0f / 3.0f) * std::max(0.0f, config.ReferenceAreaScale);
            const float32 quadCoeff = 0.5f * density * std::max(0.0f, config.QuadraticDragCoefficient) * refArea;
            const float32 linCoeff = density * std::pow(probeVol, 2.0f / 3.0f) * std::max(0.0f, config.LinearViscosity);
            float32 dragMag = submergeFraction * probe.DragScale * (quadCoeff * relSpeed + linCoeff) * relSpeed;

            // Passivity bound keeps strong drag stable under coarse simulation steps.
            if (bodyMass > 0.0f && deltaTime > 0.0f)
            {
                const float32 maxPassiveDrag = bodyMass * submergeFraction * relSpeed * invSubmergedCount / deltaTime;
                dragMag = std::min(dragMag, maxPassiveDrag);
            }

            dragForce = relVel * (-dragMag / relSpeed);
        }

        const Vector3 totalProbeForce = ClampMagnitude(liftForce + dragForce, maxForce);
        outProbe.Force = totalProbeForce;
        outProbe.SubmergedFraction = submergeFraction;
        outProbe.Valid = true;

        result.NetForce = result.NetForce + totalProbeForce;
        result.NetTorque = result.NetTorque + Vector3::Cross(lever, totalProbeForce);
        result.SubmergedVolume += displacedVolume;
        ++result.SubmergedProbeCount;

        weightedDensitySum += density * displacedVolume;
        waveNormalSum = waveNormalSum + SafeNormalize(sample.Normal, upDir) * displacedVolume;
        waveNormalWeight += displacedVolume;
    }

    result.SubmergedFraction = Math::Clamp01(result.SubmergedVolume / totalVolume);
    if (result.SubmergedVolume <= 0.0f)
        return result;

    const float32 avgDensity = weightedDensitySum / result.SubmergedVolume;

    // Rotational hydrodynamic drag (damps yaw spin even when probes sit close to the center axis).
    const float32 angSpeed = angularVelocity.Length();
    if (angSpeed > kMinSpeedEpsilon)
    {
        const float32 inertiaScale = avgDensity * totalVolume;
        const float32 angDragScale = result.SubmergedFraction * inertiaScale *
                                     (std::max(0.0f, config.QuadraticAngularDrag) * angSpeed +
                                      std::max(0.0f, config.LinearAngularDrag));
        result.NetTorque = result.NetTorque - angularVelocity * angDragScale;
    }

    // Optional angular stabilization (roll/pitch keel righting torque leaving yaw free).
    if (config.AngularStabilizationStiffness > 0.0f || config.AngularStabilizationDamping > 0.0f)
    {
        const Vector3 targetUp = (config.AlignStabilizationToWaveNormal && waveNormalWeight > kMinSpeedEpsilon)
                                     ? SafeNormalize(waveNormalSum, upDir)
                                     : upDir;
        const Vector3 bodyUp = SafeNormalize(bodyTransform.rotation.Rotate(Vector3(0.0f, 1.0f, 0.0f)), upDir);
        const Vector3 tiltAxis = Vector3::Cross(bodyUp, targetUp);
        const float32 sinAngle = tiltAxis.Length();
        const float32 cosAngle = std::clamp(Vector3::Dot(bodyUp, targetUp), -1.0f, 1.0f);
        const float32 tiltAngle = std::atan2(sinAngle, cosAngle);

        Vector3 stabilizingTorque{};
        if (sinAngle > kMinSpeedEpsilon && config.AngularStabilizationStiffness > 0.0f)
        {
            const Vector3 unitAxis = tiltAxis * (1.0f / sinAngle);
            stabilizingTorque = stabilizingTorque +
                                unitAxis * (config.AngularStabilizationStiffness * tiltAngle * result.SubmergedFraction);
        }

        if (config.AngularStabilizationDamping > 0.0f)
        {
            const Vector3 yawVel = targetUp * Vector3::Dot(angularVelocity, targetUp);
            const Vector3 tiltVel = angularVelocity - yawVel;
            stabilizingTorque = stabilizingTorque -
                                tiltVel * (config.AngularStabilizationDamping * result.SubmergedFraction);
        }

        result.NetTorque = result.NetTorque + stabilizingTorque;
    }

    return result;
}

OceanBuoyancyResult ApplyOceanBuoyancy(PhysicsWorld& world,
                                       BodyHandle body,
                                       float32 bodyMass,
                                       const OceanBuoyancyConfig& config,
                                       const IWaterSurfaceSampler& sampler,
                                       const Vector3& gravity,
                                       float32 deltaTime,
                                       std::vector<WorldPosition>& scratchPositions,
                                       std::vector<WaterSurfaceSample>& scratchSamples)
{
    if (!config.Enabled || config.Probes.empty() || !body.IsValid() || !world.IsBodyValid(body))
        return {};

    const Transform bodyTransform = world.GetBodyTransform(body);
    const size_t probeCount = config.Probes.size();
    scratchPositions.resize(probeCount);
    scratchSamples.resize(probeCount);

    for (size_t i = 0u; i < probeCount; ++i)
    {
        scratchPositions[i] = bodyTransform.position + bodyTransform.rotation.Rotate(config.Probes[i].LocalOffset);
        scratchSamples[i] = {};
    }

    sampler.SampleWaterSurfaces(scratchPositions, scratchSamples);

    const WorldPosition comWorld = world.GetCenterOfMassPosition(body);
    const Vector3 linearVel = world.GetLinearVelocity(body);
    const Vector3 angularVel = world.GetAngularVelocity(body);

    const OceanBuoyancyResult result = EvaluateOceanBuoyancy(bodyTransform,
                                                             comWorld,
                                                             linearVel,
                                                             angularVel,
                                                             bodyMass,
                                                             config,
                                                             scratchPositions,
                                                             scratchSamples,
                                                             gravity,
                                                             deltaTime);

    if (result.SubmergedProbeCount == 0u)
        return result;

    // Apply each probe force at its world point to preserve exact wave-induced pitching/rolling moments,
    // plus residual rotational drag and keel stabilization torque.
    Vector3 probeTorqueSum{};
    for (const BuoyancyProbeForce& pf : result.ProbeForces)
    {
        if (!pf.Valid)
            continue;
        world.AddForceAtPosition(body, pf.Force, pf.WorldPoint);
        probeTorqueSum = probeTorqueSum + Vector3::Cross(pf.WorldPoint - comWorld, pf.Force);
    }

    const Vector3 extraTorque = result.NetTorque - probeTorqueSum;
    if (extraTorque.LengthSquared() > kMinSpeedEpsilon * kMinSpeedEpsilon)
        world.AddTorque(body, extraTorque);

    return result;
}

} // namespace GameEngine::Physics
