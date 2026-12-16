#include "PhysicsECS/PhysicsAdvancedControls.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "Physics/ClothSimulation.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsConstraint.h"
#include "PhysicsECS/Components/PhysicsRagdoll.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsAdvancedSyncSystem.h"

#include <algorithm>

namespace GameEngine::PhysicsECS::Script
{

void SetVehicleControls(ECS::World& world,
                        ECS::EntityHandle entity,
                        float32 throttle,
                        float32 steer,
                        float32 brake,
                        float32 handBrake)
{
    if (auto* veh = world.GetComponentForWrite<Components::WheeledVehicle>(entity))
    {
        veh->throttle = Math::Clamp01(throttle);
        veh->steer = std::clamp(steer, -1.0f, 1.0f);
        veh->brake = Math::Clamp01(brake);
        veh->handBrake = Math::Clamp01(handBrake);
    }
}

float32 GetVehicleSpeedMps(ECS::World& world, ECS::EntityHandle entity)
{
    if (const auto* veh = world.GetComponent<Components::WheeledVehicle>(entity))
        return veh->speedMps;
    return 0.0f;
}

void SetConstraintEnabled(ECS::World& world, ECS::EntityHandle entity, bool enabled)
{
    if (auto* c = world.GetComponentForWrite<Components::PhysicsConstraint>(entity))
    {
        c->enabled = enabled;
        if (auto* pw = PhysicsWorldService::TryGet(); c->initialized && pw && pw->IsConstraintValid(c->handle))
            pw->SetConstraintEnabled(c->handle, enabled);
    }
}

void SetRagdollActive(ECS::World& world, ECS::EntityHandle entity, bool active)
{
    if (auto* r = world.GetComponentForWrite<Components::PhysicsRagdoll>(entity))
        r->active = active;
}

void PinClothVertex(ECS::World& world, ECS::EntityHandle entity, std::uint32_t vertexIndex, bool pinned)
{
    if (const auto* cloth = world.GetComponent<Components::ClothSurface>(entity))
    {
        if (Physics::ClothMesh* mesh = PhysicsAdvancedSyncSystem::FindRuntimeClothMesh(cloth->clothRuntimeId))
        {
            if (vertexIndex < mesh->VertexCount())
                mesh->PinVertex(vertexIndex, pinned);
        }
    }
}

float32 GetVehicleRpm(ECS::World& world, ECS::EntityHandle entity)
{
    if (const auto* veh = world.GetComponent<Components::WheeledVehicle>(entity))
        return veh->engineRpm;
    return 0.0f;
}

std::int32_t GetVehicleGear(ECS::World& world, ECS::EntityHandle entity)
{
    if (const auto* veh = world.GetComponent<Components::WheeledVehicle>(entity))
        return veh->currentGear;
    return 0;
}

void AddRagdollImpulse(ECS::World& world, ECS::EntityHandle entity, Mathematics::Vector3 impulse)
{
    auto* pw = PhysicsWorldService::TryGet();
    if (!pw)
        return;

    if (const auto* body = world.GetComponent<Components::PhysicsBody>(entity);
        body && body->initialized && pw->IsBodyValid(body->body))
    {
        pw->AddImpulse(body->body, impulse);
    }

    if (const auto* rag = world.GetComponent<Components::PhysicsRagdoll>(entity);
        rag && rag->active && rag->initialized && pw->IsRagdollValid(rag->handle))
    {
        std::vector<Physics::Transform> transforms;
        if (pw->GetRagdollBodyTransforms(rag->handle, transforms) && !transforms.empty())
        {
            const float32 invMass = 1.0f / std::max(rag->partMass, 1.0f);
            const Mathematics::Vector3 deltaPos = impulse * (invMass * 0.02f);
            Physics::RagdollPose pose{};
            pose.rootOffset = transforms[0].position + deltaPos;
            pose.bodyPositions.reserve(transforms.size());
            pose.bodyRotations.reserve(transforms.size());
            for (const Physics::Transform& t : transforms)
            {
                const Mathematics::WorldPosition shifted = t.position + deltaPos;
                pose.bodyPositions.push_back(Mathematics::Vector3{
                    static_cast<float32>(shifted.X - pose.rootOffset.X),
                    static_cast<float32>(shifted.Y - pose.rootOffset.Y),
                    static_cast<float32>(shifted.Z - pose.rootOffset.Z)});
                pose.bodyRotations.push_back(t.rotation);
            }
            pw->DriveRagdollToPoseKinematics(rag->handle, pose, 0.02f);
        }
    }
}

void SetClothWind(ECS::World& world, ECS::EntityHandle entity, Mathematics::Vector3 windVelocity)
{
    if (auto* cloth = world.GetComponentForWrite<Components::ClothSurface>(entity))
    {
        cloth->windX = windVelocity.x;
        cloth->windY = windVelocity.y;
        cloth->windZ = windVelocity.z;
    }
}

} // namespace GameEngine::PhysicsECS::Script
