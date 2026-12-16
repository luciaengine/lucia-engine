#pragma once

#include "Assets/ModelAsset.h"
#include "Mathematics/Vector3.h"
#include "Physics/PhysicsShapes.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Physics
{
class PhysicsWorld;
}

namespace GameEngine
{

struct ConvexDecompositionSettings
{
    uint32 MaxHulls = 16;
    uint32 MaxDepth = 6;
    uint32 VoxelResolution = 18;
    float32 ConcavityThreshold = 0.05f;
    uint32 MinVoxelsPerPart = 4;
};

struct ConvexHullPart
{
    std::vector<Mathematics::Vector3> Vertices;
    Mesh HullMesh;
    float32 Volume = 0.0f;
};

/// Decomposes a (possibly concave) triangle mesh into a set of convex hull parts using
/// voxelized concavity splitting, suitable for building Jolt CompoundShapeDefs.
std::vector<ConvexHullPart> DecomposeMeshToConvexHulls(const Mesh& mesh,
                                                       const ConvexDecompositionSettings& settings = {});

/// Decomposes `mesh` and registers each hull in `physicsWorld` as a CompoundShapeDef child.
Physics::CompoundShapeDef BuildConvexCompoundFromMesh(Physics::PhysicsWorld& physicsWorld,
                                                      const Mesh& mesh,
                                                      const ConvexDecompositionSettings& settings = {});

} // namespace GameEngine
