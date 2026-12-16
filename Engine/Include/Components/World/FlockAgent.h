#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Autonomous flocking agent (boids) simulated each frame by FlockUpdateSystem.
struct FlockAgent
{
    uint32 GroupId = 0u;
    Mathematics::Vector3 Velocity{1.0f, 0.0f, 0.0f};
    float32 MaxSpeed = 8.0f;
    float32 NeighborRadius = 5.0f;
    float32 SeparationWeight = 1.8f;
    float32 AlignmentWeight = 1.0f;
    float32 CohesionWeight = 1.0f;
    bool Active = true;
};

static_assert(std::is_trivially_copyable_v<FlockAgent>, "FlockAgent must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<FlockAgent>, "FlockAgent must be standard layout for ECS");

} // namespace GameEngine::Components
