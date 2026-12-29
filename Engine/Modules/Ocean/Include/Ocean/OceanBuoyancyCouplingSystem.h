#pragma once

#include "Ocean/OceanBuoyancyHook.h"
#include "Ocean/OceanCutoutSpray.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace GameEngine::Ocean
{

using OceanSplashEventCallback = std::function<void(uint64 bodyId, const OceanSplashEvent&)>;

struct OceanBuoyancyCouplingConfig
{
    OceanCutoutSpraySettings SpraySettings{};
    uint32 InitialSpraySeed = 1337u;
    float32 SplashSteepnessScale = 0.25f;
    bool EnableSprayEmission = true;
    bool AllowCalmWaterSplashSpray = true;
};

struct OceanBuoyancyCouplingBodyResult
{
    uint64 BodyId = 0u;
    OceanBuoyancyStepResult StepResult{};
};

struct OceanBuoyancyCouplingTickResult
{
    std::vector<OceanBuoyancyCouplingBodyResult> BodyResults;
    uint32 SplashEventsEmitted = 0u;
    uint32 SprayCardsEmitted = 0u;
};

/// Steps registered multi-probe floating bodies via OceanBuoyancyHook against a caller-supplied
/// water sampler and routes emitted OceanSplashEvent records into OceanCutoutSprayEmitter and
/// optional splash callbacks. Named apart from ECS Ocean::OceanBuoyancySystem in Systems/.
class OceanBuoyancyCouplingSystem
{
public:
    explicit OceanBuoyancyCouplingSystem(const OceanBuoyancyCouplingConfig& config = {});

    void SetWaterSampler(OceanWaterSampleCallback sampler);
    void SetSplashCallback(OceanSplashEventCallback callback);
    void SetSpraySettings(const OceanCutoutSpraySettings& settings);

    bool RegisterBody(uint64 bodyId,
                      const OceanBuoyancyHullDesc& hullDesc,
                      std::span<const OceanBuoyancyProbe> probes);
    bool UnregisterBody(uint64 bodyId);
    bool HasBody(uint64 bodyId) const;

    bool SetBodyState(uint64 bodyId, const OceanBuoyancyBodyState& state);
    const OceanBuoyancyBodyState* GetBodyState(uint64 bodyId) const;
    OceanBuoyancyHook* GetBodyHook(uint64 bodyId);
    const OceanBuoyancyHook* GetBodyHook(uint64 bodyId) const;
    std::size_t GetBodyCount() const noexcept { return m_Bodies.Size(); }

    OceanBuoyancyCouplingTickResult Step(float32 deltaTimeSeconds,
                                         const Mathematics::Vector2& windDirection = {1.0f, 0.0f},
                                         float32 windSpeedMetersPerSecond = 0.0f);

    OceanCutoutSprayEmitter& GetSprayEmitter() noexcept { return m_SprayEmitter; }
    const OceanCutoutSprayEmitter& GetSprayEmitter() const noexcept { return m_SprayEmitter; }

    void Clear();

private:
    struct RegisteredBody
    {
        OceanBuoyancyHook Hook;
        OceanBuoyancyBodyState State{};
    };

    OceanBuoyancyCouplingConfig m_Config{};
    OceanCutoutSprayEmitter m_SprayEmitter;
    OceanWaterSampleCallback m_WaterSampler;
    OceanSplashEventCallback m_SplashCallback;
    FlatMap<uint64, RegisteredBody> m_Bodies;
};

} // namespace GameEngine::Ocean
