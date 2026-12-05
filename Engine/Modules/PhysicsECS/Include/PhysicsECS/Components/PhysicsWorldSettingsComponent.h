#pragma once

#include "Physics/PhysicsTypes.h"

namespace GameEngine::Components
{
// ECS singleton-style component: add this to (at most) one entity in a world to
// configure how the global PhysicsWorld is initialized.
//
// Notes:
// - PhysicsWorldSettings are applied when the PhysicsWorld is first created.
// - Changing settings at runtime generally requires recreating the PhysicsWorld.
struct PhysicsWorldSettingsComponent
{
    enum Override : uint16
    {
        Gravity = 1u << 0,
        FixedTimeStep = 1u << 1,
        MaxSubSteps = 1u << 2,
        CollisionSteps = 1u << 3,
        MaxBodies = 1u << 4,
        MaxBodyPairs = 1u << 5,
        MaxContactConstraints = 1u << 6,
        TempAllocatorBytes = 1u << 7,
        NumThreads = 1u << 8,
        LayerCollisionMatrix = 1u << 9,
        All = (1u << 10) - 1
    };

    Physics::PhysicsWorldSettings settings{};
    // Programmatically constructed components own their values. Scene files own only fields they specify.
    uint16 overrides = All;

    void ApplyProjectDefaults(const Physics::PhysicsWorldSettings& project)
    {
        if (!(overrides & Gravity)) settings.gravity = project.gravity;
        if (!(overrides & FixedTimeStep)) settings.fixedTimeStep = project.fixedTimeStep;
        if (!(overrides & MaxSubSteps)) settings.maxSubSteps = project.maxSubSteps;
        if (!(overrides & CollisionSteps)) settings.collisionSteps = project.collisionSteps;
        if (!(overrides & MaxBodies)) settings.maxBodies = project.maxBodies;
        if (!(overrides & MaxBodyPairs)) settings.maxBodyPairs = project.maxBodyPairs;
        if (!(overrides & MaxContactConstraints)) settings.maxContactConstraints = project.maxContactConstraints;
        if (!(overrides & TempAllocatorBytes)) settings.tempAllocatorBytes = project.tempAllocatorBytes;
        if (!(overrides & NumThreads)) settings.numThreads = project.numThreads;
        if (!(overrides & LayerCollisionMatrix)) settings.layerCollisionMatrix = project.layerCollisionMatrix;
    }

};
} // namespace GameEngine::Components

