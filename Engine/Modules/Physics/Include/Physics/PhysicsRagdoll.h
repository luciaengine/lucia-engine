#pragma once

#include "Physics/PhysicsTypes.h"

#include <string>
#include <vector>

namespace GameEngine::Physics
{

struct RagdollPartDesc
{
    std::string name;
    int32 parentIndex = -1; // -1 for root pelvis/torso
    WorldPosition position{};
    Quaternion rotation = Quaternion::Identity();
    ShapeHandle shape{};
    float32 mass = 10.0f;

    // Swing-twist constraint limits connecting this part to `parentIndex`.
    WorldPosition jointAnchorWorld{};
    Vector3 twistAxisWorld{0.0f, 1.0f, 0.0f};
    Vector3 planeAxisWorld{1.0f, 0.0f, 0.0f};
    float32 twistMinRad = -0.5f;
    float32 twistMaxRad = 0.5f;
    float32 coneHalfAngleRad = 0.65f;

    bool enableMotor = false;
    float32 motorFrequencyHz = 8.0f;
    float32 motorDamping = 0.8f;
};

struct RagdollSettings
{
    std::vector<RagdollPartDesc> parts;
    CollisionLayer layer = Layers::Dynamic;
    uint32 collisionGroupId = 1u;
};

struct RagdollPose
{
    WorldPosition rootOffset{};
    std::vector<Vector3> bodyPositions;
    std::vector<Quaternion> bodyRotations;
};

struct CableChainSettings
{
    WorldPosition anchorStart{};
    WorldPosition anchorEnd{};
    uint32 linkCount = 6u;
    float32 linkRadius = 0.08f;
    float32 totalMass = 3.0f;
    bool pinStart = true;
    bool pinEnd = false;
    float32 springFrequencyHz = 12.0f;
    float32 springDamping = 0.65f;
    float32 slackFactor = 1.02f;
    CollisionLayer layer = Layers::Dynamic;
};

} // namespace GameEngine::Physics
