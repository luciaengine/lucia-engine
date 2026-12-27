// Ported from jeantimex/Intertidal web/src/core/pace.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalPace.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Intertidal
{
namespace
{

constexpr float kBusyLimit = 0.88f;
constexpr float kBusyComfortable = 0.7f;
constexpr float kPictureShare = 0.25f;
constexpr float kPictureComfortable = 0.2f;
constexpr float kFullRate = 60.0f;
constexpr float kLowestRate = 30.0f;
constexpr float kSlowestMotion = 0.2f;
constexpr float kRockLimitMs = 4.0f;
constexpr std::uint32_t kMostTileSaving = 4u;
constexpr float kDecideEveryMs = 700.0f;
constexpr float kTryAgainAfterMs = 8000.0f;

} // namespace

void IntertidalPace::Reset() noexcept
{
    m_TimeScale = 1.0f;
    m_SinceDecisionMs = 0.0f;
    m_GoodForMs = 0.0f;
    m_LargestGoodIndex = 0u;
    m_IntervalMs = 1000.0f / kFullRate;
    m_BusyMs = 0.0f;
}

void IntertidalPace::Update(const PaceLoad& load, bool resizable) noexcept
{
    m_IntervalMs += (std::min(load.IntervalMs, 250.0f) - m_IntervalMs) * 0.1f;
    m_BusyMs += (std::min(load.BusyMs, 250.0f) - m_BusyMs) * 0.1f;
    m_SinceDecisionMs += load.IntervalMs;
    if (m_SinceDecisionMs < kDecideEveryMs)
        return;

    const float waited = m_SinceDecisionMs;
    m_SinceDecisionMs = 0.0f;

    const bool late = (m_IntervalMs > 1.15f * (1000.0f / kFullRate)) && (m_BusyMs > 0.6f * m_IntervalMs);
    if (load.HasGpuTimings && load.Gpu.StepMs > 0.0f && load.Gpu.PictureMs > 0.0f)
        Decide(load.Gpu, load.StepsPerSecond, late, resizable);
    else
        Guess(waited, late, resizable);
}

void IntertidalPace::Decide(const PaceGpuTimings& gpu, float stepsPerSecond, bool late, bool resizable) noexcept
{
    if (late && gpu.RockMs > kRockLimitMs && m_TileSaving < kMostTileSaving)
        m_TileSaving *= 2u;
    else if (gpu.RockMs > 0.0f && gpu.RockMs < 0.4f * kRockLimitMs && m_TileSaving > 1u)
        m_TileSaving /= 2u;

    const float stepsShare = (gpu.StepMs * stepsPerSecond) / 1000.0f;
    const float currentScale = Scale();
    auto picturesShare = [&](std::size_t sizeIdx, float rate) -> float {
        const float ratio = kAutoScales[sizeIdx] / currentScale;
        const float growth = ratio * ratio;
        return (std::min(rate, stepsPerSecond) * gpu.SurfaceMs + rate * gpu.PictureMs * growth) / 1000.0f;
    };

    if (resizable)
    {
        std::size_t sizeIdx = 0u;
        auto room = [&](std::size_t candidate) -> float {
            return (candidate < m_SizeIndex)
                       ? std::max(kBusyComfortable - stepsShare, kPictureComfortable)
                       : std::max(kBusyLimit - stepsShare, kPictureShare);
        };
        while (sizeIdx < kAutoScales.size() - 1u && picturesShare(sizeIdx, kFullRate) > room(sizeIdx))
            ++sizeIdx;

        if (sizeIdx < m_SizeIndex || (sizeIdx > m_SizeIndex && late))
        {
            m_SizeIndex = sizeIdx;
            return;
        }
    }

    const float left = kBusyLimit - picturesShare(m_SizeIndex, kLowestRate);
    const float nextTimeScale = std::min(1.0f, std::max(left / std::max(stepsShare, 1e-6f), kSlowestMotion));
    if (late || nextTimeScale > m_TimeScale)
        m_TimeScale = nextTimeScale;
}

void IntertidalPace::Guess(float waitedMs, bool late, bool resizable) noexcept
{
    if (late)
    {
        m_GoodForMs = 0.0f;
        m_TileSaving = kMostTileSaving;
        if (resizable && m_SizeIndex < kAutoScales.size() - 1u)
        {
            ++m_SizeIndex;
            m_LargestGoodIndex = m_SizeIndex;
        }
        else if (m_IntervalMs > 1.1f * (1000.0f / kLowestRate))
        {
            m_TimeScale = std::max(m_TimeScale * 0.8f, kSlowestMotion);
        }
        return;
    }

    m_GoodForMs += waitedMs;
    if (m_GoodForMs < kTryAgainAfterMs)
        return;

    m_GoodForMs = 0.0f;
    if (m_TimeScale < 1.0f)
        m_TimeScale = std::min(m_TimeScale * 1.25f, 1.0f);
    else if (resizable && m_SizeIndex > m_LargestGoodIndex)
        --m_SizeIndex;
}

} // namespace GameEngine::Intertidal
