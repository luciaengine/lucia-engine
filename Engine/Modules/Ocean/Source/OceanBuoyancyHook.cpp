#include "Ocean/OceanBuoyancyHook.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
namespace
{
constexpr float32 kMinProbeRadiusMeters = 0.01f;
constexpr float32 kSplashSpeedScaleFloor = 0.5f;
} // namespace

OceanBuoyancyHook::OceanBuoyancyHook(const OceanBuoyancyHullDesc& hullDesc,
                                     std::span<const OceanBuoyancyProbe> probes)
    : m_HullDesc(hullDesc)
{
    SetProbes(probes);
}

void OceanBuoyancyHook::SetHull(const OceanBuoyancyHullDesc& hullDesc)
{
    m_HullDesc = hullDesc;
}

void OceanBuoyancyHook::SetProbes(std::span<const OceanBuoyancyProbe> probes)
{
    m_Probes.assign(probes.begin(), probes.end());
    m_NormalizedWeights.assign(m_Probes.size(), 0.0f);
    m_ProbeStates.assign(m_Probes.size(), ProbeState{});

    if (m_Probes.empty())
        return;

    float32 totalWeight = 0.0f;
    for (const OceanBuoyancyProbe& probe : m_Probes)
    {
        if (std::isfinite(probe.Weight) && probe.Weight > 0.0f)
            totalWeight += probe.Weight;
    }

    if (totalWeight > 0.0f)
    {
        const float32 invTotal = 1.0f / totalWeight;
        for (std::size_t probeIndex = 0u; probeIndex < m_Probes.size(); ++probeIndex)
        {
            const float32 weight = m_Probes[probeIndex].Weight;
            m_NormalizedWeights[probeIndex] = (std::isfinite(weight) && weight > 0.0f) ? weight * invTotal : 0.0f;
        }
        return;
    }

    const float32 uniformWeight = 1.0f / static_cast<float32>(m_Probes.size());
    std::fill(m_NormalizedWeights.begin(), m_NormalizedWeights.end(), uniformWeight);
}

void OceanBuoyancyHook::ResetProbeStates()
{
    std::fill(m_ProbeStates.begin(), m_ProbeStates.end(), ProbeState{});
}

std::vector<OceanBuoyancyProbe> OceanBuoyancyHook::MakeBoxCornerProbes(const Mathematics::Vector3& halfExtents)
{
    const float32 extentX = std::isfinite(halfExtents.x) ? std::max(halfExtents.x, 0.0f) : 0.0f;
    const float32 extentY = std::isfinite(halfExtents.y) ? std::max(halfExtents.y, kMinProbeRadiusMeters)
                                                         : kMinProbeRadiusMeters;
    const float32 extentZ = std::isfinite(halfExtents.z) ? std::max(halfExtents.z, 0.0f) : 0.0f;

    return {
        OceanBuoyancyProbe{Mathematics::Vector3(extentX, 0.0f, extentZ), extentY, 0.25f},
        OceanBuoyancyProbe{Mathematics::Vector3(extentX, 0.0f, -extentZ), extentY, 0.25f},
        OceanBuoyancyProbe{Mathematics::Vector3(-extentX, 0.0f, extentZ), extentY, 0.25f},
        OceanBuoyancyProbe{Mathematics::Vector3(-extentX, 0.0f, -extentZ), extentY, 0.25f},
    };
}

