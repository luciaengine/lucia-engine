#pragma once
// Adapted from xikhar/shadeland #1, water/cascade.js (MIT, Shikhar 2026).
// See ../Licenses/LICENSE.txt.
#include "IslandMath.h"
#include <glm/glm.hpp>

namespace GameEngine::Shadeland::World
{
struct Stream
{
    bool operator==(const Stream&) const = default;
    double Width;
    std::vector<glm::dvec2> Points;
    bool Downhill = false;
    // The painted lip remains Points.front(). Store the inlet separately,
    // from the lip back to the spring, so rerouting preserves the brush hit.
    std::vector<glm::dvec2> Inlet{};
    size_t Wet = 0;
    struct Cut
    {
        int Index;
        float Before, After;
        bool operator==(const Cut&) const = default;
    };
    std::vector<Cut> Bed{};
    double BrookRadius() const { return clamp(Width * .19, .35, 1.05); }

    // Attach the bank details to the active spring, even when a sculpt
    // shortens the inlet. Neither brush history nor authored props change.
    template <class Place>
    void SpringFrame(Place place) const
    {
        if (!Downhill || Points.size() < 2)
            return;
        const auto head = Wet ? Inlet[Wet - 1] : Points.front();
        const auto axis = (Wet > 1 ? Inlet[Wet - 2] : Wet ? Points.front() : Points[1]) - head;
        if (glm::length(axis) < .001)
            return;
        const double scale = Wet ? BrookRadius() * 1.5 : std::min(Width * .5, 2.8);
        const double seed = hash2(int(head.x * 16), int(head.y * 16), 91);
        place(head, glm::normalize(axis), scale, seed);
    }

    template <class Place>
    void SpringPlants(Place plant) const
    {
        SpringFrame([&](auto head, auto along, double scale, double seed)
        {
            const glm::dvec2 across(along.y, -along.x);
            const double yaw = seed * Tau;
            const double size = clamp(scale, .68, 1.5);
            const double side = seed < .5 ? -1. : 1.;
            auto tuft = [&](double forward, double offset, double height, double turn, bool bush)
            {
                const auto p = head + scale * (along * forward + across * (offset * side));
                plant(p, size * height, yaw + turn, bush);
            };
            tuft(-.58, .48, 1.16, .7, true);
            tuft(-.29, -.74, .94, 1.4, true);
            tuft(.16, .84, .83, 2.4, false);
            tuft(.39, -.75, .69, .1, false);
            tuft(-.73, -.19, .86, 3.2, false);
            tuft(.67, .69, .58, 1.8, false);
        });
    }

    template <class Place>
    void SpringBanks(Place place) const
    {
        SpringFrame([&](auto head, auto along, double scale, double seed)
        {
            const glm::dvec2 across(along.y, -along.x);
            const double side = seed < .5 ? -1. : 1.;
            const double yaw = std::atan2(along.y, along.x);
            auto stone = [&](double forward, double offset, double size, double height, double angle) {
                const auto p = head + scale * (along * forward + across * (offset * side));
                place(p, size * scale, height, yaw + angle + .45 * seed);
            };
            // A low shelf overlaps the head of the stream. Stagger the
            // outcrops so the opening reads as a crack in the hillside.
            stone(-.26, .18, 1.05, .34, .35);
            stone(.09, .60, .82, .43, 1.8);
            stone(.28, -.52, .57, .32, .7);
            stone(-.12, -.46, .52, .29, 2.1);
            stone(.044, -.35, .43, .52, .42);
            stone(.39, .51, .33, .49, .1);
            stone(-.34, .81, .48, .26, 1.4);
            if (Wet >= 8)
            {
                // Exposed edges of the two shelves break up the grass line.
                auto shelf = [&](double station, double offset, double size, double angle)
                {
                    const size_t i = size_t(station * Wet);
                    const auto up = glm::normalize(Inlet[i] - Inlet[i - 1]);
                    const glm::dvec2 normal(up.y, -up.x);
                    place(Inlet[i] + offset * BrookRadius() * normal, size * BrookRadius(), .46, angle + yaw);
                };
                shelf(.25, 1.03, .86, 1.1);
                shelf(.37, -1.16, .64, .5);
                shelf(.61, -.98, 1.03, 1.8);
                shelf(.75, 1.12, .48, .2);
            }
        });
    }

