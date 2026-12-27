// Ported from jeantimex/Intertidal web/src/core/pace.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace GameEngine::Intertidal
{

struct PaceGpuTimings
{
    float StepMs = 0.0f;
    float SurfaceMs = 0.0f;
    float PictureMs = 0.0f;
    float RockMs = 0.0f;
};

struct PaceLoad
{
    float IntervalMs = 16.67f;
    float BusyMs = 0.0f;
    bool HasGpuTimings = false;
    PaceGpuTimings Gpu{};
    float StepsPerSecond = 60.0f;
};

class IntertidalPace
{
public:
    static constexpr std::array<float, 6> kAutoScales{0.75f, 0.65f, 0.55f, 0.47f, 0.4f, 0.34f};

    float Scale() const noexcept { return kAutoScales[m_SizeIndex]; }
    float TimeScale() const noexcept { return m_TimeScale; }
    std::uint32_t TileSaving() const noexcept { return m_TileSaving; }

    void Reset() noexcept;
    void Update(const PaceLoad& load, bool resizable) noexcept;

private:
    void Decide(const PaceGpuTimings& gpu, float stepsPerSecond, bool late, bool resizable) noexcept;
    void Guess(float waitedMs, bool late, bool resizable) noexcept;

    float m_TimeScale = 1.0f;
    std::uint32_t m_TileSaving = 1u;
    std::size_t m_SizeIndex = 0u;
    float m_IntervalMs = 1000.0f / 60.0f;
    float m_BusyMs = 0.0f;
    float m_SinceDecisionMs = 0.0f;
    float m_GoodForMs = 0.0f;
    std::size_t m_LargestGoodIndex = 0u;
};

} // namespace GameEngine::Intertidal
