#pragma once
// Adapted from xikhar/shadeland world/cliffs.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandSoil.h"
#include <bitset>

namespace GameEngine::Shadeland::World
{
struct CliffRock
{
    double x, z, scale, yaw, y;
    int cell;
    double high = 0, run = 0, out = 0, skew = 0;
    bool operator==(const CliffRock&) const = default;
};

// Seat the rock against a cross section of the wall. A sloping face can
// shorten a buttress, but its back must remain in contact with the ground.
class CliffSurvey
{
    static constexpr int Side = 43;
    struct Offer
    {
        double x = 0, z = 0, width = 0, high = 0, run = 0, out = 0, skew = 0, nx = 0, nz = 0, foot = 0, rank = 0;
        double steepX = 0, steepZ = 0;
        bool steep = false, known = false;
        int standing = -1;
    };
    Soil soil;
    std::vector<Offer> grid{size_t(Side * Side)};
    std::vector<const CliffRock*> held = std::vector<const CliffRock*>(Side * Side);

    static bool seat(auto level, Offer& rock, double w, double run, double foot, double high, double skew, double proud)
    {
        constexpr double lines[] = {-.42, -.25, -.08, .08, .25, .42};
        constexpr double marks[] = {.15, .3, .45, .6, .7, .8, .88, .95};
        auto front = [](double u, double t)
        { return .27 - .28 * std::abs(u) - .1 * t; };
        double reach[6];
        std::fill_n(reach, 6, run + 2.5);
        double step = std::min(.3, w * .08), limit = .4 + .22 * w, shift = -.35 * w, top = 0;
        for (double t : marks)
        {
            double need = -1e4;
            for (int i = 0; i < 6; i++)
            {
                double u = lines[i];
                auto& d = reach[i];
                while (d > -1.5 && level(u * w, d) < foot + t * high + skew * u * w)
                    d -= step;
                need = std::max(need, d - run * (1 - t) - front(u, t) * w + proud);
            }
            if (need > limit && t > .4)
                break;
            shift = std::max(shift, std::min(need, limit));
            top = t;
        }
        double kept = std::min(top < .95 ? top : 1., 2 * w / high), lean = run * kept, axis = run + shift;
        high *= kept;
        for (double u : {-.48, -.36, -.12, .12, .36, .48})
            for (double v : {-.12, 0., .12})
            {
                double turf = level(u * w, axis - lean + v * w);
                if (turf > foot + .45 * high && turf - level(u * w, axis - lean + v * w + .6) < .5)
                    high = std::min(high, turf + .15 - foot - skew * u * w);
            }
        int seen = 0, loose = 0;
        for (double u : lines)
            for (double t : {.12, .35, .58, .8, .96})
            {
                double y = foot + t * high + skew * u * w, v = axis - lean * t;
                seen += level(u * w, v + front(u, t) * w) < y;
                loose += level(u * w, v - .25 * w) < y - .5;
            }
        if (seen < 14 || loose > 4 || foot + high < -2)
            return false;
        rock.high = high;
        rock.run = lean;
        rock.out = axis;
        return true;
    }

