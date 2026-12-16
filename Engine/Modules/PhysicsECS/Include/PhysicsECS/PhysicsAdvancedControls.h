#pragma once

#include "ECS/ECS.h"
#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::PhysicsECS::Script
{

void SetVehicleControls(ECS::World& world,
                        ECS::EntityHandle entity,
                        float32 throttle,
                        float32 steer,
                        float32 brake,
                        float32 handBrake = 0.0f);

float32 GetVehicleSpeedMps(ECS::World& world, ECS::EntityHandle entity);

void SetConstraintEnabled(ECS::World& world, ECS::EntityHandle entity, bool enabled);

void SetRagdollActive(ECS::World& world, ECS::EntityHandle entity, bool active);

void PinClothVertex(ECS::World& world, ECS::EntityHandle entity, std::uint32_t vertexIndex, bool pinned);

} // namespace GameEngine::PhysicsECS::Script
