#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <functional>
#include <span>
#include <vector>

namespace GameEngine::Ocean
{

/// Water surface height, velocity, and normal returned by a caller-supplied callback.
struct OceanBuoyancyWaterSample
{
    bool Valid = true;
    float64 HeightMeters = 0.0;
    Mathematics::Vector3 VelocityMetersPerSecond{};
    Mathematics::Vector3 SurfaceNormal{0.0f, 1.0f, 0.0f};
};

/// Single hull probe expressed in body-local meters.
struct OceanBuoyancyProbe
{
    Mathematics::Vector3 LocalOffset{};
    float32 RadiusMeters = 0.25f;
    float32 Weight = 1.0f;
};

/// Physical and splash-detection properties for a floating hull.
struct OceanBuoyancyHullDesc
{
    float32 MassKilograms = 100.0f;
    float32 DisplacedVolumeCubicMeters = 0.2f;
    float32 FluidDensityKgPerM3 = 1025.0f;
    float32 GravityMetersPerSecondSquared = 9.81f;
    float32 LinearDrag = 1.5f;
    float32 AngularDrag = 2.0f;
    float32 SplashSpeedThreshold = 1.25f;
    float32 SplashCooldownSeconds = 0.25f;
    float32 MaxSplashImpulse = 2500.0f;
};

/// Rigid-body kinematic snapshot passed into OceanBuoyancyHook::Step.
struct OceanBuoyancyBodyState
{
    Mathematics::WorldPosition Position{};
    Mathematics::Quaternion Orientation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 LinearVelocity{};
    Mathematics::Vector3 AngularVelocity{};
};

/// Deterministic splash record emitted when a probe enters the water surface above threshold.
struct OceanSplashEvent
{
    Mathematics::WorldPosition Position{};
    float32 Impulse = 0.0f;
    float32 RadiusMeters = 0.25f;
    float32 SpeedMetersPerSecond = 0.0f;
    uint32 ProbeIndex = 0u;
};

/// Combined forces, torques, submergence, and entry splash events from one buoyancy step.
struct OceanBuoyancyStepResult
{
    Mathematics::Vector3 NetForce{};
    Mathematics::Vector3 NetTorque{};
    float32 SubmergedFraction = 0.0f;
    std::vector<OceanSplashEvent> SplashEvents;
};

/// Callback returning water surface state at a world-space probe point.
using OceanWaterSampleCallback = std::function<OceanBuoyancyWaterSample(const Mathematics::WorldPosition&)>;

/// Backend-agnostic multi-probe buoyancy integrator with deterministic splash-event emission.
/// Single-threaded owner affinity; intended for gameplay/physics hooks outside the ECS system.
class OceanBuoyancyHook
{
public:
    OceanBuoyancyHook() = default;
    OceanBuoyancyHook(const OceanBuoyancyHullDesc& hullDesc, std::span<const OceanBuoyancyProbe> probes);

    void SetHull(const OceanBuoyancyHullDesc& hullDesc);
    const OceanBuoyancyHullDesc& GetHull() const { return m_HullDesc; }

    void SetProbes(std::span<const OceanBuoyancyProbe> probes);
    std::span<const OceanBuoyancyProbe> GetProbes() const { return m_Probes; }

    void ResetProbeStates();

    /// Integrates buoyancy lift, relative-velocity drag, restoring torque, and water-entry splash events.
    OceanBuoyancyStepResult Step(const OceanBuoyancyBodyState& body,
                                 float32 deltaTimeSeconds,
                                 const OceanWaterSampleCallback& sampleWater);

    /// Builds four symmetric corner probes spanning the horizontal footprint and vertical half-extent of a box.
    static std::vector<OceanBuoyancyProbe> MakeBoxCornerProbes(const Mathematics::Vector3& halfExtents);

private:
    struct ProbeState
    {
        bool HasPriorSample = false;
        bool WasSubmerged = false;
        bool HasSplashed = false;
        float32 TimeSinceSplash = 0.0f;
    };

    OceanBuoyancyHullDesc m_HullDesc{};
    std::vector<OceanBuoyancyProbe> m_Probes;
    std::vector<float32> m_NormalizedWeights;
    std::vector<ProbeState> m_ProbeStates;
};

} // namespace GameEngine::Ocean