    Offer& offer(int i, int j)
    {
        int id = j * Side + i;
        auto& rock = grid[id];
        if (rock.known)
            return rock;
        rock.known = true;
        const auto* prior = held[id];
        int grassy = 0;
        for (int q = prior ? -1 : 0; q < 16; q++)
        {
            bool old = q < 0;
            double ease = old ? 1.4 : 1;
            double x = old ? prior->x : i * 6 - 128 + (q * 7 % 4 + hash2(i * 16 + q, j, 51)) * 1.5;
            double z = old ? prior->z : j * 6 - 128 + ((q * 7 % 16) / 4 + hash2(i * 16 + q, j, 52)) * 1.5;
            if (soil.heightAt(x, z) < -1 || soil.slopeAt(x, z, 1) * ease < .9)
                continue;
            double ax = old ? std::sin(prior->yaw) : soil.heightAt(x - 2.2, z) - soil.heightAt(x + 2.2, z);
            double az = old ? std::cos(prior->yaw) : soil.heightAt(x, z - 2.2) - soil.heightAt(x, z + 2.2);
            double len = std::hypot(ax, az);
            if (len < .001 * (old ? 1 : std::hypot(len, 4.4)))
                continue;
            double nx = ax / len, nz = az / len;
            auto level = [&](double u, double v)
            { return soil.heightAt(x + nz * u + nx * v, z - nx * u + nz * v); };
            if (!rock.steep)
            {
                rock.steep = true;
                rock.steepX = x;
                rock.steepZ = z;
            }
            for (int up = 0; !old && up < 9 && level(0, -1.2) - level(0, -.4) > .65; up++)
            {
                x -= nx * .6;
                z -= nz * .6;
            }
            double run = .75, foot = level(0, run);
            while (run < 7.5 && foot > -2.5 && foot - std::min({level(0, run + .5), level(0, run + 1), level(0, run + 2)}) > .35)
            {
                run += .5;
                foot = level(0, run);
            }
            double back = clamp(run * .35, .3, .9), crest = level(0, -back), drop = crest - foot;
            if (crest < 1.2 || drop * ease < 1.7 || run > .66 * ease * drop || crest - level(0, 0) > 1.6 * ease || level(0, -2.4) - crest > 1.3 * ease)
                continue;
            if (soil.rockAt(x + nx * run * .35, z + nz * run * .35) < .5)
            {
                if (++grassy > 2)
                    break;
                continue;
            }
            double widest = std::min(std::max(lerp(6.2, 9.4, hash2(i, j, 53)), std::min(.6 * drop, 12.)), 1.9 * drop);
            for (double w = old ? prior->scale : widest; w > 1; w *= .84)
            {
                double a = level(-.4 * w, -back), b = level(.4 * w, -back), low = crest - .3 * ease * drop, least = .5 / ease * drop;
                if (a < low || b < low || a - level(-.4 * w, run * .8) < least || b - level(.4 * w, run * .8) < least)
                    continue;
                int face = 0;
                for (double u : {-.4, 0., .4})
                    for (double v : {.2, .55, .9})
                        face += soil.rockAt(x + nz * u * w + nx * v * run, z - nx * u * w + nz * v * run) > .5;
                if (face * ease < 6)
                    continue;
                double skew = clamp((b - a) / (.8 * w), -.22, .22), brow = crest;
                for (double u : {-.5, -.4, -.2, .2, .4, .5})
                    brow = std::min(brow, level(u * w, -back) - skew * u * w);
                if (crest - brow > .3 * ease * drop || !seat(level, rock, w, run, foot, brow + .15 - foot, skew, .06 * w + .07 * w * hash2(i, j, 55)) || rock.high < 1.19 / ease)
                    continue;
                rock.x = x;
                rock.z = z;
                rock.nx = nx;
                rock.nz = nz;
                rock.foot = foot;
                rock.width = w;
                rock.skew = skew;
                rock.rank = hash2(i, j, 54) + (prior ? 1 : 0);
                return rock;
            }
        }
        return rock;
    }
    bool stands(int i, int j)
    {
        auto& a = offer(i, j);
        if (a.standing >= 0)
            return a.standing != 0;
        a.standing = 1;
        for (int v = std::max(0, j - 2); v <= std::min(Side - 1, j + 2); v++)
            for (int u = std::max(0, i - 2); u <= std::min(Side - 1, i + 2); u++)
            {
                auto& b = offer(u, v);
                if (b.width && b.rank > a.rank && std::hypot(b.x - a.x, b.z - a.z) <= .42 * (a.width + b.width) && stands(u, v))
                {
                    a.standing = 0;
                    return false;
                }
            }
        return true;
    }
    void emit(int i, int j, std::vector<CliffRock>& out)
    {
        auto& a = offer(i, j);
        int id = j * Side + i;
        auto chance = [&](int k, int s)
        { return hash2(i * 32 + k, j, s); };
        auto round = [](double n)
        { return std::floor(n * 1000 + .5) / 1000; };
        if (!a.width)
        {
            if (!a.steep || chance(0, 61) > .3)
                return;
            double x = a.steepX, z = a.steepZ, size = lerp(1.2, 2.3, chance(0, 62));
            double levels[] = {soil.heightAt(x + 3, z), soil.heightAt(x - 3, z), soil.heightAt(x, z + 3), soil.heightAt(x, z - 3)};
            auto [lo, hi] = std::ranges::minmax(levels);
            if (soil.rockAt(x, z) > .5 && hi - lo < 1.7)
                out.push_back({round(x), round(z), round(size), round(chance(0, 63) * Tau), round(soil.heightAt(x, z) - size * .28), id});
            return;
        }
        if (!stands(i, j))
            return;
        double w = a.width;
        out.push_back({round(a.x), round(a.z), round(w), round(std::atan2(a.nx, a.nz)), round(a.foot), id, round(a.high), round(a.run), round(a.out), round(a.skew)});
        int n = int(std::round((5 + chance(0, 64) * 5) * std::min(1., w / 5)));
        for (int k = 0; k < n; k++)
        {
            bool big = k < 1 + chance(1, 64);
            double scale = big ? lerp(.22, .32, chance(k, 65)) * w : (.35 + .8 * sq(chance(k, 65))) * std::min(1., w / 4);
            double u = (chance(k, 66) - .5) * w * 1.15, d = a.out + .16 * w + (big ? .3 : lerp(.2, 2.6, chance(k, 67)));
            double x = a.x + a.nx * d + a.nz * u, z = a.z + a.nz * d - a.nx * u, y = soil.heightAt(x, z);
            if (y < a.foot + 2 && y + scale * .6 > -2)
                out.push_back({round(x), round(z), round(scale), round(chance(k, 68) * Tau), round(y - scale * .12), id});
        }
    }

  public:
    using Cleared = std::bitset<Side * Side>;
    explicit CliffSurvey(Soil surface) : soil(surface) {}
    std::vector<CliffRock> Dress(const std::vector<CliffRock>& previous = {}, Extent area = {0, 0, 1023, 1023}, Cleared erased = {})
    {
        // A 13 m footprint and two cells of overlap cover neighbouring offers.
        auto cell = [](int t)
        { return std::clamp(t / 24, 0, Side - 1); };
        int x0 = cell(area.x0 - 100), x1 = cell(area.x1 + 101), z0 = cell(area.z0 - 100), z1 = cell(area.z1 + 101);
        std::vector<CliffRock> result;
        for (const auto& r : previous)
        {
            if (r.high)
                held[r.cell] = &r;
            int x = r.cell % Side, z = r.cell / Side;
            if (x < x0 || x > x1 || z < z0 || z > z1)
                result.push_back(r);
        }
        for (int j = z0; j <= z1; j++)
            for (int i = x0; i <= x1; i++)
                if (!erased[j * Side + i])
                    emit(i, j, result);
        return result;
    }
};
} // namespace GameEngine::Shadeland::World
