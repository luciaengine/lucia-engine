#pragma once
// Adapted from xikhar/shadeland world/island.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandMath.h"
namespace GameEngine::Shadeland::World
{
class SeedMap
{
    static constexpr int G = 512, N = G * G;
    static constexpr double cell = .5, FLANK = .68, STEEP = .98;
    struct Point
    {
        double x, z, w;
    };
    using Curve = std::vector<Point>;
    struct Ridge
    {
        double radius;
        Curve points;
    };
    std::vector<Curve> bones;
    std::vector<Ridge> ridges;
    double rockyBias = 0, base = 0, warp = 0, grow = 0, beachWidth = 0;
    uint32_t seed;
    static double at(int i) { return (i + .5) * cell - 128; }
    static double softMax(double a, double b, double k)
    {
        double h = clamp(.5 + .5 * (a - b) / k);
        return lerp(b, a, h) + k * h * (1 - h);
    }
    static double project(Point a, Point b, double x, double z)
    {
        double u = b.x - a.x, v = b.z - a.z;
        return clamp(((x - a.x) * u + (z - a.z) * v) / (u * u + v * v));
    }
    static double boneDistance(const Curve& path, double x, double z)
    {
        if (path.size() == 1)
            return path[0].w - std::hypot(x - path[0].x, z - path[0].z);
        double best = -1e3;
        for (size_t i = 1; i < path.size(); i++)
        {
            auto a = path[i - 1], b = path[i];
            double t = project(a, b, x, z);
            best = std::max(best, lerp(a.w, b.w, t) - std::hypot(x - a.x - (b.x - a.x) * t, z - a.z - (b.z - a.z) * t));
        }
        return best;
    }
    double cliff(double x, double z) const { return .42 + rockyBias + .75 * noise(x / 37 + 5, z / 37, seed + 9); }
    double hills(double x, double z) const
    {
        double u = x + 5 * noise(x / 23, z / 23, seed + 41), v = z + 5 * noise(x / 23, z / 23, seed + 42), sum = cube(base);
        for (auto& [r, path] : ridges)
        {
            double best = 0;
            for (size_t i = 1; i < path.size(); i++)
            {
                auto a = path[i - 1], b = path[i];
                double t = project(a, b, u, v), q = std::hypot(u - a.x - (b.x - a.x) * t, v - a.z - (b.z - a.z) * t) / r;
                if (q < 2.2)
                    best = std::max(best, lerp(a.w, b.w, t) * std::exp(-1.7 * std::pow(q, 1.9)));
            }
            sum += cube(best);
        }
        return std::cbrt(sum);
    }
    double basinX = 0, basinZ = 0, basinRadius = 1, basinDepth = 0;
    void Plan()
    {
        Random r{seed * 7919u + 3};
        auto between = [&](double a, double b)
        { return lerp(a, b, r()); };
        const double turn = r() * Tau;
        auto parameters = [&](double bias, double level, double bend, double scale, double width)
        {rockyBias=bias;base=level;warp=bend;grow=scale;beachWidth=width; };
        switch ((seed - 2) % 6)
        {
        case 0:
        {
            double gap = between(.1, .2), beads = between(0, 9), radius = between(50, 58);
            Curve arc;
            for (int i = 0; i <= 26; i++)
            {
                double t = i / 26., angle = t * Tau * (1 - gap);
                arc.push_back({std::cos(angle) * radius, std::sin(angle) * radius * .86, 7 + 7.5 * smoothstep(-.2, .7, noise(t * 8 + beads, 3.3, seed)) + 6 * smoothstep(.12, 0, std::abs(t - .5))});
            }
            bones = {arc, {{between(-14, 10), between(-12, 12), 7}}};
            basinRadius = 24;
            basinDepth = 1.8;
            parameters(-.55, 3, .75, 1.05, 7);
            break;
        }
        case 1:
        {
            double d = between(35, 41), a = between(20, 25), b = between(15, 20);
            bones = {{{-d - 14, -10, a - 5}, {-d, 6, a}}, {{d, -8, b}, {d + 13, 9, b - 5}}, {{-d, 6, 9}, {0, between(-14, 14), 3.6}, {d, -8, 8}}};
            ridges = {{a, {{-d - 20, -12, 9}, {-d - 4, -2, 20}, {-d + 8, 10, 9}}}, {b, {{d - 5, -12, 8}, {d + 3, -3, 14}, {d + 15, 8, 6}}}};
            parameters(.02, 3.4, 1, 1.2, 10);
            break;
        }
        case 2:
        {
            double bend = between(15, 28), k = r() < .5 ? 1 : -1;
            bones = {{{-88, bend * k, 5}, {-52, 4 * k, 11}, {-12, -bend * .5 * k, 13}, {30, -2 * k, 17}, {58, bend * k, 13}, {76, bend * 1.6 * k, 5}}};
            ridges = {{17, {{14, -5 * k, 5}, {32, -2 * k, 11.5}, {50, bend * .8 * k, 6}}}, {13, {{-56, 5 * k, 3}, {-38, -k, 5.5}, {-20, -bend * .4 * k, 3}}}};
            parameters(-.2, 2.8, .85, 1.08, 8);
            break;
        }
        case 3:
        {
            for (int i = 0; i < 5; i++)
            {
                double a = i / 5. * Tau + between(-.3, .3), l = between(36, 58);
                auto point = [&](double t, double w)
                { return Point{std::cos(a) * l * t, std::sin(a) * l * t, w}; };
                bones.push_back({point(0, 24), point(.55, 16), point(1, 8)});
                ridges.push_back({24, {point(.08, 15), point(.45, between(13, 18)), point(.95, between(8, 12))}});
            }
            parameters(.3, 5, 1.1, 1.3, 8);
            break;
        }
        case 4:
        {
            double width = between(16, 19);
            Curve arc;
            ridges = {{23, {}}, {18, {}}};
            constexpr double heights[] = {6, 11, 17, 20, 13, 9, 7, 12, 14, 9, 5};
            for (int i = 0; i <= 14; i++)
            {
                double t = i / 14., a = lerp(.75, Tau - 1, t), x = std::cos(a) * 47, z = 8 + std::sin(a) * 47 * .86;
                arc.push_back({x, z, 6 + width * std::sin(Tau * .5 * (t * .9 + .05))});
                double k = i < 8 ? 1.04 : 1;
                if (i >= 2 && i < 13)
                    ridges[i >= 8].points.push_back({x * k, z * k, heights[i - 2]});
            }
            bones = {arc};
            basinX = basinZ = 8;
            basinRadius = 17;
            basinDepth = 1.2;
            parameters(.03, 3.2, .8, 1.05, 10);
            break;
        }
        default:
        {
            bones = {{{-20, 8, 19}, {4, -6, 22}, {18, 6, 14}}};
            ridges = {{23, {{-26, 10, 9}, {-6, 0, 18}, {8, -8, 15}, {20, 4, 7}}}};
            for (int i = 0; i < 6; i++)
            {
                double a = i / 6. * Tau + between(-.25, .25), d = between(56, 74), size = between(5, 13), x = std::cos(a) * d, z = std::sin(a) * d;
                bones.push_back({{x, z, size}, {x + between(-9, 9), z + between(-9, 9), size * .6}});
                if (size > 7)
                    ridges.push_back({size * 1.2, {{x - 2, z, size * .8}, {x + 3, z + 1, size * .6}}});
            }
            parameters(.08, 3, .9, 1.12, 8);
            break;
        }
        }
        double c = std::cos(turn) * grow, s = std::sin(turn) * grow;
        auto spin = [&](double& x, double& z)
        {double u=x*c-z*s;z=(x*s+z*c)*.9;x=u; };
        for (auto& path : bones)
            for (auto& p : path)
            {
                spin(p.x, p.z);
                p.w *= grow;
            }
        for (auto& ridge : ridges)
        {
            ridge.radius *= grow;
            for (auto& p : ridge.points)
                spin(p.x, p.z);
        }
        spin(basinX, basinZ);
    }
    static Field resample(const Field& src, int n, int m)
    {
        std::vector<int> idx(m * 4);
        Field w(m * 4), wide(n * m), out(m * m);
        for (int i = 0; i < m; i++)
        {
            double u = (i + .5) * n / m - .5;
            int k = static_cast<int>(std::floor(u));
            double t = u - k;
            double f[] = {((2 - t) * t - 1) * t / 2, (t * t * (3 * t - 5) + 2) / 2, ((4 - 3 * t) * t + 1) * t / 2, (t - 1) * t * t / 2};
            for (int q = 0; q < 4; q++)
            {
                idx[i * 4 + q] = std::clamp(k - 1 + q, 0, n - 1);
                w[i * 4 + q] = static_cast<float>(f[q]);
            }
        }
        auto pick = [&](const Field& data, int index, int off, int step)
        {
            double v = 0;
            for (int a = index * 4; a < index * 4 + 4; a++)
                v += double(data[off + idx[a] * step]) * w[a];
            return v;
        };
        for (int j = 0; j < n; j++)
            for (int i = 0; i < m; i++)
                wide[j * m + i] = static_cast<float>(pick(src, i, j * n, 1));
        for (int j = 0; j < m; j++)
            for (int i = 0; i < m; i++)
                out[j * m + i] = static_cast<float>(pick(wide, j, i, m));
        return out;
    }
    static Field up(auto fn, int n = G / 4)
    {
        Field f(n * n);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
                f[j * n + i] = static_cast<float>(fn((i + .5) * 256 / n - 128, (j + .5) * 256 / n - 128));
        return resample(f, n, G);
    }

