#pragma once
// Adapted from xikhar/shadeland props/grass.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandSoil.h"
#include <glm/glm.hpp>
#include <unordered_map>
namespace GameEngine::Shadeland::World
{
class Meadow
{
    static constexpr int TURF = 3, MEADOW = 0, TALL = 1, HANGING = 2, MOSS = 3, CLOVER = 4, ROSETTE = 5, SPEEDWELL = 6;
    static constexpr double SPACING = .0625, HERB_CELL = .08, FAN_CELL = 2.6, VERGE_CELL = .48, LEAN = .17, Lens = .3152987888789835;
    struct Tuft
    {
        glm::vec3 Root;
        float Size, Kind, Seed, X, Z, Stalks, Color;
    };
    struct Planter : Soil
    {
        std::vector<Tuft>& plants;
        bool put(double x, double y, double z, double size, double kind, double seed, double lx, double lz, double stalks = 0, double color = 0)
        {
            plants.push_back({{x, y, z}, float(size), float(kind), float(seed), float(lx), float(lz), float(stalks), float(color)});
            return true;
        }
        double allowed(double x, double z, double luck)
        {
            if (painted(x, z, 3) > .5)
                return 0;
            if (painted(x, z, 0) < .45)
                return 1;
            double deep = std::min({painted(x - .6, z, 0), painted(x + .6, z, 0), painted(x, z - .6, 0), painted(x, z + .6, 0)});
            return deep < .5 && luck < .3 ? .6 : 0;
        }
        bool meadow(int level, int i, int j)
        {
            const double k = (1 << level), a = i * k, b = j * k, cell = SPACING * k;
            const int ai = static_cast<int>(a), bi = static_cast<int>(b);
            const double rx = hash2(ai, bi, 1), rz = hash2(ai, bi, 2), x = (i + (rx - 0.5) * 0.9) * cell, z = (j + (rz - 0.5) * 0.9) * cell;
            if (std::max(std::abs(x), std::abs(z)) > 256 * 0.49)
                return false;
            const double y = heightAt(x, z);
            if (y - tide < 0.7)
                return false;
            const double luck = hash2(ai, bi, 3), r = hash2(ai, bi, 4), seed = hash2(ai, bi, 5), hold = allowed(x, z, luck);
            if (!hold)
                return false;
            if (hold < 1)
                return level >= TURF && put(x, y, z, hold * (0.3 + 0.3 * r), TALL, seed, 0, 0);
            const double cover = grassAt(x, z);
            // Thin turf on worn ground: a few short tufts, seen from close by only.
            if (cover < 0.45)
                return cover > 0.22 && level < TURF && luck < 0.4 && put(x, y, z, 0.06 + 0.07 * r, MEADOW, seed, 0, 0);

            // Tufts hang over the brink of a drop, not down an even slope.
            const double e = 1.5, west = heightAt(x - e, z), east = heightAt(x + e, z), north = heightAt(x, z - e), south = heightAt(x, z + e);
            auto drop = [&](double h)
            { return std::max(y - h - 1, 0.); };
            double fx = drop(east) - drop(west), fz = drop(south) - drop(north), fall = std::hypot(fx, fz);
            if (fall > 0.45 && y - heightAt(x - (fx / fall) * e, z - (fz / fall) * e) > -0.7)
                return level > 0 && put(x, y, z, level < TURF ? 0.2 + 0.2 * r : 0.45 + 0.3 * r, HANGING, seed, fx / fall, fz / fall);

            // Tufts are tallest in the heart of a clump and dwindle toward the clearings, where only the finest layers grow.
            const double wide = (1 << std::max(0, level - TURF - 1)), clump = noise2(x / (4.5 * wide), z / (4.5 * wide), 31) + 0.45 * noise2(x / (1.7 * wide), z / (1.7 * wide), 32);
            const double heart = smoothstep(0, 0.7, clump);
            double size;
            if (level < TURF)
            {
                if (luck > (level ? 0.7 : 0.6) + 0.3 * smoothstep(-0.4, 0.1, clump))
                    return false;
                size = 0.07 + 0.03 * level + 0.08 * r + 0.16 * heart;
            }
            else
            {
                // Clearings keep every other tuft, and a low one.
                const double open = clump < 0.3 * luck - 0.12;
                if (open && r > 0.5)
                    return false;
                size = open ? 0.18 + 0.32 * r : 0.22 + 0.3 * heart * (0.6 + 0.8 * r);
            }
            const double drift = noise2(x / 7, z / 7, 41) + 0.3 * (r - 0.5);
            double stalks = 0, colour = 0;
            if (level > 1 && drift > 0.05 && hash2(ai, bi, 6) < 0.03 + 0.09 * level)
            {
                stalks = 1 + std::floor(2.99 * hash2(ai, bi, 7));
                const double hue = noise2(x / 8, z / 8, 43) + 0.9 * (hash2(ai, bi, 8) - 0.5);
                colour = hue < 0.02 ? 1 : hue < 0.3 ? 2
                                      : hue < 0.62  ? (noise2(x / 11, z / 11, 44) > 0.42 ? 5 : 3)
                                                    : 4;
                size = clamp(size, 0.2, 0.36);
            }
            // Grasses in seed stand in drifts of their own and show close to the eye only.
            if (level < TURF && !stalks && noise2(x / 5, z / 5, 45) > 0.15 && hash2(ai, bi, 9) < 0.05)
            {
                stalks = 1 + std::floor(1.99 * hash2(ai, bi, 7));
                size = 0.2 + 0.1 * r;
            }
            return put(x, y, z, size, MEADOW, seed, ((west - east) / e) * LEAN, ((north - south) / e) * LEAN, stalks, colour);
        }

