#pragma once

#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Engine::WorldSystems
{

/// Drives FlockAgent + Transform entities using AI::FlockSimulation (boids Reynolds steering).
class FlockUpdateSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "FlockUpdate"; }
    void Update(ECS::World& world, float32 deltaTime) override;
};

/// Evaluates active RotorDownwash emitters into Wind::RotorDownwashSource fields,
/// couples downwash velocities onto ClothSurface entities, and optionally stamps dust media.
class DownwashUpdateSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    explicit DownwashUpdateSystem(Renderer::RenderServices* renderServices = nullptr)
        : m_RenderServices(renderServices)
    {
    }

    const char* GetName() const override { return "DownwashUpdate"; }
    void Update(ECS::World& world, float32 deltaTime) override;

  private:
    Renderer::RenderServices* m_RenderServices = nullptr;
};

/// Advances moving VesselWake entities and injects hull wake splashes into Ocean::WaterRippleFeature.
class VesselWakeSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    explicit VesselWakeSystem(Renderer::RenderServices* renderServices = nullptr)
        : m_RenderServices(renderServices)
    {
    }

    const char* GetName() const override { return "VesselWake"; }
    void Update(ECS::World& world, float32 deltaTime) override;

  private:
    Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<uint64, Mathematics::Vector3> m_PrevPositions;
};

/// Transports overlapping entities and PhysicsBody actors along active ConveyorBelt OBBs.
class ConveyorBeltSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "ConveyorBelt"; }
    void Update(ECS::World& world, float32 deltaTime) override;
};

} // namespace GameEngine::Engine::WorldSystems