    bool Intersects(glm::dvec2 p, double radius) const
    {
        for (const auto& bank : Inlet)
            if (glm::length(bank - p) < radius + BrookRadius())
                return true;
        // A blocked spring has no visible channel, but can still be erased.
        if (Points.size() == 1)
            return glm::length(Points.front() - p) < radius + Width * .5;
        for (size_t i = 1; i < Points.size(); ++i)
        {
            auto v = Points[i] - Points[i - 1], w = p - Points[i - 1];
            double t = clamp(glm::dot(w, v) / std::max(1e-12, glm::dot(v, v)));
            if (glm::length(w - v * t) < radius + Width * .5)
                return true;
        }
        return false;
    }
};
class Cascades
{
    static constexpr int Cols = 16;
    struct Row
    {
        glm::dvec2 Center, Across;
        double Bed[Cols + 1], Height[Cols + 1], Phase, Grade, Radius;
        double Impact = 0.;
    };
    struct Vertex
    {
        glm::dvec2 Point;
        double Height, U, V, Grade, Kind;
        glm::dvec2 Upstream{};
        // Signed distance across a ribbon, or radius for a circular eddy.
        // U still controls the silhouette independently of paint density.
        double Meters = 0., Impact = 0.;
    };
    Vertex m_Last{};
    void Put(const Vertex& v)
    {
        Data[0].insert(Data[0].end(), {float(v.Point.x), float(v.Height), float(v.Point.y)});
        Data[1].insert(Data[1].end(), {float(v.U), float(v.V), float(v.Grade), float(v.Kind)});
        Data[2].insert(Data[2].end(), {float(v.Upstream.x), float(v.Upstream.y), float(v.Meters), float(v.Impact)});
        m_Last = v;
    }
    void Pair(bool first, Vertex a, Vertex b)
    {
        if (first && !Data[0].empty())
        {
            Put(m_Last);
            Put(a);
        }
        Put(a);
        Put(b);
    }

