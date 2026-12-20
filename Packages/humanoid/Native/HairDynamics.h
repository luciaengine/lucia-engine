#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::Humanoid
{
// The first three GLB channels are authoring controls. Only this exact
// signature opts a mesh into the runtime driver.
struct HairChannels
{
    enum { Wind, Stiffness, Damping, Left, Right, Count };
    static constexpr std::array<const char*, Count> Names{
        "Wind", "Stiffness", "Damping", "Humanoid.SwayLeft", "Humanoid.SwayRight"};

    template<class Targets>
    static bool Matches(const Targets& targets)
    {
        if (targets.size() != Count)
            return false;
        for (size_t i = 0; i < Count; ++i)
            if (targets[i].Name != Names[i])
                return false;
        return true;
    }
};

// Reduced spring coordinate between collision-constrained ribbon poses.
// The moving head is the spring base, so changes of velocity excite the tips.
class HairDynamics
{
    float m_Time = 0, m_Position = 0, m_Velocity = 0, m_BaseVelocity = 0;

public:
    bool Step(float* weights, float delta, float lateralMeters, float yawRadians)
    {
        if (!std::isfinite(delta + lateralMeters + yawRadians + weights[0] + weights[1] + weights[2]) || delta <= 0)
            return false;
        const float dt = std::min(delta, .1f);
        const float speed = std::clamp((lateralMeters + yawRadians * .1f) / dt, -3.f, 3.f);
        if (std::abs(lateralMeters) > .5f || std::abs(yawRadians) > 1.5f || delta > .25f)
            *this = {};
        else
        {
            m_Velocity -= (speed - m_BaseVelocity) * 5.f;
            m_BaseVelocity = speed;
        }
        const float stiffness = 24.f + 110.f * std::clamp(weights[1], 0.f, 1.f);
        const float damping = 2.f + 15.f * std::clamp(weights[2], 0.f, 1.f);
        const int steps = std::max(1, int(std::ceil(dt * 120.f)));
        const float step = dt / steps;
        for (int i = 0; i < steps; ++i)
        {
            m_Time += step;
            const float force = std::clamp(weights[0], -1.f, 1.f) * (44.f + 17.f * std::sin(4.f * m_Time));
            m_Velocity += step * (force - stiffness * m_Position - damping * m_Velocity);
            m_Position += step * m_Velocity;
            if (std::abs(m_Position) > 1.f)
            {
                m_Position = std::clamp(m_Position, -1.f, 1.f);
                m_Velocity = 0.f;
            }
        }
        const float value = std::abs(m_Position) < .0001f ? 0.f : m_Position;
        const float left = std::max(0.f, -value), right = std::max(0.f, value);
        if (weights[HairChannels::Left] == left && weights[HairChannels::Right] == right)
            return false;
        weights[HairChannels::Left] = left;
        weights[HairChannels::Right] = right;
        return true;
    }
};
}
