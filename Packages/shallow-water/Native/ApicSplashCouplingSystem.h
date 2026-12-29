#pragma once

#include "ApicSplashSystem.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatSet.h"

#include <cstdint>

namespace GameEngine::Ocean
{
class ShallowWaterSimulation;
} // namespace GameEngine::Ocean

namespace GameEngine::ShallowWater
{

struct ApicSplashCouplingConfig
{
    SplashSystemParameters SplashParams{};
    float FixedTimeStep = 1.0f / 60.0f;
    float MaxFrameDelta = 0.05f;
    std::uint32_t MaxSubstepsPerTick = 4u;
    bool AutoTriggerShallowWaterImpacts = true;
    bool StepShallowWater = true;
};

struct ApicSplashCouplingTickResult
{
    std::uint32_t Substeps = 0u;
    std::uint32_t ImpactsTriggered = 0u;
    std::uint32_t DropletsEmitted = 0u;
    SplashDiagnostics Diagnostics{};
};

/// Coordinates ApicSplashSystem droplets, wetness evaporation, rivulet advection,
/// and Ocean::ShallowWaterSimulation impact triggers and re-entry under a fixed timestep.
class ApicSplashCouplingSystem
{
public:
    explicit ApicSplashCouplingSystem(const ApicSplashCouplingConfig& config = {});

    void Configure(const ApicSplashCouplingConfig& config);
    const ApicSplashCouplingConfig& GetConfig() const noexcept { return m_Config; }

    void BindShallowWater(Ocean::ShallowWaterSimulation* shallowWater,
                          const Mathematics::Vector3& waterWorldOrigin = {});
    Ocean::ShallowWaterSimulation* GetShallowWater() const noexcept { return m_ShallowWater; }
    const Mathematics::Vector3& GetWaterWorldOrigin() const noexcept { return m_WaterWorldOrigin; }

    SplashImpactSummary TriggerImpact(const SplashImpactDesc& impact, bool coupleToShallowWater = false);
    std::uint32_t SyncShallowWaterImpacts(std::uint32_t* outDropletsEmitted = nullptr);

    ApicSplashCouplingTickResult Tick(float deltaTime);

    ApicSplashSystem& GetSplashSystem() noexcept { return m_SplashSystem; }
    const ApicSplashSystem& GetSplashSystem() const noexcept { return m_SplashSystem; }
    float GetAccumulator() const noexcept { return m_Accumulator; }
    std::size_t GetTrackedImpactCount() const noexcept { return m_TrackedImpactIds.Size(); }

    void Reset();

private:
    ApicSplashCouplingConfig m_Config{};
    ApicSplashSystem m_SplashSystem;
    Ocean::ShallowWaterSimulation* m_ShallowWater = nullptr;
    Mathematics::Vector3 m_WaterWorldOrigin{};
    FlatSet<std::uint64_t> m_TrackedImpactIds;
    float m_Accumulator = 0.0f;
};

} // namespace GameEngine::ShallowWater
