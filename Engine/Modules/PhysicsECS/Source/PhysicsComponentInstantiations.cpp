// Explicit cross-DLL instantiation for PhysicsECS's public components.
// See ECS/ECSTemplates.h for the rationale (GE_INSTANTIATE_ENGINE_COMPONENT).
//
// Without this, macOS / Linux linkers fail to resolve `World::AddComponent<T>`
// symbols when Editor.exe inspectors
// (PhysicsBodyInspector, PhysicsColliderInspector, ...) and engine scene
// loaders (BuiltInSceneSchemas, TerrainPhysicsSystem) attach physics
// components.
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/BuoyancyComponent.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/DestructibleGeometryCollection.h"
#include "PhysicsECS/Components/DriftVehicleController.h"
#include "PhysicsECS/Components/HeightFieldColliderShape.h"
#include "PhysicsECS/Components/MeshColliderShape.h"
#include "PhysicsECS/Components/MovingPlatform.h"
#include "PhysicsECS/Components/KinematicBody.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PhysicsECS/Components/PhysicsColliderOwner.h"
#include "PhysicsECS/Components/PhysicsConstraint.h"
#include "PhysicsECS/Components/PhysicsRagdoll.h"
#include "PhysicsECS/Components/PhysicsWorldSettingsComponent.h"
#include "PhysicsECS/Components/PlaneColliderShape.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "PhysicsECS/Components/WheeledVehicle.h"

#include "ECS/ECSTemplates.h"

namespace GameEngine::ECS
{
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::BoxColliderShape);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::BuoyancyComponent);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::CapsuleColliderShape);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::CharacterController);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::ClothSurface);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::DestructibleGeometryCollection);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::DriftVehicleController);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::HeightFieldColliderShape);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::MeshColliderShape);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::MovingPlatform);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::KinematicBody);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::PhysicsBody);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::PhysicsCollider);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::PhysicsColliderOwner);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::PhysicsConstraint);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::PhysicsRagdoll);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::PhysicsWorldSettingsComponent);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::PlaneColliderShape);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::SphereColliderShape);
    GE_INSTANTIATE_ENGINE_COMPONENT(Components::WheeledVehicle);
} // namespace GameEngine::ECS
