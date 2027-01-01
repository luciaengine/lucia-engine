#pragma once
// Adapted from xikhar/shadeland core/math.js and world/island.js (MIT, Shikhar 2026).
// See ../Licenses/LICENSE.txt.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace GameEngine::Shadeland::World
{
using Field = std::vector<float>;
constexpr double Tau = 2 * std::numbers::pi;
inline double clamp(double x, double a = 0, double b = 1)
{
    return std::clamp(x, a, b);
}
inline double lerp(double a, double b, double t)
{
    return a + (b - a) * t;
}
inline double smoothstep(double a, double b, double x)
{
    double t = clamp((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}
inline double sq(double x)
{
    return x * x;
}
inline double cube(double x)
{
    return x * x * x;
}
struct Random
{
    uint32_t State;
    double operator()()
    {
        uint32_t t = State += 0x6d2b79f5u;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return (t ^ (t >> 14)) / 4294967296.;
    }
};
inline double hash2(int x, int y, uint32_t seed = 0)
{
    uint32_t h = x * 374761393u + y * 668265263u + seed * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (h ^ (h >> 16)) / 4294967296.;
}
struct Gradients
{
    int P[512];
    float X[256], Z[256];
    Gradients()
    {
        for (int i = 0; i < 256; i++)
        {
            P[i] = i;
            X[i] = static_cast<float>(1.5 * std::cos(i * Tau / 256));
            Z[i] = static_cast<float>(1.5 * std::sin(i * Tau / 256));
        }
        for (int i = 255; i > 0; i--)
            std::swap(P[i], P[int(hash2(i, 5, 11) * (i + 1))]);
        std::copy_n(P, 256, P + 256);
    }
};
inline double fade(double x)
{
    return x * x * x * (x * (x * 6 - 15) + 10);
}
inline double noise(double x, double z, uint32_t seed = 0)
{
    static const Gradients g;
    const auto& p = g.P;
    const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(z));
    const double u = x - i, v = z - j;
    const int s = p[seed & 255] + int(seed >> 8), a = p[(i + s) & 255], b = p[(i + 1 + s) & 255], k = (j + s * 7) & 255, l = (k + 1) & 255;
    auto dot = [&](int t, double dx, double dz)
    { return g.X[t] * dx + g.Z[t] * dz; };
    return lerp(lerp(dot(p[a + k], u, v), dot(p[b + k], u - 1, v), fade(u)), lerp(dot(p[a + l], u, v - 1), dot(p[b + l], u - 1, v - 1), fade(u)), fade(v));
}
inline double noise2(double x, double z, uint32_t seed)
{
    const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(z));
    double u = x - i, v = z - j;
    auto dot = [&](int a, int b)
    {double t=hash2(i+a,j+b,seed)*Tau;return std::cos(t)*(u-a)+std::sin(t)*(v-b); };
    return 1.5 * lerp(lerp(dot(0, 0), dot(1, 0), fade(u)), lerp(dot(0, 1), dot(1, 1), fade(u)), fade(v));
}
inline double fbm(double x, double z, int octaves, uint32_t seed)
{
    double sum = 0;
    for (int i = 0; i < octaves; i++, x = x * 2.03 + 11.3, z = z * 2.03 - 7.1)
        sum += noise(x, z, seed + i * 17) / (2 << i);
    return sum;
}
inline std::array<double, 2> crag(double x, double z)
{
    static const auto jitter = []
    {
        Field f(128 * 128 * 4);
        for (int i = 0; i < int(f.size()); i++)
        {
            double v = hash2(i / 4 % 128, i / 512, 31 + (i & 3));
            f[i] = static_cast<float>(i & 2 ? v : .1 + .8 * v);
        }
        return f;
    }();
    double u = x / 5.2, v = z / 5.2, near = 1e9, w = 0, a = 0, b = 0;
    int ix = static_cast<int>(std::floor(u)), iz = static_cast<int>(std::floor(v));
    for (int j = iz - 1; j <= iz + 1; j++)
        for (int i = ix - 1; i <= ix + 1; i++)
        {
            int c = ((j & 127) * 128 + (i & 127)) * 4;
            double d = std::sqrt(sq(i + double(jitter[c]) - u) + sq(j + double(jitter[c + 1]) - v)) * 5.2;
            if (d > near + 1.2)
                continue;
            if (d < near - 1.2)
                w = a = b = 0;
            near = std::min(near, d);
            double k = std::exp(-5 * d);
            w += k;
            a += k * jitter[c + 2];
            b += k * jitter[c + 3];
        }
    return {2 * a / w - 1, b / w};
}
inline void blur(Field& f, int w, int h, int r)
{
    Field tmp(w * h);
    auto line = [&](const Field& src, Field& dst, int o, int step, int n)
    {
        double sum = 0;
        for (int k = -r; k <= r; k++)
            sum += src[o + std::clamp(k, 0, n - 1) * step];
        for (int i = 0; i < n; i++)
        {
            dst[o + i * step] = static_cast<float>(sum / (2 * r + 1));
            sum += double(src[o + std::min(i + r + 1, n - 1) * step]) - src[o + std::max(i - r, 0) * step];
        }
    };
    for (int pass = 0; pass < 2; pass++)
    {
        for (int j = 0; j < h; j++)
            line(f, tmp, j * w, 1, w);
        for (int i = 0; i < w; i++)
            line(tmp, f, i, w, h);
    }
}
} // namespace GameEngine::Shadeland::World
