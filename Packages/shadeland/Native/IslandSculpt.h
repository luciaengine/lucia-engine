#pragma once
// Adapted from xikhar/shadeland world/terrain.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandMath.h"
#include <string_view>
namespace GameEngine::Shadeland::World
{
inline const auto& brushTile()
{
    static const auto result = []
    {
        Field f(512 * 512, .5);
        Random r{77};
        struct Layer
        {
            int count;
            double length, width, opacity;
        };
        for (auto [count, length, width, opacity] : {Layer{90, 7, 4, .75}, Layer{420, 2.6, 1.1, .6}, Layer{900, 1.1, .42, .45}})
            for (int n = 0; n < count; n++)
            {
                double cx = r() * 512, cz = r() * 512, a = r() * Tau, c = std::cos(a), s = std::sin(a), v = r(), l = length * 8 * (.6 + .8 * r()), w = width * 8 * (.6 + .8 * r());
                int R = static_cast<int>(std::ceil(l * 1.1));
                for (int j = -R; j <= R; j++)
                    for (int i = -R; i <= R; i++)
                    {
                        double u = (i * c + j * s) / l, q = u * u + sq((j * c - i * s + .25 * u * l * u) / w);
                        if (q >= 1)
                            continue;
                        int o = ((int(cz) + j) & 511) * 512 + ((int(cx) + i) & 511);
                        f[o] = static_cast<float>(lerp(f[o], v, opacity * smoothstep(1, .8, q)));
                    }
            }
        for (auto& v : f)
            v = std::round(v * 255);
        return f;
    }();
    return result;
}
struct Extent
{
    int x0 = 1024, z0 = 1024, x1 = -1, z1 = -1;
    void reset() { *this = {}; }
    void add(int i, int j)
    {
        x0 = std::min(x0, i);
        z0 = std::min(z0, j);
        x1 = std::max(x1, i);
        z1 = std::max(z1, j);
    }
    void merge(const Extent& e)
    {
        if (e.x1 >= e.x0)
        {
            add(e.x0, e.z0);
            add(e.x1, e.z1);
        }
    }
};
class Sculpt
{
    static constexpr int RES = 1024, TILE = 512, LUMPS = 32, SWEEP = 36000, PATCHES = 513;
    static constexpr double c = .25, SIZE = 256, PATCH = .5, SEABED = -9.5, PEAK = 38, CREASE = .02, PATIENCE = 2, CROWN = .42;
    struct Hub
    {
        double x = 0, z = 0, radius = 0, ground = 0, sx = 0, sz = 0, held = 0, rested = 0;
    } hub;
    struct Pile
    {
        int sign = 0;
        double radius = 0, i = 0, j = 0, reach = 0, top = 0, crown = 0;
    };
    struct Flow
    {
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        Pile pile;
        Extent found;
        int turn = 0, row = -1;
    } flow;
    Extent changed;
    Field& H;
    const Field& B;
    Field R, C;
    std::vector<uint8_t> K;
    float profile[800], strata[800];
    uint32_t seed;
    double tide, eased = 0, surface = 0;
    static double smallness(double r) { return smoothstep(6, 2, r); }
    static double nearBorder(double i, double j) { return smoothstep(0, 56, std::min({i, j, 1023 - i, 1023 - j})); }
    static double ceiling(int o)
    {
        int i = o % RES, j = o / RES;
        if (i >= 240 && j >= 240 && i < 784 && j < 784)
            return PEAK;
        auto rise = [](int n, int k)
        {
            double d = n * c, bias = float(.3 + .15 * noise(k / 60., .5, 66)), foot = 15 - 15 * bias;
            return d < foot ? lerp(SEABED, -3, d / foot) : -3 + (d - foot) * bias + .022 * sq(std::max(0., d - 18));
        };
        return float(std::min({PEAK, rise(std::min(i, 1023 - i), j), rise(std::min(j, 1023 - j), i)}));
    }
    static double relief(double x, double z, double wave)
    {
        double sum = 0, w = wave, high = 1;
        for (int k = 61; w > .9 && k < 65; k++, w /= 2.3, high *= .75)
            sum += w * high * (.2 * std::abs(noise(x / w, z / w, k)) + .2 * noise(z / w, x / w, k) - .05);
        return sum;
    }
    static double cubic(const Field& f, int w, int h, double u, double v)
    {
        int i = static_cast<int>(clamp(std::floor(u), 1, w - 3)), j = static_cast<int>(clamp(std::floor(v), 1, h - 3));
        auto cat = [](double a, double b, double cVal, double d, double x)
        { return b + .5 * x * (cVal - a + x * (2 * a - 5 * b + 4 * cVal - d + x * (3 * (b - cVal) + d - a))); };
        auto row = [&](int k)
        {int o=k*w+i;return cat(f[o-1],f[o],f[o+1],f[o+2],clamp(u-i)); };
        return cat(row(j - 1), row(j), row(j + 1), row(j + 2), clamp(v - j));
    }
    void brushLand(std::string_view tool, double x, double z, double radius, double amount, double level, double dx, double dz)
    {
        bool local = tool == "smooth" || tool == "noise";
        double brisk = 1 + 1.5 * smallness(radius), wave = clamp(.5 * radius, 1.3, 12);
        int span = static_cast<int>(std::ceil((tool == "noise" ? .23 * wave : .2 + .1 * radius) / c));
        int margin = tool == "push" ? int(std::ceil(std::hypot(dx, dz) / c)) + 3 : local ? span * 2
                                                                                         : 1;
        const double ci = (x / SIZE + 0.5) * RES - 0.5, cj = (z / SIZE + 0.5) * RES - 0.5, r = radius / c;
        const int i0 = static_cast<int>(clamp(std::floor(ci - r) - margin, 0, RES - 1)), i1 = static_cast<int>(clamp(std::ceil(ci + r) + margin, 0, RES - 1));
        const int j0 = static_cast<int>(clamp(std::floor(cj - r) - margin, 0, RES - 1)), j1 = static_cast<int>(clamp(std::ceil(cj + r) + margin, 0, RES - 1));
        const int w = i1 - i0 + 1, h = j1 - j0 + 1, n = w * h;
        if (w < 4 || h < 4)
            return;
        Field old(n), mask(n), work;
        const auto& tile = brushTile();
        for (int j = 0, o = 0; j < h; j++)
        {
            const int row = (j0 + j) * RES + i0;
            for (int i = 0; i < w; i++, o++)
            {
                old[o] = H[row + i];
                const double di = i0 + i - ci, dj = j0 + j - cj;
                double q = (di * di + dj * dj) / (r * r);
                mask[o] = 0;
                if (q >= 1)
                    continue;
                q *= 1 + 0.42 * q * (tile[(((j0 + j) >> 1) & (TILE - 1)) * TILE + (((i0 + i) >> 1) & (TILE - 1))] / 255.);
                if (q >= 1)
                    continue;
                mask[o] = static_cast<float>((1 - q) * (1 - q) * nearBorder(i0 + i, j0 + j));
            }
        }
        if (local)
        {
            work = old;
            blur(work, w, h, span);
        }
        if (tool == "push")
        {
            blur(mask, w, h, radius > 2 ? 2 : 1);
            for (int i = 0; i < w; i++)
                mask[i] = mask[(h - 1) * w + i] = 0;
            for (int j = 0; j < h; j++)
                mask[j * w] = mask[j * w + w - 1] = 0;
        }
        const double depth = amount * std::min(0.2 + 0.35 * radius, 1.6); // of the ground a pushing brush shoves along
        changed.reset();
        for (int j = 1; j < h - 1; j++)
            for (int i = 1; i < w - 1; i++)
            {
                const int o = j * w + i;
                double m = mask[o], a = old[o], p = (j0 + j) * RES + i0 + i;
                double v;
                if (tool == "push")
                {
                    // Carries what is there along, and shoves a heap of loose ground before it that leaves a hollow where it was taken up.
                    const double next = std::max(0., cubic(mask, w, h, i - dx / c, j - dz / c));
                    if (m <= 0 && next <= 0)
                        continue;
                    v = cubic(old, w, h, i - (amount * m * dx) / c, j - (amount * m * dz) / c) + depth * (next - m);
                }
                else if (m <= 0)
                    continue;
                else if (tool == "flatten")
                    v = lerp(a, level, 1 - std::exp(-8 * amount * m));
                else if (tool == "smooth")
                    v = lerp(a, work[o], 1 - std::exp(-9 * brisk * amount * m));
                else
                    v = lerp(a, work[o] + relief((i0 + i) * c, (j0 + j) * c, wave), 1 - std::exp(-5 * brisk * amount * m)); // repeated strokes settle instead of growing spikes
                H[static_cast<size_t>(p)] = static_cast<float>(v > a ? std::max(a, std::min(v, ceiling(static_cast<int>(p)))) : std::max(v, SEABED));
                if (H[static_cast<size_t>(p)] != a)
                    changed.add(i0 + i, j0 + j);
            }

        if (tool == "push")
            slump(i0, j0, i0 + w - 1, j0 + h - 1, {1, radius, (x / SIZE + 0.5) * RES, (z / SIZE + 0.5) * RES, radius / c, PEAK, 0});
    }

