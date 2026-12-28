#include "PhysicsECS/Systems/OceanBuoyancySystem.h"

#include "ECS/Query.h"
#include "ECS/World.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BuoyancyComponent.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"

#include <atomic>

namespace GameEngine::PhysicsECS
{
namespace
{
std::atomic<const Physics::IWaterSurfaceSampler*> s_GlobalWaterSampler{nullptr};
} // namespace

OceanBuoyancySystem::OceanBuoyancySystem(const Physics::IWaterSurfaceSampler* sampler)
    : m_Sampler(sampler)
{
}

void OceanBuoyancySystem::SetGlobalWaterSampler(const Physics::IWaterSurfaceSampler* sampler)
{
    s_GlobalWaterSampler.store(sampler, std::memory_order_release);
}

const Physics::IWaterSurfaceSampler* OceanBuoyancySystem::GetGlobalWaterSampler()
{
    return s_GlobalWaterSampler.load(std::memory_order_acquire);
}

void OceanBuoyancySystem::Update(ECS::World& world, float32 deltaTime)
{
    const Physics::IWaterSurfaceSampler* sampler = m_Sampler ? m_Sampler : GetGlobalWaterSampler();
    if (!sampler)
        return;

    Physics::PhysicsWorld* physics = PhysicsWorldService::TryGet();
    if (!physics)
        return;

    const Physics::Vector3 gravity = PhysicsWorldService::GetSettings().gravity;
    world.Query<ECS::Write<Components::BuoyancyComponent>, ECS::Read<Components::PhysicsBody>>().Each(
        [&](ECS::EntityHandle /*entity*/,
            Components::BuoyancyComponent& buoyancy,
            const Components::PhysicsBody& body)
        {
            if (!body.initialized || !body.body.IsValid() || !buoyancy.Config.Enabled)
            {
                buoyancy.SubmergedFraction = 0.0f;
                buoyancy.SubmergedProbeCount = 0u;
                buoyancy.LastNetForce = {};
                buoyancy.LastNetTorque = {};
                return;
            }

            const float32 mass = (buoyancy.MassOverride > 0.0f) ? buoyancy.MassOverride : body.mass;
            const Physics::OceanBuoyancyResult result = Physics::ApplyOceanBuoyancy(*physics,
                                                                                    body.body,
                                                                                    mass,
                                                                                    buoyancy.Config,
                                                                                    *sampler,
                                                                                    gravity,
                                                                                    deltaTime,
                                                                                    m_ScratchPositions,
                                                                                    m_ScratchSamples);
            buoyancy.SubmergedFraction = result.SubmergedFraction;
            buoyancy.SubmergedProbeCount = result.SubmergedProbeCount;
            buoyancy.LastNetForce = result.NetForce;
            buoyancy.LastNetTorque = result.NetTorque;
        });
}
} // namespace GameEngine::PhysicsECS
