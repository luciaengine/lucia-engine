#pragma once

#include "Mathematics/Interpolation.h"
#include <algorithm>
#include <array>

namespace GameEngine::Engine::Renderer
{
// Each view keeps its own landing times. Looking away stops new hits while
// existing crystals finish melting in lens space.
struct LensSnow
{
    static constexpr float Lifetime = 1.8f;
    static constexpr std::size_t Capacity = 2;
    using LandingTimes = std::array<float, Capacity>;
    LandingTimes Landings{-1.0f, -1.0f};

    bool Advance(float now, float forwardY, float layers)
    {
        if (now < m_LastTime)
            *this = {};
        const float elapsed = m_LastTime < 0.0f ? 0.0f : now - m_LastTime;
        m_LastTime = now;
        for (auto& start : Landings)
            if (now - start >= Lifetime)
                start = -1.0f;

        const float upward = Math::Clamp01((forwardY - 0.42f) / 0.48f);
        const float rate = upward * Math::Clamp01(layers);
        if (rate == 0.0f)
            m_Progress = 0.0f;
        else
        {
            m_Progress += std::min(elapsed, 0.25f) * rate;
            if (m_Progress >= 1.0f)
            {
                Landings[1] = Landings[0];
                Landings[0] = now;
                m_Progress -= 1.0f;
            }
        }
        return Landings[0] >= 0.0f;
    }

  private:
    float m_LastTime = -1.0f;
    float m_Progress = 0.0f;
};
}
