#include "GeoloNoise.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace GameEngine::GeoloJs
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;

uint32_t HashMixByte(uint32_t h, char c) noexcept
{
    return (h ^ static_cast<uint8_t>(c)) * 16777619u;
}

uint32_t HashMixString(uint32_t h, std::string_view s) noexcept
{
    for (char c : s)
        h = HashMixByte(h, c);
    return h;
}

float Fade(float t) noexcept
{
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

SeededStream::SeededStream(uint32_t seed, std::string_view id, std::string_view channel)
{
    uint32_t h = 2166136261u;
    const std::string seedStr = std::to_string(seed);
    h = HashMixString(h, "[");
    h = HashMixString(h, seedStr);
    h = HashMixString(h, ",\"");
    h = HashMixString(h, id);
    h = HashMixString(h, "\",\"");
    h = HashMixString(h, channel);
    h = HashMixString(h, "\"]");
    m_State = h;
}

float SeededStream::Next()
{
    m_State = m_State + 0x6d2b79f5u;
    uint32_t t = (m_State ^ (m_State >> 15u)) * (1u | m_State);
    t ^= t + ((t ^ (t >> 7u)) * (61u | t));
    return static_cast<float>(t ^ (t >> 14u)) / 4294967296.0f;
}

float SeededStream::Range(float lo, float hi)
{
    return lo + (hi - lo) * Next();
}

std::array<float, 3> SeededStream::RandomUnit()
{
    const float y = Next() * 2.0f - 1.0f;
    const float a = Next() * kTwoPi;
    const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
    return {r * std::cos(a), y, r * std::sin(a)};
}

RockNoise::RockNoise(int32_t seed, float offset, uint32_t zPrime)
    : m_Seed(seed == 0 ? 1u : static_cast<uint32_t>(seed))
    , m_Offset(offset)
    , m_ZPrime(zPrime)
{
}

float RockNoise::Hash3i(int32_t x, int32_t y, int32_t z) const noexcept
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                 static_cast<uint32_t>(y) * 668265263u +
                 static_cast<uint32_t>(z) * m_ZPrime +
                 m_Seed * 144665u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= h >> 16u;
    if (m_Offset == 0.0f)
        return static_cast<float>(static_cast<int32_t>(h)) / 4294967296.0f;
    return static_cast<float>(h) / 4294967296.0f;
}

float RockNoise::Value3(float x, float y, float z) const noexcept
{
    const int32_t ix = static_cast<int32_t>(std::floor(x));
    const int32_t iy = static_cast<int32_t>(std::floor(y));
    const int32_t iz = static_cast<int32_t>(std::floor(z));
    const float fx = Fade(x - static_cast<float>(ix));
    const float fy = Fade(y - static_cast<float>(iy));
    const float fz = Fade(z - static_cast<float>(iz));
    const int32_t jx = ix + 1;
    const int32_t jy = iy + 1;
    const int32_t jz = iz + 1;

    const float c000 = Hash3i(ix, iy, iz);
    const float c100 = Hash3i(jx, iy, iz);
    const float c010 = Hash3i(ix, jy, iz);
    const float c110 = Hash3i(jx, jy, iz);
    const float c001 = Hash3i(ix, iy, jz);
    const float c101 = Hash3i(jx, iy, jz);
    const float c011 = Hash3i(ix, jy, jz);
    const float c111 = Hash3i(jx, jy, jz);

    return MixF(
        MixF(MixF(c000, c100, fx), MixF(c010, c110, fx), fy),
        MixF(MixF(c001, c101, fx), MixF(c011, c111, fx), fy),
        fz);
}

float RockNoise::Value2(float x, float z) const noexcept
{
    return Value3(x, 77.7f, z);
}

