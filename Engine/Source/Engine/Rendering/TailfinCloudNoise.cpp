// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/TailfinCloudNoise.h"

#include "JobSystem/WorkStealingThreadPool.h"
#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <mutex>

namespace GameEngine::Engine::Renderer
{
namespace
{

class Mulberry32
{
  public:
    explicit Mulberry32(uint32_t seed)
        : m_State(seed)
    {
    }

    float Next()
    {
        m_State += 0x6d2b79f5u;
        uint32_t t = (m_State ^ (m_State >> 15u)) * (1u | m_State);
        t = (t + (t ^ (t >> 7u)) * (61u | t)) ^ t;
        return static_cast<float>(t ^ (t >> 14u)) / 4294967296.0f;
    }

  private:
    uint32_t m_State = 0u;
};

float SrgbChannelToLinear(float c)
{
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

ColorLinear HexToLinearColor(uint32_t rgbHex)
{
    const float r = static_cast<float>((rgbHex >> 16u) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((rgbHex >> 8u) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(rgbHex & 0xFFu) / 255.0f;
    return ColorLinear{SrgbChannelToLinear(r), SrgbChannelToLinear(g), SrgbChannelToLinear(b), 1.0f};
}

ColorLinear LerpColor(const ColorLinear& a, const ColorLinear& b, float t)
{
    return ColorLinear{
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        1.0f,
    };
}

ColorLinear ScaleColor(const ColorLinear& c, float s)
{
    return ColorLinear{c.r * s, c.g * s, c.b * s, 1.0f};
}

uint8_t FloatToByte(float v)
{
    return static_cast<uint8_t>(std::lround(Math::Clamp01(v) * 255.0f));
}

float Wrap01(float x)
{
    const float m = std::fmod(x, 1.0f);
    return (m < 0.0f) ? (m + 1.0f) : m;
}

std::vector<float> BuildWorleyPoints3D(uint32_t period, uint32_t seed)
{
    Mulberry32 rng(seed);
    const size_t total = static_cast<size_t>(period) * period * period;
    std::vector<float> pts(total * 3u);
    for (size_t i = 0; i < total; ++i)
    {
        pts[i * 3u + 0u] = rng.Next();
        pts[i * 3u + 1u] = rng.Next();
        pts[i * 3u + 2u] = rng.Next();
    }
    return pts;
}

std::vector<float> SamplePeriodicWorley3DGrid(uint32_t size, uint32_t period, const std::vector<float>& pts)
{
    std::vector<float> out(static_cast<size_t>(size) * size * size);
    const float invSize = static_cast<float>(period) / static_cast<float>(size);
    const uint32_t p2 = period * period;

    for (uint32_t z = 0; z < size; ++z)
    {
        const float fz = static_cast<float>(z) * invSize;
        const int32_t cz = static_cast<int32_t>(std::floor(fz));
        const float lz = fz - static_cast<float>(cz);
        const size_t zOff = static_cast<size_t>(z) * size * size;
        const uint32_t nz[3] = {
            static_cast<uint32_t>((cz - 1 + static_cast<int32_t>(period)) % static_cast<int32_t>(period)),
            static_cast<uint32_t>(cz % static_cast<int32_t>(period)),
            static_cast<uint32_t>((cz + 1) % static_cast<int32_t>(period)),
        };

        for (uint32_t y = 0; y < size; ++y)
        {
            const float fy = static_cast<float>(y) * invSize;
            const int32_t cy = static_cast<int32_t>(std::floor(fy));
            const float ly = fy - static_cast<float>(cy);
            const size_t yzOff = zOff + static_cast<size_t>(y) * size;
            const uint32_t ny[3] = {
                static_cast<uint32_t>((cy - 1 + static_cast<int32_t>(period)) % static_cast<int32_t>(period)),
                static_cast<uint32_t>(cy % static_cast<int32_t>(period)),
                static_cast<uint32_t>((cy + 1) % static_cast<int32_t>(period)),
            };

            for (uint32_t x = 0; x < size; ++x)
            {
                const float fx = static_cast<float>(x) * invSize;
                const int32_t cx = static_cast<int32_t>(std::floor(fx));
                const float lx = fx - static_cast<float>(cx);
                const uint32_t nx[3] = {
                    static_cast<uint32_t>((cx - 1 + static_cast<int32_t>(period)) % static_cast<int32_t>(period)),
                    static_cast<uint32_t>(cx % static_cast<int32_t>(period)),
                    static_cast<uint32_t>((cx + 1) % static_cast<int32_t>(period)),
                };

                float minDistSq = 10.0f;
                for (int iz = 0; iz < 3; ++iz)
                {
                    const float dz = static_cast<float>(iz - 1);
                    const uint32_t nzBase = nz[iz] * p2;
                    for (int iy = 0; iy < 3; ++iy)
                    {
                        const float dy = static_cast<float>(iy - 1);
                        const uint32_t nyzBase = nzBase + ny[iy] * period;
                        for (int ix = 0; ix < 3; ++ix)
                        {
                            const float dx = static_cast<float>(ix - 1);
                            const size_t idx = static_cast<size_t>(nyzBase + nx[ix]) * 3u;
                            const float ox = dx + pts[idx + 0u] - lx;
                            const float oy = dy + pts[idx + 1u] - ly;
                            const float oz = dz + pts[idx + 2u] - lz;
                            const float dSq = ox * ox + oy * oy + oz * oz;
                            if (dSq < minDistSq)
                                minDistSq = dSq;
                        }
                    }
                }

                const float dist = std::sqrt(minDistSq);
                const float inv = 1.0f - std::min(1.0f, dist * 1.04f);
                out[yzOff + x] = Math::SmoothStep(0.0f, 1.0f, inv);
            }
        }
    }
    return out;
}

float SamplePeriodicValue3D(float x, float y, float z, uint32_t period, const std::vector<float>& grid)
{
    const float fx = Wrap01(x) * static_cast<float>(period);
    const float fy = Wrap01(y) * static_cast<float>(period);
    const float fz = Wrap01(z) * static_cast<float>(period);
    const uint32_t x0 = static_cast<uint32_t>(std::floor(fx)) % period;
    const uint32_t y0 = static_cast<uint32_t>(std::floor(fy)) % period;
    const uint32_t z0 = static_cast<uint32_t>(std::floor(fz)) % period;
    const uint32_t x1 = (x0 + 1u) % period;
    const uint32_t y1 = (y0 + 1u) % period;
    const uint32_t z1 = (z0 + 1u) % period;

    const float tx = fx - std::floor(fx);
    const float ty = fy - std::floor(fy);
    const float tz = fz - std::floor(fz);
    const float sx = Math::SmoothStep(0.0f, 1.0f, tx);
    const float sy = Math::SmoothStep(0.0f, 1.0f, ty);
    const float sz = Math::SmoothStep(0.0f, 1.0f, tz);

    const uint32_t p2 = period * period;
    const float c000 = grid[z0 * p2 + y0 * period + x0];
    const float c100 = grid[z0 * p2 + y0 * period + x1];
    const float c010 = grid[z0 * p2 + y1 * period + x0];
    const float c110 = grid[z0 * p2 + y1 * period + x1];
    const float c001 = grid[z1 * p2 + y0 * period + x0];
    const float c101 = grid[z1 * p2 + y0 * period + x1];
    const float c011 = grid[z1 * p2 + y1 * period + x0];
    const float c111 = grid[z1 * p2 + y1 * period + x1];

    const float c00 = Math::Lerp(c000, c100, sx);
    const float c10 = Math::Lerp(c010, c110, sx);
    const float c01 = Math::Lerp(c001, c101, sx);
    const float c11 = Math::Lerp(c011, c111, sx);
    const float c0 = Math::Lerp(c00, c10, sy);
    const float c1 = Math::Lerp(c01, c11, sy);
    return Math::Lerp(c0, c1, sz);
}

float TrilinearSample3D(const std::vector<float>& field, uint32_t size, float u, float v, float w)
{
    const float fx = Wrap01(u) * static_cast<float>(size);
    const float fy = Wrap01(v) * static_cast<float>(size);
    const float fz = Wrap01(w) * static_cast<float>(size);
    const uint32_t x0 = static_cast<uint32_t>(std::floor(fx)) % size;
    const uint32_t y0 = static_cast<uint32_t>(std::floor(fy)) % size;
    const uint32_t z0 = static_cast<uint32_t>(std::floor(fz)) % size;
    const uint32_t x1 = (x0 + 1u) % size;
    const uint32_t y1 = (y0 + 1u) % size;
    const uint32_t z1 = (z0 + 1u) % size;

    const float tx = fx - std::floor(fx);
    const float ty = fy - std::floor(fy);
    const float tz = fz - std::floor(fz);

    const uint32_t s2 = size * size;
    const float c000 = field[z0 * s2 + y0 * size + x0];
    const float c100 = field[z0 * s2 + y0 * size + x1];
    const float c010 = field[z0 * s2 + y1 * size + x0];
    const float c110 = field[z0 * s2 + y1 * size + x1];
    const float c001 = field[z1 * s2 + y0 * size + x0];
    const float c101 = field[z1 * s2 + y0 * size + x1];
    const float c011 = field[z1 * s2 + y1 * size + x0];
    const float c111 = field[z1 * s2 + y1 * size + x1];

    const float c00 = Math::Lerp(c000, c100, tx);
    const float c10 = Math::Lerp(c010, c110, tx);
    const float c01 = Math::Lerp(c001, c101, tx);
    const float c11 = Math::Lerp(c011, c111, tx);
    const float c0 = Math::Lerp(c00, c10, ty);
    const float c1 = Math::Lerp(c01, c11, ty);
    return Math::Lerp(c0, c1, tz);
}

float SamplePeriodicValue2D(float u, float v, uint32_t period, const std::vector<float>& grid)
{
    const float fx = Wrap01(u) * static_cast<float>(period);
    const float fy = Wrap01(v) * static_cast<float>(period);
    const uint32_t x0 = static_cast<uint32_t>(std::floor(fx)) % period;
    const uint32_t y0 = static_cast<uint32_t>(std::floor(fy)) % period;
    const uint32_t x1 = (x0 + 1u) % period;
    const uint32_t y1 = (y0 + 1u) % period;
    const float tx = fx - std::floor(fx);
    const float ty = fy - std::floor(fy);
    const float sx = Math::SmoothStep(0.0f, 1.0f, tx);
    const float sy = Math::SmoothStep(0.0f, 1.0f, ty);

    const float c00 = grid[y0 * period + x0];
    const float c10 = grid[y0 * period + x1];
    const float c01 = grid[y1 * period + x0];
    const float c11 = grid[y1 * period + x1];
    const float c0 = Math::Lerp(c00, c10, sx);
    const float c1 = Math::Lerp(c01, c11, sx);
    return Math::Lerp(c0, c1, sy);
}

std::vector<float> BuildPeriodicGrid2D(uint32_t period, uint32_t seed)
{
    Mulberry32 rng(seed);
    std::vector<float> grid(static_cast<size_t>(period) * period);
    for (float& v : grid)
        v = rng.Next();
    return grid;
}

std::vector<uint8_t> BuildShapeNoiseBytes()
{
    constexpr uint32_t N = kTailfinShapeNoiseSize;
    constexpr uint32_t lowGrid = 32u;
    constexpr uint32_t hiGrid = 48u;

    const auto w4Grid = SamplePeriodicWorley3DGrid(lowGrid, 4u, BuildWorleyPoints3D(4u, 1337u));
    const auto w6Grid = SamplePeriodicWorley3DGrid(lowGrid, 6u, BuildWorleyPoints3D(6u, 4219u));
    const auto w11Grid = SamplePeriodicWorley3DGrid(hiGrid, 11u, BuildWorleyPoints3D(11u, 7919u));
    const auto w18Grid = SamplePeriodicWorley3DGrid(hiGrid, 18u, BuildWorleyPoints3D(18u, 15485u));

    Mulberry32 rng(99173u);
    std::vector<float> val4(4u * 4u * 4u);
    for (float& v : val4) v = rng.Next();
    std::vector<float> val8(8u * 8u * 8u);
    for (float& v : val8) v = rng.Next();
    std::vector<float> val16(16u * 16u * 16u);
    for (float& v : val16) v = rng.Next();

    std::vector<uint8_t> data(static_cast<size_t>(N) * N * N * 4u);
    const float invN = 1.0f / static_cast<float>(N);

    for (uint32_t z = 0; z < N; ++z)
    {
        const float w = static_cast<float>(z) * invN;
        const size_t zBase = static_cast<size_t>(z) * N * N;
        for (uint32_t y = 0; y < N; ++y)
        {
            const float v = static_cast<float>(y) * invN;
            const size_t yzBase = zBase + static_cast<size_t>(y) * N;
            for (uint32_t x = 0; x < N; ++x)
            {
                const float u = static_cast<float>(x) * invN;
                const size_t voxelIdx = yzBase + x;

                const float pFbm =
                    SamplePeriodicValue3D(u, v, w, 4u, val4) * 0.54f +
                    SamplePeriodicValue3D(u + 0.37f, v + 0.19f, w + 0.61f, 8u, val8) * 0.3f +
                    SamplePeriodicValue3D(u + 0.71f, v + 0.43f, w + 0.29f, 16u, val16) * 0.16f;

                const float w4 = TrilinearSample3D(w4Grid, lowGrid, u, v, w);
                const float w6 = TrilinearSample3D(w6Grid, lowGrid, u, v, w);
                const float w11 = TrilinearSample3D(w11Grid, hiGrid, u, v, w);
                const float w18 = TrilinearSample3D(w18Grid, hiGrid, u, v, w);

                const float worleyMacro = w4 * 0.6f + w6 * 0.4f;
                const float lowBound = (1.0f - worleyMacro) * 0.72f;
                const float perlinWorley = Math::Clamp01((pFbm - lowBound) / (1.0f - lowBound + 1e-4f));
                const float baseShape = Math::Clamp01(perlinWorley * 0.62f + worleyMacro * 0.38f);

                const size_t outIdx = voxelIdx * 4u;
                data[outIdx + 0u] = FloatToByte(baseShape);
                data[outIdx + 1u] = FloatToByte(w6);
                data[outIdx + 2u] = FloatToByte(w11);
                data[outIdx + 3u] = FloatToByte(w18);
            }
        }
    }
    return data;
}

std::vector<uint8_t> BuildDetailNoiseBytes()
{
    constexpr uint32_t N = kTailfinDetailNoiseSize;
    constexpr uint32_t lowGrid = 32u;
    constexpr uint32_t hiGrid = 48u;

    const auto d5Grid = SamplePeriodicWorley3DGrid(lowGrid, 5u, BuildWorleyPoints3D(5u, 21013u));
    const auto d10Grid = SamplePeriodicWorley3DGrid(hiGrid, 10u, BuildWorleyPoints3D(10u, 37199u));
    const auto d18Grid = SamplePeriodicWorley3DGrid(hiGrid, 18u, BuildWorleyPoints3D(18u, 54881u));

    Mulberry32 rng(61333u);
    std::vector<float> val8(8u * 8u * 8u);
    for (float& v : val8) v = rng.Next();
    std::vector<float> val16(16u * 16u * 16u);
    for (float& v : val16) v = rng.Next();

    const size_t total = static_cast<size_t>(N) * N * N;
    std::vector<float> billows(total);
    std::vector<float> potential(total);
    const float invN = 1.0f / static_cast<float>(N);

    for (uint32_t z = 0; z < N; ++z)
    {
        const float w = static_cast<float>(z) * invN;
        const size_t zBase = static_cast<size_t>(z) * N * N;
        for (uint32_t y = 0; y < N; ++y)
        {
            const float v = static_cast<float>(y) * invN;
            const size_t yzBase = zBase + static_cast<size_t>(y) * N;
            for (uint32_t x = 0; x < N; ++x)
            {
                const float u = static_cast<float>(x) * invN;
                const size_t i = yzBase + x;
                const float r = TrilinearSample3D(d5Grid, lowGrid, u, v, w);
                const float g = TrilinearSample3D(d10Grid, hiGrid, u, v, w);
                const float b = TrilinearSample3D(d18Grid, hiGrid, u, v, w);
                const float wisp =
                    SamplePeriodicValue3D(u, v, w, 8u, val8) * 0.56f +
                    SamplePeriodicValue3D(u, v, w, 16u, val16) * 0.44f;
                potential[i] = wisp;
                billows[i] = r * 0.61f + g * 0.32f + b * 0.21f + (wisp - 0.5f) * 0.38f;
            }
        }
    }

    auto at = [&](int32_t x, int32_t y, int32_t z) -> float
    {
        const uint32_t mask = N - 1u;
        const uint32_t ux = static_cast<uint32_t>(x) & mask;
        const uint32_t uy = static_cast<uint32_t>(y) & mask;
        const uint32_t uz = static_cast<uint32_t>(z) & mask;
        return potential[(static_cast<size_t>(uz) * N + uy) * N + ux];
    };

    std::vector<uint8_t> data(total * 4u);
    for (int32_t z = 0; z < static_cast<int32_t>(N); ++z)
    {
        for (int32_t y = 0; y < static_cast<int32_t>(N); ++y)
        {
            for (int32_t x = 0; x < static_cast<int32_t>(N); ++x)
            {
                const float curlX =
                    at(x, y + 1, z) - at(x, y - 1, z) - at(x + 15, y + 31, z + 8) + at(x + 15, y + 31, z + 6);
                const float curlY =
                    at(x + 34, y + 9, z + 26) - at(x + 34, y + 9, z + 24) - at(x + 1, y, z) + at(x - 1, y, z);
                const float curlZ =
                    at(x + 16, y + 31, z + 7) - at(x + 14, y + 31, z + 7) - at(x + 34, y + 10, z + 25) +
                    at(x + 34, y + 8, z + 25);
                const size_t base = ((static_cast<size_t>(z) * N + static_cast<size_t>(y)) * N + static_cast<size_t>(x)) * 4u;
                const float warped = TrilinearSample3D(
                    billows,
                    N,
                    1.0f + (static_cast<float>(x) + 1.45f * curlX) * invN,
                    1.0f + (static_cast<float>(y) + 1.45f * curlY) * invN,
                    1.0f + (static_cast<float>(z) + 1.45f * curlZ) * invN);
                data[base + 0u] = FloatToByte(warped);
                data[base + 1u] = FloatToByte(0.5f + curlX * 1.15f);
                data[base + 2u] = FloatToByte(0.5f + curlY * 1.15f);
                data[base + 3u] = FloatToByte(0.5f + curlZ * 1.15f);
            }
        }
    }
    return data;
}

std::vector<uint8_t> BuildWeatherMapBytes()
{
    constexpr uint32_t S = kTailfinWeatherMapSize;
    std::vector<uint8_t> bytes(static_cast<size_t>(S) * S * 4u);

    const auto g2 = BuildPeriodicGrid2D(2u, 1777u);
    const auto g3 = BuildPeriodicGrid2D(3u, 2411u);
    const auto g4 = BuildPeriodicGrid2D(4u, 3011u);
    const auto g8 = BuildPeriodicGrid2D(8u, 5023u);
    const auto g16 = BuildPeriodicGrid2D(16u, 8017u);
    const auto g32 = BuildPeriodicGrid2D(32u, 12041u);
    const auto gTower = BuildPeriodicGrid2D(5u, 20021u);
    const auto gTop = BuildPeriodicGrid2D(7u, 31019u);

    const float invS = 1.0f / static_cast<float>(S);
    for (uint32_t y = 0; y < S; ++y)
    {
        const float v = static_cast<float>(y) * invS;
        const size_t rowBase = static_cast<size_t>(y) * S;
        for (uint32_t x = 0; x < S; ++x)
        {
            const float u = static_cast<float>(x) * invS;

            const float warpU =
                (SamplePeriodicValue2D(u, v, 2u, g2) - 0.5f) * 0.15f +
                (SamplePeriodicValue2D(u + 0.13f, v + 0.41f, 4u, g4) - 0.5f) * 0.095f;
            const float warpV =
                (SamplePeriodicValue2D(u + 0.37f, v + 0.19f, 2u, g2) - 0.5f) * 0.15f +
                (SamplePeriodicValue2D(u + 0.59f, v + 0.07f, 4u, g4) - 0.5f) * 0.095f;
            const float wu = u + warpU;
            const float wv = v + warpV;

            const float n2 = SamplePeriodicValue2D(wu, wv, 2u, g2);
            const float n3 = SamplePeriodicValue2D(wu + 0.23f, wv + 0.61f, 3u, g3);
            const float n4 = SamplePeriodicValue2D(wu + 0.41f, wv + 0.17f, 4u, g4);
            const float n8 = SamplePeriodicValue2D(wu + 0.67f, wv + 0.53f, 8u, g8);
            const float n16 = SamplePeriodicValue2D(wu + 0.19f, wv + 0.83f, 16u, g16);
            const float n32 = SamplePeriodicValue2D(wu + 0.73f, wv + 0.37f, 32u, g32);

            const float synopticFront = n2 * 0.52f + n3 * 0.48f;
            const float dryBreakMask = Math::SmoothStep(0.26f, 0.64f, synopticFront);
            const float clusterField = n4 * 0.5f + n8 * 0.34f + n16 * 0.16f;

            const float rawCov = clusterField * (0.38f + 0.62f * dryBreakMask) + synopticFront * 0.25f;
            const float cov = Math::Clamp01((rawCov - 0.17f) / 0.54f);

            const float towerNoise =
                SamplePeriodicValue2D(wu, wv, 5u, gTower) * 0.56f +
                SamplePeriodicValue2D(wu + 0.19f, wv + 0.31f, 16u, g16) * 0.28f +
                dryBreakMask * 0.16f;
            const float tower = Math::Clamp01((towerNoise - 0.28f) / 0.48f);

            const float topRaw =
                SamplePeriodicValue2D(wu, wv, 7u, gTop) * 0.42f + tower * 0.42f + dryBreakMask * 0.16f;
            const float topHeight = 0.24f + 0.76f * std::pow(Math::Clamp01(topRaw), 1.28f);
            const float fineMod = 0.5f + 0.5f * (n8 * 0.32f + n16 * 0.42f + n32 * 0.26f);

            const size_t idx = (rowBase + x) * 4u;
            bytes[idx + 0u] = FloatToByte(cov);
            bytes[idx + 1u] = FloatToByte(tower);
            bytes[idx + 2u] = FloatToByte(topHeight);
            bytes[idx + 3u] = FloatToByte(fineMod);
        }
    }
    return bytes;
}

std::vector<uint8_t> BuildBlueNoiseBytes()
{
    constexpr uint32_t kSideBits = 6u;
    constexpr uint32_t kSide = kTailfinBlueNoiseSize;
    constexpr uint32_t kMask = kSide - 1u;
    constexpr uint32_t kCount = kSide * kSide;
    constexpr int32_t kRadius = 5;

    std::vector<float> energy(kCount, 0.0f);
    std::vector<uint8_t> occupied(kCount, 0u);
    std::vector<uint16_t> ranks(kCount, 0u);
    std::array<float, 2 * kRadius + 1> kernel{};
    for (int32_t i = 0; i <= 2 * kRadius; ++i)
    {
        const float d = static_cast<float>(i - kRadius) / 1.55f;
        kernel[static_cast<size_t>(i)] = std::exp(-0.5f * d * d);
    }

    auto toggle = [&](uint32_t index, uint8_t value)
    {
        occupied[index] = value;
        const int32_t x = static_cast<int32_t>(index & kMask);
        const int32_t y = static_cast<int32_t>(index >> kSideBits);
        const float signScale = static_cast<float>(static_cast<int32_t>(value) * 2 - 1);
        for (int32_t dy = -kRadius; dy <= kRadius; ++dy)
        {
            const uint32_t row = (static_cast<uint32_t>(y + dy) & kMask) * kSide;
            const float scale = signScale * kernel[static_cast<size_t>(dy + kRadius)];
            for (int32_t dx = -kRadius; dx <= kRadius; ++dx)
            {
                const uint32_t p = row + (static_cast<uint32_t>(x + dx) & kMask);
                energy[p] += scale * kernel[static_cast<size_t>(dx + kRadius)];
            }
        }
    };

    auto peak = [&](uint8_t value) -> uint32_t
    {
        float best = -std::numeric_limits<float>::infinity();
        uint32_t index = 0u;
        const float sign = static_cast<float>(static_cast<int32_t>(value) * 2 - 1);
        for (uint32_t p = 0; p < kCount; ++p)
        {
            if (occupied[p] == value && energy[p] * sign > best)
            {
                best = energy[p] * sign;
                index = p;
            }
        }
        return index;
    };

    uint32_t seed = 73u;
    uint32_t count = 0u;
    constexpr uint32_t kInitial = kCount >> 3u;
    while (count < kInitial)
    {
        const uint32_t h = Hashing::PcgHash32(++seed);
        const uint32_t index = h >> (32u - 2u * kSideBits);
        if (!occupied[index])
        {
            toggle(index, 1u);
            ++count;
        }
    }
    for (uint32_t i = 0; i < kInitial; ++i)
    {
        const uint32_t a = peak(1u);
        toggle(a, 0u);
        const uint32_t b = peak(0u);
        toggle(b, 1u);
        if (a == b)
            break;
    }
    const std::vector<uint8_t> initialMask = occupied;
    for (int32_t i = static_cast<int32_t>(kInitial) - 1; i >= 0; --i)
    {
        const uint32_t index = peak(1u);
        ranks[index] = static_cast<uint16_t>(i);
        toggle(index, 0u);
    }
    std::fill(energy.begin(), energy.end(), 0.0f);
    for (uint32_t i = 0; i < kCount; ++i)
    {
        if (initialMask[i])
            toggle(i, 1u);
    }
    for (uint32_t i = kInitial; i < kCount; ++i)
    {
        const uint32_t index = peak(0u);
        ranks[index] = static_cast<uint16_t>(i);
        toggle(index, 1u);
    }

    auto at = [&](int32_t x, int32_t y) -> uint8_t
    {
        const uint32_t ux = static_cast<uint32_t>(x) & kMask;
        const uint32_t uy = static_cast<uint32_t>(y) & kMask;
        return static_cast<uint8_t>(ranks[uy * kSide + ux] >> (2u * kSideBits - 8u));
    };

    std::vector<uint8_t> data(kCount * 4u);
    for (int32_t y = 0; y < static_cast<int32_t>(kSide); ++y)
    {
        for (int32_t x = 0; x < static_cast<int32_t>(kSide); ++x)
        {
            const size_t i = (static_cast<size_t>(y) * kSide + static_cast<size_t>(x)) * 4u;
            data[i + 0u] = at(x, y);
            data[i + 1u] = at(31 - y, x + 18);
            data[i + 2u] = at(x + 13, 47 - y);
            data[i + 3u] = at(y + 23, 8 - x);
        }
    }
    return data;
}

} // namespace

const std::vector<uint8_t>& GetTailfinShapeNoise3D()
{
    static const std::vector<uint8_t> s_Data = BuildShapeNoiseBytes();
    return s_Data;
}

const std::vector<uint8_t>& GetTailfinDetailNoise3D()
{
    static const std::vector<uint8_t> s_Data = BuildDetailNoiseBytes();
    return s_Data;
}

const std::vector<uint8_t>& GetTailfinWeatherMap2D()
{
    static const std::vector<uint8_t> s_Data = BuildWeatherMapBytes();
    return s_Data;
}

const std::vector<uint8_t>& GetTailfinBlueNoise2D()
{
    static const std::vector<uint8_t> s_Data = BuildBlueNoiseBytes();
    return s_Data;
}

bool TailfinCloudNoisePreparation::IsReadyOrRequest(JobSystem::WorkStealingThreadPool& pool)
{
    // Only the requesters touch this handle. A canceled build can be retried after pool shutdown.
    std::unique_lock lock(m_Mutex, std::try_to_lock);
    if (!lock.owns_lock() || !m_Build.IsDone())
        return false;
    if (m_Build.IsCompleted())
        return true;

    // Populate the same immutable caches used by synchronous uploads. This job may outlive
    // the requesting view, its render graph, and even its device.
    m_Build = pool.Submit([] {
        (void)GetTailfinShapeNoise3D();
        (void)GetTailfinDetailNoise3D();
        (void)GetTailfinWeatherMap2D();
        (void)GetTailfinBlueNoise2D();
    }, JobSystem::JobPriority::Background);
    return false;
}

void GetTailfinCloudSubpixel(uint32_t frameIndex, float& outX, float& outY)
{
    static constexpr int32_t kSubpixel[8][2] = {
        {1, -3},
        {-1, 3},
        {5, 1},
        {-3, -5},
        {-5, 5},
        {-7, -1},
        {3, 7},
        {7, -7},
    };
    const uint32_t idx = frameIndex & 7u;
    outX = static_cast<float>(kSubpixel[idx][0]) / 16.0f;
    outY = static_cast<float>(kSubpixel[idx][1]) / 16.0f;
}

void UpdateTailfinSkyPalette(TailfinSkyPalette& out,
                             float sunElevationDeg,
                             float altitudeMeters,
                             float overcastMix,
                             float stormDarkening,
                             float sunIntensityScale,
                             float hemiIntensityScale)
{
    static constexpr float kRadToDeg = 180.0f / 3.14159265359f;

    const ColorLinear nightZenith = HexToLinearColor(0x080e1eu);
    const ColorLinear nightSky = HexToLinearColor(0x13213au);
    const ColorLinear nightLimb = HexToLinearColor(0x25334du);
    const ColorLinear nightBounce = HexToLinearColor(0x141926u);
    const ColorLinear twilightZenith = HexToLinearColor(0x182541u);
    const ColorLinear twilightMid = HexToLinearColor(0x445888u);
    const ColorLinear twilightHorizon = HexToLinearColor(0x896b79u);
    const ColorLinear twilightWarm = HexToLinearColor(0xf77543u);

    const ColorLinear cDawnZenith = HexToLinearColor(0x1b2b51u);
    const ColorLinear cGoldenZenith = HexToLinearColor(0x244675u);
    const ColorLinear cNoonZenith = HexToLinearColor(0x234c86u);
    const ColorLinear cStratosphereZenith = HexToLinearColor(0x102746u);
    const ColorLinear cStormZenith = HexToLinearColor(0x131c2bu);

    const ColorLinear cDawnMid = HexToLinearColor(0x54658cu);
    const ColorLinear cGoldenMid = HexToLinearColor(0x39699eu);
    const ColorLinear cNoonMid = HexToLinearColor(0x3578b4u);
    const ColorLinear cStormMid = HexToLinearColor(0x233144u);

    const ColorLinear cDawnHoriz = HexToLinearColor(0xab877du);
    const ColorLinear cGoldenHoriz = HexToLinearColor(0x89aacdu);
    const ColorLinear cNoonHoriz = HexToLinearColor(0x9ac2e6u);
    const ColorLinear cStormHoriz = HexToLinearColor(0x4d5f73u);

    const ColorLinear cDawnWarm = HexToLinearColor(0xffa053u);
    const ColorLinear cGoldenWarm = HexToLinearColor(0xffca84u);
    const ColorLinear cNoonWarm = HexToLinearColor(0xe8f3fcu);
    const ColorLinear cStormWarm = HexToLinearColor(0x667789u);

    const ColorLinear cDawnSun = HexToLinearColor(0xffab60u);
    const ColorLinear cGoldenSun = HexToLinearColor(0xffdb9du);
    const ColorLinear cNoonSun = HexToLinearColor(0xfff8edu);
    const ColorLinear cStormSun = HexToLinearColor(0xb0c3d8u);

    const ColorLinear cTopAmbGolden = HexToLinearColor(0x739ccdu);
    const ColorLinear cTopAmbNoon = HexToLinearColor(0x83abd2u);
    const ColorLinear cTopAmbStorm = HexToLinearColor(0x3e5066u);

    const ColorLinear cBaseAmbGolden = HexToLinearColor(0x405372u);
    const ColorLinear cBaseAmbNoon = HexToLinearColor(0x516b8cu);
    const ColorLinear cBaseAmbStorm = HexToLinearColor(0x131b28u);

    const ColorLinear cGroundClear = HexToLinearColor(0x455652u);
    const ColorLinear cGroundGolden = HexToLinearColor(0x5f584du);
    const ColorLinear cGroundStorm = HexToLinearColor(0x151d26u);

    const ColorLinear diffuseGrey = HexToLinearColor(0x8e9caau);
    const ColorLinear horizonGrey = HexToLinearColor(0xafbac0u);
    const ColorLinear cloudGrey = HexToLinearColor(0x98a7b2u);
    const ColorLinear forestBounce = HexToLinearColor(0x596567u);

    const float altClamped = std::max(0.0f, altitudeMeters);
    const float dip = std::acos(std::clamp(static_cast<float>(kTailfinEarthRadiusM / (kTailfinEarthRadiusM + altClamped)),
                                           -1.0f, 1.0f)) *
                      kRadToDeg;
    const float el = sunElevationDeg;
    const float solarDisc = Math::SmoothStep(-0.4f, 0.8f, el + dip);
    const float airMass = Math::SmoothStep(-0.5f, 6.0f, el + dip);
    const float twilight = Math::SmoothStep(-10.5f, -3.0f, el);
    const float day = Math::SmoothStep(-3.0f, 5.0f, el);
    const float goldenT = Math::SmoothStep(2.0f, 16.0f, el);
    const float noonT = Math::SmoothStep(16.0f, 48.0f, el);

    const float highAltT = Math::Clamp01((altClamped - 2500.0f) / 9500.0f);
    const float altRayleighScale = std::exp(-altClamped / 14500.0f);
    const float stormBlend = std::clamp(overcastMix * 0.65f + stormDarkening * 0.55f, 0.0f, 0.96f);

    out.ZenithColor = ScaleColor(
        LerpColor(LerpColor(LerpColor(LerpColor(cDawnZenith, cGoldenZenith, goldenT), cNoonZenith, noonT),
                            cStratosphereZenith, highAltT * 0.88f),
                  cStormZenith, stormBlend),
        (1.0f + (0.72f - 1.0f) * highAltT) * (0.84f + 0.16f * altRayleighScale) * (1.0f - stormDarkening * 0.44f));

    out.MidSkyColor = ScaleColor(
        LerpColor(LerpColor(LerpColor(cDawnMid, cGoldenMid, goldenT), cNoonMid, noonT), cStormMid, stormBlend),
        (1.0f + (0.78f - 1.0f) * highAltT) * (1.0f - stormDarkening * 0.4f));

    out.HorizonColor = ScaleColor(
        LerpColor(LerpColor(LerpColor(cDawnHoriz, cGoldenHoriz, goldenT), cNoonHoriz, noonT), cStormHoriz, stormBlend),
        1.0f - stormDarkening * 0.42f);

    out.HorizonWarmColor = ScaleColor(
        LerpColor(LerpColor(LerpColor(cDawnWarm, cGoldenWarm, goldenT), cNoonWarm, noonT), cStormWarm, stormBlend),
        1.0f - stormDarkening * 0.46f);

    out.SunColor = LerpColor(LerpColor(LerpColor(cDawnSun, cGoldenSun, goldenT), cNoonSun, noonT),
                             cStormSun, stormBlend * 0.82f);

    out.CloudTopAmbient = ScaleColor(
        LerpColor(LerpColor(cTopAmbGolden, cTopAmbNoon, noonT), cTopAmbStorm, stormBlend),
        1.0f - stormDarkening * 0.34f);

    out.CloudBaseAmbient = ScaleColor(
        LerpColor(LerpColor(cBaseAmbGolden, cBaseAmbNoon, noonT), cBaseAmbStorm, stormBlend),
        1.0f - stormDarkening * 0.48f);

    out.GroundBounceColor = LerpColor(LerpColor(cGroundGolden, cGroundClear, noonT), cGroundStorm, stormBlend);

    const float ceiling = Math::SmoothStep(0.22f, 0.88f, overcastMix);
    const float diffuse = ceiling * (1.0f - stormDarkening * 0.51f);
    const float greyLight = diffuse * (0.4f + 0.6f * Math::SmoothStep(-3.0f, 20.0f, el));

    out.ZenithColor = LerpColor(out.ZenithColor, diffuseGrey, greyLight * 0.82f);
    out.MidSkyColor = LerpColor(out.MidSkyColor, diffuseGrey, greyLight * 0.91f);
    out.HorizonColor = LerpColor(out.HorizonColor, horizonGrey, greyLight * 0.9f);
    out.HorizonWarmColor = LerpColor(out.HorizonWarmColor, horizonGrey, greyLight * 0.82f);
    out.CloudBaseAmbient = LerpColor(out.CloudBaseAmbient, cloudGrey, diffuse * 0.94f);
    out.CloudTopAmbient = LerpColor(out.CloudTopAmbient, horizonGrey, diffuse * 0.91f);
    out.GroundBounceColor = LerpColor(out.GroundBounceColor, forestBounce, diffuse);

    const float daylight = 0.086f + twilight * 0.136f + day * 0.68f;
    const float sunTransmission = solarDisc * (0.24f + 0.76f * airMass);
    out.SunColor = ScaleColor(out.SunColor, sunTransmission);
    out.ZenithColor = LerpColor(LerpColor(out.ZenithColor, twilightZenith, 1.0f - day), nightZenith, 1.0f - twilight);
    out.MidSkyColor = LerpColor(LerpColor(out.MidSkyColor, twilightMid, 1.0f - day), nightSky, 1.0f - twilight);
    out.HorizonColor = LerpColor(LerpColor(out.HorizonColor, twilightHorizon, 1.0f - day), nightLimb, 1.0f - twilight);
    out.HorizonWarmColor = LerpColor(LerpColor(out.HorizonWarmColor, twilightWarm, 1.0f - day), nightLimb, 1.0f - twilight);

    const float grey = stormBlend * (1.0f - day);
    out.HorizonWarmColor = LerpColor(out.HorizonWarmColor, out.MidSkyColor, grey * 0.88f);
    out.HorizonColor = LerpColor(out.HorizonColor, out.MidSkyColor, grey * 0.68f);

    out.CloudTopAmbient = LerpColor(ScaleColor(out.CloudTopAmbient, daylight), nightSky, (1.0f - twilight) * 0.43f);
    out.CloudBaseAmbient = LerpColor(ScaleColor(out.CloudBaseAmbient, daylight), nightBounce, (1.0f - twilight) * 0.38f);
    out.GroundBounceColor = LerpColor(ScaleColor(out.GroundBounceColor, daylight), nightBounce, (1.0f - twilight) * 0.62f);

    const float elIntensity = 2.35f + (4.05f - 2.35f) * (goldenT * 0.55f + noonT * 0.45f);
    out.SunLightIntensity = elIntensity * sunIntensityScale;
    out.HemiIntensity = (0.76f + (1.12f - 0.76f) * (goldenT * 0.5f + noonT * 0.5f)) * hemiIntensityScale;
}

} // namespace GameEngine::Engine::Renderer
