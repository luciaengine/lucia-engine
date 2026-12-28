#pragma once

#include "Physics/PhysicsTypes.h"

#include <span>
#include <vector>

namespace GameEngine::Physics
{
class PhysicsWorld;

/// Water surface kinematics sampled at a single world-space probe point.
/// Designed to map cleanly from Ocean::OceanSurfaceSample + OceanCurrentSample
/// without creating a dependency from Physics onto Ocean.
struct WaterSurfaceSample
{
    float64 Height = 0.0;             ///< World-space water surface Y (meters).
    Vector3 Normal{0.0f, 1.0f, 0.0f}; ///< Unit water surface normal.
    Vector3 Velocity{};               ///< Combined orbital wave and current velocity (m/s).
    float32 Density = 1025.0f;        ///< Local fluid density (kg/m^3; <= 0 uses config default).
    bool Valid = false;               ///< False when the probe lies outside valid water coverage.
};

/// Water-height and velocity callback interface consumed by multi-point buoyancy.
/// Implementations must be safe to call on the simulation thread before PhysicsStep.
class IWaterSurfaceSampler
{
public:
    virtual ~IWaterSurfaceSampler() = default;

    /// Evaluates water surface state for each world-space probe position in `worldPositions`.
    /// `outSamples.size()` must equal `worldPositions.size()`.
    virtual void SampleWaterSurfaces(std::span<const WorldPosition> worldPositions,
                                     std::span<WaterSurfaceSample> outSamples) const = 0;
};

/// Analytic infinite-plane water sampler for calm pools, fallback paths, and unit tests.
class UniformWaterPlaneSampler final : public IWaterSurfaceSampler
{
public:
    UniformWaterPlaneSampler() = default;
    UniformWaterPlaneSampler(float64 height,
                             const Vector3& velocity = {},
                             float32 density = 1025.0f,
                             const Vector3& normal = Vector3(0.0f, 1.0f, 0.0f));

    void SetHeight(float64 height) { m_Height = height; }
    float64 GetHeight() const { return m_Height; }
    void SetVelocity(const Vector3& velocity) { m_Velocity = velocity; }
    void SetDensity(float32 density) { m_Density = density; }
    void SetNormal(const Vector3& normal);

    void SampleWaterSurfaces(std::span<const WorldPosition> worldPositions,
                             std::span<WaterSurfaceSample> outSamples) const override;

private:
    float64 m_Height = 0.0;
    Vector3 m_Velocity{};
    float32 m_Density = 1025.0f;
    Vector3 m_Normal{0.0f, 1.0f, 0.0f};
};

/// Single pontoon or voxel-cell buoyancy probe in body-local space.
struct BuoyancyProbe
{
    Vector3 LocalOffset{};    ///< Probe center relative to body origin (meters).
    float32 Radius = 0.25f;   ///< Vertical half-height / sphere radius for submersion ramp (meters).
    float32 Volume = 0.25f;   ///< Displaced volume at full submersion (m^3).
    float32 DragScale = 1.0f; ///< Relative hydrodynamic drag multiplier for this probe.
};

/// Multi-point Archimedes buoyancy, quadratic water drag, and angular stabilization settings.
struct OceanBuoyancyConfig
{
    std::vector<BuoyancyProbe> Probes;
    float32 WaterDensity = 1025.0f;               ///< Default fluid density (kg/m^3).
    float32 BuoyancyMultiplier = 1.0f;            ///< Scale factor applied to Archimedes lift.
    float32 QuadraticDragCoefficient = 0.8f;      ///< Dimensionless quadratic drag coefficient Cd.
    float32 LinearViscosity = 0.25f;              ///< Low-speed linear damping term (m/s^-1 scale).
    float32 QuadraticAngularDrag = 0.6f;          ///< Quadratic rotational damping coefficient.
    float32 LinearAngularDrag = 0.4f;             ///< Linear rotational damping coefficient.
    float32 ReferenceAreaScale = 1.0f;            ///< Cross-sectional area multiplier over V^(2/3).
    float32 MaxForcePerProbe = 1.0e6f;            ///< Safety clamp per probe force magnitude (N).
    float32 AngularStabilizationStiffness = 0.0f; ///< Righting torque stiffness (N*m/rad).
    float32 AngularStabilizationDamping = 0.0f;   ///< Derivative damping for roll/pitch only (N*m*s/rad).
    bool AlignStabilizationToWaveNormal = false;  ///< Align righting torque to average wave normal instead of up.
    bool Enabled = true;
};

/// Per-probe force contribution emitted by EvaluateOceanBuoyancy.
struct BuoyancyProbeForce
{
    WorldPosition WorldPoint{};
    Vector3 Force{};
    float32 SubmergedFraction = 0.0f;
    bool Valid = false;
};

/// Complete force/torque evaluation for one buoyant body during a single simulation step.
struct OceanBuoyancyResult
{
    std::vector<BuoyancyProbeForce> ProbeForces;
    Vector3 NetForce{};
    Vector3 NetTorque{};
    float32 SubmergedFraction = 0.0f; ///< Volume-weighted fraction in [0, 1].
    float32 SubmergedVolume = 0.0f;   ///< Total displaced volume (m^3).
    uint32 SubmergedProbeCount = 0u;
};

/// Distributes `countX * countY * countZ` voxel buoyancy probes evenly inside a box of `halfExtents`.
/// If `totalVolume <= 0`, uses the exact box volume `8 * hx * hy * hz`.
std::vector<BuoyancyProbe> GenerateBoxBuoyancyProbes(const Vector3& halfExtents,
                                                     uint32 countX = 2u,
                                                     uint32 countY = 1u,
                                                     uint32 countZ = 2u,
                                                     float32 totalVolume = 0.0f);

/// Pure Archimedes buoyancy evaluation with quadratic hydrodynamic drag and angular stabilization.
/// Does not mutate a PhysicsWorld, making equilibrium and damping checks straightforward to test.
OceanBuoyancyResult EvaluateOceanBuoyancy(const Transform& bodyTransform,
                                          const WorldPosition& centerOfMassWorld,
                                          const Vector3& linearVelocity,
                                          const Vector3& angularVelocity,
                                          float32 bodyMass,
                                          const OceanBuoyancyConfig& config,
                                          std::span<const WorldPosition> probeWorldPositions,
                                          std::span<const WaterSurfaceSample> samples,
                                          const Vector3& gravity,
                                          float32 deltaTime);

/// Samples water surfaces via `sampler`, evaluates buoyancy forces/torques, and applies them to `body`.
/// Reusable scratch buffers prevent per-body heap allocations across simulation steps.
OceanBuoyancyResult ApplyOceanBuoyancy(PhysicsWorld& world,
                                       BodyHandle body,
                                       float32 bodyMass,
                                       const OceanBuoyancyConfig& config,
                                       const IWaterSurfaceSampler& sampler,
                                       const Vector3& gravity,
                                       float32 deltaTime,
                                       std::vector<WorldPosition>& scratchPositions,
                                       std::vector<WaterSurfaceSample>& scratchSamples);

} // namespace GameEngine::Physics