float RockNoise::Fbm3(float x, float y, float z, int octaves, float lacunarity, float gain) const noexcept
{
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    float fx = x;
    float fy = y;
    float fz = z;
    for (int o = 0; o < octaves; ++o)
    {
        sum += (Value3(fx, fy, fz) - 0.5f) * 2.0f * amp;
        norm += amp;
        amp *= gain;
        fx = fx * lacunarity + 13.1f;
        fy = fy * lacunarity + 7.7f;
        fz = fz * lacunarity + 3.9f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

float RockNoise::Fbm2(float x, float z, int octaves) const noexcept
{
    return Fbm3(x, 31.7f, z, octaves);
}

WorleySample RockNoise::Worley2(float x, float z) const noexcept
{
    const int32_t ix = static_cast<int32_t>(std::floor(x));
    const int32_t iz = static_cast<int32_t>(std::floor(z));
    WorleySample out{};
    for (int32_t dz = -1; dz <= 1; ++dz)
    {
        for (int32_t dx = -1; dx <= 1; ++dx)
        {
            const int32_t cx = ix + dx;
            const int32_t cz = iz + dz;
            const float px = static_cast<float>(cx) + Hash3i(cx, 11, cz);
            const float pz = static_cast<float>(cz) + Hash3i(cx, 47, cz);
            const float d = std::hypot(px - x, pz - z);
            if (d < out.F1)
            {
                out.F2 = out.F1;
                out.F1 = d;
                out.Id = Hash3i(cx, 91, cz);
            }
            else if (d < out.F2)
            {
                out.F2 = d;
            }
        }
    }
    return out;
}

WorleySample RockNoise::Worley3(float x, float y, float z) const noexcept
{
    const int32_t ix = static_cast<int32_t>(std::floor(x));
    const int32_t iy = static_cast<int32_t>(std::floor(y));
    const int32_t iz = static_cast<int32_t>(std::floor(z));
    WorleySample out{};
    for (int32_t dz = -1; dz <= 1; ++dz)
    {
        for (int32_t dy = -1; dy <= 1; ++dy)
        {
            for (int32_t dx = -1; dx <= 1; ++dx)
            {
                const int32_t cx = ix + dx;
                const int32_t cy = iy + dy;
                const int32_t cz = iz + dz;
                const float px = static_cast<float>(cx) + Hash3i(cx, cy, cz);
                const float py = static_cast<float>(cy) + Hash3i(cx + 7, cy, cz);
                const float pz = static_cast<float>(cz) + Hash3i(cx, cy, cz + 7);
                const float ddx = px - x;
                const float ddy = py - y;
                const float ddz = pz - z;
                const float d = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
                if (d < out.F1)
                {
                    out.F2 = out.F1;
                    out.F1 = d;
                    out.Id = Hash3i(cx + 3, cy + 5, cz + 9);
                }
                else if (d < out.F2)
                {
                    out.F2 = d;
                }
            }
        }
    }
    return out;
}

float ClampF(float v, float lo, float hi) noexcept
{
    return std::max(lo, std::min(hi, v));
}

float MixF(float a, float b, float t) noexcept
{
    return a + (b - a) * t;
}

float Smoothstep(float edge0, float edge1, float x) noexcept
{
    const float t = ClampF((x - edge0) / std::max(1e-8f, edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float SmoothMin(float a, float b, float k) noexcept
{
    if (k <= 0.0f)
        return std::min(a, b);
    const float h = ClampF(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
    return MixF(b, a, h) - k * h * (1.0f - h);
}

float SmoothMax(float a, float b, float k) noexcept
{
    return -SmoothMin(-a, -b, k);
}

float PolygonSdf2D(const std::vector<std::array<float, 2>>& polygon, float x, float z) noexcept
{
    const std::size_t n = polygon.size();
    if (n == 0u)
        return std::numeric_limits<float>::infinity();

    float minDistSq = std::numeric_limits<float>::infinity();
    bool inside = false;
    for (std::size_t i = 0u, j = n - 1u; i < n; j = i++)
    {
        const auto& a = polygon[j];
        const auto& b = polygon[i];
        const float ex = b[0] - a[0];
        const float ez = b[1] - a[1];
        const float wx = x - a[0];
        const float wz = z - a[1];
        const float denom = ex * ex + ez * ez;
        const float t = ClampF((wx * ex + wz * ez) / (denom > 1e-12f ? denom : 1e-12f), 0.0f, 1.0f);
        const float px = wx - ex * t;
        const float pz = wz - ez * t;
        minDistSq = std::min(minDistSq, px * px + pz * pz);

        const bool crosses = ((b[1] > z) != (a[1] > z)) &&
                             (x < (a[0] - b[0]) * (z - b[1]) /
                                          ((std::fabs(a[1] - b[1]) > 1e-12f) ? (a[1] - b[1]) : 1e-12f) +
                                      b[0]);
        if (crosses)
            inside = !inside;
    }
    return (inside ? -1.0f : 1.0f) * std::sqrt(minDistSq);
}

} // namespace GameEngine::GeoloJs
