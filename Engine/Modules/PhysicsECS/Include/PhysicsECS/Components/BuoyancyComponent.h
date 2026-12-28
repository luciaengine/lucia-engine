#pragma once

#include "Physics/OceanBuoyancy.h"

#include <algorithm>
#include <array>
#include <span>
#include <type_traits>

namespace GameEngine::Components
{
/// Opt-in multi-point Archimedes buoyancy component driven by PhysicsECS::OceanBuoyancySystem.
/// Distinct from Ocean's single-quad Components::OceanBuoyancy so both can coexist without collision.
/// Trivially copyable for archetype ECS storage.
struct BuoyancyComponent
{
    static constexpr uint32 kMaxInlineProbes = 16u;

    std::array<Physics::BuoyancyProbe, kMaxInlineProbes> Probes{};
    uint32 ProbeCount = 0u;
    float32 WaterDensity = 1025.0f;
    float32 BuoyancyMultiplier = 1.0f;
    float32 QuadraticDragCoefficient = 0.8f;
    float32 LinearViscosity = 0.25f;
    float32 QuadraticAngularDrag = 0.6f;
    float32 LinearAngularDrag = 0.4f;
    float32 ReferenceAreaScale = 1.0f;
    float32 MaxForcePerProbe = 1.0e6f;
    float32 AngularStabilizationStiffness = 0.0f;
    float32 AngularStabilizationDamping = 0.0f;
    bool AlignStabilizationToWaveNormal = false;
    bool Enabled = true;
    float32 MassOverride = 0.0f; ///< Uses PhysicsBody::mass when <= 0.

    // Runtime telemetry populated by PhysicsECS::OceanBuoyancySystem.
    float32 SubmergedFraction = 0.0f;
    uint32 SubmergedProbeCount = 0u;
    Physics::Vector3 LastNetForce{};
    Physics::Vector3 LastNetTorque{};

    void SetProbes(std::span<const Physics::BuoyancyProbe> probes)
    {
        const size_t count = std::min(probes.size(), static_cast<size_t>(kMaxInlineProbes));
        for (size_t i = 0; i < count; ++i)
            Probes[i] = probes[i];
        ProbeCount = static_cast<uint32>(count);
    }
};

static_assert(std::is_trivially_copyable_v<BuoyancyComponent>,
              "BuoyancyComponent must remain trivially copyable for ECS storage.");
} // namespace GameEngine::Components
