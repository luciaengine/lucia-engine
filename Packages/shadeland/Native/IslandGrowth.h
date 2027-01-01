#pragma once
// Adapted from xikhar/shadeland world/scatter.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "IslandCliffs.h"
#include <nlohmann/json.hpp>
namespace GameEngine::Shadeland::World
{
// Survey in two-meter cells. Jitter candidates in continuous space, then test
// the actual root against the settled surface and the pre-stroke shoreline.
class Habitats
{
    struct Site
    {
        double x, z, scale = 0;
    };
    struct Cell
    {
        double h, s, sea, wall, land, hollow;
    };
    const Soil soil;
    const Field& before;
    Extent region;
    bool young;
    Random random;
    nlohmann::json& output;
    std::vector<Cell> cells;
    double density = 0;
    enum Kind
    {
        Palm,
        Tree,
        Bush,
        Plant,
        Rock,
        Stack,
        Shell,
        Pebble,
        Wood,
        Slab,
        Count
    };
    static constexpr const char* names[] = {"palm", "tree", "bush", "plant", "rock", "stack", "shell", "pebble", "driftwood", "slab"};
    std::array<std::vector<Site>, Count> items;
    static int grid(double x) { return std::clamp(int(std::floor(x * .5 + 64)), 0, 127); }
    static double at(int i) { return i * .25 - 128; }
    double between(double a, double b) { return lerp(a, b, random()); }
    Site around(Site p, double lo, double hi)
    {
        double angle = random() * Tau, r = between(lo, hi);
        return {p.x + std::cos(angle) * r, p.z + std::sin(angle) * r};
    }
    bool clear(Kind type, Site p, double distance) const
    {
        return std::ranges::none_of(items[type], [&](Site q)
                                    { return sq(p.x - q.x) + sq(p.z - q.z) <= sq(distance); });
    }
    bool raised(Site p) const
    {
        if (!young)
            return true;
        if (p.x <= at(region.x0) || p.z <= at(region.z0) || p.x >= at(region.x1 + 1) || p.z >= at(region.z1 + 1))
            return false;
        return before[int((p.z + 128) * 4) * 1024 + int((p.x + 128) * 4)] <= 1;
    }
    bool fresh(Site p) const { return raised(p) && soil.heightAt(p.x, p.z) > std::max(1., soil.tide + .35); }
    bool brink(Site p, double r) const
    {
        double floor = soil.heightAt(p.x, p.z) - .4 - r;
        for (int i = 0; i < 8; i++)
            if (soil.heightAt(p.x + r * std::cos(Tau * i / 8), p.z + r * std::sin(Tau * i / 8)) < floor)
                return true;
        return false;
    }
    void add(Kind type, Site p, double scale)
    {
        auto rounded = [](double v)
        { return std::floor(v * 1000 + .5) / 1000; };
        items[type].push_back({rounded(p.x), rounded(p.z), rounded(scale)});
        output.push_back({{"tool", names[type]}, {"x", rounded(p.x)}, {"z", rounded(p.z)}, {"scale", rounded(scale)}, {"yaw", rounded(random() * Tau)}, {"natural", true}});
    }
    void survey()
    {
        constexpr int n = 128;
        cells.resize(n * n);
        Field heights(n * n);
        int dry = 0;
        for (int k = 0; k < n * n; k++)
        {
            double x = (k % n) * 2 - 127, z = (k / n) * 2 - 127;
            auto& cell = cells[k];
            heights[k] = static_cast<float>(soil.heightAt(x, z));
            cell.h = heights[k];
            cell.s = float(soil.slopeAt(x, z, 1));
            if (cell.h > 0)
                dry += 4;
        }
        if (!young)
            density = clamp(dry / 17000., .3, 1.25);
        blur(heights, n, n, 3);
        for (int k = 0; k < n * n; k++)
            cells[k].hollow = heights[k] - cells[k].h;
        auto spread = [&](auto field, auto test)
        {
            for (auto& cell : cells)
                cell.*field = test(cell) ? 0 : 10000;
            for (int s : {1, -1})
                for (int k = 0; k < n * n; k++)
                {
                    int o = s > 0 ? k : n * n - 1 - k, i = o % n, row = o - s * n;
                    auto& d = cells[o].*field;
                    if (i - s >= 0 && i - s < n)
                        d = std::min(d, cells[o - s].*field + 2);
                    if (row < 0 || row >= n * n)
                        continue;
                    d = std::min(d, cells[row].*field + 2);
                    if (i > 0)
                        d = std::min(d, cells[row - 1].*field + 2.828);
                    if (i < n - 1)
                        d = std::min(d, cells[row + 1].*field + 2.828);
                }
        };
        spread(&Cell::sea, [](Cell a)
               { return a.h < 0; });
        spread(&Cell::land, [](Cell a)
               { return a.h > 0; });
        spread(&Cell::wall, [](Cell a)
               { return a.h > -1.5 && a.s > 1.3; });
    }
    // Points are sampled lazily. Picking a point and planting its family share
    // one random stream, including the last candidate when a quota fills.
    void visit(auto test, auto next)
    {
        std::vector<int> eligible;
        for (int j = grid(at(region.z0)); j <= grid(at(region.z1 + 1)); j++)
            for (int i = grid(at(region.x0)); i <= grid(at(region.x1 + 1)); i++)
                if (test(cells[j * 128 + i]))
                    eligible.push_back(j * 128 + i);
        for (size_t k = eligible.size(); k > 0; k--)
        {
            size_t q = size_t(random() * k);
            int o = eligible[q];
            eligible[q] = eligible[k - 1];
            if (!next(Site{(o % 128 + random()) * 2 - 128, (o / 128 + random()) * 2 - 128}))
                break;
        }
    }
    void fill(Kind kind, int n, auto test, auto place)
    {
        const auto limit = items[kind].size() + n;
        visit(test, [&](Site p)
              {if(items[kind].size()>=limit)return false;place(p);return true; });
    }
    int share(int n) { return int(std::floor(n * density + (young ? random() : .5))); }
    Site seaward(Site p) const
    {
        int i = std::clamp(grid(p.x), 2, 125) + 128 * std::clamp(grid(p.z), 2, 125);
        double x = cells[i - 2].sea - cells[i + 2].sea, z = cells[i - 256].sea - cells[i + 256].sea, l = std::hypot(x, z);
        return l ? Site{x / l, z / l} : Site{};
    }
    double hollow(Site p) const { return cells[grid(p.x) + 128 * grid(p.z)].hollow; }
    void plant(int palms, int trees, int bushes, int plants, double broad)
    {
        size_t end[] = {items[Palm].size() + palms, items[Tree].size() + trees, items[Bush].size() + bushes, items[Plant].size() + plants};
        auto full = [&](Kind type)
        { return items[type].size() >= end[type]; };
        auto allowed = [&](Site p, bool tall)
        { return !young || (fresh(p) && !brink(p, tall ? 3.6 : 1.8)); };
        auto grow = [&](Kind type, Site p, double gap, double scale, int variant = 0, double tint = -1, double lean = 0)
        {
            bool tall = type == Palm || type == Tree;
            if (full(type) || soil.heightAt(p.x, p.z) < (type == Plant ? .95 : 1.15) || !allowed(p, tall) ||
                soil.slopeAt(p.x, p.z) > (!young ? .8 : tall ? .95
                                                             : 1.3) ||
                !clear(type, p, gap) || soil.rockAt(p.x, p.z) > .25)
                return false;
            add(type, p, scale);
            if (variant)
                output.back()["variant"] = variant;
            if (tint >= 0)
                output.back()["tint"] = clamp(tint);
            if (type == Palm && variant)
                output.back()["lean"] = lean;
            return true;
        };
        auto bush = [&](Site p, double size, bool low = false, double tint = -1)
        {
            constexpr int shapes[][4] = {{1, 5, 4, 1}, {2, 4, 2, 5}};
            int variant = low && random() < .07 ? 3 : shapes[low][int(random() * 4)];
            grow(Bush, p, 1.15, size, variant, tint);
        };
        std::vector<Site> hubs, beach;
        for (int band = 0; band < 2; band++)
            visit([&](Cell a)
                  { return a.h > (band ? 2 : 1.2) && a.h < (band ? 3.2 : 2) && a.s < .4 && a.sea > (young ? 3 : 5) && a.sea < 32 && a.wall > 6; },
                  [&](Site p)
                  {beach.push_back(p);return true; });
        for (Site p : beach)
        {
            if (full(Palm))
                break;
            if (!clear(Palm, p, 11) || std::ranges::any_of(hubs, [&](Site q)
                                                           { return std::hypot(q.x - p.x, q.z - p.z) < 16; }))
                continue;
            auto dir = seaward(p);
            int n = 2 + int(4 * std::pow(random(), .35));
            double tall = between(9.6, 11);
            for (int i = 0, t = 0; i < n && t < n * 6; t++)
            {
                Site q = i ? around(p, 2, 2 + n * .75) : p;
                bool bends = random() < .65;
                double lean = bends ? std::atan2(dir.z, dir.x) + between(-.5, .5) : 0;
                int variant = bends ? 1 + int(random() * 3) : 0;
                if (grow(Palm, q, 2, std::max(8., tall * (i ? between(.72, .98) : 1)), variant, -1, lean))
                    ++i;
                else if (!i)
                    break;
            }
            if (clear(Palm, p, .1))
                continue;
            hubs.push_back(p);
            double side = between(-2, 2), length = between(6, 9);
            for (int i = 0, m = 8 + int(random() * 4); i < m; i++)
            {
                double u = side + length * (2 * (i + random()) / m - 1), v = .6 + 3 * random();
                bush({p.x - dir.x * v - dir.z * u, p.z - dir.z * v + dir.x * u}, between(1.1, 1.7), true);
            }
        }
        struct Thicket
        {
            Site p;
            double reach, gap;
        };
        std::vector<Thicket> thickets;
        if (young)
            visit([](Cell a)
                  { return a.h > 1.6 && a.s < 1.2 && a.sea > 3; }, [&](Site p)
                  {
            if(full(Bush)||(full(Tree)&&thickets.size()>2))return false;
            int n=full(Tree)?0:int(std::round(6*std::pow(random(),1.5)));
            double reach=1.4+.6*n;
            if(!allowed(p,n>0)||std::ranges::any_of(thickets,[&](Thicket t){return std::hypot(t.p.x-p.x,t.p.z-p.z)<reach+t.reach+t.gap;}))return true;
            thickets.push_back({p,reach,between(3,15)});
            double a=random()*Tau,c=std::cos(a),s=std::sin(a),flat=between(.4,.8);
            auto near=[&](double lo,double hi){auto q=around({},lo,hi);return Site{p.x+q.x*c-q.z*flat*s,p.z+q.x*s+q.z*flat*c};};
            for(int i=0,t=0;i<n&&t<n*5;t++){
                double size=i?between(3.7,6.2):between(3.8,5.6+.4*n);
                auto q=i?near(1.5,reach):p;
                if(grow(Tree,q,2.2,size,size<4.6?3:0,between(.25,.95)))i++;
            }
            for(int i=2+int(std::round(n*between(.8,1.8)));i>0;i--){
                auto q=near(.4,reach+1.2);double size=between(.7,2.2);
                bush(q,size,true,between(.5,1));
            }
            for(int i=int(random()*4);i>0;i--){auto q=near(.6,reach+1.6);grow(Plant,q,.7,between(.6,1.4));}
            return true; });
        auto tree = [&](Site p, double size, double tint)
        {
            auto dir = seaward(p);
            for (auto q : items[Palm])
            {
                double x = p.x - q.x, z = p.z - q.z, d = std::hypot(x, z);
                if (d < 5 || (d < 7 && x * dir.x + z * dir.z > 0))
                    return false;
            }
            return grow(Tree, p, 3, size, 0, tint);
        };
        std::vector<Site> valleys, grown;
        visit([](Cell a)
              { return a.h > 2.4 && a.s < .65 && a.sea > 12 && a.hollow > .25; }, [&](Site p)
              {valleys.push_back(p);return true; });
        auto score = [&](Site p)
        { return hollow(p) + .7 * noise2(p.x / 26, p.z / 26, 91); };
        std::stable_sort(valleys.begin(), valleys.end(), [&](Site a, Site b)
                         { return score(a) > score(b); });
        for (auto p : valleys)
        {
            if (young || items[Tree].size() >= end[Tree] - std::round(trees * .12))
                break;
            if (std::ranges::any_of(grown, [&](Site q)
                                    { return std::hypot(q.x - p.x, q.z - p.z) < 19; }))
                continue;
            int n = std::max(3, int(std::round(between(9, 12) - 2.5 * grown.size())));
            double a = std::atan2(soil.heightAt(p.x - 4, p.z) - soil.heightAt(p.x + 4, p.z), soil.heightAt(p.x, p.z + 4) - soil.heightAt(p.x, p.z - 4));
            double c = std::cos(a), s = std::sin(a), length = 1.5 + n * .9, width = 2.5 + n * .15;
            auto spot = [&](double u, double v)
            { return Site{p.x + u * c - v * s, p.z + u * s + v * c}; };
            int i = 0;
            for (int t = 0; i < n && t < n * 6; t++)
            {
                double u = i ? between(-1, 1) : 0, v = i ? between(-1, 1) : 0, r = std::hypot(u, v);
                if (r > 1)
                    continue;
                auto q = spot(u * length, v * width);
                double size = between(6, 7.8) * (1 - .3 * r), tint = .78 - (random() < .12 ? .35 : 0);
                if (tree(q, size, tint + between(-.1, .12)))
                    i++;
            }
            if (!i)
                continue;
            grown.push_back(p);
            for (int k = int(std::round((length + width) / broad)); k > 0; k--)
            {
                double angle = random() * Tau, r = 1.1 * std::sqrt(between(.15, 1)), size = between(1.3, 2.4) * broad;
                bush(spot(std::cos(angle) * r * length, std::sin(angle) * r * width), size, true, between(.65, 1));
            }
        }
        visit([](Cell a)
              { return a.h > 2.6 && a.s < .55 && a.sea > 12; }, [&](Site p)
              {
            if(young||full(Tree))return false;
            if(clear(Tree,p,9)){double size=between(4.6,6.2);tree(p,size,between(.2,.6));}
            return true; });
        int left = int(end[Bush] - items[Bush].size());
        if (!young)
            fill(Bush, int(std::round(left * .35)), [](Cell a)
                 { return a.h > 4 && a.s < .7 && a.wall < 5; }, [&](Site p)
                 { bush(p, between(.8, 1.6)); });
        fill(Bush, int(std::round(left * (young ? .3 : .5))), [](Cell a)
             { return a.h > 1.5 && a.h < 2.6 && a.s < .5 && a.sea < 30; }, [&](Site p)
             {
            if(noise2(p.x/15,p.z/15,92)<(young?.15:0))return;
            auto dir=seaward(p);
            for(int i=0,m=3+int(random()*4);i<m;i++){
                Site q{p.x-dir.z*(i-m*.5)*1.5+between(-.6,.6),p.z+dir.x*(i-m*.5)*1.5+between(-.6,.6)};
                bush(q,between(1,1.6),true);
            } });
        fill(Bush, left, [&](Cell a)
             { return a.h > 3 && a.s < (young ? 1.2 : .7); }, [&](Site p)
             { bush(p, between(.7, 1.5)); });
        auto leaves = [&](Site p, double lo, double hi)
        {auto q=around(p,lo,hi);grow(Plant,q,.7,between(.6,1.4)); };
        for (auto p : items[Palm])
            if (random() < .75)
                leaves(p, .5, 2);
        for (auto p : items[Tree])
            if (random() < .6)
                leaves(p, 1.6, 3.4);
        for (auto p : items[Bush])
            if (random() < .3)
                leaves(p, .7, 1.7);
        fill(Plant, plants, [](Cell a)
             { return a.h > 1.1 && a.h < 3.2 && a.s < .5 && a.sea < 26; }, [&](Site p)
             {if(random()<.4)leaves(p,0,1); });
    }
    void reefs(uint32_t seed)
    {
        fill(Stack, 6, [](Cell a)
             { return a.h > -4.5 && a.h < -1.2 && a.s < 1 && a.wall > 5 && a.wall < 14 && a.land > 5; }, [&](Site p)
             {
            if(clear(Stack,p,9))add(Stack,p,items[Stack].empty()?between(8,11):between(3.4,5.9)); });
        auto boulder = [&](Site p, double size)
        {
            if (soil.heightAt(p.x, p.z) < -6 || soil.slopeAt(p.x, p.z) > 1.6 || !clear(Stack, p, 1.5))
                return false;
            for (auto q : items[Rock])
                if (std::hypot(q.x - p.x, q.z - p.z) <= .37 * (q.scale + size))
                    return false;
            add(Rock, p, size);
            return true;
        };
        auto flat = [&](Site p, double size)
        {
            double squash = std::min(-.6 * soil.heightAt(p.x, p.z) / size, between(.2, .38));
            bool dark = random() < .7;
            if (!boulder(p, size))
                return false;
            output.back()["squash"] = squash;
            output.back()["dark"] = dark;
            return true;
        };
        std::vector<Site> shelf;
        visit([](Cell a)
              { return a.h < -1 && a.h > -2.6 && a.land > 13 && a.land < 48; }, [&](Site p)
              {
            for(int k=0;k<6;k++)if(soil.heightAt(p.x+11*std::cos(k*Tau/6),p.z+11*std::sin(k*Tau/6))<=-3.3)return true;
            shelf.push_back(p);return true; });
        std::stable_sort(shelf.begin(), shelf.end(), [&](Site p, Site q)
                         { return hollow(p) < hollow(q); });
        struct Reef
        {
            Site p;
            double length, width, turn;
        };
        std::vector<Reef> fields;
        for (auto p : shelf)
        {
            if (int(fields.size()) >= share(13))
                break;
            if (std::ranges::any_of(fields, [&](Reef f)
                                    { return std::hypot(f.p.x - p.x, f.p.z - p.z) < 21; }))
                continue;
            double length = between(5, 10);
            fields.push_back({p, length, length * between(.35, .7), random() * Tau});
        }
        for (auto [p, length, width, turn] : fields)
        {
            double c = std::cos(turn), s = std::sin(turn);
            auto lay = [&](int n, double reach, double lo, double hi)
            {
                for (int t = n * 4; n > 0 && t > 0; t--)
                {
                    double a = random() * Tau, r = std::sqrt(random()) * reach, u = std::cos(a) * r * length, v = std::sin(a) * r * width;
                    if (flat({p.x + u * c - v * s, p.z + u * s + v * c}, between(lo, hi)))
                        n--;
                }
            };
            lay(int(std::round(length / 5)), .6, 4.6, 7.4);
            lay(int(std::round(length * width / 8 * between(.8, 1.2))), 1, 1.7, 3.8);
            lay(int(std::round(length * between(.4, .8))), 1.35, .5, 1.4);
        }
        fill(Rock, share(55), [](Cell a)
             { return a.h > -3.2 && a.h < .7 && a.wall > 1 && a.wall < 9; }, [&](Site p)
             {
            if(random()>=.35)return;
            double size=between(1.4,4);
            boulder(p,size);
            for(int i=1+int(random()*3);i>0;i--){auto q=around(p,size*.7,size*1.6+1);boulder(q,size*between(.32,.55));}
            for(int i=3+int(random()*5);i>0;i--){auto q=around(p,size*.7,size*2.2+1.5);boulder(q,size*between(.1,.24)+.1);} });
        fill(Rock, share(30), [](Cell a)
             { return a.h > -3.2 && a.h < -.8 && a.s < .5 && a.wall > 9 && a.land > 5; }, [&](Site p)
             {
            if(noise2(p.x/22,p.z/22,seed+93)<=.12)return;
            double size=between(1,2.6);
            flat(p,size);
            for(int i=2+int(random()*3);i>0;i--){auto q=around(p,size*.6,size*1.5+.5);flat(q,size*between(.42,.75));}
            for(int i=int(random()*4);i>0;i--){auto q=around(p,size,size*2.2+1);flat(q,between(.4,1));} });
        fill(Rock, share(14), [](Cell a)
             { return a.h > .2 && a.h < 1.6 && a.s < .3; }, [&](Site p)
             { boulder(p, between(.4, 1.1)); });
    }
    void beach()
    {
        auto lay = [&](Kind kind, Site p, double size)
        {if(raised(p))add(kind,p,size); };
        auto pebble = [&](Site p)
        { lay(Pebble, p, .05 + .2 * sq(random())); };
        auto dry = [&](Site p)
        {double h=soil.heightAt(p.x,p.z);return h>-.4&&h<2&&soil.slopeAt(p.x,p.z)<.5; };
        for (auto type : {Rock, Stack, Slab})
            for (auto p : items[type])
            {
                if (p.scale < .7 || !dry(p))
                    continue;
                double side = random() * Tau;
                for (int i = 3 + int(random() * 7); i > 0; i--)
                {
                    double a = side + between(-1, 1), d = p.scale * .5 + .1 + .7 * sq(random());
                    Site q{p.x + std::cos(a) * d, p.z + std::sin(a) * d};
                    if (dry(q))
                        pebble(q);
                }
            }
        auto tideline = [&](Site p)
        {
            double level = between(.36, .52);
            for (int i = 0; i < 4; i++)
            {
                double x = soil.heightAt(p.x - .5, p.z) - soil.heightAt(p.x + .5, p.z);
                double z = soil.heightAt(p.x, p.z - .5) - soil.heightAt(p.x, p.z + .5);
                double y = 1 / std::sqrt(x * x + z * z + 1);
                x *= y;
                z *= y;
                double k = clamp((soil.heightAt(p.x, p.z) - level) * y / std::max(x * x + z * z, .001), -8, 8);
                p.x += x * k;
                p.z += z * k;
            }
            return p;
        };
        auto wet = [](Cell a)
        { return a.h > .15 && a.h < .75 && a.s < .3; };
        auto sand = [](Cell a)
        { return a.h > .4 && a.h < 1.35 && a.s < .25; };
        if (young)
            density *= 1.5;
        fill(Wood, share(22), wet, [&](Site p)
             {
            auto q=tideline(p);
            lay(Wood,q,between(.8,2.3));
            for(int i=int(random()*5);i>0;i--){
                bool shell=random()<.4;
                auto r=around(q,.4,1.3);
                if(shell)lay(Shell,r,between(.08,.2));else pebble(r);
            } });
        fill(Shell, share(80), wet, [&](Site p)
             {
            for(int i=1+int(random()*4);i>0;i--){auto q=tideline(around(p,0,1.4));lay(Shell,q,between(.08,.24));} });
        fill(Shell, share(25), sand, [&](Site p)
             { lay(Shell, p, between(.13, .27)); });
        fill(Pebble, share(60), sand, pebble);
    }

