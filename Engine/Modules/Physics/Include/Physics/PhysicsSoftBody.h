#pragma once

#include "Physics/PhysicsTypes.h"

#include <vector>

namespace GameEngine::Physics
{

struct SoftBodyVertexDef
{
    Vector3 position{};
    Vector3 velocity{};
    float32 inverseMass = 1.0f; // 0 pins the vertex
};

struct SoftBodyFaceDef
{
    uint32 v0 = 0;
    uint32 v1 = 0;
    uint32 v2 = 0;
};

struct SoftBodySettings
{
    WorldPosition position{};
    Quaternion rotation = Quaternion::Identity();
    CollisionLayer layer = Layers::Dynamic;
    float32 compliance = 1.0e-4f;
    float32 friction = 0.2f;
    float32 restitution = 0.0f;
    float32 pressure = 0.0f;
    bool doubleSidedFaces = true;
    std::vector<SoftBodyVertexDef> vertices;
    std::vector<SoftBodyFaceDef> faces;
};

} // namespace GameEngine::Physics
