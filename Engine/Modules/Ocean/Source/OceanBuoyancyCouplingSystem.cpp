#include "Ocean/OceanBuoyancyCouplingSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace GameEngine::Ocean
{
namespace
{
constexpr float32 kSplashUpwardVelocityScale = 0.35f;
constexpr float32 kMaxSplashUpwardVelocity = 10.0f;
} // namespace

OceanBuoyancyCouplingSystem::OceanBuoyancyCouplingSystem(const OceanBuoyancyCouplingConfig& config)
    : m_Config(config)
    , m_SprayEmitter(config.SpraySettings, config.InitialSpraySeed)
{
}

void OceanBuoyancyCouplingSystem::SetWaterSampler(OceanWaterSampleCallback sampler)
{
    m_WaterSampler = std::move(sampler);
}

void OceanBuoyancyCouplingSystem::SetSplashCallback(OceanSplashEventCallback callback)
{
    m_SplashCallback = std::move(callback);
}

void OceanBuoyancyCouplingSystem::SetSpraySettings(const OceanCutoutSpraySettings& settings)
{
    m_Config.SpraySettings = settings;
    m_SprayEmitter.SetSettings(settings);
}

bool OceanBuoyancyCouplingSystem::RegisterBody(uint64 bodyId,
                                               const OceanBuoyancyHullDesc& hullDesc,
                                               std::span<const OceanBuoyancyProbe> probes)
{
    const bool inserted = !m_Bodies.Contains(bodyId);
    RegisteredBody entry{};
    entry.Hook = OceanBuoyancyHook(hullDesc, probes);
    m_Bodies.InsertOrAssign(bodyId, std::move(entry));
    return inserted;
}

bool OceanBuoyancyCouplingSystem::UnregisterBody(uint64 bodyId)
{
    return m_Bodies.Erase(bodyId);
}

bool OceanBuoyancyCouplingSystem::HasBody(uint64 bodyId) const
{
    return m_Bodies.Contains(bodyId);
}

bool OceanBuoyancyCouplingSystem::SetBodyState(uint64 bodyId, const OceanBuoyancyBodyState& state)
{
    RegisteredBody* entry = m_Bodies.Find(bodyId);
    if (!entry)
        return false;
    entry->State = state;
    return true;
}

const OceanBuoyancyBodyState* OceanBuoyancyCouplingSystem::GetBodyState(uint64 bodyId) const
{
    const RegisteredBody* entry = m_Bodies.Find(bodyId);
    return entry ? &entry->State : nullptr;
}

OceanBuoyancyHook* OceanBuoyancyCouplingSystem::GetBodyHook(uint64 bodyId)
{
    RegisteredBody* entry = m_Bodies.Find(bodyId);
    return entry ? &entry->Hook : nullptr;
}

const OceanBuoyancyHook* OceanBuoyancyCouplingSystem::GetBodyHook(uint64 bodyId) const
{
    const RegisteredBody* entry = m_Bodies.Find(bodyId);
    return entry ? &entry->Hook : nullptr;
}

OceanBuoyancyCouplingTickResult OceanBuoyancyCouplingSystem::Step(float32 deltaTimeSeconds,
                                                                  const Mathematics::Vector2& windDirection,
                                                                  float32 windSpeedMetersPerSecond)
{
    OceanBuoyancyCouplingTickResult result{};
    const float32 safeDt = std::isfinite(deltaTimeSeconds) ? std::max(deltaTimeSeconds, 0.0f) : 0.0f;
    const float32 safeWindSpeed =
        std::isfinite(windSpeedMetersPerSecond) ? std::max(windSpeedMetersPerSecond, 0.0f) : 0.0f;
    const float32 steepnessScale =
        std::isfinite(m_Config.SplashSteepnessScale) ? std::max(m_Config.SplashSteepnessScale, 0.0f) : 0.0f;
    const float32 minSprayWind = std::isfinite(m_Config.SpraySettings.MinWindSpeedMetersPerSecond)
                                     ? std::max(m_Config.SpraySettings.MinWindSpeedMetersPerSecond, 0.0f)
                                     : 0.0f;

    if (m_WaterSampler)
    {
        result.BodyResults.reserve(m_Bodies.Size());
        for (auto& [bodyId, entry] : m_Bodies)
        {
            OceanBuoyancyStepResult stepResult = entry.Hook.Step(entry.State, safeDt, m_WaterSampler);
            for (const OceanSplashEvent& splashEvent : stepResult.SplashEvents)
            {
                ++result.SplashEventsEmitted;
                if (m_SplashCallback)
                    m_SplashCallback(bodyId, splashEvent);

                if (m_Config.EnableSprayEmission)
                {
                    const float32 splashSpeed = std::isfinite(splashEvent.SpeedMetersPerSecond)
                                                    ? std::max(splashEvent.SpeedMetersPerSecond, 0.0f)
                                                    : 0.0f;
                    const float32 upwardSpeed =
                        std::min(splashSpeed * kSplashUpwardVelocityScale, kMaxSplashUpwardVelocity);
                    OceanSprayCrestSample crest{};
                    crest.Position = splashEvent.Position;
                    crest.SurfaceNormal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
                    crest.SurfaceVelocity = Mathematics::Vector3(0.0f, upwardSpeed, 0.0f);
                    crest.CrestSteepness = m_Config.SpraySettings.SteepnessThreshold + splashSpeed * steepnessScale;
                    crest.WindSpeedMetersPerSecond =
                        m_Config.AllowCalmWaterSplashSpray ? std::max(safeWindSpeed, minSprayWind) : safeWindSpeed;

                    const std::array<OceanSprayCrestSample, 1u> crests{crest};
                    result.SprayCardsEmitted += m_SprayEmitter.EmitFromCrests(crests, windDirection);
                }
            }

            result.BodyResults.push_back(OceanBuoyancyCouplingBodyResult{bodyId, std::move(stepResult)});
        }
    }

    m_SprayEmitter.Step(safeDt, windDirection, safeWindSpeed);
    return result;
}

void OceanBuoyancyCouplingSystem::Clear()
{
    m_Bodies.Clear();
    m_SprayEmitter.Clear();
}

} // namespace GameEngine::Ocean
