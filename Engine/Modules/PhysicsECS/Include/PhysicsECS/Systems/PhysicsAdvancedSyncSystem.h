#pragma once

#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Physics/PhysicsTypes.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Physics
{
class ClothMesh;
class ClothVbdSolver;
class GeometryCollectionInstance;
}

namespace GameEngine::PhysicsECS
{

struct VehicleWheelTelemetry
{
    bool hasContact = false;
    float32 suspensionLength = 0.0f;
    float32 steerAngle = 0.0f;
    float32 rotationAngle = 0.0f;
};

// Provisions and drives PhysicsConstraint, WheeledVehicle, ClothSurface (VBD solver + collision),
// PhysicsRagdoll, and DestructibleGeometryCollection components prior to PhysicsStepSystem, and
// publishes live CPU/GPU procedural meshes via ProceduralMeshInstanceService.
class PhysicsAdvancedSyncSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "PhysicsAdvancedSyncSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    void SetRenderServices(Engine::Renderer::RenderServices* renderServices) noexcept { m_RenderServices = renderServices; }

    static Physics::ClothMesh* FindRuntimeClothMesh(std::uint64_t runtimeId);
    static Physics::ClothVbdSolver* FindRuntimeClothVbdSolver(std::uint64_t runtimeId);
    static bool PinRuntimeClothVertex(std::uint64_t runtimeId, std::uint32_t vertexIndex, bool pinned);
    static bool CopyClothVertices(std::uint64_t runtimeId, std::vector<Mathematics::Vector3>& outPositions);
    static Physics::GeometryCollectionInstance* FindRuntimeDestructible(std::uint64_t runtimeId);
    static bool CopyDestructibleShardTransforms(std::uint64_t runtimeId, std::vector<Physics::Transform>& outTransforms);
    static bool ApplyDestructibleImpulse(ECS::World& world,
                                         ECS::EntityHandle entity,
                                         const Mathematics::Vector3& worldPoint,
                                         const Mathematics::Vector3& impulse,
                                         float radius);
    static bool GetVehicleWheelTelemetry(Physics::VehicleHandle handle,
                                         std::uint32_t wheelCount,
                                         std::vector<VehicleWheelTelemetry>& outWheels);
    static void ClearRuntimeState();

  private:
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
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