        /** Herb of generation `level` in cell (i, j). Moss, clover and speedwell each keep to their own patches, with quiet ground between. */
        bool herb(int level, int i, int j)
        {
            const double k = 1. / (1 << level), cell = HERB_CELL * k, n = 100 + level * 10;
            const uint32_t nu = static_cast<uint32_t>(n);
            const double x = (i + hash2(i, j, nu + 1)) * cell, z = (j + hash2(i, j, nu + 2)) * cell;
            if (std::max(std::abs(x), std::abs(z)) > 256 * 0.49)
                return false;
            const double y = heightAt(x, z);
            if (y - tide < 0.7 || grassAt(x, z) < 0.22 || allowed(x, z, 1) < 1 || slopeAt(x, z) > 0.9)
                return false;
            const double luck = hash2(i, j, nu + 3), r = hash2(i, j, nu + 4), wide = 0.4 + 0.6 * k;
            const double damp = noise2(x / (1.5 * wide), z / (1.5 * wide), nu + 5), patch = noise2(x / (0.8 * wide), z / (0.8 * wide), nu + 6) + 0.4 * noise2(x / 3.1, z / 3.1, 62);
            const double kind = damp > 0.28 && luck < 0.3 ? MOSS : patch > 0 && luck < 0.05 + 0.5 * patch ? CLOVER
                                                               : damp < -0.25 && luck < 0.16              ? SPEEDWELL
                                                               : luck > 0.88                              ? ROSETTE
                                                                                                          : -1;
            return kind > 0 && put(x, y, z, (kind == MOSS ? 0.08 + 0.04 * r : kind == CLOVER ? 0.048 + 0.026 * r
                                                                                             : 0.036 + 0.03 * r) *
                                                k,
                                   kind, hash2(i, j, nu + 7), 0, 0);
        }

        /** Beach grass: fan `n` of the group in cell (i, j). Groups stand on the border of green and sand, with long gaps between them. */
        bool fan(int i, int j, int n)
        {
            const double turn = hash2(i, j, 21) * Tau;
            double x = (i + 0.15 + 0.7 * hash2(i, j, 22)) * FAN_CELL, z = (j + 0.15 + 0.7 * hash2(i, j, 23)) * FAN_CELL;
            if (heightAt(x, z) - tide < 0.75)
                return false;
            if (noise2(x / 8, z / 8, 51) + 0.4 * (hash2(i, j, 24) - 0.5) < -0.05 || (n == 2 && hash2(i, j, 25) < 0.4))
                return false;
            const double e = 1.3, west = grassAt(x - e, z), east = grassAt(x + e, z), north = grassAt(x, z - e), south = grassAt(x, z + e);
            const double around = (west + east + north + south) / 4;
            if (around < 0.1 || around > 0.85)
                return false;
            if (n)
            {
                const double a = turn + n * 2.4, d = 0.3 + 0.45 * hash2(i, j, 26 + n);
                x += std::cos(a) * d;
                z += std::sin(a) * d;
            }
            const double y = heightAt(x, z), hold = allowed(x, z, hash2(i, j, 30 + n));
            if (!hold || y - tide < 0.7 || slopeAt(x, z) > 0.6 || rockAt(x, z) > 0.5)
                return false;
            // The whole group bends one way: out over the sand and off to one side.
            const double ox = west - east + 0.8 * std::cos(turn), oz = north - south + 0.8 * std::sin(turn), l = std::hypot(ox, oz) + 1e-3, bow = 0.3 + 0.35 * hash2(i, j, 34);
            const double size = hold * (0.75 + 0.4 * hash2(i, j, 35)) * (n == 0 ? 1 : n == 1 ? .72
                                                                                             : .5);
            return put(x, y, z, size, TALL, hash2(i, j, 36 + n), (ox / l) * bow, (oz / l) * bow, n ? 0 : std::floor(3.99 * hash2(i, j, 40)));
        }

