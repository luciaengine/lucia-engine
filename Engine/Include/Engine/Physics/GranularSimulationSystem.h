#pragma once

#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Physics/GranularSimulation.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Engine::PhysicsSystems
{

/// Steps Physics::GranularSystem instances for active GranularEmitter ECS entities,
/// colliding against scene BoxColliderShape and PlaneColliderShape volumes.
class GranularSimulationSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    explicit GranularSimulationSystem(Renderer::RenderServices* renderServices = nullptr)
        : m_RenderServices(renderServices)
    {
    }

    const char* GetName() const override { return "GranularSimulation"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    uint32 GetTotalGrainCount() const;
    const Physics::GranularSystem* FindEmitterState(uint64 entityBits) const;

  private:
    Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<uint64, Physics::GranularSystem> m_Emitters;
};

} // namespace GameEngine::Engine::PhysicsSystems