  public:
    std::array<Field, 3> Data;
    template <class Sample>
    void Append(const Stream& stream, Sample ground, double tide)
    {
        if (stream.Points.size() < 2)
            return;
        std::vector<glm::dvec2> course;
        if (stream.Wet)
        {
            course.reserve(stream.Wet + stream.Points.size());
            for (size_t i = stream.Wet; i > 0; --i)
                course.push_back(stream.Inlet[i - 1]);
            course.insert(course.end(), stream.Points.begin(), stream.Points.end());
        }
        const auto& points = stream.Wet ? course : stream.Points;
        double radius = stream.Width * .5;
        auto across = [](int j)
        { return 1.14 * (2. * j / Cols - 1); };
        auto level = [&](glm::dvec2 p)
        { return std::max(ground(p.x, p.y) + .14, tide + .08); };
        std::vector<double> lengths{0};
        for (size_t i = 1; i < points.size(); ++i)
            lengths.push_back(lengths.back() + glm::length(points[i] - points[i - 1]));
        if (lengths.back() < .001)
            return;
        int steps = std::clamp(int(std::ceil(lengths.back() / .16)), 4, 384);
        double step = lengths.back() / steps;
        int reach = std::max(1, int(std::round(radius * .5 / step)));
        size_t edge = 1;
        std::vector<glm::dvec2> samples;
        for (int i = 0; i <= steps; ++i)
        {
            double s = i * step;
            while (edge + 1 < lengths.size() && lengths[edge] <= s)
                ++edge;
            double t = (s - lengths[edge - 1]) / std::max(1e-12, lengths[edge] - lengths[edge - 1]);
            samples.push_back(glm::mix(points[edge - 1], points[edge], t));
        }
        // A current keeps its launch point until it actually strikes
        // a ledge. Vary launch speed slightly across the channel.
        int launch = -1;
        std::array<double, Cols + 1> curvature{};
        if (stream.Downhill)
            for (int j = 0; j <= Cols; ++j)
            {
                const double u = across(j);
                const double speed = 2.38 + .17 * std::sin(12. * u) + .11 * std::sin(22. * u);
                curvature[j] = 4.905 / sq(speed);
            }
        const int shore = steps;
        const bool atSea = stream.Downhill && level(samples.back()) <= tide + .141;
        std::vector<Row> rows(steps + 1);
        for (int i = 0; i <= steps; ++i)
        {
            // A smoothed corner can cut across a ridge the brush went around.
            int k = stream.Downhill ? 0 : std::min({i, steps - i, int(radius * .4 / step)});
            rows[i].Center = .25 * (samples[i - k] + 2. * samples[i] + samples[i + k]);
        }
        auto at = [&](int i) -> Row&
        { return rows[std::clamp(i, 0, steps)]; };
        const double lip = lengths[stream.Wet];
        const double throat = clamp(radius * .84, .55, 2.25);
        double phase = 0, speed = 1.6, drop = 0;
        std::vector<std::pair<int, double>> landings;
        std::vector<std::pair<int, int>> flights;
        for (int i = 0; i <= steps; ++i)
        {
            auto& row = rows[i];
            auto axis = at(i + reach).Center - at(i - reach).Center;
            double angle = std::atan2(axis.y, axis.x);
            row.Across = {std::sin(angle), -std::cos(angle)};
            row.Radius = radius * (1 + .05 * std::sin(i * step * 1.4) + .08 * std::sin(i * step * .63));
            // A narrow spring opens into the sheet. Use ground distance so
            // the throat stays put when the far end of the route changes.
            const double opening = stream.Downhill ? smoothstep(0., throat, i * step) : 1.;
            if (stream.Wet)
            {
                const double s = i * step;
                const double brook = stream.BrookRadius() * (.94 + .11 * std::sin(s * 2.3) + .07 * std::sin(s * 4.1));
                row.Radius = lerp(brook * (.52 + .48 * opening), row.Radius,
                                  smoothstep(lip - .7, lip + throat, s));
            }
            else
                row.Radius *= .31 + .69 * opening;
            // The banks can be meters apart vertically. A free surface
            // leaves the lip together, with a slight roll at the edges.
            const double surface = i > shore ? tide + .08 : level(row.Center) + .09 * (1. - opening);
            const int center = Cols / 2;
            if (stream.Downhill && i && launch < 0 && rows[i - 1].Height[center] - surface > .65 * step)
                launch = i - 1;
            const double flight = launch >= 0 ? (i - launch) * step : 0.;
            for (int j = 0; j <= Cols; ++j)
            {
                const double u = across(j);
                double h = i > shore ? surface : level(row.Center + row.Across * (u * row.Radius));
                if (stream.Downhill)
                {
                    h = std::max(tide + .08, surface + clamp(h - surface, -.14, .04) * std::abs(u));
                    if (launch >= 0)
                        h = std::max(h, rows[launch].Height[j] - .23 * flight - curvature[j] * sq(flight));
                    if (i)
                        h = std::min(h, rows[i - 1].Height[j]);
                }
                else
                {
                    row.Bed[j] = h;
                    for (int k = 1; k <= std::min(i, 24); ++k)
                    {
                        const double d = k * step;
                        h = std::max(h, rows[i - k].Bed[j] - .23 * d - .76 * d * d);
                    }
                }
                row.Height[j] = h;
            }
            const bool contact = launch >= 0 && row.Height[center] <= surface + .001;
            if (contact)
            {
                const double height = rows[launch].Height[center] - row.Height[center];
                if (height > 1.2)
                    flights.emplace_back(launch, i);
                // Measure the full arc. Small steps can have fewer than
                // two steep samples before the water touches down.
                if (height > .18)
                    landings.emplace_back(i, height);
                launch = -1;
            }
            double fall = at(i - 1).Height[8] - row.Height[8], grade = clamp(fall / step);
            double distance = std::hypot(step, fall), next = std::sqrt(std::max(0., speed * speed + 16 * fall));
            double velocity = clamp(1.6 + (next - 1.6) * std::exp(-distance * (1.5 - 1.47 * grade)), 1.6, 12);
            if (i)
                phase += 2 * distance / (speed + velocity);
            speed = velocity;
            row.Phase = phase;
            row.Grade = (speed - 1.6) / 10.4;
            if (stream.Downhill)
            {
                // Contract as the current speeds up. Keep the cross section
                // continuous across contact with a terrace or plunge pool.
                const double target = row.Radius * (1. - .10 * smoothstep(.08, .74, row.Grade));
                const double relaxation = target > at(i - 1).Radius ? .16 : .58;
                row.Radius = i ? lerp(target, rows[i - 1].Radius, std::exp(-step / relaxation)) : target;
            }
            if (grade > .48)
                drop += fall;
            // The stroke ends at the waterline, but the sheet can still be
            // airborne there. Carry it out over the sea until it lands.
            if (atSea && i == steps && i < shore + 128 && row.Height[8] > tide + .09)
            {
                const auto acrossShore = rows[shore].Across;
                const auto nextCenter = row.Center + step * glm::dvec2(-acrossShore.y, acrossShore.x);
                if (level(nextCenter) <= tide + .141)
                {
                    rows.emplace_back().Center = nextCenter;
                    ++steps;
                }
            }
            if (launch < 0 && (grade <= .48 || contact || i == steps))
            {
                if (!contact && drop > 1.6 && (stream.Downhill || landings.size() < 6))
                    landings.emplace_back(i, drop);
                drop = 0;
            }
        }
        // Follow the receiving water surface with the foam. A horizontal
        // sea ring would hang in space on a stair or cut through the bank.
        for (auto [index, height] : landings)
        {
            if (!stream.Downhill || level(rows[index].Center) < tide + .28)
                continue;
            const double reach = clamp(.45 + .22 * height, .5, 1.3);
            for (int i = index - 1; i <= steps && (i - index) * step < reach; ++i)
            {
                const double d = (i - index) * step;
                const double fade = smoothstep(-.25, 0., d) * (1. - smoothstep(.02, reach, d));
                rows[i].Impact = std::max(rows[i].Impact, fade * clamp(std::sqrt(height * 1.9)));
            }
        }
        auto upstream = [](const Row& row)
        { return glm::dvec2(row.Across.y, -row.Across.x); };
        auto bank = [&](int i, int j)
        {
            auto& r = rows[i];
            double u = across(j);
            double t = r.Phase + .1 * r.Grade * (r.Height[8] - r.Height[j]);
            // Reserve the short interval above -1 for the inlet. Carry the
            // local slope into the wash, including the small ledge landings.
            double kind = stream.Downhill ? -1. : 0.;
            if (stream.Wet && i * step < lip)
            {
                const double grade = (at(i - 3).Height[8] - at(i + 1).Height[8]) / (4 * step);
                kind += (.12 + .32 * smoothstep(.16, .8, grade)) * smoothstep(0., .45, lip - i * step);
            }
            return Vertex{r.Center + r.Across * (u * r.Radius), r.Height[j], u, t, r.Grade, kind, upstream(r), u * r.Radius, r.Impact};
        };
        for (int j = 0; j < Cols; ++j)
            for (int i = 0; i <= steps; ++i)
                Pair(i == 0, bank(i, j), bank(i, j + 1));
        // Narrow plumes peel away from the curtain. Their paint travels
        // in the same time coordinates as the main current.
        if (stream.Downhill)
            for (int j : {2, 5, 9, 12, 14})
                for (int i = 0; i <= steps; ++i)
                {
                    const auto& row = rows[i];
                    const double f = smoothstep(.04, .54, row.Grade);
                    const double spread = (.18 + .11 * std::sin(4. * j)) * f;
                    const auto plume = [&](double side) {
                        auto v = bank(i, j);
                        v.Point += row.Across * (side * row.Radius * .088) - v.Upstream * spread;
                        v.U = side;
                        v.Meters = side * row.Radius * .088;
                        v.Impact = 0.;
                        v.Kind = -2. - j;
                        return v;
                    };
                    Pair(i == 0, plume(-1.), plume(1.));
                }
        // Each spray quad carries the drop height and horizontal travel
        // from the lip to the impact. Animate these in the vertex stage.
        for (auto [start, end] : flights)
        {
            const auto& lip = rows[start];
            const auto& pool = rows[end];
            for (int i = 0; i < 96; ++i)
            {
                const double u = 2. * std::fmod(i * .618034, 1.) - 1.;
                const auto p = lip.Center + u * lip.Radius * lip.Across;
                const auto target = pool.Center + u * pool.Radius * pool.Across;
                const double height = lip.Height[8] - pool.Height[8];
                const double kind = -100. - i - start * .371;
                for (double side : {-1., 1.})
                    Pair(side < 0, {p, lip.Height[8], side, -1, height, kind, target - p},
                                   {p, lip.Height[8], side, 1, height, kind, target - p});
            }
        }
        auto eddy = [&](const Row& r, double size, double impact)
        {
            bool sea = level(r.Center) < tide + .28;
            // Circular ripples belong on open water. A rock shelf gets
            // impact spray only, since there may be no pool on the shelf.
            if (stream.Downhill && !sea)
                return;
            auto point = [&](double u, double v)
            {
                auto p = r.Center + size * (glm::dvec2(u, v) - (impact == 1 ? .32 : 0.) * upstream(r));
                return Vertex{p, sea ? tide + .09 : level(p) + .025, u, v, impact, 1, {}, size};
            };
            for (int j = -6; j < 6; ++j)
                for (int i = -6; i <= 6; ++i)
                    Pair(i == -6, point(i / 6., j / 6.), point(i / 6., (j + 1) / 6.));
        };
        if (!stream.Downhill)
            eddy(rows.front(), radius * 1.25, 0);
        if (!stream.Downhill || landings.empty() || landings.back().first < steps - reach)
            eddy(rows.back(), radius * 1.5, .4);
        for (auto [index, height] : landings)
        {
            const auto& r = rows[index];
            eddy(r, stream.Downhill ? r.Radius * 2.35 : radius * 3.35, 1);
            const double width = stream.Downhill ? 2. * r.Radius : stream.Width;
            double scale = std::min(width * 1.25, std::sqrt(height) * 1.6);
            if (stream.Downhill)
                scale *= -.68; // Negative scale anchors the spray to the actual landing.
            double offset = std::fmod(std::abs(r.Center.x * .57 + r.Center.y * .31), 1.);
            const int count = stream.Downhill ? int(clamp(36. * width + 12. * height, 28., 144.)) : 144;
            for (int k = 0; k < count; ++k)
            {
                const int i = k * 144 / count;
                auto p = r.Center + r.Across * (r.Radius * (2 * std::fmod(i * .618 + offset, 1.) - 1));
                double h = level(p);
                if (stream.Downhill)
                {
                    if (h > r.Height[8] + .45)
                        continue;
                    h = r.Height[8];
                }
                for (double u : {-1., 1.})
                    Pair(u < 0, {p, h, u, -1, scale, i + 2 + offset, upstream(r)}, {p, h, u, 1, scale, i + 2 + offset, upstream(r)});
            }
        }
    }
};
} // namespace GameEngine::Shadeland::World
