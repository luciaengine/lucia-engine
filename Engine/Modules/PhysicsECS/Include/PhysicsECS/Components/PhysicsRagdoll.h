#pragma once

#include "Physics/PhysicsTypes.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// ECS component creating and writing back an articulated Jolt ragdoll hierarchy.
struct PhysicsRagdoll
{
    bool active = true;
    float32 kinematicDriveBlend = 0.0f;
    float32 partMass = 15.0f;
    float32 torsoHeight = 0.7f;
    float32 capsuleRadius = 0.16f;
    uint32 partCount = 0u;

    float32 rootX = 0.0f;
    float32 rootY = 0.0f;
    float32 rootZ = 0.0f;

    bool initialized = false;
    Physics::RagdollHandle handle{}; // @ge-hidden
    std::uint64_t worldGeneration = 0u; // @ge-hidden
};

} // namespace GameEngine::Components