  public:
    Habitats(Soil surface, const Field& baseline, Extent area, bool stroke, nlohmann::json& objects)
        : soil(surface), before(baseline), region(area), young(stroke), output(objects) {}
    void Populate(uint32_t seed, const std::vector<CliffRock>& cliffs)
    {
        survey();
        random.State = seed * 977 + 5;
        plant(share(60), share(55), share(190), share(140), 1);
        auto state = random;
        random.State = seed * 613 + 29;
        plant(share(20), share(56), share(112), share(6), 1.5);
        random = state;
        reefs(seed);
        for (const auto& r : cliffs)
            if (!r.high)
                items[Slab].push_back({r.x, r.z, r.scale});
        beach();
    }
    void Colonize(double wild)
    {
        if (!wild)
            return;
        int area = 0;
        for (double x = at(region.x0) + .5; x < at(region.x1 + 1); x++)
            for (double z = at(region.z0) + .5; z < at(region.z1 + 1); z++)
                if (fresh({x, z}))
                    area++;
        if (area < 4)
            return;
        random.State = uint32_t(int(std::floor((at(region.x0) * 31 + at(region.z0)) * 7 + area + .5)));
        density = area * wild * std::max(2., 8 / (1 + area / 600.)) / 17000;
        survey();
        int palms = share(60), trees = share(75), bushes = share(420), plants = share(220);
        plant(palms, trees, bushes, plants, 1);
        // A few small trees can take root on a ledge even near a sheer cliff.
        fill(Tree, int(std::round(trees * .2)), [](Cell a)
             { return a.h > 5 && a.wall < 5; }, [&](Site p)
             {
            if(fresh(p)&&brink(p,2.4)&&!brink(p,1.2)&&soil.rockAt(p.x,p.z)<.25&&clear(Tree,p,7)){
                add(Tree,p,between(3.4,4.8));
                output.back()["variant"]=4;
                output.back()["tint"]=random();
            } });
        fill(Rock, share(30), [](Cell a)
             { return a.h > .3 && a.h < 2.2 && a.s < .4; }, [&](Site p)
             {
            if(raised(p)&&clear(Rock,p,1.5))add(Rock,p,lerp(.35,1.2,sq(random()))); });
        beach();
    }
};
} // namespace GameEngine::Shadeland::World
