#pragma once
// Adapted from xikhar/shadeland #2, world/looks.js (MIT, Shikhar 2026).
// See ../Licenses/LICENSE.txt.
#include "IslandMath.h"
#include <glm/glm.hpp>

namespace GameEngine::Shadeland::World
{
struct IslandLight
{
    glm::vec4 Tints[10];
    float Caustics;
};
inline IslandLight LightAt(double hour, double rain, double mist, double time)
{
    struct Key
    {
        glm::vec3 Colors[10];
        double Own, Dark, Stars;
    };
    // Sun, shade, water, foam, cloud, horizon, low sky, high sky, air and glow.
    static constexpr Key Night = {{{0.36, 0.44, 0.66}, {0.2, 0.25, 0.4}, {0.24, 0.32, 0.44}, {0.44, 0.53, 0.72}, {0.25, 0.31, 0.5}, {0.22, 0.3, 0.48}, {0.115, 0.17, 0.345}, {0.045, 0.07, 0.19}, {0.15, 0.21, 0.37}, {0.42, 0.5, 0.66}}, 1, 1, 1};
    static constexpr Key Dawn = {{{0.66, 0.56, 0.7}, {0.5, 0.5, 0.68}, {0.52, 0.58, 0.74}, {0.78, 0.72, 0.84}, {0.78, 0.6, 0.68}, {0.98, 0.7, 0.6}, {0.62, 0.55, 0.68}, {0.24, 0.33, 0.56}, {0.6, 0.54, 0.66}, {0.5, 0.26, 0.16}}, 1, 0.75, 0.12};
    static constexpr Key Sunrise = {{{1.02, 0.86, 0.76}, {0.84, 0.8, 0.92}, {0.96, 0.88, 0.9}, {1, 0.93, 0.89}, {1, 0.87, 0.82}, {1, 0.86, 0.72}, {0.86, 0.8, 0.8}, {0.4, 0.58, 0.77}, {0.9, 0.8, 0.77}, {0.7, 0.44, 0.22}}, 1, 0.1, 0};
    static constexpr Key Noon = {{{1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {0.915, 0.93, 0.905}, {0.6, 0.795, 0.895}, {0.32, 0.57, 0.8}, {0.8, 0.86, 0.87}, {0, 0, 0}}, 0, 0, 0};
    static constexpr Key Afternoon = {{{1.1, 0.92, 0.68}, {0.86, 0.76, 0.84}, {1.04, 0.93, 0.82}, {1.03, 0.95, 0.82}, {1.02, 0.9, 0.74}, {1, 0.88, 0.64}, {0.9, 0.82, 0.72}, {0.36, 0.56, 0.74}, {0.96, 0.84, 0.66}, {0.9, 0.6, 0.26}}, 1, 1.2323034259073759e-29, 0};
    static constexpr Key Sunset = {{{1.12, 0.72, 0.5}, {0.7, 0.56, 0.72}, {0.98, 0.7, 0.72}, {1.04, 0.8, 0.68}, {1.05, 0.68, 0.54}, {1.03, 0.7, 0.4}, {0.94, 0.56, 0.46}, {0.34, 0.38, 0.6}, {0.92, 0.6, 0.5}, {1, 0.5, 0.18}}, 1, 0.55, 0};
    static constexpr Key Twilight = {{{0.56, 0.5, 0.66}, {0.42, 0.44, 0.64}, {0.44, 0.48, 0.64}, {0.68, 0.64, 0.8}, {0.62, 0.45, 0.56}, {0.95, 0.58, 0.42}, {0.5, 0.42, 0.58}, {0.14, 0.21, 0.44}, {0.44, 0.42, 0.6}, {0.5, 0.24, 0.14}}, 1, 1, 0.2};

    static constexpr Key keys[] = {Night, Night, Dawn, Sunrise, Noon, Noon, Afternoon, Sunset, Twilight, Night, Night};
    static constexpr double hours[] = {0, 4.6, 5.7, 6.8, 9, 15.2, 17.2, 18.5, 19.5, 21, 24};
    hour = std::fmod(std::fmod(hour, 24.) + 24., 24.);
    size_t i = 1;
    while (hours[i] < hour)
        ++i;
    const auto& a = keys[i - 1];
    const auto& b = keys[i];
    float t = float(smoothstep(hours[i - 1], hours[i], hour));
    float wet = float(clamp(rain)), own = std::max(wet, float(lerp(a.Own, b.Own, t)));
    glm::vec3 c[10];
    for (int j = 0; j < 10; ++j)
        c[j] = glm::mix(a.Colors[j], b.Colors[j], t);
    float day = std::clamp((c[0].r + c[0].g + c[0].b) / 3, 0.f, 1.f);
    c[0] = glm::mix(c[0], c[1], .35f * wet) * (1 - .1f * wet);
    for (int j = 0; j < 5; ++j)
    {
        auto grey = glm::vec3(glm::dot(c[j], glm::vec3(.3, .59, .11)));
        auto slate = glm::mix(c[j], grey, .5f) * glm::vec3(.88, .95, 1.02) * (1 - .4f * wet);
        c[j] = glm::mix(c[j], slate, wet * (j == 1 ? .9f : j == 3 ? .5f
                                                                  : 1.f));
    }
    const glm::vec3 lid[] = {{.62, .68, .72}, {.43, .49, .56}, {.27, .33, .41}};
    for (int j = 0; j < 3; ++j)
        c[j + 5] = glm::mix(c[j + 5], lid[j] * (.22f + .78f * day), wet);
    c[8] = glm::mix(c[8], lid[0] * (.22f + .78f * day) * .92f, wet);
    c[9] *= 1 - wet;
    double cell = std::floor(time / 6.5);
    double at = time - cell * 6.5 - 1.2 - 3.4 * std::fmod(std::abs(std::sin(cell * 127.1 + 3.7) * 43758.5453), 1.);
    auto pulse = [](double d)
    { return d < 0 ? 0. : std::exp(-11 * d); };
    IslandLight result{};
    for (int j = 0; j < 10; ++j)
        result.Tints[j] = {c[j], 0};
    result.Tints[0].w = mist > 0 || wet > 0 || own > 0;
    result.Tints[2].w = lerp(a.Stars, b.Stars, t) * (1 - wet);
    result.Tints[3].w = clamp((pulse(at) * .7 + pulse(at - .17)) * smoothstep(.75, 1, wet));
    result.Tints[4].w = wet;
    result.Tints[5].w = own;
    result.Tints[6].w = smoothstep(19.1, 20.2, hour) + 1 - smoothstep(4.4, 5.6, hour);
    result.Tints[8].w = mist;
    result.Caustics = lerp(1, .15, std::max(lerp(a.Dark, b.Dark, t), double(wet)));
    return result;
}
} // namespace GameEngine::Shadeland::World
