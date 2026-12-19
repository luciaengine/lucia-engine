#pragma once

#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::Humanoid
{
// Group nearby locks of comparable length. Each guide is an actual sampled
// strand in centimeters. Followers keep their offsets from its rest curve.
class GroomMotion
{
    static constexpr int Segments = 10;
    using Curve = std::array<glm::vec3, Segments + 1>;
    struct Guide
    {
        Curve Rest{}, Position{}, Previous{};
        bool Used = false;
    };
    std::array<Guide, 48> m_Guides{};
    float m_Time = 0, m_Remainder = 0, m_Yaw = 0;
    bool m_Initialized = false;

public:
    bool Simulate = false;
    float Wind = 0.f, Stiffness = .4f, Damping = .45f;

    template<class Sample>
    size_t Bind(glm::vec3 direction, float length, Sample sample)
    {
        const float angle = std::atan2(direction.z, direction.x);
        const auto sector = std::min(11, int((angle + 3.141593f) * 1.909859f));
        const size_t index = sector + 12 * int(std::min(3.f, length / 10.f));
        auto& guide = m_Guides[index];
        if (!guide.Used)
        {
            for (int j = 0; j <= Segments; ++j)
                guide.Rest[j] = sample(float(j) / Segments);
            guide.Previous = guide.Position = guide.Rest;
            guide.Used = true;
        }
        return index;
    }

    bool HasMotion() const { return m_Initialized; }

    void ResetMotion()
    {
        for (auto& guide : m_Guides)
            guide.Previous = guide.Position = guide.Rest;
        m_Time = m_Remainder = 0;
        m_Initialized = false;
    }

    void Advance(float delta, float yaw)
    {
        constexpr float step = 1.f / 120.f;
        m_Remainder += std::clamp(delta, 0.f, .1f);
        const float turn = m_Initialized ? std::remainder(yaw - m_Yaw, 360.f) : 0.f;
        if (m_Remainder < step)
            return;
        m_Initialized = true;
        m_Yaw = yaw;
        const float rotation = glm::radians(turn) / std::floor(m_Remainder / step);
        const float drag = std::exp(-(1.8f + 12.f * Damping) * step);
        while (m_Remainder >= step)
        {
            m_Time += step;
            m_Remainder -= step;
            for (size_t g = 0; g < m_Guides.size(); ++g)
            {
                auto& guide = m_Guides[g];
                if (!guide.Used)
                    continue;
                auto& p = guide.Position;
                const auto& rest = guide.Rest;
                const float gust = Wind * (340.f + 155.f * std::sin(4.f * m_Time + g * .12f));
                for (int j = 1; j <= Segments; ++j)
                {
                    const auto velocity = (p[j] - guide.Previous[j]) * drag;
                    guide.Previous[j] = p[j];
                    const float t = float(j) / Segments;
                    const auto force = glm::vec3(gust, -95.f, gust * .18f) * t +
                                       (rest[j] - p[j]) * (19.f + 110.f * Stiffness);
                    p[j] += velocity + force * step * step +
                            glm::vec3(-rest[j].z, 0.f, rest[j].x) * (rotation * t);
                }
                // Restore segment lengths without moving the root.
                for (int pass = 0; pass < 5; ++pass)
                    for (int j = 1; j <= Segments; ++j)
                    {
                        const auto d = p[j] - p[j - 1];
                        const float length = glm::length(d);
                        if (length < .0001f)
                            continue;
                        const auto correction = d * (1.f - glm::distance(rest[j], rest[j - 1]) / length);
                        p[j] -= correction * (j == 1 ? 1.f : .5f);
                        if (j > 1)
                            p[j - 1] += .5f * correction;
                    }
            }
            // Keep moving guide bundles apart without changing root placement
            // or expanding locks that were already close in the authored groom.
            for (size_t i = 0; i < m_Guides.size(); ++i)
            {
                auto& a = m_Guides[i];
                if (!a.Used)
                    continue;
                for (size_t k = 0; k < i; ++k)
                {
                    auto& b = m_Guides[k];
                    if (!b.Used)
                        continue;
                    for (int j = 1; j <= Segments; ++j)
                    {
                        const auto d = a.Position[j] - b.Position[j];
                        const float squared = glm::dot(d, d);
                        if (squared >= .36f)
                            continue;
                        const float gap = std::min(.6f, glm::distance(a.Rest[j], b.Rest[j]));
                        const float distance = std::sqrt(squared);
                        if (distance >= gap)
                            continue;
                        const auto axis = distance > .0001f ? d / distance : glm::normalize(a.Rest[j] - b.Rest[j]);
                        const auto correction = axis * (.5f * (gap - distance));
                        a.Position[j] += correction;
                        b.Position[j] -= correction;
                    }
                }
            }
        }
    }

    glm::vec3 Offset(size_t index, float t) const
    {
        const auto& guide = m_Guides[index];
        const float s = std::clamp(t, 0.f, 1.f) * Segments;
        const int j = std::min(int(s), Segments - 1);
        return glm::mix(guide.Position[j] - guide.Rest[j], guide.Position[j + 1] - guide.Rest[j + 1], s - j);
    }
};
}