OceanBuoyancyStepResult OceanBuoyancyHook::Step(const OceanBuoyancyBodyState& body,
                                                float32 deltaTimeSeconds,
                                                const OceanWaterSampleCallback& sampleWater)
{
    OceanBuoyancyStepResult result{};
    if (!sampleWater || m_Probes.empty())
        return result;

    const float32 safeDt = std::isfinite(deltaTimeSeconds) ? std::max(deltaTimeSeconds, 0.0f) : 0.0f;
    const float32 mass = std::isfinite(m_HullDesc.MassKilograms) ? std::max(m_HullDesc.MassKilograms, 0.0f) : 0.0f;
    const float32 volume = std::isfinite(m_HullDesc.DisplacedVolumeCubicMeters)
                               ? std::max(m_HullDesc.DisplacedVolumeCubicMeters, 0.0f)
                               : 0.0f;
    const float32 density = std::isfinite(m_HullDesc.FluidDensityKgPerM3)
                                ? std::max(m_HullDesc.FluidDensityKgPerM3, 0.0f)
                                : 0.0f;
    const float32 gravity = std::isfinite(m_HullDesc.GravityMetersPerSecondSquared)
                                ? std::max(m_HullDesc.GravityMetersPerSecondSquared, 0.0f)
                                : 0.0f;
    const float32 linearDrag = std::isfinite(m_HullDesc.LinearDrag) ? std::max(m_HullDesc.LinearDrag, 0.0f) : 0.0f;
    const float32 angularDrag = std::isfinite(m_HullDesc.AngularDrag) ? std::max(m_HullDesc.AngularDrag, 0.0f) : 0.0f;
    const float32 splashThreshold = std::isfinite(m_HullDesc.SplashSpeedThreshold)
                                        ? std::max(m_HullDesc.SplashSpeedThreshold, 0.0f)
                                        : 0.0f;
    const float32 splashCooldown = std::isfinite(m_HullDesc.SplashCooldownSeconds)
                                       ? std::max(m_HullDesc.SplashCooldownSeconds, 0.0f)
                                       : 0.0f;
    const float32 maxImpulse = std::isfinite(m_HullDesc.MaxSplashImpulse)
                                   ? std::max(m_HullDesc.MaxSplashImpulse, 0.0f)
                                   : 0.0f;

    const float32 fullBuoyancyForce = density * gravity * volume;
    const Mathematics::Quaternion unitOrientation = body.Orientation.Normalized();

    for (std::size_t probeIndex = 0u; probeIndex < m_Probes.size(); ++probeIndex)
    {
        const OceanBuoyancyProbe& probe = m_Probes[probeIndex];
        const float32 weight = m_NormalizedWeights[probeIndex];
        ProbeState& state = m_ProbeStates[probeIndex];
        if (state.HasSplashed)
            state.TimeSinceSplash += safeDt;

        // Rotate the local offset directly so far-from-origin coordinates never cancel out lever arms.
        const Mathematics::Vector3 worldOffset = unitOrientation.Rotate(probe.LocalOffset);
        const Mathematics::WorldPosition probeWorldPos = body.Position + worldOffset;
        const OceanBuoyancyWaterSample water = sampleWater(probeWorldPos);
        if (!water.Valid || !std::isfinite(water.HeightMeters))
        {
            state.HasPriorSample = false;
            state.WasSubmerged = false;
            continue;
        }

        const float32 radius = std::isfinite(probe.RadiusMeters)
                                   ? std::max(probe.RadiusMeters, kMinProbeRadiusMeters)
                                   : kMinProbeRadiusMeters;
        const float64 depthMeters = water.HeightMeters - (probeWorldPos.Y - static_cast<float64>(radius));
        const float32 probeSubmerged = Math::Clamp01(static_cast<float32>(depthMeters / (2.0 * radius)));
        const bool isSubmerged = probeSubmerged > 0.0f;

        const Mathematics::Vector3 probeVelocity =
            body.LinearVelocity + Mathematics::Vector3::Cross(body.AngularVelocity, worldOffset);
        const Mathematics::Vector3 relativeVelocity = probeVelocity - water.VelocityMetersPerSecond;
        const Mathematics::Vector3 waterNormal =
            water.SurfaceNormal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        const float32 entrySpeed = Mathematics::Vector3::Dot(water.VelocityMetersPerSecond - probeVelocity, waterNormal);

        const bool canEmitSplash = state.HasPriorSample && !state.WasSubmerged && isSubmerged &&
                                   (!state.HasSplashed || state.TimeSinceSplash >= splashCooldown);
        if (canEmitSplash && std::isfinite(entrySpeed) && entrySpeed >= splashThreshold && maxImpulse > 0.0f)
        {
            const float32 excessScale = Math::Clamp01((entrySpeed - splashThreshold) /
                                                      std::max(splashThreshold, kSplashSpeedScaleFloor));
            OceanSplashEvent splashEvent{};
            splashEvent.Position = Mathematics::WorldPosition{probeWorldPos.X, water.HeightMeters, probeWorldPos.Z};
            splashEvent.Impulse = std::clamp(mass * weight * entrySpeed, 0.0f, maxImpulse);
            splashEvent.RadiusMeters = radius * (1.0f + excessScale);
            splashEvent.SpeedMetersPerSecond = entrySpeed;
            splashEvent.ProbeIndex = static_cast<uint32>(probeIndex);
            result.SplashEvents.push_back(splashEvent);

            state.HasSplashed = true;
            state.TimeSinceSplash = 0.0f;
        }

        state.HasPriorSample = true;
        state.WasSubmerged = isSubmerged;

        if (!isSubmerged || weight <= 0.0f)
            continue;

        const float32 weightedSubmergence = weight * probeSubmerged;
        result.SubmergedFraction += weightedSubmergence;

        const Mathematics::Vector3 liftForce(0.0f, fullBuoyancyForce * weightedSubmergence, 0.0f);
        const Mathematics::Vector3 dragForce = relativeVelocity * (0.0f - mass * linearDrag * weightedSubmergence);
        const Mathematics::Vector3 probeForce = liftForce + dragForce;
        result.NetForce = result.NetForce + probeForce;
        result.NetTorque = result.NetTorque + Mathematics::Vector3::Cross(worldOffset, probeForce);
    }

    if (result.SubmergedFraction > 0.0f && angularDrag > 0.0f)
    {
        const Mathematics::Vector3 angularDamping =
            body.AngularVelocity * (0.0f - mass * angularDrag * result.SubmergedFraction);
        result.NetTorque = result.NetTorque + angularDamping;
    }

    return result;
}

} // namespace GameEngine::Ocean
