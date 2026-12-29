#include "FireyJsSimulation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::FireyJs
{
namespace
{

float Sinc(float x) noexcept
{
    if (std::fabs(x) < 1e-5f)
        return 1.0f;
    return std::sin(x) / x;
}

} // namespace

float Clamp01(float x) noexcept
{
    if (!std::isfinite(x))
        return 0.0f;
    return std::clamp(x, 0.0f, 1.0f);
}

float SmoothStep(float a, float b, float x) noexcept
{
    const float denom = b - a;
    if (std::fabs(denom) < 1e-8f)
        return x >= b ? 1.0f : 0.0f;
    const float t = Clamp01((x - a) / denom);
    return t * t * (3.0f - 2.0f * t);
}

float SampleRandom01(uint32_t seed) noexcept
{
    uint32_t x = (seed ^ (seed >> 15u)) * (seed | 1u);
    x ^= x + ((x ^ (x >> 7u)) * (x | 61u));
    return static_cast<float>(x ^ (x >> 14u)) / 4294967296.0f;
}

float GustFactor(float timeSeconds, float ageSeconds, float phase) noexcept
{
    const float center = timeSeconds - 0.5f * ageSeconds;
    return 1.0f
        + 0.17f * Sinc(0.917f * ageSeconds) * std::sin(1.834f * center + phase)
        + 0.093f * Sinc(2.07f * ageSeconds) * std::sin(4.14f * center + 0.58f * phase);
}

float JetSupplyEnvelope(bool isDragon, float timeSeconds) noexcept
{
    if (isDragon)
    {
        const float u = timeSeconds - 6.68f * std::floor(timeSeconds / 6.68f);
        const float breath = SmoothStep(0.064f, 0.474f, u) * (1.0f - SmoothStep(4.09f, 4.55f, u));
        const float dSurge = u - 0.529f;
        const float dPause = u - 2.22f;
        const float surge = std::exp(-(dSurge * dSurge) / 0.049f);
        const float pause = std::exp(-(dPause * dPause) / 0.064f);
        return breath * Clamp01(0.931f + 0.067f * std::sin(timeSeconds * 5.2f) + 0.18f * surge - 0.379f * pause);
    }
    const float u = timeSeconds - 5.63f * std::floor(timeSeconds / 5.63f);
    const float boost = SmoothStep(0.11f, 0.426f, u) * (1.0f - SmoothStep(2.91f, 3.407f, u));
    return 0.086f + 0.914f * boost;
}

WindHistory::WindHistory(bool primeAtStart) noexcept
    : m_PrimeAtStart(primeAtStart)
{
}

void WindHistory::Begin(double timeSeconds, float windX, float windZ) noexcept
{
    if (timeSeconds < m_Time || m_Count == 0 || timeSeconds == 0.0 || (m_PrimeAtStart && m_Time == 0.0))
    {
        m_Current = 1;
        m_Count = 1;
        m_When[1] = timeSeconds;
        m_Vx[1] = windX;
        m_Vz[1] = windZ;
        m_SumX[1] = 0.0;
        m_SumZ[1] = 0.0;
    }
    else if (m_Vx[m_Current] != static_cast<double>(windX) ||
             m_Vz[m_Current] != static_cast<double>(windZ))
    {
        const int32_t last = m_Current;
        if (timeSeconds > m_When[last] || m_Count == 1)
        {
            m_Current = (last + 1) & kMask;
            m_Count = std::min(kCapacity, m_Count + 1);
            m_SumX[m_Current] = m_SumX[last] + (timeSeconds - m_When[last]) * m_Vx[last];
            m_SumZ[m_Current] = m_SumZ[last] + (timeSeconds - m_When[last]) * m_Vz[last];
        }
        m_When[m_Current] = timeSeconds;
        m_Vx[m_Current] = windX;
        m_Vz[m_Current] = windZ;
    }

    m_Time = timeSeconds;
    m_TotalX = m_SumX[m_Current] + (timeSeconds - m_When[m_Current]) * m_Vx[m_Current];
    m_TotalZ = m_SumZ[m_Current] + (timeSeconds - m_When[m_Current]) * m_Vz[m_Current];
}

WindSample WindHistory::Over(double ageSeconds) const noexcept
{
    WindSample out{};
    if (m_Count <= 1 || ageSeconds < 1e-6)
    {
        out.X = static_cast<float>(m_Vx[m_Current]);
        out.Z = static_cast<float>(m_Vz[m_Current]);
        return out;
    }

    const double t = m_Time - ageSeconds;
    if (t >= m_When[m_Current])
    {
        out.X = static_cast<float>(m_Vx[m_Current]);
        out.Z = static_cast<float>(m_Vz[m_Current]);
        return out;
    }

    int32_t lo = m_Current - m_Count + 1;
    int32_t hi = m_Current;
    while (lo + 1 < hi)
    {
        const int32_t mid = (lo + hi) >> 1;
        if (m_When[mid & kMask] > t)
            hi = mid;
        else
            lo = mid;
    }
    const int32_t j = lo & kMask;
    if (m_When[(j + 1) & kMask] == m_Time)
    {
        out.X = static_cast<float>(m_Vx[j]);
        out.Z = static_cast<float>(m_Vz[j]);
        return out;
    }
    out.X = static_cast<float>((m_TotalX - m_SumX[j] - (t - m_When[j]) * m_Vx[j]) / ageSeconds);
    out.Z = static_cast<float>((m_TotalZ - m_SumZ[j] - (t - m_When[j]) * m_Vz[j]) / ageSeconds);
    return out;
}

SplitEvent ComputeSplitEvent(uint32_t seed, int32_t slot, FireyEmitterKind kind, FireySceneId sceneId) noexcept
{
    uint32_t cursor = (seed ^ 0x44333u) + static_cast<uint32_t>(slot) * 84541u;
    const bool isAsh = (kind == FireyEmitterKind::Ember);
    const bool isTorch = (sceneId == FireySceneId::Sconce || sceneId == FireySceneId::Torch);
    const bool isForge = (sceneId == FireySceneId::Forge);
    const float chance = isAsh ? 0.31f : (isTorch ? 0.47f : (isForge ? 0.44f : 0.81f));

    auto next = [&cursor]() noexcept -> float {
        cursor += 0x6d2b79f5u;
        return SampleRandom01(cursor);
    };

    const float angle = next() * kTau;
    const float radius = (0.11f + 0.219f * next()) * (isTorch ? 0.57f : 1.0f);

    SplitEvent ev{};
    ev.Slot = slot;
    ev.X = std::cos(angle) * radius;
    ev.Z = std::sin(angle) * radius;
    ev.Y = isAsh ? 0.017f : (isTorch ? 0.042f : (0.084f + next() * 0.122f));
    ev.TimeSeconds = (static_cast<float>(slot) + 0.08f + 0.84f * next()) * kSplitPeriodSeconds;
    const float roll = next();
    const float rawPower = next();
    ev.Strength = (roll > chance)
        ? 0.0f
        : (0.19f + 0.81f * std::pow(rawPower, 1.74f)) * (isAsh ? 0.61f : (isTorch ? 0.66f : 1.0f));
    ev.Swirl = next() * kTau;
    return ev;
}

} // namespace GameEngine::FireyJs
