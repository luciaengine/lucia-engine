#pragma once
// Adapted from xikhar/shadeland #3, world/highlands.js and water/lakes.js
// (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandSculpt.h"

namespace GameEngine::Shadeland::World
{
struct Drainage
{
    static constexpr int N = 256, Count = N * N;
    Field Heights, Level;
    std::vector<int> Parent, Rain;
    std::vector<uint8_t> Wet;

    explicit Drainage(const Field& terrain) : Heights(Count), Parent(Count, -2), Rain(Count, 1)
    {
        for (int i = 0; i < Count; ++i)
        {
            const int p = (i / N * 4 + 1) * 1024 + i % N * 4 + 1;
            Heights[i] = (terrain[p] + terrain[p + 1] + terrain[p + 1024] + terrain[p + 1025]) * .25f;
        }
        Level = Heights;
        // Match the reference heap's ordering at equal spill heights. It determines
        // which outlet receives rain on level ground.
        std::vector<int> heap, order;
        auto push = [&](int i, int from)
        {
            if (Parent[i] != -2)
                return;
            Parent[i] = from;
            if (from >= 0)
                Level[i] = std::max(Heights[i], Level[from]);
            int k = int(heap.size());
            heap.push_back(i);
            while (k && Level[heap[(k - 1) / 2]] > Level[i])
            {
                heap[k] = heap[(k - 1) / 2];
                k = (k - 1) / 2;
            }
            heap[k] = i;
        };
        for (int i = 0; i < N; ++i)
        {
            push(i, -1);
            push(Count - N + i, -1);
            push(i * N, -1);
            push(i * N + N - 1, -1);
        }
        while (!heap.empty())
        {
            int p = heap.front(), last = heap.back();
            order.push_back(p);
            heap.pop_back();
            if (!heap.empty())
            {
                int i = 0;
                while (i * 2 + 1 < int(heap.size()))
                {
                    int c = i * 2 + 1;
                    if (c + 1 < int(heap.size()) && Level[heap[c + 1]] < Level[heap[c]])
                        ++c;
                    if (Level[heap[c]] >= Level[last])
                        break;
                    heap[i] = heap[c];
                    i = c;
                }
                heap[i] = last;
            }
            if (p % N)
                push(p - 1, p);
            if (p % N < N - 1)
                push(p + 1, p);
            if (p >= N)
                push(p - N, p);
            if (p + N < Count)
                push(p + N, p);
        }
        for (auto it = order.rbegin(); it != order.rend(); ++it)
            if (Parent[*it] >= 0)
                Rain[Parent[*it]] += Rain[*it];
    }

    void Erode(Field& terrain, double tide) const
    {
        for (int i = 0; i < Count; ++i)
        {
            int j = Parent[i];
            if (j < 0 || Heights[i] <= tide || Level[i] > Heights[i] || Rain[i] < 4)
                continue;
            double depth = std::min(.72, .044 * std::sqrt(Rain[i]) * std::sqrt(double(Heights[i]) - Level[j]));
            for (int z = -4; z < 4; ++z)
                for (int x = -4; x < 4; ++x)
                {
                    double d = (sq(x + .5) + sq(z + .5)) / 16;
                    auto& h = terrain[(i / N * 4 + 2 + z) * 1024 + i % N * 4 + 2 + x];
                    if (d < 1 && h > tide)
                        h = std::max(tide, h - depth * sq(1 - d));
                }
        }
        Sculpt::LimitRelief(terrain);
    }

    void Basins(const std::vector<uint8_t>& paint)
    {
        Wet.assign(Count, 0);
        for (int i = 0; i < Count; ++i)
            if (Level[i] > Heights[i] + .02 && paint[4 * ((i / N * 2 + 1) * 512 + i % N * 2 + 1)] < 110)
                Wet[i] = 1;
        std::vector<int> open;
        for (int i = 0; i < Count; ++i)
        {
            if (Wet[i] != 1)
                continue;
            open.assign(1, i);
            Wet[i] = 2;
            float depth = 0;
            for (size_t j = 0; j < open.size(); ++j)
            {
                int p = open[j];
                depth = std::max(depth, Level[p] - Heights[p]);
                // Every perimeter cell is a dry outlet.
                for (int q : {p - N, p + N, p - 1, p + 1})
                    if (Wet[q] == 1)
                    {
                        Wet[q] = 2;
                        open.push_back(q);
                    }
            }
            if (depth < 1.25f || open.size() < 60)
                for (int p : open)
                    Wet[p] = 0;
        }
    }

