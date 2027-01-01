#pragma once
// Adapted from xikhar/shadeland props/fish.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandFish.h"
#include "IslandSoil.h"
#include <glm/glm.hpp>

namespace GameEngine::Shadeland::World
{
struct FishRoute
{
    Field Path, Bend;
    double Length{};
    glm::dvec2 Center{};
    bool Blocked{}, Search{};

    // Catmull-Rom loop resampled at equal distances. Average the curvature over a
    // body length so the school narrows smoothly as it enters a bend.
    void Fit(const std::array<glm::dvec2, 10>& points)
    {
        constexpr int count = School::Samples;
        std::array<glm::dvec2, 321> dense;
        std::array<double, 321> distances{};
        for (int i = 0; i < 10; i++)
        {
            const auto a = points[(i + 9) % 10], b = points[i], c = points[(i + 1) % 10], d = points[(i + 2) % 10];
            for (int j = 0; j < 32; j++)
            {
                double t = j / 32.;
                dense[i * 32 + j] = .5 * (2. * b + (c - a) * t + (2. * a - 5. * b + 4. * c - d) * t * t + (3. * b - a - 3. * c + d) * t * t * t);
            }
        }
        dense.back() = dense.front();
        for (size_t i = 1; i < dense.size(); i++)
            distances[i] = distances[i - 1] + glm::length(dense[i] - dense[i - 1]);
        Length = distances.back();
        Path.resize(count * 2);
        Bend.resize(count);
        for (int i = 0, j = 0; i < count; i++)
        {
            double d = Length * i / count;
            while (distances[j + 1] < d)
                ++j;
            auto p = glm::mix(dense[j], dense[j + 1], (d - distances[j]) / (distances[j + 1] - distances[j]));
                    Path[2 * i] = static_cast<float>(p.x);
                    Path[2 * i + 1] = static_cast<float>(p.y);
        }
        auto offset = [](int i)
        { return (i + count) % count * 2; };
        Field old;
        for (int pass = 0; pass < 20; pass++)
        {
            old = Path;
            for (int i = 0; i < count; i++)
                for (int c = 0; c < 2; c++)
                    Path[2 * i + c] = static_cast<float>((old[offset(i - 1) + c] + 2. * old[2 * i + c] + old[offset(i + 1) + c]) * .25);
        }
        auto point = [&](int i)
        { return glm::dvec2(Path[offset(i)], Path[offset(i) + 1]); };
        int reach = std::max(2, int(std::round(.6 * count / Length)));
        for (int i = 0; i < count; i++)
        {
            double sum = 0;
            for (int w = -reach; w <= reach; w++)
            {
                auto u = point(i + w) - point(i + w - reach), v = point(i + w + reach) - point(i + w);
                double l = glm::length(u);
                if (l > 0)
                    sum += std::abs(std::atan2(u.x * v.y - u.y * v.x, glm::dot(u, v))) / l;
            }
            Bend[i] = static_cast<float>(sum / (2 * reach + 1));
        }
    }
};

struct Lagoon
{
    Soil Surface;
    const std::vector<glm::vec3>& Rocks;
    bool Open(glm::dvec2 p) const
    {
        double depth = Surface.tide - Surface.heightAt(p.x, p.y);
        return depth > .75 && depth < 4.4 && std::ranges::none_of(Rocks, [&](auto r)
                                                                  { return sq(r.x - p.x) + sq(r.y - p.y) < sq(r.z); });
    }
    bool Clear(const FishRoute& route) const
    {
        if (route.Path.empty())
            return false;
        for (size_t i = 0; i < route.Path.size(); i += 16)
            if (!Open({route.Path[i], route.Path[i + 1]}))
                return false;
        return true;
    }
    bool Plan(FishRoute& route, uint32_t seed, uint32_t id, const std::vector<glm::dvec2>& occupied) const
    {
        Random random{id * 7919 + seed * 13 + 1};
        for (int tries = 0; tries < 1000; tries++)
        {
            double x = (random() - .5) * 210, z = (random() - .5) * 190, bend = random() * Tau, wide = 2 + 1.8 * random(), length = 5 + 6 * random();
            glm::dvec2 center{x, z};
            if (!Open(center) || (seed == 1 && std::hypot(x - 62, z + 16) < 22))
                continue;
            if (std::ranges::any_of(occupied, [&](auto p)
                                    { return glm::length(p - center) < (tries < 600 ? 20 : 9); }))
                continue;
            glm::dvec2 down{Surface.heightAt(x - 2, z) - Surface.heightAt(x + 2, z), Surface.heightAt(x, z - 2) - Surface.heightAt(x, z + 2)};
            down = glm::length(down) > 4e-5 ? glm::normalize(down) : glm::dvec2(1, 0);
            std::array<glm::dvec2, 10> points;
            for (int i = 0; i < 10; i++)
            {
                double a = (i / 10.) * (id % 2 ? Tau : -Tau), r = 1 + .22 * std::sin(a * 2 + bend) + .12 * std::sin(a * 3 + 2 * bend);
                points[i] = center + glm::dvec2(-down.y, down.x) * (std::cos(a) * length * r) + down * (std::sin(a) * wide * r);
            }
            bool valid = true;
            for (int i = 0; i < 10 && valid; i++)
                valid = Open(points[i]) && Open(.5 * (points[i] + points[(i + 1) % 10]));
            if (!valid)
                continue;
            route.Fit(points);
            if (!Clear(route))
                continue;
            route.Center = center;
            return true;
        }
        route.Path.clear();
        return false;
    }
};
} // namespace GameEngine::Shadeland::World