        /** Clump on the line where green meets sand, in cell (i, j). A third of them lean out over the sand; short gaps stay open. */
        bool verge(int i, int j)
        {
            const double x = (i + hash2(i, j, 61)) * VERGE_CELL, z = (j + hash2(i, j, 62)) * VERGE_CELL;
            if (std::max(std::abs(x), std::abs(z)) > 256 * 0.49)
                return false;
            const double y = heightAt(x, z);
            if (y - tide < 0.7)
                return false;
            // Sand ends at the foot of the dunes or where a visitor painted; looking at the cover is dear, so skip the rest.
            if ((y < 1.05 || y > 2.1) && painted(x, z, 0) + painted(x, z, 1) < 0.02)
                return false;
            if (noise2(x / 1.9, z / 1.9, 63) < -0.4 || !allowed(x, z, 1))
                return false;
            const auto [grass, rock] = coverAt(x, z);
            if (grass < 0.3 || rock > 0.3)
                return false;
            const double e = 0.7, ox = grassAt(x - e, z) - grassAt(x + e, z), oz = grassAt(x, z - e) - grassAt(x, z + e), l = std::hypot(ox, oz);
            if (l < 0.35)
                return false;
            // Clumps crowd toward the sand, so that they stand over the line itself.
            const double r = hash2(i, j, 64), bow = (hash2(i, j, 65) < 0.35 ? 0.75 : 0.2) / l, px = x + (ox / l) * 0.3, pz = z + (oz / l) * 0.3;
            return put(px, heightAt(px, pz), pz, 0.28 + 0.27 * r * r, TALL, hash2(i, j, 66), ox * bow, oz * bow);
        }
    };
    struct Layer
    {
        double width, reach;
    };
    static constexpr Layer layers[] = {{.64, 4.4}, {.32, 2.1}, {.16, 1}, {.5, 2.7}, {1, 9.5}, {2, 22}, {4, 66}, {8, 132}, {16, 264}, {32, 528}, {64, 1056}, {20.8, 260}, {5.76, 115}};
    struct Tile
    {
        std::vector<Tuft> plants;
        uint64_t pass;
        double x, z, w;
        void Populate(Soil soil, int layer, int i, int j)
        {
            Planter p{soil, plants};
            if (layer == 11)
            {
                for (int v = 0; v < 8; v++)
                    for (int u = 0; u < 8; u++)
                        for (int n = 0; n < 3; n++)
                            p.fan(i * 8 + u, j * 8 + v, n);
            }
            else if (layer == 12)
            {
                for (int v = 0; v < 12; v++)
                    for (int u = 0; u < 12; u++)
                        p.verge(i * 12 + u, j * 12 + v);
            }
            else if (layer < 3)
            {
                for (int v = 0; v < 8; v++)
                    for (int u = 0; u < 8; u++)
                        p.herb(layer, i * 8 + u, j * 8 + v);
            }
            else
                for (int v = 0; v < 4; v++)
                    for (int u = 0; u < 4; u++)
                        for (int k = 1; k <= 3; k++)
                            p.meadow(layer - 3, i * 8 + u * 2 + (k & 1), j * 8 + v * 2 + (k >> 1));
        }
    };
    std::unordered_map<uint32_t, Tile> tiles;
    uint64_t pass = 0;
    glm::mat4 last{};
    void add(int layer, const Tuft& t, double d)
    {
        bool herbs = layer < 3, tall = t.Kind == TALL;
        int level = layer - 3;
        double reach = layers[layer].reach * (layer == 11 && t.Stalks == 0 ? .45 : 1);
        double near = 1 - smoothstep(.7, 1, d * (1 + .4 * t.Seed) / reach);
        if (near <= 0 || Streams[0].size() >= 16384 * 4)
            return;
        double grow = herbs ? 1 : std::min(std::sqrt(std::max(d / (tall ? 14 : 12), 1.)), tall ? 2.6 : 4.);
        double size = t.Size * near * grow, px = size * 882 / (2 * Lens * std::max(.0001, d));
        if (px < 1.5)
            return;
        double many = t.Kind == MOSS ? 15 : tall ? clamp((layer == 12 ? 9 : 5) + .14 * px, 5, 26)
                                                 : clamp(3.6 + .085 * px, 4, !herbs && level < TURF ? 9 : 15);
        float index = static_cast<float>(Streams[0].size() / 4);
        Streams[0].insert(Streams[0].end(), {t.Root.x, t.Root.z, float(size), float(many)});
        Streams[1].insert(Streams[1].end(), {t.Kind, t.Seed, t.X, t.Z});
        auto push = [&](int batch, float stalk = 0, float species = 0, float petals = 0)
        {
            auto& out = Streams[batch];
            out.insert(out.end(), {index, stalk, species, petals});
        };
        if (t.Kind >= CLOVER)
        {
            push(14 + (px > 80 ? 2 : px > 38 ? 1
                                             : 0));
            if (px > 20)
                push(18);
            return;
        }
        int blade = many <= 5 && px <= 30 ? 0 : many <= 9 ? (px <= 80 ? 1 : 2)
                                            : many <= 15  ? (px <= 80 ? 3 : 4)
                                                          : 5;
        push(2 + blade);
        if (tall ? layer == 11 : t.Kind == MEADOW && level >= TURF && px > 20)
            push(18);
        if (tall && d < 60)
            push(17);
        int detail = px > 160 ? 2 : px > 40 ? 1
                                            : 0;
        for (int i = 0; i < t.Stalks; i++)
            push((t.Color ? 8 : 11) + detail, static_cast<float>(i), t.Color, t.Color ? static_cast<float>(5 + detail * 4) : 0.0f);
    }