    void Coast(Field& near, Field& wall, Field& strand) const
    {
        Field px(N, 1e5), pz(N, 1e5);
        auto f = up([&](double x, double z)
                    {
            double u=x+warp*15*noise(x/41,z/41,seed+1),v=z+warp*15*noise(x/41,z/41,seed+2),d=-1e3;
            for(auto& path:bones)d=softMax(d,boneDistance(path,u,v),7);
            return d+warp*(6.5*noise(x/17,z/17,seed+3)+2.2*noise(x/7,z/7,seed+4)); }, G / 2);
        for (int j = 1; j < G - 1; j++)
            for (int i = 1; i < G - 1; i++)
            {
                int o = j * G + i;
                auto same = [&](int k)
                { return (f[o] > 0) == (f[o + k] > 0); };
                if (same(-1) && same(1) && same(-G) && same(G))
                    continue;
                double gx = (double(f[o + 1]) - f[o - 1]) / (2 * cell), gz = (double(f[o + G]) - f[o - G]) / (2 * cell), k = f[o] / std::max(gx * gx + gz * gz, .05);
                px[o] = static_cast<float>(at(i) - clamp(k * gx, -cell, cell));
                pz[o] = static_cast<float>(at(j) - clamp(k * gz, -cell, cell));
            }
        auto take = [&](int o, int q, double ax, double az)
        {
            if (sq(px[q] - ax) + sq(pz[q] - az) < sq(px[o] - ax) + sq(pz[o] - az))
            {
                px[o] = px[q];
                pz[o] = pz[q];
            }
        };
        auto spread = [&]()
        {
            for (int s : {1, -1})
                for (int b = 1; b < G; b++)
                {
                    const int j = s > 0 ? b : G - 1 - b, row = j * G;
                    double az = at(j);
                    for (int i = 0; i < G; i++)
                    {
                        const int o = row + i, q = o - s * G;
                        double ax = at(i);
                        take(o, q, ax, az);
                        if (i > 0)
                            take(o, q - 1, ax, az);
                        if (i < G - 1)
                            take(o, q + 1, ax, az);
                    }
                    for (int i = 1; i < G; i++)
                        take(row + i, row + i - 1, at(i), az);
                    for (int i = G - 2; i >= 0; i--)
                        take(row + i, row + i + 1, at(i), az);
                }
            Field d(N);
            for (int j = 0, o = 0; j < G; j++)
                for (int i = 0; i < G; i++, o++)
                    d[o] = static_cast<float>(std::hypot(px[o] - at(i), pz[o] - at(j)));
            return d;
        };
        near = spread();
        for (int o = 0; o < N; o++)
        {
            wall[o] = static_cast<float>(smoothstep(0.42, 0.62, cliff(px[o], pz[o])));
            if (near[o] > 1.5 * cell || wall[o] > 0.35)
                px[o] = pz[o] = 1e5;
        }
        strand = spread();
        for (int o = 0; o < N; o++)
        {
            strand[o] = std::min(strand[o], 60.f);
            if (f[o] <= 0)
                near[o] = -near[o];
        }
    }

