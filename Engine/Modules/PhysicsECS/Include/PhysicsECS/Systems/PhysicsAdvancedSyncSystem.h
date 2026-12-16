#pragma once

#include "ECS/Systems.h"
#include "Types/Types.h"

namespace GameEngine::Physics
{
class ClothMesh;
}

namespace GameEngine::PhysicsECS
{

// Provisions and drives PhysicsConstraint, WheeledVehicle, ClothSurface, and PhysicsRagdoll
// components prior to PhysicsStepSystem.
class PhysicsAdvancedSyncSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "PhysicsAdvancedSyncSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    static Physics::ClothMesh* FindRuntimeClothMesh(std::uint64_t runtimeId);
    static void ClearRuntimeState();
};

// Reads simulated WheeledVehicle telemetry and PhysicsRagdoll root transforms after PhysicsStepSystem.
class PhysicsAdvancedWritebackSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "PhysicsAdvancedWritebackSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;
};

} // namespace GameEngine::PhysicsECS
