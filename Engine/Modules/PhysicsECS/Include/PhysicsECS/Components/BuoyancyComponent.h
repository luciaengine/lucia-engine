#pragma once

#include "Physics/OceanBuoyancy.h"

namespace GameEngine::Components
{
/// Opt-in multi-point Archimedes buoyancy component driven by PhysicsECS::OceanBuoyancySystem.
/// Distinct from Ocean's single-quad Components::OceanBuoyancy so both can coexist without collision.
struct BuoyancyComponent
{
    Physics::OceanBuoyancyConfig Config{};
    float32 MassOverride = 0.0f; ///< Uses PhysicsBody::mass when <= 0.

    // Runtime telemetry populated by PhysicsECS::OceanBuoyancySystem.
    float32 SubmergedFraction = 0.0f;
    uint32 SubmergedProbeCount = 0u;
    Physics::Vector3 LastNetForce{};
    Physics::Vector3 LastNetTorque{};
};
} // namespace GameEngine::Components