    void brushPile(int sign, double x, double z, double radius, double amount, double dt)
    {
        constexpr int N = LUMPS + 1;
        float L[N * N], row[N];
        if (R.empty())
        {
            R.resize(RES * RES);
            C.resize(PATCHES * PATCHES);
        }
        const double ci = (x / SIZE + 0.5) * RES - 0.5, cj = (z / SIZE + 0.5) * RES - 0.5, r = radius / c, mesh = LUMPS / (2 * r), small = smallness(radius);
        const double pond = sign < 0 && hub.ground > tide, held = pond ? smoothstep(0.2, 1.2, hub.held) : 0;
        const double wade = std::min(0.3 + 0.3 * radius, 1.45), peak = (1.2 + 0.25 * small) * amount;
        if (pond && surface < tide - 0.8 * wade)
            hub.rested += dt;
        const double bed = pond ? tide - wade - 0.5 * std::max(0., hub.rested - PATIENCE) : SEABED, brake = pond ? 2.2 : 1.5;
        for (int b = 0, k = 0; b < N; b++)
            for (int a = 0; a < N; a++, k++)
            {
                const double u = (2. * a) / LUMPS - 1, v = (2. * b) / LUMPS - 1, d = u * u + v * v;
                if (d >= 1)
                {
                    L[k] = 0;
                    continue;
                }
                const double s = x / radius + u, t = z / radius + v, lump = noise(s / 0.75, t / 0.75, seed) + 0.2 * noise(s / 0.29, t / 0.29, seed + 8);
                const double q = clamp(d * (1.25 + 0.75 * lump) + 0.25 * lump);
                L[k] = static_cast<float>(peak * (1 - q) * lerp(1 - q, 1 + q, held) * nearBorder(ci + u * r, cj + v * r));
            }
        const int i0 = static_cast<int>(clamp(std::ceil(ci - r), 0, RES - 1)), i1 = static_cast<int>(clamp(std::floor(ci + r), 0, RES - 1)), j0 = static_cast<int>(clamp(std::ceil(cj - r), 0, RES - 1)), j1 = static_cast<int>(clamp(std::floor(cj + r), 0, RES - 1));
        double top = -INFINITY, thick = 0;
        changed.reset();
        for (int j = j0; j <= j1; j++)
        {
            const double v = (j - cj + r) * mesh;
            int b = std::min(int(v), LUMPS - 1);
            for (int a = 0; a < N; a++)
                row[a] = static_cast<float>(lerp(L[b * N + a], L[b * N + N + a], v - b));
            for (int i = i0; i <= i1; i++)
            {
                const double u = (i - ci + r) * mesh;
                int a = std::min(int(u), LUMPS - 1);
                const size_t pIdx = static_cast<size_t>(j * RES + i);
                double m = lerp(row[a], row[a + 1], u - a), was = H[pIdx];
                if (m > 0)
                {
                    // Growth slows a little around the waterline, giving the beach time to form, and as the pile outgrows its brush.
                    const double tall = (was - B[pIdx]) / std::max(radius, 2.6), shore = std::max(0., 1 - sq((was - .3) / 1.6));
                    double rate = (m * (1 - 0.45 * shore)) / (1 + (1.5 + 1.5 * small) * tall * tall);
                    if (held)
                        rate = lerp(rate, m * (0.55 + 0.17 * clamp(was - tide, 0, 15)), held);
                    H[pIdx] = static_cast<float>(sign > 0 ? std::max(was, std::min(was + rate * clamp((PEAK - was) / 6), ceiling(static_cast<int>(pIdx)))) : was - rate * clamp((was - bed - (pond ? 0.9 * wade * sq(1 - m / peak) : 0)) / brake));
                    if (H[pIdx] != was)
                        changed.add(i, j);
                }
                if (sign * H[pIdx] > top)
                {
                    top = sign * H[pIdx];
                    thick = std::abs(H[pIdx] - B[pIdx]);
                }
            }
        }

        slump(i0, j0, i1, j1, {sign, radius, ci, cj, r, top, CROWN * thick});
    }
    void ease(double radius)
    {
        if (eased == radius)
            return;
        eased = radius;
        const double gentle = lerp(0.27, 0.62, smallness(radius)), foot = clamp(0.45 * radius, 0.8, 5.5), step = clamp(0.32 * radius, 0.7, 5);
        for (int i = 0; i < 800; i++)
        {
            const double h = i / 16. - 10, wave = noise(h / step, 0.5, 67) + 0.6 * noise((h / step) * 2.7, 0.5, 68);
            profile[i] = static_cast<float>(h < 0.3 ? lerp(1.4, gentle, smoothstep(-2, -0.4, h)) : lerp(gentle, 1, smoothstep(0.5, 0.5 + foot, h)));
            strata[i] = static_cast<float>(1 + clamp(2.2 * wave, -0.6, 0.7) * smoothstep(0.5, 0.8 + 0.5 * foot, h));
        }
    }