  public:
    std::array<Field, 19> Streams;
    void Invalidate(Extent area)
    {
        pass++;
        last = glm::mat4(0.f);
        std::erase_if(tiles, [&](const auto& pair)
                      {
            const auto& t=pair.second;
            return t.x+t.w>=area.x0*.25-130&&t.x<=area.x1*.25-126&&t.z+t.w>=area.z0*.25-130&&t.z<=area.z1*.25-126; });
    }
    void Gather(const Soil& soil, const glm::mat4& matrix, glm::vec3 eye, glm::vec3 fwd, glm::vec3 right, glm::vec3 up, double tangent, double aspect)
    {
        if (pass && last == matrix)
            return;
        ++pass;
        last = matrix;
        for (auto& stream : Streams)
            stream.clear();
        double zoom = tangent / Lens, tanX = tangent * aspect, secX = std::hypot(1., tanX), secY = std::hypot(1., tangent);
        auto sees = [&](glm::vec3 d, double r)
        {
            double f = glm::dot(d, fwd);
            return f > -r && std::abs(glm::dot(d, right)) - f * tanX < r * secX && std::abs(glm::dot(d, up)) - f * tangent < r * secY;
        };
        for (int l = 0; l < int(std::size(layers)); l++)
        {
            double w = layers[l].width, reach = layers[l].reach / zoom, r = w * .9 + 1.5;
            if (std::abs(eye.x) > reach + 128 || std::abs(eye.z) > reach + 128)
                continue;
            int i0 = static_cast<int>(std::floor(std::max(eye.x - reach, -128.) / w)), i1 = static_cast<int>(std::floor(std::min(eye.x + reach, 127.999) / w));
            int j0 = static_cast<int>(std::floor(std::max(eye.z - reach, -128.) / w)), j1 = static_cast<int>(std::floor(std::min(eye.z + reach, 127.999) / w));
            for (int j = j0; j <= j1; j++)
                for (int i = i0; i <= i1; i++)
                {
                    double x = (i + .5) * w, z = (j + .5) * w;
                    glm::vec3 delta = glm::vec3(x, soil.heightAt(x, z), z) - eye;
                    if (glm::dot(delta, delta) > sq(reach + r) || !sees(delta, r))
                        continue;
                    auto [it, inserted] = tiles.try_emplace((l << 24) + ((j + 2048) << 12) + i + 2048);
                    auto& tile = it->second;
                    if (inserted)
                    {
                        tile.x = i * w;
                        tile.z = j * w;
                        tile.w = w;
                        tile.Populate(soil, l, i, j);
                    }
                    tile.pass = pass;
                    for (auto& t : tile.plants)
                    {
                        auto d = t.Root - eye;
                        if (sees(d, t.Size * 2 + .3))
                            add(l, t, glm::length(d) * zoom);
                    }
                    if (Streams[0].size() >= 16384 * 4)
                        break;
                }
        }
        if (tiles.size() > 9000)
            std::erase_if(tiles, [&](const auto& x)
                          { return x.second.pass != pass; });
    }
};
} // namespace GameEngine::Shadeland::World
