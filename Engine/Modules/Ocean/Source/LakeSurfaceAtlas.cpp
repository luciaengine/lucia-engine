// Provenance: Adapted from Sierra Water surfaceAtlas()
// (https://patch.gg/rehan/sierra-water, commit f154e614c21097bb628c3a3f6ab4616e44db8ed8)
// under the MIT License (Copyright (c) 2026 Rehan and Sierra Water contributors).

#include "Ocean/LakeSimulationMath.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace GameEngine::Ocean
{

std::vector<uint8_t> GenerateLakeSurfaceAtlas(uint32_t size)
{
    const uint32_t n = std::max(16u, size);
    const uint32_t total = n * n;

    // Linear congruential generator matching Sierra Water's deterministic seed.
    uint32_t seed = 0x719cadaU;
    auto rng = [&seed]() -> float
    {
        seed = 1664525U * seed + 1013904223U;
        return static_cast<float>(seed) / 4294967296.0f;
    };

    std::vector<float> random(total);
    std::vector<float> foamX(total);
    std::vector<float> foamY(total);
    for (uint32_t i = 0; i < total; ++i)
        random[i] = rng();
    for (uint32_t i = 0; i < total; ++i)
        foamX[i] = rng();
    for (uint32_t i = 0; i < total; ++i)
        foamY[i] = rng();

    auto wrapCoord = [](int32_t v, int32_t mod) -> uint32_t
    {
        const int32_t r = v % mod;
        return static_cast<uint32_t>(r < 0 ? (r + mod) : r);
    };

    auto tile = [&](float x, float y, int32_t cells, int32_t offset) -> float
    {
        x *= static_cast<float>(cells);
        y *= static_cast<float>(cells);
        const int32_t i = static_cast<int32_t>(std::floor(x));
        const int32_t j = static_cast<int32_t>(std::floor(y));
        const float fx = x - static_cast<float>(i);
        const float fy = y - static_cast<float>(j);
        const float sx = fx * fx * (3.0f - 2.0f * fx);
        const float sy = fy * fy * (3.0f - 2.0f * fy);

        const uint32_t a = (wrapCoord(i, cells) + static_cast<uint32_t>(offset)) % n;
        const uint32_t b = (wrapCoord(i + 1, cells) + static_cast<uint32_t>(offset)) % n;
        const uint32_t c = wrapCoord(j, cells) % n;
        const uint32_t d = wrapCoord(j + 1, cells) % n;

        const float v00 = random[c * n + a];
        const float v10 = random[c * n + b];
        const float v01 = random[d * n + a];
        const float v11 = random[d * n + b];
        return (v00 * (1.0f - sx) + v10 * sx) * (1.0f - sy) +
               (v01 * (1.0f - sx) + v11 * sx) * sy;
    };

    auto worleyEdge = [&](float x, float y) -> float
    {
        x *= 16.0f;
        y *= 16.0f;
        const int32_t ix = static_cast<int32_t>(std::floor(x));
        const int32_t iy = static_cast<int32_t>(std::floor(y));
        float d1 = 10.0f;
        float d2 = 10.0f;
        for (int32_t j = iy - 1; j <= iy + 1; ++j)
        {
            for (int32_t i = ix - 1; i <= ix + 1; ++i)
            {
                const uint32_t wx = wrapCoord(i, 16);
                const uint32_t wy = wrapCoord(j, 16);
                const uint32_t p = (wx + wy * 16u) % total;
                const float dx = static_cast<float>(i) + foamX[p] - x;
                const float dy = static_cast<float>(j) + foamY[p] - y;
                const float d = dx * dx + dy * dy;
                d2 = std::min(d2, std::max(d1, d));
                d1 = std::min(d1, d);
            }
        }
        return std::sqrt(d2) - std::sqrt(d1);
    };

    auto packByte = [](float v) -> uint8_t
    {
        const int32_t q = static_cast<int32_t>(std::lround(v * 255.0f));
        return static_cast<uint8_t>(std::clamp(q, 0, 255));
    };

    std::vector<float> height(total, 0.0f);
    std::vector<uint8_t> data(static_cast<size_t>(total) * 4u, 0u);

    const float invN = 1.0f / static_cast<float>(n);
    for (uint32_t py = 0; py < n; ++py)
    {
        const float v = static_cast<float>(py) * invN;
        for (uint32_t px = 0; px < n; ++px)
        {
            const uint32_t i = py * n + px;
            const float u = static_cast<float>(px) * invN;
            const float x = u + 0.066f * tile(u, v, 8, 0) + 0.012f * tile(u, v, 16, 16);
            const float y = v + 0.065f * tile(u, v, 8, 32) + 0.012f * tile(u, v, 16, 48);

            const float a = tile(x, y, 4, 60);
            const float b = tile(x, y, 8, 64);
            const float c = tile(x, y, 16, 72);
            const float d = tile(x, y, 32, 88);
            const float e = tile(x, y, 64, 120);

            height[i] = 0.43f * b + 0.33f * c + 0.17f * d + 0.07f * e;
            data[4u * i + 2u] = packByte(a * 0.41f + b * 0.29f + c * 0.19f + d * 0.18f + e * 0.13f - 0.1f);
            data[4u * i + 3u] = packByte(worleyEdge(x, y) * 1.64f);
        }
    }

    const float slopeScale = 3.6f * (static_cast<float>(n) / 256.0f);
    for (uint32_t py = 0; py < n; ++py)
    {
        const uint32_t prevRow = ((py + n - 1u) % n) * n;
        const uint32_t currRow = py * n;
        const uint32_t nextRow = ((py + 1u) % n) * n;
        for (uint32_t px = 0; px < n; ++px)
        {
            const uint32_t i = currRow + px;
            const uint32_t prevCol = (px + n - 1u) % n;
            const uint32_t nextCol = (px + 1u) % n;

            const float dx = height[currRow + nextCol] - height[currRow + prevCol];
            const float dz = height[nextRow + px] - height[prevRow + px];
            data[4u * i + 0u] = packByte(0.5f - dx * slopeScale);
            data[4u * i + 1u] = packByte(0.5f - dz * slopeScale);
        }
    }

    return data;
}

} // namespace GameEngine::Ocean
