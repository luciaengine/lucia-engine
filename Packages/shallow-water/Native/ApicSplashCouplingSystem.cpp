#include "ApicSplashCouplingSystem.h"

#include "Ocean/ShallowWaterSimulation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::ShallowWater
{
namespace
{

constexpr float kAccumulatorEpsilon = 1.0e-7f;
constexpr float kMinFixedTimeStep = 1.0e-4f;

float SanitizeFixedTimeStep(float value) noexcept
{
    if (!std::isfinite(value) || value < kMinFixedTimeStep)
        return Ocean::ShallowWaterSimulation::kTickSeconds;
    return value;
}

float SanitizeMaxFrameDelta(float value) noexcept
{
    if (!std::isfinite(value) || value < 0.0f)
        return 0.0f;
    return value;
}

} // namespace

ApicSplashCouplingSystem::ApicSplashCouplingSystem(const ApicSplashCouplingConfig& config)
    : m_Config(config)
    , m_SplashSystem(config.SplashParams)
{
    m_Config.FixedTimeStep = SanitizeFixedTimeStep(config.FixedTimeStep);
    m_Config.MaxFrameDelta = SanitizeMaxFrameDelta(config.MaxFrameDelta);
}

void ApicSplashCouplingSystem::Configure(const ApicSplashCouplingConfig& config)
{
    m_Config = config;
    m_Config.FixedTimeStep = SanitizeFixedTimeStep(config.FixedTimeStep);
    m_Config.MaxFrameDelta = SanitizeMaxFrameDelta(config.MaxFrameDelta);
    m_SplashSystem.Configure(m_Config.SplashParams);
}

void ApicSplashCouplingSystem::BindShallowWater(Ocean::ShallowWaterSimulation* shallowWater,
                                                const Mathematics::Vector3& waterWorldOrigin)
{
    if (m_ShallowWater != shallowWater)
    {
        m_TrackedImpactIds.Clear();
        m_Accumulator = 0.0f;
    }
    m_ShallowWater = shallowWater;
    m_WaterWorldOrigin = waterWorldOrigin;
}

SplashImpactSummary ApicSplashCouplingSystem::TriggerImpact(const SplashImpactDesc& impact,
                                                            bool coupleToShallowWater)
{
    const SplashImpactSummary summary = m_SplashSystem.TriggerImpact(impact);
    if (!coupleToShallowWater || !m_ShallowWater || !m_ShallowWater->IsConfigured())
        return summary;

    const float localX = impact.Position.x - m_WaterWorldOrigin.x;
    const float localZ = impact.Position.z - m_WaterWorldOrigin.z;
    const float derivedPower = impact.ImpulseMagnitude > 0.0f
                                   ? impact.ImpulseMagnitude * 0.25f
                                   : (impact.Mass * std::max(0.5f, std::abs(impact.Velocity.y)) * 0.4f);
    const float power = std::max(0.1f, derivedPower);
    const float entryRadius = std::max(impact.Radius, 0.05f);
    const Ocean::ShallowWaterImpact hit =
        m_ShallowWater->Impact(localX, localZ, power, entryRadius, impact.PhaseOffsetRad);
    m_TrackedImpactIds.Insert(hit.Id);
    return summary;
}

std::uint32_t ApicSplashCouplingSystem::SyncShallowWaterImpacts(std::uint32_t* outDropletsEmitted)
{
    if (outDropletsEmitted)
        *outDropletsEmitted = 0u;

    if (!m_ShallowWater || !m_ShallowWater->IsConfigured())
    {
        m_TrackedImpactIds.Clear();
        return 0u;
    }

    FlatSet<std::uint64_t> activeIds;
    std::uint32_t impactsTriggered = 0u;
    std::uint32_t dropletsEmitted = 0u;

    for (const Ocean::ShallowWaterImpact& impact : m_ShallowWater->ActiveImpacts())
    {
        activeIds.Insert(impact.Id);
        if (m_TrackedImpactIds.Contains(impact.Id))
            continue;

        const SplashImpactSummary summary =
            m_SplashSystem.TriggerImpactFromShallowWater(impact, *m_ShallowWater, m_WaterWorldOrigin);
        ++impactsTriggered;
        dropletsEmitted += summary.DropletsEmitted;
    }

    m_TrackedImpactIds = activeIds;
    if (outDropletsEmitted)
        *outDropletsEmitted = dropletsEmitted;
    return impactsTriggered;
}

ApicSplashCouplingTickResult ApicSplashCouplingSystem::Tick(float deltaTime)
{
    ApicSplashCouplingTickResult result{};
    const float fixedDt = SanitizeFixedTimeStep(m_Config.FixedTimeStep);
    const float maxFrameDelta = SanitizeMaxFrameDelta(m_Config.MaxFrameDelta);
    const float clampedDt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, maxFrameDelta) : 0.0f;
    m_Accumulator += clampedDt;

    while (result.Substeps < m_Config.MaxSubstepsPerTick && m_Accumulator + kAccumulatorEpsilon >= fixedDt)
    {
        m_Accumulator = std::max(0.0f, m_Accumulator - fixedDt);

        if (m_Config.AutoTriggerShallowWaterImpacts)
        {
            std::uint32_t stepDroplets = 0u;
            result.ImpactsTriggered += SyncShallowWaterImpacts(&stepDroplets);
            result.DropletsEmitted += stepDroplets;
        }

        m_SplashSystem.Step(fixedDt, m_ShallowWater, m_WaterWorldOrigin);

        if (m_Config.StepShallowWater && m_ShallowWater && m_ShallowWater->IsConfigured())
            m_ShallowWater->StepTick(fixedDt);

        ++result.Substeps;
    }

    if (m_Accumulator + kAccumulatorEpsilon >= fixedDt)
        m_Accumulator = std::min(m_Accumulator, fixedDt * 0.9999f);

    result.Diagnostics = m_SplashSystem.ComputeDiagnostics();
    return result;
}

void ApicSplashCouplingSystem::Reset()
{
    m_SplashSystem.Reset();
    m_TrackedImpactIds.Clear();
    m_Accumulator = 0.0f;
}

} // namespace GameEngine::ShallowWater