    double restAt(int i, int j)
    {
        double u = (i + .5) * c / PATCH, v = (j + .5) * c / PATCH;
        int a = int(u), b = int(v), k = b * PATCHES + a;
        auto at = [&](int o, int x, int z)
        {if(!C[o])C[o]=static_cast<float>(restNear(x*PATCH-128,z*PATCH-128));return C[o]; };
        return (R[j * RES + i] = static_cast<float>(lerp(lerp(at(k, a, b), at(k + 1, a + 1, b), u - a), lerp(at(k + PATCHES, a, b + 1), at(k + PATCHES + 1, a + 1, b + 1), u - a), v - b)));
    }
    double restNear(double x, double z)
    {
        double cx = hub.x, cz = hub.z, radius = hub.radius, L = clamp(radius / 12, .14, 1.6);
        const double u = x + 4 * L * noise(x / 17 / L, z / 17 / L, seed + 1) + 1.2 * L * noise(x / 6 / L, z / 6 / L, seed + 7);
        const double v = z + 4 * L * noise(x / 17 / L, z / 17 / L, seed + 2) + 1.2 * L * noise(x / 6 / L, z / 6 / L, seed + 8);
        const double dx = (u - cx) / L, dz = (v - cz) / L, r = std::sqrt(dx * dx + dz * dz + 1), turn = (0.85 + r / 70) / r;
        const double p = dx * turn + (0.03 * cx) / L, q = dz * turn + (0.03 * cz) / L;
        auto spur = [&](double k, int s)
        { return smoothstep(0, 0.4, std::abs(noise(p * k, q * k, s))); };
        const double flank = 0.7 + 0.2 * clamp(1.5 * noise(x / 27 / L, z / 27 / L, seed + 5), -1, 1);
        // Slopes pause and drop again on the way down, which gives the skyline shoulders.
        double rest = lerp(0.36, 1.25 * flank, spur(1, seed + 3)) * (1 + 0.4 * noise(x / 12 / L, z / 12 / L, seed + 6));
        // Every doubling of the way down, the spurs fork.
        for (double k = 2, least = std::max(0.9, 1.2 * L); k <= 16; k *= 2)
        {
            const double on = smoothstep(least, 2 * least, (r * L) / k);
            if (on)
                rest *= 1 + on * lerp(-0.4, 0.3, spur(k, static_cast<int>(seed + 9 + k)));
        }
        return lerp(0.55, clamp(rest, 0.26, 1.15), smoothstep(1, 5, r)) * (1 + 0.3 * smallness(radius));
    }
    void slump(int i0, int j0, int i1, int j1, Pile pile)
    {
        if (R.empty())
        {
            R.resize(RES * RES);
            C.resize(PATCHES * PATCHES);
        }
        auto start = [&](int x0, int z0, int x1, int z1)
        { flow = {x0, z0, x1, z1, pile, {}}; };
        if (flow.pile.sign != pile.sign || flow.x0 > i1 || flow.x1 < i0 || flow.z0 > j1 || flow.z1 < j0)
            start(i0, j0, i1, j1);
        flow.pile = pile;
        i0 = std::max(1, std::min(i0, flow.x0) - 8);
        i1 = std::min(RES - 2, std::max(i1, flow.x1) + 8);
        j0 = std::max(1, std::min(j0, flow.z0) - 8);
        j1 = std::min(RES - 2, std::max(j1, flow.z1) + 8);
        ease(pile.radius);
        const int ci = static_cast<int>(clamp(std::round(pile.i), i0, i1)), cj = static_cast<int>(clamp(std::round(pile.j), j0, j1)), lap = static_cast<int>(std::min(8., std::ceil(pile.reach / 4)));
        changed.reset();
        for (int room = SWEEP; room > 0 && flow.turn < 4;)
        {
            const int di = flow.turn & 1 ? 1 : -1, dj = flow.turn & 2 ? 1 : -1, i2 = di > 0 ? i1 : i0, j2 = dj > 0 ? j1 : j0;
            const int a = static_cast<int>(clamp(ci - lap * di, i0, i1)), b = flow.row < 0 ? static_cast<int>(clamp(cj - lap * dj, j0, j1)) : flow.row, wide = (i2 - a) * di + 1;
            const int rows = std::min((j2 - b) * dj + 1, int(std::ceil(double(room) / wide)));
            if (rows > 0)
                spread(a, b, i2, b + dj * (rows - 1), di, dj, pile);
            room -= std::max(1, rows) * wide;
            flow.row = b + dj * rows;
            if ((j2 - flow.row) * dj >= 0)
                continue;
            flow.turn++;
            flow.row = -1;
        }
        flow.found.merge(changed);
        flow.x0 = std::min(flow.x0, changed.x0);
        flow.x1 = std::max(flow.x1, changed.x1);
        flow.z0 = std::min(flow.z0, changed.z0);
        flow.z1 = std::max(flow.z1, changed.z1);
        if (flow.turn > 3)
        {
            // All quarters had their turn: ground that came to rest drops out.
            auto [x0, z0, x1, z1] = flow.found;
            if (x1 < 0)
                flow = {};
            else
                start(x0, z0, x1, z1);
        }
    }
    void spread(int i0, int j0, int i1, int j1, int di, int dj, Pile pile)
    {
        double s = pile.sign, crown = pile.crown, bed = s > 0 ? 0 : .12, summit = pile.top - crown, crease = std::max(CREASE, .48 / pile.reach);
        auto fresh = [&](int o)
        { return s * (double(H[o]) - B[o]) >= .005; };
        int x0 = RES, x1 = -1, z0 = RES, z1 = -1;
        for (int j = j0; (j1 - j) * dj >= 0; j += dj)
            for (int i = i0, o = j * RES + i0; (i1 - i) * di >= 0; i += di, o += di)
            {
                const double own = s * H[o], west = s * H[o - 1], east = s * H[o + 1], north = s * H[o - RES], south = s * H[o + RES];
                double h = own, a = west > east ? west : east, b = north > south ? north : south, up = a > b ? a : b;
                if (up > h)
                {
                    const double share = R[o] ? R[o] : restAt(i, j), at = clamp((s * up + 10) * 16, 0, 799), level = clamp(at + 50 * share - 25, 0, 799);
                    double rest = (bed + share * profile[int(at)] * strata[int(level)]) * c;
                    if (crown > 0 && up > summit)
                    {
                        // Slopes ease toward the summit under the brush, which rounds it.
                        const double away = std::hypot(i - pile.i, j - pile.j) / pile.reach;
                        if (away < 1.4)
                            rest *= lerp(std::sqrt(std::max(0., pile.top - up) / crown + 0.03), 1, smoothstep(1, 1.4, away));
                    }
                    const double steepX = a > h ? a - h : 0, steepZ = b > h ? b - h : 0;
                    if (steepX * steepX + steepZ * steepZ > rest * rest * 1.0001)
                    {
                        // Only moved ground pushes on. Slopes that were already there may stay, but a pile on them thins out downhill.
                        const double bed0 = s * B[o];
                        double da = 0, db = 0;
                        a = b = -1e3;
                        if (fresh(o + 1))
                            a = east, da = s * B[o + 1] - bed0;
                        if (west > a && fresh(o - 1))
                            a = west, da = s * B[o - 1] - bed0;
                        if (fresh(o - RES))
                            b = north, db = s * B[o - RES] - bed0;
                        if (south > b && fresh(o + RES))
                            b = south, db = s * B[o + RES] - bed0;
                        up = a > b ? a : b;
                        if (up > h)
                        {
                            if (da < 0)
                                da = 0;
                            if (db < 0)
                                db = 0;
                            const double slope = std::sqrt(da * da + db * db), fall = std::max(rest, slope + std::min(0.6 * slope, 0.35 * std::max(0.1 * c, c - slope))), gap = a - b;
                            h = std::max(h, gap >= fall || -gap >= fall ? up - fall : (a + b - std::sqrt(2 * fall * fall - gap * gap)) / 2);
                        }
                    }
                }
                if (s > 0 && h - B[o] > 0.05)
                {
                    // Pools that the gullies leave between spurs silt up.
                    const double low = std::min({west, east, north, south});
                    if (low > h)
                        h = low;
                }
                if (h - s * B[o] > 0.05)
                {
                    // Takes the edge off sharp crests and creases.
                    const double bend = (west + east + north + south) / 4 - h, sharp = bend > 0 ? bend - crease : bend + crease;
                    if (bend * sharp > 0)
                        h += 0.3 * sharp;
                }
                if (h > own && s > 0)
                    h = std::max(own, std::min(h, ceiling(o)));
                const double move = h - own;
                if (move < 5e-4 && move > -5e-4)
                    continue;
                H[o] = static_cast<float>(s * h);
                if (i < x0)
                    x0 = i;
                if (i > x1)
                    x1 = i;
                if (j < z0)
                    z0 = j;
                if (j > z1)
                    z1 = j;
            }
        if (x1 >= x0)
            changed.add(x0, z0), changed.add(x1, z1);
    }
    void brushCliff(double x, double z, double radius, double amount, double level)
    {
        if (K.empty())
            K.resize(RES * RES * 4);
        double reach = radius + 4, blend = 1 - std::exp(-1.5 * amount);
        const double lift = level - hub.ground, wild = smoothstep(2, 6, lift) * smoothstep(3, 8, hub.radius), roll = wild * std::min(1.6, 0.08 * lift);
        const double broad = smoothstep(2.5, 6, hub.radius), dense = lerp(2.4, 1, broad), jut = lerp(0.35, 0.6, broad);
        auto at = [](double v)
        { return std::round((v + 128) / c); };
        const int i0 = static_cast<int>(clamp(at(x - reach), 0, RES - 1)), i1 = static_cast<int>(clamp(at(x + reach), 0, RES - 1)), j0 = static_cast<int>(clamp(at(z - reach), 0, RES - 1)), j1 = static_cast<int>(clamp(at(z + reach), 0, RES - 1));
        changed.reset();
        for (int j = j0; j <= j1; j++)
            for (int i = i0; i <= i1; i++)
            {
                int o = j * RES + i;
                double a = H[o], wx = (i + 0.5) * c - SIZE / 2, wz = (j + 0.5) * c - SIZE / 2, dx = wx - x, dz = wz - z;
                const double out = std::sqrt(dx * dx + dz * dz) - radius * 0.8;
                if (out > reach - radius * 0.8 || level + 0.6 + roll - 4.5 * std::max(0., out - 4.4) < a)
                    continue;
                double goal = level + 0.3 * noise(wx / 6, wz / 6, 64);
                if (roll)
                    goal += roll * clamp(2.4 * noise(wx / 14, wz / 14, 71), -1, 1);
                if (out > -3)
                {
                    int k = o * 4;
                    if (!K[k])
                    {
                        auto block = crag(wx * dense, wz * dense);
                        auto fine = crag(wx * dense * 2.6 + 40, wz * dense * 2.6);
                        K[k] = static_cast<uint8_t>(128 + 126 * block[0]);
                        K[k + 1] = static_cast<uint8_t>(254 * block[1]);
                        K[k + 2] = static_cast<uint8_t>(128 + 126 * fine[0]);
                        K[k + 3] = static_cast<uint8_t>(254 * fine[1]);
                    }
                    // Rock blocks step in and out; each leaves a ledge of its own width part-way down the wall.
                    double e = out + std::min(1.9, 0.3 + radius * 0.25) * (K[k] / 126. - 1) + jut * (K[k + 2] / 126. - 1);
                    const double ledge = (broad * K[k + 1]) / 141;
                    if (roll)
                    {
                        const double rim = smoothstep(-3, -1, out), notch = rim * smoothstep(0.16, 0.05, std::abs(noise(wx / 11, wz / 11, 72))) * smoothstep(-0.05, 0.1, noise(wx / 19, wz / 19, 73));
                        goal -= roll * (0.7 * rim * (K[k + 1] / 254.) + notch);
                        e += 0.9 * wild * notch;
                    }
                    goal += 0.4 * (K[k + 3] / 254. - 0.5) - 4.5 * (clamp(e, 0, 1) + std::max(0., e - 1 - ledge));
                }
                goal = std::min(goal, ceiling(o));
                if (goal <= a)
                    continue;
                H[o] = static_cast<float>(a + std::min(goal - a, (goal - a) * blend + 1.5 * amount) * nearBorder(i, j));
                if (H[o] != a)
                    changed.add(i, j);
            }
    }

