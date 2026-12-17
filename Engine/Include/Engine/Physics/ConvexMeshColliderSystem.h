#pragma once

#include "Assets/ConvexDecomposition.h"
#include "Assets/ModelAsset.h"
#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Physics/PhysicsShapes.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Physics
{
class PhysicsWorld;
}

namespace GameEngine::Engine::PhysicsSystems
{

/// Builds and attaches Jolt CompoundShapeDef colliders from ConvexMeshCollider components,
/// caching decomposed hull lists by (model GUID, MaxHulls, Concavity).
class ConvexMeshColliderSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::EditAndPlay;

    const char* GetName() const override { return "ConvexMeshCollider"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    /// Builds or refreshes the decomposed compound body for `entity` in `physicsWorld`.
    /// When `overrideMesh` is non-null, decomposes `overrideMesh` instead of loading `comp.Model`.
    bool BuildOrAttachForEntity(ECS::World& world,
                                ECS::EntityHandle entity,
                                Physics::PhysicsWorld& physicsWorld,
                                const Mesh* overrideMesh = nullptr);

    size_t GetCachedDecompositionCount() const { return m_HullCache.Size(); }

  private:
    const std::vector<ConvexHullPart>& GetOrComputeHulls(uint64 cacheKey,
                                                         const Mesh& mesh,
                                                         const ConvexDecompositionSettings& settings);

    FlatMap<uint64, std::vector<ConvexHullPart>> m_HullCache;
};

} // namespace GameEngine::Engine::PhysicsSystems
