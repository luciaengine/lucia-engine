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
    enum { Wind, Stiffness, Damping, Left, Right, Down, Up, Back, Forward, Count };
    static constexpr std::array<const char*, Count> Names{
        "Wind", "Stiffness", "Damping", "Humanoid.SwayLeft", "Humanoid.SwayRight",
        "Humanoid.Fall", "Humanoid.Lift", "Humanoid.Back", "Humanoid.Forward"};
    static constexpr size_t LegacyCount = 5;

    template<class Targets>
    static bool Matches(const Targets& targets)
    {
        if (targets.size() != Count && targets.size() != LegacyCount)
            return false;
        for (size_t i = 0; i < targets.size(); ++i)
            if (targets[i].Name != Names[i])
                return false;
        return true;
    }
};

// Spring coordinates between collision-constrained ribbon poses.
// The moving head is the spring base, so changes of velocity excite the tips.
class HairDynamics
{
    struct Axis
    {
        float Position = 0, Velocity = 0, BaseVelocity = 0;
    };
    float m_Time = 0;
    std::array<Axis,3> m_Axes{};

public:
    bool Step(float* weights, float delta, float lateralMeters, float yawRadians,
              float vertical = 0, float forward = 0, float upwind = 0, float tailwind = 0,
              size_t count = HairChannels::Count)
    {
        if (!std::isfinite(delta + lateralMeters + yawRadians + weights[0] + weights[1] + weights[2] +
                           vertical + forward + upwind + tailwind) || delta <= 0 ||
            (count != HairChannels::Count && count != HairChannels::LegacyCount))
            return false;
        const float dt = std::min(delta, .1f);
        const size_t axes = count == HairChannels::Count ? 3 : 1;
        const float travel[] = {lateralMeters + yawRadians * .1f, vertical, forward};
        const float wind[] = {weights[0], upwind, tailwind};
        if (lateralMeters*lateralMeters + vertical*vertical + forward*forward > .25f ||
            std::abs(yawRadians) > 1.5f || delta > .25f)
            *this = {};
        else
            for (size_t i = 0; i < axes; ++i)
            {
                auto& axis = m_Axes[i];
                const float speed = std::clamp(travel[i]/dt, -3.f, 3.f);
                axis.Velocity -= (speed - axis.BaseVelocity) * 5.f;
                axis.BaseVelocity = speed;
            }
        const float stiffness = 24.f + 110.f * std::clamp(weights[1], 0.f, 1.f);
        const float damping = 2.f + 15.f * std::clamp(weights[2], 0.f, 1.f);
        const int steps = std::max(1, int(std::ceil(dt * 120.f)));
        const float step = dt / steps;
        for (int j = 0; j < steps; ++j)
        {
            m_Time += step;
            const float gust = 44.f + 17.f * std::sin(4.f * m_Time);
            for (size_t i = 0; i < axes; ++i)
            {
                auto& axis = m_Axes[i];
                const float force = std::clamp(wind[i], -1.f, 1.f) * gust - (i == 1 ? 18.f : 0.f);
                axis.Velocity += step * (force - stiffness * axis.Position - damping * axis.Velocity);
                axis.Position += step * axis.Velocity;
                if (std::abs(axis.Position) > 1.f)
                {
                    axis.Position = std::clamp(axis.Position, -1.f, 1.f);
                    axis.Velocity = 0.f;
                }
            }
        }
        // Keep the result inside the convex hull of the exported poses.
        float total = 0;
        for (size_t i = 0; i < axes; ++i)
            total += std::abs(m_Axes[i].Position);
        bool changed = false;
        for (size_t i = 0; i < axes; ++i)
        {
            const float value = std::abs(m_Axes[i].Position) < .0001f ? 0.f :
                                m_Axes[i].Position / std::max(1.f,total);
            auto* pair = weights + HairChannels::Left + 2*i;
            const float low = std::max(0.f,-value), high = std::max(0.f,value);
            changed |= pair[0] != low || pair[1] != high;
            pair[0] = low;
            pair[1] = high;
        }
        return changed;
    }
};
}