    static void easeSlopes(Field& h, auto rise)
    {
        auto ease = [&](int o, int step)
        {
            double r = rise(o), low = std::min(h[o - step], h[o - step * G]) + r, across = std::min(h[o - step * G - 1], h[o - step * G + 1]) + r * std::sqrt(2.);
            h[o] = static_cast<float>(std::min({double(h[o]), low, across}));
        };
        for (int o = G + 1; o < N - G - 1; o++)
            ease(o, 1);
        for (int o = N - G - 2; o > G; o--)
            ease(o, -1);
    }
    void raiseReefs(Field& soft, Field& foot, const Field& near) const
    {
        Random r{seed * 311 + 7};
        Curve reefs;
        auto mound = [&](double x, double z)
        {
            double length = lerp(5, 9, r()), wide = length * lerp(.6, .9, r()), turn = r() * Tau, top = lerp(-1.8, -1.1, r());
            const double c = std::cos(turn), s = std::sin(turn);
            const int i = static_cast<int>(std::floor((x + 128) / cell)), j = static_cast<int>(std::floor((z + 128) / cell)), n = static_cast<int>(std::ceil((length * 1.4) / cell));
            for (int b = std::max(0, j - n); b <= std::min(G - 1, j + n); b++)
                for (int a = std::max(0, i - n); a <= std::min(G - 1, i + n); a++)
                {
                    const double dx = at(a) - x, dz = at(b) - z, q = std::max(0., std::hypot((dx * c + dz * s) / length, (dz * c - dx * s) / wide) + 0.35 * noise(at(a) / 4, at(b) / 4, seed + 64));
                    int o = b * G + a;
                    double lift = std::max(0., top - soft[o]) * smoothstep(1, 0.35, q);
                    soft[o] += static_cast<float>(lift);
                    foot[o] += static_cast<float>(lift);
                }
        };
        for (int tries = 0; reefs.size() < 7 && tries < 4000; tries++)
        {
            const int i = static_cast<int>(std::floor(r() * G)), j = static_cast<int>(std::floor(r() * G)), o = j * G + i;
            double x = at(i), z = at(j);
            if (soft[o] > -1.9 || soft[o] < -5 || near[o] > -24 || near[o] < -52 || std::ranges::any_of(reefs, [&](Point q)
                                                                                                        { return std::hypot(q.x - x, q.z - z) < 32; }))
                continue;
            reefs.push_back({x, z, 0});
            mound(x, z);
            for (double k = std::floor(r() * 3), a = r() * Tau; k > 0; k--, a += lerp(1.5, 3, r()))
            {
                const double d = lerp(9, 14, r());
                mound(x + std::cos(a) * d, z + std::sin(a) * d);
            }
        }
    }

