#pragma once
// Adapted from xikhar/shadeland render/terrain.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandSoil.h"
#include <glm/glm.hpp>

namespace GameEngine::Shadeland::World
{
class Patches
{
    struct Bounds
    {
        float low = 100, high = -100;
        bool steep = false;
    };
    std::array<std::vector<Bounds>, 7> nodes;

  public:
    std::array<Field, 5> Streams;
    void Measure(const Field& heights, Extent area)
    {
        for (int level = 6; level >= 0; --level)
        {
            const int n = 1 << level;
            auto& current = nodes[level];
            current.resize(n * n);
            for (int j = 0; j < n; j++)
                for (int i = 0; i < n; i++)
                {
                    auto& b = current[j * n + i];
                    if (level == 6)
                    {
                        if (i * 16 > area.x1 + 4 || j * 16 > area.z1 + 4 || (i + 1) * 16 < area.x0 - 4 || (j + 1) * 16 < area.z0 - 4)
                            continue;
                        b = {};
                        for (int v = std::max(0, j * 16 - 2); v < std::min(1024, (j + 1) * 16 + 2); ++v)
                            for (int u = std::max(0, i * 16 - 2); u < std::min(1024, (i + 1) * 16 + 2); ++u)
                            {
                                int k = v * 1024 + u;
                                float h = heights[k];
                                b.low = std::min(b.low, h);
                                b.high = std::max(b.high, h);
                                if (u < 1023 && v < 1023 && sq(heights[k + 1] - h) + sq(heights[k + 1024] - h) > sq(.95 * .25))
                                    b.steep = true;
                            }
                    }
                    else
                    {
                        b = {};
                        for (int q = 0; q < 4; q++)
                        {
                            const auto& child = nodes[level + 1][(j * 2 + q / 2) * n * 2 + i * 2 + q % 2];
                            b.low = std::min(b.low, child.low);
                            b.high = std::max(b.high, child.high);
                            b.steep |= child.steep;
                        }
                    }
                }
        }
    }
    void Gather(const glm::mat4& matrix, glm::vec3 focus, float distance, bool shadow, float tide)
    {
        auto rows = glm::transpose(matrix);
        float edge = shadow ? 0.0f : -1.0f;
        glm::vec4 planes[] = {rows[0] - edge * rows[3], rows[3] - rows[0], rows[1] - edge * rows[3], rows[3] - rows[1]};
        for (int i = shadow ? 3 : 0; i < (shadow ? 5 : 3); ++i)
            Streams[i].clear();
        auto visit = [&](auto& self, int level, int i, int j) -> void
        {
            int n = 1 << level;
            const auto& b = nodes[level][j * n + i];
            if (shadow && b.high < tide - 2)
                return;
            float side = 256.f / n, x = i * side - 128, z = j * side - 128;
            for (auto p : planes)
                if (p.x * (p.x > 0 ? x + side + 1 : x - 1) + p.y * (p.y > 0 ? b.high + 1 : b.low - 1) + p.z * (p.z > 0 ? z + side + 1 : z - 1) + p.w < 0)
                    return;
            float half = side * .5f, dx = std::max(0.f, std::abs(focus.x - x - half) - half), dz = std::max(0.f, std::abs(focus.z - z - half) - half);
            if (side > 32 || (level < 6 && sq(dx) + sq(dz) + sq(.7 * distance) < sq(4 * side)))
            {
                for (int q = 0; q < 4; q++)
                    self(self, level + 1, i * 2 + q % 2, j * 2 + q / 2);
                return;
            }
            int kind = b.steep ? (shadow ? 2 : 0) : (side < 32 ? 1 : 2);
            auto& stream = Streams[kind + (shadow ? 2 : 0)];
            stream.insert(stream.end(), {x, z, side});
        };
        visit(visit, 0, 0, 0);
    }
};
} // namespace GameEngine::Shadeland::World
