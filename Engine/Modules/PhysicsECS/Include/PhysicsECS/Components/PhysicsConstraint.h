#pragma once

#include "ECS/ECS.h"
#include "Physics/PhysicsTypes.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

enum class ConstraintKind : uint8
{
    Distance = 0,
    Fixed = 1,
    Point = 2,
    Hinge = 3,
    Slider = 4,
    Cone = 5,
};

// ECS component connecting this entity's PhysicsBody to targetEntity (or fixed world when invalid).
struct PhysicsConstraint
{
    ECS::EntityHandle targetEntity{};
    ConstraintKind kind = ConstraintKind::Distance;
    bool enabled = true;
    bool enableCollision = false;

    float32 localAnchorX = 0.0f;
    float32 localAnchorY = 0.0f;
    float32 localAnchorZ = 0.0f;
    float32 targetAnchorX = 0.0f;
    float32 targetAnchorY = 0.0f;
    float32 targetAnchorZ = 0.0f;

    float32 axisX = 0.0f;
    float32 axisY = 1.0f;
    float32 axisZ = 0.0f;

    float32 minLimit = -1.0f;
    float32 maxLimit = -1.0f;

    uint8 motorMode = 0u; // 0 = Off, 1 = Velocity, 2 = Position
    float32 motorTarget = 0.0f;

    bool initialized = false;
    Physics::ConstraintHandle handle{}; // @ge-hidden
    std::uint64_t worldGeneration = 0u; // @ge-hidden
};

} // namespace GameEngine::Components