    Field Lakes(float fill) const
    {
        Field vertices;
        if (fill <= 0)
            return vertices;
        for (int i = 0; i < Count; ++i)
        {
            float y = Level[i] - (1 - fill) * 6;
            if (!Wet[i] || y <= Heights[i] + .02 || y < -1.2)
                continue;
            float a = i % N - 128.5f, b = a + 2, c = i / N - 128.5f, d = c + 2;
            vertices.insert(vertices.end(), {a, y, c, a, y, d, b, y, c, b, y, c, a, y, d, b, y, d});
        }
        return vertices;
    }
};

struct SandCover
{
    std::vector<int> Sums;
    explicit SandCover(const std::vector<uint8_t>& paint)
    {
        if (paint.empty())
            return;
        Sums.resize(513 * 513);
        for (int j = 0; j < 512; ++j)
        {
            int row = 0;
            for (int i = 0; i < 512; ++i)
            {
                row += paint[(j * 512 + i) * 4];
                Sums[(j + 1) * 513 + i + 1] = Sums[j * 513 + i + 1] + row;
            }
        }
    }
    double operator()(int i, int j) const
    {
        if (Sums.empty())
            return 0;
        int x = std::max(0, i - 12), y = std::max(0, j - 12) * 513, a = std::min(512, i + 12), b = std::min(512, j + 12) * 513;
        return smoothstep(.36, .91, (Sums[b + a] - Sums[b + x] - Sums[y + a] + Sums[y + x]) / (24. * 24 * 255));
    }
};
inline void Dunes(Field& heights, uint32_t seed, double bearing, const std::vector<uint8_t>& paint, const std::vector<uint8_t>& previous = {})
{
    SandCover cover(paint), old(previous);
    double a = std::cos(bearing), b = std::sin(bearing);
    for (int j = 0; j < 1024; ++j)
        for (int i = 0; i < 1024; ++i)
        {
            auto& h = heights[j * 1024 + i];
            if (h < 1)
                continue;
            double amount = cover(i / 2, j / 2) - old(i / 2, j / 2);
            if (amount == 0)
                continue;
            double x = (i + .5) * .25 - 128, z = (j + .5) * .25 - 128;
            double along = a * x + b * z, cross = a * z - b * x, warp = noise(along / 30, cross / 16, seed);
            double phase = along * .46 + 2.3 * warp + .6 * std::sin(cross * .17);
            h += amount * smoothstep(1, 4, h) * (1.7 + 1.95 * (std::sin(phase) - .31 * std::sin(2 * phase)) + .68 * warp);
            if (!previous.empty())
                Sculpt::LimitReliefAt(heights, j*1024+i);
        }
    if (previous.empty())
        Sculpt::LimitRelief(heights);
}
inline void Highlands(Field& heights, std::vector<uint8_t>& paint, uint32_t seed, double bearing, double tide)
{
    constexpr double peaks[][3] = {{-33, -40, 35}, {-2, -58, 31}, {28, -43, 33}, {-55, -12, 22}, {18, -15, 20}, {-63, 34, 16}};
    auto sand = [seed](double x, double z)
    { return smoothstep(20, 34, x + 7 * noise(x / 24, z / 34, seed)) * smoothstep(-23, -6, z); };
    heights.resize(1024 * 1024);
    for (int j = 0; j < 1024; ++j)
    {
        double z = (j + .5) * .25 - 128, river = -11 + 8 * std::sin(z / 10) + 4 * noise(z / 18, 7, seed);
        for (int i = 0; i < 1024; ++i)
        {
            double x = (i + .5) * .25 - 128, a = noise(x / 21, z / 21, seed), b = noise(x / 8, z / 8, seed + 7), c = noise(x / 3, z / 3, seed);
            double coast = 96 - std::hypot(x, z * 1.04) + 7 * a + 3 * b, ridge = 0;
            for (auto& [u, v, h] : peaks)
                ridge = std::max(ridge, h - std::hypot(x - u + 3 * a, z - v + 2 * b) * 1.03);
            double rock = ridge + smoothstep(0, 9, ridge) * (4 - 6 * std::abs(a) - 4 * std::abs(b) + c);
            double y = 6 + 2.7 * a + .78 * b + .22 * c + rock * .87;
            double lake = std::hypot((x + 12) * .82, z - 3) + 3.3 * a + 1.65 * b + .36 * c;
            y = lerp(lake * .45 - 2, y, smoothstep(11, 23, lake));
            double d = std::abs(x - river), bed = 4.4 + 10 * smoothstep(-21, -48, z) - 2.5 * smoothstep(18, 26, z) - 1.35 * smoothstep(28, 75, z) - 1.1 * smoothstep(75, 91, z);
            double cut = smoothstep(-44, -35, z) * (1 - smoothstep(2, 10, d)), channel = bed + .077 * d * d;
            y = lerp(y, std::min(y, channel), cut);
            y = lerp(y, channel, cut * (1 - smoothstep(2, 4, d)) * smoothstep(10, 14, std::abs(z - 3)) * smoothstep(0, 5, coast));
            heights[j * 1024 + i] = std::min(lerp(y, 5.8, sand(x, z) * .65), coast * .68);
        }
    }
    paint.assign(512 * 512 * 4, 0);
    for (int j = 0; j < 512; ++j)
        for (int i = 0; i < 512; ++i)
            paint[(j * 512 + i) * 4] = uint8_t(255 * sand((i + .5) * .5 - 128, (j + .5) * .5 - 128));
    Dunes(heights, seed, bearing, paint);
    Drainage(heights).Erode(heights, tide);
}
} // namespace GameEngine::Shadeland::World
