#include "PhysicsECS/PhysicsAdvancedControls.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "Physics/ClothSimulation.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/ClothSurface.h"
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

} // namespace GameEngine::PhysicsECS::Script