    static double borderDistance(double x, double z) { return std::pow(std::pow(std::abs(x), 3.2) + std::pow(std::abs(z), 3.2), 1 / 3.2); }
    static double seaDepth(double q) { return 1.1 * (1 - std::exp(-q / 9)) + .35 * std::log1p(std::exp((q - 12) / 6)) - .044; }

  public:
    explicit SeedMap(uint32_t value) : seed(value) { Plan(); }
    Field Generate() const
    {
        Field near(N), wall(N), strand(N);
        Coast(near, wall, strand);
        blur(strand, G, G, 5);
        blur(wall, G, G, 12);
        Field mid = near;
        blur(mid, G, G, 6);
        Field far = mid;
        blur(far, G, G, 14);
        auto land = up([&](double x, double z)
                       { return hills(x, z); });
        auto hummocks = up([&](double x, double z)
                           { return 0.8 * fbm(x / 17, z / 17, 2, seed + 44); });
        auto gullies = up([&](double x, double z)
                          { return std::max(0., 1 - std::abs(noise(x / 15, z / 15, seed + 43)) * 3); }),
             steps = up([&](double x, double z)
                        { return 1.6 * noise(x / 27, z / 27, seed + 45); });
        easeSlopes(land, [](int)
                   { return FLANK * cell; });
        blur(land, G, G, 3);
        for (int o = 0; o < N; o++)
        {
            // Shallow gullies furrow the flanks, and slopes pause every few metres.
            const double h = double(land[o]) + hummocks[o] - 1.1 * gullies[o] * smoothstep(5, 9, land[o]) * smoothstep(21, 15, land[o]);
            land[o] = static_cast<float>(h + 0.25 * std::sin((h + steps[o]) * 1.45));
        }
        auto rocky = up([&](double x, double z)
                        { return smoothstep(0.42, 0.62, cliff(x, z) + 0.16 * noise(x / 9, z / 9, seed + 51)); }, G / 2);
        Field bluff(N);
        for (int o = 0; o < N; o++)
            bluff[o] = static_cast<float>(rocky[o] * smoothstep(20, 10, near[o]));
        blur(bluff, G, G, 6);
        auto wide = up([&](double x, double z)
                       { return beachWidth * (1 + clamp(0.55 * noise(x / 24, z / 24, seed + 52), -0.4, 0.4)); });
        auto dip = up([&](double x, double z)
                      { return basinDepth * std::exp(-(sq(x - basinX) + sq(z - basinZ)) / sq(basinRadius)); });
        auto reef = up([&](double x, double z)
                       { return smoothstep(0.18, 0.5, fbm(x / 15, z / 15, 3, seed + 54) * 1.5) * (0.75 + 0.6 * noise(x / 4.5, z / 4.5, seed + 55)); }, G / 2);
        auto bars = up([&](double x, double z)
                       { return noise(x / 24, z / 24, seed + 56); });
        // The slope runs out in long fingers and is cut by inlets; washes of shallower ground break up its lower half.
        auto reach = up([&](double x, double z)
                        { return 1 / std::max(0.75, 1.05 + 0.35 * noise(x / 43, z / 43, seed + 57) + 0.25 * noise(x / 21, z / 21, seed + 58)); });
        auto wash = up([&](double x, double z)
                       { return smoothstep(0.05, 0.5, noise(x / 19, z / 19, seed + 62) + 0.35 * noise(x / 9, z / 9, seed + 63)); });
        // The shelf ends in a long bank, which starts anywhere between the beach and the open sea: here a channel comes in, there a shoal
        // runs out. The last fall, just inside the map, lies in water too deep to show it.
        auto room = up([&](double x, double z)
                       { return std::max(0., 256 * 0.49 - borderDistance(x, z)); });
        auto brink = up([&](double x, double z)
                        { return 0.64 + 1.1 * noise(x / 44, z / 44, seed + 59) + 0.3 * noise(x / 16, z / 16, seed + 60); });
        auto inset = up([&](double x, double z)
                        { return 5 + 18 * noise(x / 33, z / 33, seed + 61) + 7 * noise(x / 12, z / 12, seed + 64); });

        auto bank = [&](int o, double e)
        {
            double whole = e + std::max(0., double(room[o]) - inset[o]) + 1, start = clamp(brink[o], 0, std::max(0., 1 - 24 / whole));
            return 4.4 * std::pow(clamp((e / whole - start) / (1 - start)), 1.15) + 5.1 * smoothstep(12, 0, room[o]);
        };
        Field soft(N), top(N), foot(N);
        for (int o = 0; o < N; o++)
        {
            const double s = near[o], c = rocky[o], a = std::abs(s);
            const double d = lerp(lerp(s, mid[o], smoothstep(4, 9, a)), far[o], smoothstep(14, 30, a));
            if (s >= 0)
            {
                // Foreshore, berm, then low dunes where the grass starts. Hills rise only behind sandy shores, not behind cliffs.
                const double w = wide[o], beach = 0.1 * d - 0.03 * std::max(0., d - 3) + 0.95 * smoothstep(w - 4, w + 3, d) - 0.05 * std::max(0., d - w);
                soft[o] = static_cast<float>(lerp(beach + 0.16 * bars[o] * smoothstep(3, 8, d), land[o], smoothstep(w - 2, w + 13, strand[o])));
            }
            // Rocky shores stand in deeper water. Sandy ones reach the same floor within a few metres, so the two always join.
            const double e = std::max(0., -d), run = e * lerp(1, reach[o], smoothstep(3, 22, e));
            const double out = cube(bank(o, e));
            auto floor = [&](double drop)
            { return -std::cbrt(cube(seaDepth(run + 12 * wall[o] * drop * std::exp(-e / 16))) + out); };
            const double relief = smoothstep(4, 14, e) * (1 - 0.9 * wall[o]), bar = std::exp(-sq((e - 11 - 5 * bars[o]) / 3.2)) * smoothstep(-0.15, 0.3, bars[o]);
            auto shape = [&](double h)
            { return h * (1 - 0.32 * wash[o] * smoothstep(14, 30, e) * smoothstep(-8.5, -6, h)) + (0.4 * bar + 0.6 * reef[o] * (1 - smoothstep(26, 44, e))) * relief - dip[o] * smoothstep(3, 11, e); };
            if (s < 0)
                soft[o] = static_cast<float>(shape(floor(smoothstep(0, 12, e))));
            foot[o] = static_cast<float>(shape(floor(1)));
            // Cliff tops belong to the hills behind; the sea below a cliff must not pull them down.
            const double high = softMax(land[o], 8.6 + 2.5 * bars[o], 2.5);
            top[o] = static_cast<float>(s >= 0 ? lerp(soft[o], high, c) : c > 0.3 ? 1e3 : soft[o]);
        }
        easeSlopes(top, [&](int o)
                   { return lerp(FLANK, STEEP, smoothstep(0, .2, bluff[o])) * cell; });
        // Steep sand would show as rock, so nothing but the cliff feet falls faster than about two in five under water.
        raiseReefs(soft, foot, near);
        Field bed(N);
        for (int o = 0; o < N; ++o)
            bed[o] = near[o] < 0 ? soft[o] : 0;
        easeSlopes(bed, [](int)
                   { return .42 * cell; });
        for (int o = 0; o < N; o++)
        {
            if (near[o] >= 0)
                soft[o] = top[o];
            else
            {
                soft[o] = bed[o];
                foot[o] = std::min(foot[o], bed[o]);
                top[o] = static_cast<float>(std::max(top[o] + STEEP * near[o], 1.));
            }
        }
        blur(soft, G, G, 1);
        Field out = resample(soft, G, 1024);
        for (int j = 0; j < 1024; j++)
            for (int i = 0; i < 1024; i++)
            {
                int p = j * 1024 + i, q = (j / 2) * G + i / 2;
                if (rocky[q] >= .004 && near[q] >= -14)
                {
                    double u = clamp((i + .5) * .5 - .5, 0, G - 1.001), v = clamp((j + .5) * .5 - .5, 0, G - 1.001);
                    int o = int(v) * G + int(u);
                    double fx = u - int(u), fz = v - int(v);
                    auto pick = [&](const Field& f)
                    { return lerp(lerp(f[o], f[o + 1], fx), lerp(f[o + G], f[o + G + 1], fx), fz); };
                    const double c = pick(rocky), t = pick(top), footHeight = pick(foot), s = pick(near);
                    const double x = (u + 0.5) * cell - 128, z = (v + 0.5) * cell - 128;
                    double h;
                    if (s < -7)
                        h = footHeight;
                    else if (s > 11)
                        h = t;
                    else
                    {
                        auto block = crag(x, z);
                        auto fine = crag(x * 2.6 + 40, z * 2.6);
                        const double e = s + 2.7 * block[0] + 0.75 * fine[0], ledge = 0.24 + 0.42 * block[1];
                        const double cliffWall = ledge * smoothstep(-2.6, -1.3, e) + (0.93 - ledge) * smoothstep(0.7, 2.3, e) + 0.07 * smoothstep(2, 8, e);
                        // Notches cut in from the sea end on dry ledges, never in pits below sea level.
                        const double low = lerp(footHeight, 0.5 + 0.12 * s, smoothstep(0, 1.6, s));
                        h = low + (t - low) * cliffWall + 0.5 * (fine[1] - 0.5) * cliffWall * smoothstep(9, 4, s);
                    }

                    out[p] = static_cast<float>(lerp(out[p], h, c));
                }
                double x = std::abs((i + .5) * .25 - 128), z = std::abs((j + .5) * .25 - 128);
                if (out[p] <= -9.5)
                    out[p] = -9.5;
                else if (std::max(x, z) > 128 * .7)
                    out[p] = static_cast<float>(lerp(out[p], -9.5, smoothstep(128 * .92, 128 * .99, std::max({x, z, borderDistance(x, z) * .94}))));
                out[p] = static_cast<float>(std::floor(out[p] * 1024. + .5) / 1024);
            }
        return out;
    }
};
} // namespace GameEngine::Shadeland::World
