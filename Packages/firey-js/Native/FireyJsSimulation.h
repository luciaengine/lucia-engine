#pragma once

#include "FireyJsTypes.h"

#include <array>
#include <cstdint>

namespace GameEngine::FireyJs
{

inline constexpr float kTau = 6.2831853071795864769f;

float Clamp01(float x) noexcept;
float SmoothStep(float a, float b, float x) noexcept;
float SampleRandom01(uint32_t seed) noexcept;
float GustFactor(float timeSeconds, float ageSeconds, float phase) noexcept;
float JetSupplyEnvelope(bool isDragon, float timeSeconds) noexcept;

struct WindSample
{
    float X = 0.0f;
    float Z = 0.0f;
};

// Bounded history of wind changes matching upstream FireyJS windHistory().
// Integrating wind segments preserves displacement along the plume column.
class WindHistory
{
public:
    explicit WindHistory(bool primeAtStart = false) noexcept;

    void Begin(double timeSeconds, float windX, float windZ) noexcept;
    WindSample Over(double ageSeconds) const noexcept;

private:
    static constexpr int32_t kCapacity = 256;
    static constexpr int32_t kMask = kCapacity - 1;

    std::array<double, kCapacity> m_When{};
    std::array<double, kCapacity> m_Vx{};
    std::array<double, kCapacity> m_Vz{};
    std::array<double, kCapacity> m_SumX{};
    std::array<double, kCapacity> m_SumZ{};

    bool m_PrimeAtStart = false;
    int32_t m_Count = 0;
    int32_t m_Current = 0;
    double m_Time = 0.0;
    double m_TotalX = 0.0;
    double m_TotalZ = 0.0;
};

struct SplitEvent
{
    int32_t Slot = -1;
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float TimeSeconds = 0.0f;
    float Strength = 0.0f;
    float Swirl = 0.0f;
};

inline constexpr float kSplitPeriodSeconds = 0.761f;

SplitEvent ComputeSplitEvent(uint32_t seed, int32_t slot, FireyEmitterKind kind, FireySceneId sceneId) noexcept;

} // namespace GameEngine::FireyJs
