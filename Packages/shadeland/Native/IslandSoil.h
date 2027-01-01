#pragma once
// Adapted from xikhar/shadeland world/terrain.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandSculpt.h"
namespace GameEngine::Shadeland::World
{
struct Soil
{
    const Field& heights;
    const std::vector<uint8_t>& paint;
    double tide;
    static double sample(const Field& f, double x, double z)
    {
        double u = (x + 128) * 4 - .5, v = (z + 128) * 4 - .5;
        int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
        if (i < 0 || j < 0 || i >= 1023 || j >= 1023)
            return -9.5;
        auto p = f.data() + j * 1024 + i;
        return lerp(lerp(p[0], p[1], u - i), lerp(p[1024], p[1025], u - i), v - j);
    }
    double heightAt(double x, double z) const { return sample(heights, x, z); }
    double slopeAt(double x, double z, double e = .5) const { return std::hypot(heightAt(x + e, z) - heightAt(x - e, z), heightAt(x, z + e) - heightAt(x, z - e)) / (2 * e); }
    double smoothAt(double x, double z) const
    {
        double u = (x + 128) * 4 - .5, v = (z + 128) * 4 - .5;
        int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
        if (i < 1 || j < 1 || i >= 1022 || j >= 1022)
            return -9.5;
        auto spline = [](double t)
        {
            double a = cube(1 - t) / 6, b = (4 - 6 * t * t + 3 * cube(t)) / 6, d = cube(t) / 6;
            return std::array<double, 4>{a, b, 1 - a - b - d, d};
        };
        auto wx = spline(u - i), wz = spline(v - j);
        double h = 0;
        for (int k = 0; k < 4; k++)
        {
            const auto* row = heights.data() + (j - 1 + k) * 1024 + i - 1;
            h += wz[k] * (row[0] * wx[0] + row[1] * wx[1] + row[2] * wx[2] + row[3] * wx[3]);
        }
        return h;
    }
    double painted(double x, double z, int channel) const
    {
        double u = clamp((x + 128) * 2 - .5, 0, 510.999), v = clamp((z + 128) * 2 - .5, 0, 510.999);
        int i = int(u), j = int(v);
        auto p = paint.data() + (j * 512 + i) * 4 + channel;
        return lerp(lerp(p[0], p[4], u - i), lerp(p[2048], p[2052], u - i), v - j) / 255;
    }
    // Use stable ground cover, not wave height or screen-space brush noise.
    // The shallow beach belt ends at turf, exposed stone or a steep bank.
    bool beachAt(double x, double z, double margin = 0.) const
    {
        const double up = heightAt(x, z) - tide;
        if (up < 0.)
            return false;
        if (painted(x, z, 0) >= .4 - margin)
            return true;
        if (up > 1.95 + margin || slopeAt(x, z, .25) >= .5 + margin)
            return false;
        const auto cover = coverAt(x, z);
        return cover[0] < .5 + margin && cover[1] < .5 + margin;
    }
    static double pattern(double x, double z, double span)
    {
        double u = x / span * 512 - .5, v = z / span * 512 - .5;
        int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
        const auto& t = brushTile();
        auto row = [&](int k)
        {int off=(k&511)*512;return lerp(t[off+(i&511)],t[off+((i+1)&511)],u-i); };
        return lerp(row(j), row(j + 1), v - j) / 255;
    }
    std::array<double, 2> coverAt(double x, double z) const
    {
        auto slopeOver = [&](double e)
        { return std::hypot(smoothAt(x + e, z) - smoothAt(x - e, z), smoothAt(x, z + e) - smoothAt(x, z - e)) / (2 * e); };
        double h = smoothAt(x, z), s = slopeOver(.25), a = pattern(x, z, 64), b = pattern(z, x, 149), n = a * .6 + b * .4;
        double grass = smoothstep(-.07, .07, h - 1.1 - .85 * n) * (1 - smoothstep(1, 1.2, s + (n - .5) * .4)) * (1 - smoothstep(1.1, 1.8, slopeOver(.6)));
        grass *= 1 - .7 * smoothstep(.62, .68, a) * smoothstep(.42, .6, s + (b - .5) * .3);
        double rock = smoothstep(1.08, 1.35, s + (n - .5) * .4);
        auto layer = [&](int c)
        {double p=painted(x,z,c);return smoothstep(.4,.6,p+(a-.5)*2.4*p*(1-p)); };
        double sand = layer(0), green = layer(1), stone = layer(2);
        return {lerp(grass * (1 - sand), 1, green) * (1 - stone), lerp(rock * (1 - std::max(sand, green)), 1, stone)};
    }
    double grassAt(double x, double z) const { return coverAt(x, z)[0]; }
    double rockAt(double x, double z) const { return coverAt(x, z)[1]; }
};
} // namespace GameEngine::Shadeland::World
