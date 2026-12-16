#pragma once

#include "ECS/RequiredComponents.h"
#include "Physics/PhysicsTypes.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// ECS component driving a Jolt wheeled vehicle bound to the entity's PhysicsBody chassis.
struct WheeledVehicle
{
    bool enabled = true;
    bool tracked = false;  // Differential tracked skid-steer drive mode
    uint32 wheelCount = 4u; // Clamped to [2, 8] (default 4-wheel layout)

    float32 chassisHalfWidth = 0.9f;
    float32 chassisHalfLength = 1.6f;
    float32 wheelRadius = 0.35f;
    float32 wheelWidth = 0.22f;
    float32 suspensionMinLength = 0.15f;
    float32 suspensionMaxLength = 0.45f;
    float32 suspensionFrequency = 1.5f;
    float32 suspensionDamping = 0.5f;
    float32 maxSteerAngleRadians = 0.55f;

    float32 maxTorque = 550.0f;
    float32 minRpm = 1000.0f;
    float32 maxRpm = 6000.0f;

    // Runtime driving inputs
    float32 throttle = 0.0f;
    float32 steer = 0.0f;
    float32 brake = 0.0f;
    float32 handBrake = 0.0f;

    // Runtime readback telemetry
    float32 engineRpm = 0.0f;
    int32 currentGear = 0;
    float32 speedMps = 0.0f;
    uint32 groundedWheelCount = 0u;
    float32 averageWheelRotation = 0.0f;

    bool initialized = false;
    Physics::VehicleHandle handle{}; // @ge-hidden
    std::uint64_t worldGeneration = 0u; // @ge-hidden
};

} // namespace GameEngine::Components

namespace GameEngine::ECS::Detail
{
template <>
struct RequiredComponents<GameEngine::Components::WheeledVehicle>
{
    using type = TypeList<GameEngine::Components::PhysicsBody>;
};
} // namespace GameEngine::ECS::Detail
