#pragma once

#include "Audio/SurfaceAudioProfile.h"
#include "ECS/ECS.h"
#include "Physics/PhysicsMaterial.h"
#include "Types/Types.h"

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Audio
{

class AcousticScene;

// Associates an active AcousticScene and per-entity surface acoustic profiles with an
// ECS::World without adding heavy members onto ECS::World itself.
class AcousticWorldService
{
  public:
    static void RegisterAcousticScene(ECS::World& world, AcousticScene* scene);
    static void UnregisterAcousticScene(ECS::World& world);
    static AcousticScene* FindAcousticScene(const ECS::World& world);

    static void SetEntitySurfaceProfile(ECS::World& world, ECS::EntityHandle entity,
                                        const SurfaceAudioProfile& profile);
    static void ClearEntitySurfaceProfile(ECS::World& world, ECS::EntityHandle entity);
    static bool FindEntitySurfaceProfile(const ECS::World& world, ECS::EntityHandle entity,
                                         SurfaceAudioProfile& outProfile);
    static void ClearWorldSurfaceProfiles(ECS::World& world);

    // Maps backend-agnostic PhysicsMaterial friction/restitution into reasonable acoustic
    // synthesis parameters when an entity has no explicit SurfaceAudioProfile override.
    static SurfaceAudioProfile InferSurfaceProfile(const Physics::PhysicsMaterial& material);
};

} // namespace GameEngine::Audio
