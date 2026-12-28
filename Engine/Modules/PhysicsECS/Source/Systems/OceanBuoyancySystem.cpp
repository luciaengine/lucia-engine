#include "PhysicsECS/Systems/OceanBuoyancySystem.h"

#include "ECS/Query.h"
#include "ECS/World.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BuoyancyComponent.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"

#include <algorithm>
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
    Physics::OceanBuoyancyConfig config;
    world.Query<ECS::Write<Components::BuoyancyComponent>, ECS::Read<Components::PhysicsBody>>().Each(
        [&](ECS::EntityHandle /*entity*/,
            Components::BuoyancyComponent& buoyancy,
            const Components::PhysicsBody& body)
        {
            if (!body.initialized || !body.body.IsValid() || !buoyancy.Enabled || buoyancy.ProbeCount == 0u)
            {
                buoyancy.SubmergedFraction = 0.0f;
                buoyancy.SubmergedProbeCount = 0u;
                buoyancy.LastNetForce = {};
                buoyancy.LastNetTorque = {};
                return;
            }

            const size_t probeCount =
                std::min(static_cast<size_t>(buoyancy.ProbeCount), static_cast<size_t>(Components::BuoyancyComponent::kMaxInlineProbes));
            config.Probes.assign(buoyancy.Probes.data(), buoyancy.Probes.data() + probeCount);
            config.WaterDensity = buoyancy.WaterDensity;
            config.BuoyancyMultiplier = buoyancy.BuoyancyMultiplier;
            config.QuadraticDragCoefficient = buoyancy.QuadraticDragCoefficient;
            config.LinearViscosity = buoyancy.LinearViscosity;
            config.QuadraticAngularDrag = buoyancy.QuadraticAngularDrag;
            config.LinearAngularDrag = buoyancy.LinearAngularDrag;
            config.ReferenceAreaScale = buoyancy.ReferenceAreaScale;
            config.MaxForcePerProbe = buoyancy.MaxForcePerProbe;
            config.AngularStabilizationStiffness = buoyancy.AngularStabilizationStiffness;
            config.AngularStabilizationDamping = buoyancy.AngularStabilizationDamping;
            config.AlignStabilizationToWaveNormal = buoyancy.AlignStabilizationToWaveNormal;
            config.Enabled = buoyancy.Enabled;

            const float32 mass = (buoyancy.MassOverride > 0.0f) ? buoyancy.MassOverride : body.mass;
            const Physics::OceanBuoyancyResult result = Physics::ApplyOceanBuoyancy(*physics,
                                                                                    body.body,
                                                                                    mass,
                                                                                    config,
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
