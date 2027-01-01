#pragma once

#include "ECS/Reflection.h"
#include "GameFeel.h"

#include <type_traits>

namespace GameEngine::Components
{

struct GameFeel
{
    ::GameEngine::GameFeel::GameFeelPreset Preset = ::GameEngine::GameFeel::GameFeelPreset::CrispAction;
    ::GameEngine::GameFeel::HitstopStackPolicy HitstopPolicy = ::GameEngine::GameFeel::HitstopStackPolicy::Max;
    float HitstopMs = 65.0f;
    float HitstopRecoveryMs = 45.0f;
    float HitstopTimeScale = 0.02f;
    float CoyoteMs = 110.0f;
    float BufferMs = 120.0f;
    float SpringStiffness = 260.0f;
    float SpringDamping = 20.0f;
    float MinScale = 0.45f;
    float MaxScale = 1.95f;
    float ShakeTrauma = 0.70f;
    float ShakeAmplitude = 0.25f;
    float ShakeDecayPerSecond = 2.8f;
    float ShakeFrequencyHz = 26.0f;
    float RecoilStiffness = 240.0f;
    float RecoilDamping = 22.0f;
    float FlashDurationMs = 95.0f;
    bool Enabled = true;
};

static_assert(std::is_trivially_copyable_v<GameFeel>,
              "GameFeel must remain trivially copyable for ECS");
static_assert(sizeof(GameFeel) <= 512,
              "GameFeel must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components

GE_REFLECT(GameEngine::Components::GameFeel, Preset, HitstopPolicy, HitstopMs, HitstopRecoveryMs, HitstopTimeScale,
           CoyoteMs, BufferMs, SpringStiffness, SpringDamping, MinScale, MaxScale, ShakeTrauma, ShakeAmplitude,
           ShakeDecayPerSecond, ShakeFrequencyHz, RecoilStiffness, RecoilDamping, FlashDurationMs, Enabled);

namespace GameEngine::GameFeel
{

inline GameFeelSettings ToSettings(const Components::GameFeel& comp)
{
    GameFeelSettings s;
    s.Preset = comp.Preset;
    s.HitstopPolicy = comp.HitstopPolicy;
    s.HitstopMs = comp.HitstopMs;
    s.HitstopRecoveryMs = comp.HitstopRecoveryMs;
    s.HitstopTimeScale = comp.HitstopTimeScale;
    s.CoyoteMs = comp.CoyoteMs;
    s.BufferMs = comp.BufferMs;
    s.SpringStiffness = comp.SpringStiffness;
    s.SpringDamping = comp.SpringDamping;
    s.MinScale = comp.MinScale;
    s.MaxScale = comp.MaxScale;
    s.ShakeTrauma = comp.ShakeTrauma;
    s.ShakeAmplitude = comp.ShakeAmplitude;
    s.ShakeDecayPerSecond = comp.ShakeDecayPerSecond;
    s.ShakeFrequencyHz = comp.ShakeFrequencyHz;
    s.RecoilStiffness = comp.RecoilStiffness;
    s.RecoilDamping = comp.RecoilDamping;
    s.FlashDurationMs = comp.FlashDurationMs;
    s.Sanitize();
    return s;
}

inline void ApplySettings(Components::GameFeel& comp, const GameFeelSettings& settings)
{
    comp.Preset = settings.Preset;
    comp.HitstopPolicy = settings.HitstopPolicy;
    comp.HitstopMs = settings.HitstopMs;
    comp.HitstopRecoveryMs = settings.HitstopRecoveryMs;
    comp.HitstopTimeScale = settings.HitstopTimeScale;
    comp.CoyoteMs = settings.CoyoteMs;
    comp.BufferMs = settings.BufferMs;
    comp.SpringStiffness = settings.SpringStiffness;
    comp.SpringDamping = settings.SpringDamping;
    comp.MinScale = settings.MinScale;
    comp.MaxScale = settings.MaxScale;
    comp.ShakeTrauma = settings.ShakeTrauma;
    comp.ShakeAmplitude = settings.ShakeAmplitude;
    comp.ShakeDecayPerSecond = settings.ShakeDecayPerSecond;
    comp.ShakeFrequencyHz = settings.ShakeFrequencyHz;
    comp.RecoilStiffness = settings.RecoilStiffness;
    comp.RecoilDamping = settings.RecoilDamping;
    comp.FlashDurationMs = settings.FlashDurationMs;
}

} // namespace GameEngine::GameFeel
