#pragma once

#include "ECS/Systems.h"
#include "Physics/OceanBuoyancy.h"

#include <vector>

namespace GameEngine::PhysicsECS
{
/// Drives multi-point Archimedes buoyancy, quadratic water drag, and angular stabilization
/// for entities carrying Components::BuoyancyComponent and Components::PhysicsBody.
/// Uses an injected Physics::IWaterSurfaceSampler so PhysicsECS stays decoupled from Ocean.
class OceanBuoyancySystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;

    explicit OceanBuoyancySystem(const Physics::IWaterSurfaceSampler* sampler = nullptr);

    /// Returns "PhysicsBuoyancy" to avoid colliding with Ocean::OceanBuoyancySystem ("OceanBuoyancy").
    const char* GetName() const override { return "PhysicsBuoyancy"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    void SetWaterSampler(const Physics::IWaterSurfaceSampler* sampler) { m_Sampler = sampler; }
    const Physics::IWaterSurfaceSampler* GetWaterSampler() const { return m_Sampler; }

    /// Optional process-wide fallback sampler (e.g., registered by an Ocean/Water adapter).
    /// Callers must clear it before destroying the sampler instance.
    static void SetGlobalWaterSampler(const Physics::IWaterSurfaceSampler* sampler);
    static const Physics::IWaterSurfaceSampler* GetGlobalWaterSampler();

private:
    const Physics::IWaterSurfaceSampler* m_Sampler = nullptr;
    std::vector<Physics::WorldPosition> m_ScratchPositions;
    std::vector<Physics::WaterSurfaceSample> m_ScratchSamples;
};
} // namespace GameEngine::PhysicsECS
