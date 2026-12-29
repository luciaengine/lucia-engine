#pragma once

// Adapted from xikhar/shadeland, MIT, Copyright 2026 Shikhar. See ../Licenses/LICENSE.txt.
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>

namespace GameEngine::Shadeland
{
struct School
{
    static constexpr int Samples = 256;
    static constexpr int Fields = 13;
    std::span<const float> Path;
    std::span<const float> Bend;
    std::span<const double> Habits;
    double Length, Speed, Phase, Start, Visibility;
    bool Fixed;

    void Swim(double time, std::span<float> places, std::span<float> motion, std::span<float> faces) const
    {
        constexpr double look = 0.3;
        const double breathe = 0.72 + 0.28 * std::cos((time - Start) * 0.21);
        const double delta = (time - 6.0) / 1.6;
        const double slip = Fixed ? std::exp(-delta * delta) : 0;
        std::array<double, 3> distance{};
        for (int i = 0; i < 3; ++i)
        {
            const double t = time + (i - 1) * look;
            distance[i] = Speed * (t + 0.48 * std::sin(t * 0.52 + Phase) + 0.16 * std::sin(t * 1.13 + Phase * 2.3) + 0.05 * std::sin(t * 2.6 + Phase * 0.7));
        }
        for (size_t j = 0; j < Habits.size() / Fields; ++j)
        {
            const auto fish = Habits.subspan(j * Fields, Fields);
            const auto drift = [&](double t)
            {
                return 0.12 * std::sin(t * fish[10] + fish[7]) + 0.025 * std::sin(t * fish[11] + fish[8]);
            };
            std::array<double, 3> x{}, z{};
            for (int i = 0; i < 3; ++i)
            {
                const double t = time + (i - 1) * look;
                const double sway = 0.13 * std::sin(t * fish[12] + fish[9]) + 0.03 * std::sin(t * fish[11] + fish[7]);
                Point(fish[0] + distance[i] + drift(t), fish[1] * breathe + sway - fish[6], x[i], z[i]);
            }
            const double ax = x[1] - x[0], az = z[1] - z[0], bx = x[2] - x[1], bz = z[2] - z[1];
            const double length = std::hypot(ax, az) + std::hypot(bx, bz);
            const double turn = std::atan2(ax * bz - az * bx, ax * bx + az * bz) / std::max(length * 0.5, 0.08);
            places[4 * j] = static_cast<float>(x[1]);
            places[4 * j + 1] = static_cast<float>(fish[3]);
            places[4 * j + 2] = static_cast<float>(z[1]);
            places[4 * j + 3] = static_cast<float>(std::atan2(z[2] - z[0], x[2] - x[0]) + fish[5] * slip);
            motion[4 * j] = static_cast<float>(fish[2]);
            motion[4 * j + 1] = static_cast<float>(std::fmod(time * 3.2 + (distance[1] + drift(time)) * 11 + fish[7],
                                                             2 * std::numbers::pi));
            motion[4 * j + 2] = static_cast<float>(0.02 + 0.03 * std::clamp(length / (2 * look), 0.0, 1.0));
            motion[4 * j + 3] = static_cast<float>(std::clamp(turn, -1.6, 1.6));
            faces[2 * j] = static_cast<float>(fish[4]);
            faces[2 * j + 1] = static_cast<float>(Visibility);
        }
    }

    // Preserve pair order across schools and the three relaxation passes.
    static void Separate(std::span<float> places)
    {
        for (int pass = 0; pass < 3; ++pass)
            for (size_t i = 0; i < places.size(); i += 4)
                for (size_t j = i + 4; j < places.size(); j += 4)
                {
                    const double dx = double(places[j]) - places[i], dz = double(places[j + 2]) - places[i + 2];
                    if (std::abs(dx) > 1 || std::abs(dz) > 1)
                        continue;
                    for (int k = -1; k < 2; ++k)
                    {
                        const double x = dx - k * 0.24, z = dz - k * 0.55, gap = k ? 0.32 : 0.42;
                        if (x * x + z * z >= gap * gap)
                            continue;
                        const double d = std::hypot(x, z), push = (k ? 0.25 : 0.5) * (gap - d) / (d + 0.03);
                        places[i] = static_cast<float>(places[i] - x * push);
                        places[i + 2] = static_cast<float>(places[i + 2] - z * push);
                        places[j] = static_cast<float>(places[j] + x * push);
                        places[j + 2] = static_cast<float>(places[j + 2] + z * push);
                    }
                }
    }

  private:
    void Point(double distance, double side, double& x, double& z) const
    {
        const double sample = std::fmod(std::fmod(distance / Length, 1.0) + 1, 1.0) * Samples;
        const int i = static_cast<int>(sample), next = (i + 1) % Samples;
        const int a = (i + Samples - 1) % Samples * 2, b = 2 * i, c = 2 * next, d = (i + 2) % Samples * 2;
        const auto mix = [k = sample - i](double from, double to)
        { return from + (to - from) * k; };
        const double tx = mix(double(Path[c]) - Path[a], double(Path[d]) - Path[b]);
        const double tz = mix(double(Path[c + 1]) - Path[a + 1], double(Path[d + 1]) - Path[b + 1]);
        const double length = std::hypot(tx, tz);
        side /= 1 + 2.2 * std::abs(side) * mix(Bend[i], Bend[next]);
        x = static_cast<float>(mix(Path[b], Path[c]) - tz / (length ? length : 1) * side);
        z = static_cast<float>(mix(Path[b + 1], Path[c + 1]) + tx / (length ? length : 1) * side);
    }
};
} // namespace GameEngine::Shadeland
