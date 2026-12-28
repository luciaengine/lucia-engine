// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#pragma once

#include "ECS/Systems.h"
#include "Physics/DriftVehicleModel.h"

#include <cstdint>

namespace GameEngine::PhysicsECS
{

/// Steps entities carrying Components::DriftVehicleController on the deterministic 120 Hz
/// model, syncs Transform / WorldTransform (and optional kinematic PhysicsBody / WheeledVehicle
/// telemetry), and exposes wheel-contact telemetry for audio and surface deformation systems.
class DriftVehicleSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;

    explicit DriftVehicleSystem(const Physics::ISurfaceHeightAndMaterialSampler* sampler = nullptr);

    const char* GetName() const override { return "DriftVehicle"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    void SetSurfaceSampler(const Physics::ISurfaceHeightAndMaterialSampler* sampler) noexcept
    {
        m_Sampler = sampler;
    }
    const Physics::ISurfaceHeightAndMaterialSampler* GetSurfaceSampler() const noexcept
    {
        return m_Sampler;
    }

    /// Optional process-wide fallback sampler (cleared before destroying the sampler object).
    static void SetGlobalSurfaceSampler(const Physics::ISurfaceHeightAndMaterialSampler* sampler) noexcept;
    static const Physics::ISurfaceHeightAndMaterialSampler* GetGlobalSurfaceSampler() noexcept;

    /// Copies the latest deterministic state for a live controller runtime id.
    static bool CopyVehicleState(std::uint64_t runtimeId, Physics::DriftVehicleState& outState);

    /// Releases all cached vehicle simulation instances (called on world teardown / tests).
    static void ClearRuntimeState();

private:
    const Physics::ISurfaceHeightAndMaterialSampler* m_Sampler = nullptr;
};

} // namespace GameEngine::PhysicsECS