  public:
    static void LimitReliefAt(Field& heights, int i)
    {
        heights[i] = std::floor(clamp(heights[i], SEABED, ceiling(i)) * 1024 + .5) / 1024;
    }
    static void LimitRelief(Field& heights)
    {
        for (int i = 0; i < RES * RES; ++i)
            LimitReliefAt(heights, i);
    }
    Sculpt(Field& heights, const Field& baseline, uint32_t key, double sea) : H(heights), B(baseline), seed(key), tide(sea) {}
    void Dab(std::string_view tool, double x, double z, double radius, double strength, double dt, double level, double dx, double dz, double height)
    {
        surface = height;
        if (x + radius + 4 < -128 || x - radius - 4 > 128 || z + radius + 4 < -128 || z - radius - 4 > 128)
            return;
        if (!hub.radius)
            hub = {x, z, radius, height, x, z};
        hub.x = x;
        hub.z = z;
        if (std::hypot(x - hub.sx, z - hub.sz) > radius * .4)
        {
            hub.sx = x;
            hub.sz = z;
            hub.held = hub.rested = 0;
        }
        hub.held += dt;
        if (tool == "raise" || tool == "lower")
            brushPile(tool == "raise" ? 1 : -1, x, z, radius, strength * dt, dt);
        else if (tool == "cliff")
            brushCliff(x, z, radius, strength * dt, level);
        else if (tool == "push")
        {
            int steps = static_cast<int>(std::min(4096., std::ceil(std::hypot(dx, dz) / (radius * .2))));
            for (int i = 0; i < steps; i++)
                brushLand(tool, x + dx * (double(i) / steps - 1), z + dz * (double(i) / steps - 1), radius, std::min(1., strength), level, dx / steps, dz / steps);
        }
        else
            brushLand(tool, x, z, radius, strength * dt, level, 0, 0);
    }
    Extent Finish()
    {
        for (int i = 0; i < 48 && flow.pile.sign; ++i)
            slump(flow.x0, flow.z0, flow.x1, flow.z1, flow.pile);
        Extent area;
        for (int i = 0; i < RES * RES; i++)
        {
            if (H[i] == B[i])
                continue;
            H[i] = static_cast<float>(std::floor(double(H[i]) * 1024 + .5) / 1024);
            if (H[i] != B[i])
                area.add(i % RES, i / RES);
        }
        return area;
    }
};
} // namespace GameEngine::Shadeland::World
