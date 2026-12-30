#include "Audio/SoundEvent.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{
namespace
{

constexpr float32 kTwoPi = 6.28318530717958647692f;

} // namespace

SoundEventPlayer::SoundEventPlayer(uint64 seed)
    : m_State(seed)
{
}

void SoundEventPlayer::SetSeed(uint64 seed)
{
    m_State = seed;
    m_LastVariationIndex = -1;
    m_ScatterArmed = false;
    m_ScatterTimer = 0.0f;
}

uint64 SoundEventPlayer::NextRand()
{
    uint64 z = (m_State += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

float32 SoundEventPlayer::NextFloat01()
{
    return static_cast<float32>((NextRand() >> 40) * (1.0 / 16777216.0));
}

SoundEventTrigger SoundEventPlayer::Pick(const SoundEventDef& def)
{
    SoundEventTrigger trig{};
    if (def.Variations.empty())
        return trig;

    const int32 count = static_cast<int32>(def.Variations.size());
    float32 totalWeight = 0.0f;
    for (int32 i = 0; i < count; ++i)
    {
        if (def.AvoidImmediateRepeat && count > 1 && i == m_LastVariationIndex)
            continue;
        totalWeight += std::max(0.0f, def.Variations[static_cast<size_t>(i)].Weight);
    }

    int32 chosen = 0;
    if (totalWeight > 0.0f)
    {
        float32 pick = NextFloat01() * totalWeight;
        for (int32 i = 0; i < count; ++i)
        {
            if (def.AvoidImmediateRepeat && count > 1 && i == m_LastVariationIndex)
                continue;
            const float32 w = std::max(0.0f, def.Variations[static_cast<size_t>(i)].Weight);
            if (pick <= w)
            {
                chosen = i;
                break;
            }
            pick -= w;
            chosen = i;
        }
    }

    m_LastVariationIndex = chosen;
    const auto& v = def.Variations[static_cast<size_t>(chosen)];
    trig.ClipId = v.ClipId;

    const float32 gainJitter = (NextFloat01() * 2.0f - 1.0f) * def.GainJitterDb;
    trig.LinearGain = std::pow(10.0f, (v.GainDb + gainJitter) / 20.0f);
    trig.Pitch = def.PitchMin + (def.PitchMax - def.PitchMin) * NextFloat01();

    if (def.Scatter.Enabled)
    {
        const float32 rMin = std::max(0.0f, def.Scatter.MinRadius);
        const float32 rMax = std::max(rMin, def.Scatter.MaxRadius);
        const float32 r = rMin + (rMax - rMin) * NextFloat01();
        const float32 angle = NextFloat01() * kTwoPi;
        if (def.Scatter.Planar2D)
            trig.PositionOffset = Mathematics::Vector3(std::cos(angle) * r, std::sin(angle) * r, 0.0f);
        else
            trig.PositionOffset = Mathematics::Vector3(std::cos(angle) * r, 0.0f, std::sin(angle) * r);
    }

    return trig;
}

bool SoundEventPlayer::UpdateScatter(const SoundEventDef& def,
                                     float32 deltaSeconds,
                                     SoundEventTrigger& outTrigger)
{
    if (!def.Scatter.Enabled || def.Variations.empty())
        return false;

    const float32 minI = std::max(0.05f, def.Scatter.MinIntervalSeconds);
    const float32 maxI = std::max(minI, def.Scatter.MaxIntervalSeconds);

    if (!m_ScatterArmed)
    {
        m_ScatterTimer = minI + (maxI - minI) * NextFloat01();
        m_ScatterArmed = true;
    }

    m_ScatterTimer -= std::max(0.0f, deltaSeconds);
    if (m_ScatterTimer > 0.0f)
        return false;

    outTrigger = Pick(def);
    m_ScatterTimer = minI + (maxI - minI) * NextFloat01();
    return true;
}

} // namespace GameEngine::Audio
