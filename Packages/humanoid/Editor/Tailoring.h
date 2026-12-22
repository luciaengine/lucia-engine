#pragma once

#include "Mathematics/Geometry.h"
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::Humanoid
{
struct Tailoring
{
    using Json = nlohmann::json;
    struct Panel
    {
        float Top = 0, Waist = 0, Hem = 0, Length = 0;
        bool operator==(const Panel&) const = default;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(Panel, Top, Waist, Hem, Length)
    };
    struct Stitch
    {
        int From = 0, To = 1;
        float Source = 0.f, Target = 0.f, Strength = 1.f;
        bool operator==(const Stitch&) const = default;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(Stitch, From, To, Source, Target, Strength)
    };
    std::vector<Stitch> Stitches;
    using Outline = std::vector<std::array<float,2>>;
    std::array<std::array<Outline,2>,5> Cuts{};

    struct Piece
    {
        int Side = 0;
        bool Opening = false;
        Outline Corners;
        bool operator==(const Piece&) const = default;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(Piece, Side, Opening, Corners)
    };
    std::array<std::vector<Piece>,5> Pieces{};

    using EdgePair = std::array<int,2>;
    std::array<std::vector<EdgePair>,5> Join{};

    struct Edge
    {
        int Garment, Panel, Index;
        bool operator==(const Edge&) const = default;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(Edge, Garment, Panel, Index)
    };
    struct Connection
    {
        Edge A, B;
        bool Reverse;
        bool operator==(const Connection&) const = default;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(Connection, A, B, Reverse)
    };
    std::vector<Connection> Seams;

    const Outline& Boundary(int id, int panel) const
    {
        return panel < 2 ? Cuts[id][panel] : Pieces[id][panel-2].Corners;
    }

    bool ValidEdge(Edge e) const
    {
        return e.Garment >= 0 && e.Garment < 5 && e.Panel >= 0 &&
               e.Panel < int(Pieces[e.Garment].size())+2 &&
               e.Index >= 0 && e.Index < int(Boundary(e.Garment,e.Panel).size());
    }

    bool Sew(Edge a, Edge b, bool reverse)
    {
        if (a == b || !ValidEdge(a) || !ValidEdge(b))
            return false;
        std::erase_if(Seams,[&](const Connection& c) {
            return c.A == a || c.A == b || c.B == a || c.B == b;
        });
        Seams.push_back({a,b,reverse});
        return true;
    }

    void RemovePiece(int id, int index)
    {
        Pieces[id].erase(Pieces[id].begin()+index);
        const int panel = index+2;
        std::erase_if(Seams,[&](const Connection& c) {
            return (c.A.Garment == id && c.A.Panel == panel) || (c.B.Garment == id && c.B.Panel == panel);
        });
        for (auto& c : Seams)
            for (auto* e : {&c.A,&c.B})
                if (e->Garment == id && e->Panel > panel)
                    --e->Panel;
    }

    void ClearSeams(int id)
    {
        std::erase_if(Seams,[&](const Connection& c) { return c.A.Garment == id || c.B.Garment == id; });
    }

    // Both sides use the same subdivision count, so matching edge samples
    // can share their bind position even when the outlines have different lengths.
    glm::vec3 JoinedPoint(int id, int surface, glm::vec2 uv) const
    {
        auto actual = [&](int layer,int panel) {
            return panel >= 2 && Pieces[layer][panel-2].Opening ? Pieces[layer][panel-2].Side : panel;
        };
        auto wrap = [&](int layer,int index, glm::vec2 p) {
            const int panel = index < 2 ? index : Pieces[layer][index-2].Side;
            const float angle = p.x * 3.14159265f;
            const float flare = layer == 4 ? .085f*p.y : 0.f;
            auto pos = glm::vec3(-std::cos(angle)*(Width[layer]+flare),TopY[layer]-p.y*Height[layer],
                             (panel ? -1.f : 1.f)*std::sin(angle)*(Depth[layer]+flare));
            if (index >= 2)
                pos += .005f * glm::vec3(pos.x,0,pos.z)/std::max(.001f,glm::length(glm::vec2(pos.x,pos.z)));
            return pos;
        };
        const auto point = wrap(id,surface,uv);
        const int side = surface;
        float closest = .16f;
        auto result = point;
        for (const auto& seam : Seams)
        {
            for (bool second : {false,true})
            {
                const auto from = second ? seam.B : seam.A;
                const auto to = second ? seam.A : seam.B;
                if (from.Garment != id || actual(id,from.Panel) != surface)
                    continue;
                auto corner = [&](Edge edge,int offset) {
                    const auto& outline = Boundary(edge.Garment,edge.Panel);
                    const auto& p = outline[(edge.Index+offset)%outline.size()];
                    return glm::vec2(p[0],p[1]);
                };
                const auto a = corner(from,0), b = corner(from,1);
                const float t = glm::clamp(glm::dot(uv-a,b-a)/glm::dot(b-a,b-a),0.f,1.f);
                const auto local = glm::mix(a,b,t);
                const float distance = glm::distance(uv,local);
                if (distance >= closest)
                    continue;
                closest = distance;
                // A corner can join more than two panels. Follow every
                // incident thread and give that entire junction one position.
                if (distance < .000001f && (t < .000001f || t > .999999f))
                {
                    auto endpoint = [&](Edge edge,bool end) {
                        if (end)
                            edge.Index = (edge.Index+1)%int(Boundary(edge.Garment,edge.Panel).size());
                        return edge;
                    };
                    std::vector<Edge> junction{endpoint(from,t > .5f)};
                    for (size_t j = 0; j < junction.size(); ++j)
                        for (const auto& link : Seams)
                            for (bool end : {false,true})
                            {
                                const auto left = endpoint(link.A,end);
                                const auto right = endpoint(link.B,end != link.Reverse);
                                if (junction[j] != left && junction[j] != right)
                                    continue;
                                const auto adjacent = junction[j] == left ? right : left;
                                if (std::find(junction.begin(),junction.end(),adjacent) == junction.end())
                                    junction.push_back(adjacent);
                            }
                    glm::vec3 sum(0);
                    for (const auto& edge : junction)
                        sum += wrap(edge.Garment,actual(edge.Garment,edge.Panel),corner(edge,0));
                    return sum/float(junction.size());
                }
                const auto remote = glm::mix(corner(to,seam.Reverse),corner(to,!seam.Reverse),t);
                const auto partner = wrap(to.Garment,actual(to.Garment,to.Panel),remote);
                result = point+.5f*(1.f-glm::smoothstep(0.f,.16f,distance))*(partner-wrap(id,surface,local));
            }
        }
        if (surface >= 2)
            return result;
        for (auto pair : Join[id])
        {
            auto corner = [&](int panel,int offset) {
                const auto& cut = Cuts[id][panel];
                const auto& p = cut[(pair[panel]+offset)%cut.size()];
                return glm::vec2(p[0],p[1]);
            };
            const auto a = corner(side,0), b = corner(side,1);
            auto c = corner(1-side,0), d = corner(1-side,1);
            if (glm::distance(a,c)+glm::distance(b,d) > glm::distance(a,d)+glm::distance(b,c))
                std::swap(c,d);
            const float t = glm::clamp(glm::dot(uv-a,b-a)/glm::dot(b-a,b-a),0.f,1.f);
            const auto local = glm::mix(a,b,t);
            const float distance = glm::distance(uv,local);
            if (distance >= closest)
                continue;
            closest = distance;
            const auto partner = wrap(id,1-side,glm::mix(c,d,t));
            const float w = .5f*(1.f-glm::smoothstep(0.f,.16f,distance));
            result = point+w*(partner-wrap(id,side,local));
        }
        return result;
    }

    bool ValidCut(int id, int side) const
    {
        return ValidOutline(Cuts[id][side]);
    }

    static bool ValidOutline(const Outline& cut)
    {
        if (cut.size() < 3 || cut.size() > 48)
            return false;
        auto at = [&](size_t i) {
            const auto& v = cut[i % cut.size()];
            return Mathematics::Vector2(v[0],v[1]);
        };
        float area = 0;
        for (size_t i = 0; i < cut.size(); ++i)
        {
            const auto a = at(i), b = at(i+1);
            if (!(a.x >= 0 && a.x <= 1 && a.y >= 0 && a.y <= 1) ||
                std::abs(a.x-b.x)+std::abs(a.y-b.y) < .001f)
                return false;
            area += a.x*b.y-b.x*a.y;
            for (size_t j = i+2; j < cut.size(); ++j)
                if ((i || j+1 < cut.size()) && Mathematics::SegmentsIntersect(a,b,at(j),at(j+1)))
                    return false;
        }
        return std::abs(area) > .001f;
    }
    bool ValidPieces(int id) const
    {
        using namespace Mathematics;
        auto vertices = [](const Outline& cut) {
            std::vector<Vector2> points;
            for (auto v : cut)
                points.emplace_back(v[0],v[1]);
            return points;
        };
        auto intersects = [](const auto& a, const auto& b) {
            for (size_t i = 0; i < a.size(); ++i)
                for (size_t j = 0; j < b.size(); ++j)
                    if (SegmentsIntersect(a[i],a[(i+1)%a.size()],b[j],b[(j+1)%b.size()]))
                        return true;
            return false;
        };
        // Include repeated bridge vertices in the subdivision budget.
        size_t count = 0;
        for (const auto& cut : Cuts[id])
            count += cut.empty() ? 4 : cut.size();
        std::array<std::vector<std::vector<Vector2>>,2> holes;
        for (const auto& piece : Pieces[id])
        {
            count += piece.Corners.size()+2;
            if (count > 320 || piece.Side < 0 || piece.Side > 1 || !ValidOutline(piece.Corners))
                return false;
            if (!piece.Opening)
                continue;
            const auto hole = vertices(piece.Corners);
            const auto outer = vertices(Cuts[id][piece.Side]);
            if (outer.empty() || !PointInPolygon(hole.front(),outer) || intersects(outer,hole))
                return false;
            for (const auto& other : holes[piece.Side])
                if (intersects(hole,other) || PointInPolygon(hole.front(),other) || PointInPolygon(other.front(),hole))
                    return false;
            holes[piece.Side].push_back(hole);
        }
        return true;
    }

    struct Fabric
    {
        const char* Name;
        float Stiffness, Damping, Roughness;
    };
    static constexpr std::array<Fabric, 4> Fabrics{{
        {"Cotton", .72f, .92f, .78f}, {"Silk", .35f, .96f, .32f},
        {"Wool", .82f, .83f, .92f}, {"Denim", .96f, .8f, .8f}}};
    static constexpr std::array TopY{1.448f,1.42f,.965f,.963f,.895f};
    static constexpr std::array Height{.146f,.62f,.13f,.982f,.28f};
    static constexpr std::array Width{.153f,.24f,.219f,.218f,.22f};
    static constexpr std::array Depth{.138f,.15f,.155f,.143f,.153f};
    std::array<std::array<Panel,2>,5> Panels{};
    std::array<int,5> Order{0,1,2,3,4}, Material{2,0,3,3,0};
    std::array<bool,5> Linked{true,true,true,true,true};
    std::array<float,5> Seam{1,1,1,1,1};
    float Spacing = 0;
    bool operator==(const Tailoring&) const = default;
    NLOHMANN_DEFINE_TYPE_INTRUSIVE(Tailoring, Panels, Order, Material, Linked, Seam, Spacing)

    void Store(Json& model) const
    {
        auto& data = model["asset"]["extras"]["tailoring"];
        data = *this;
        if (Cuts != decltype(Cuts){})
            data["cuts"] = Cuts;
        if (Pieces != decltype(Pieces){})
            data["pieces"] = Pieces;
        if (Join != decltype(Join){})
            data["join"] = Join;
        if (!Seams.empty())
            data["seams"] = Seams;
        if (!Stitches.empty())
            data["stitches"] = Stitches;
    }

    static Tailoring Read(const Json& model)
    {
        if (!model.contains("asset") || !model["asset"].contains("extras") ||
            !model["asset"]["extras"].contains("tailoring"))
            return {};
        try
        {
            auto result = model["asset"]["extras"]["tailoring"].get<Tailoring>();
            if (!std::is_permutation(result.Order.begin(), result.Order.end(), Tailoring{}.Order.begin()) ||
                !(result.Spacing >= 0 && result.Spacing <= .02f))
                return {};
            for (size_t i = 0; i < result.Panels.size(); ++i)
            {
                if (result.Material[i] < 0 || result.Material[i] >= int(Fabrics.size()) ||
                    !(result.Seam[i] >= 0 && result.Seam[i] <= 1))
                    return {};
                for (auto panel : result.Panels[i])
                    for (float v : {panel.Top, panel.Waist, panel.Hem, panel.Length})
                        if (!(v >= -.45f && v <= .75f))
                            return {};
            }
            const auto& data = model["asset"]["extras"]["tailoring"];
            if (data.contains("cuts"))
            {
                data.at("cuts").get_to(result.Cuts);
                for (int id = 0; id < 5; ++id)
                    for (int side = 0; side < 2; ++side)
                        if (!result.Cuts[id][side].empty() && !result.ValidCut(id,side))
                            return {};
            }
            if (data.contains("pieces"))
            {
                data.at("pieces").get_to(result.Pieces);
                for (int id = 0; id < 5; ++id)
                    if (!result.ValidPieces(id))
                        return {};
            }
            if (data.contains("seams"))
            {
                if (!data["seams"].is_array() || data["seams"].size() > 1600)
                    return {};
                for (const auto& raw : data["seams"])
                {
                    const auto seam = raw.get<Connection>();
                    if (!result.Sew(seam.A,seam.B,seam.Reverse))
                        return {};
                }
            }
            if (data.contains("join"))
            {
                data.at("join").get_to(result.Join);
                for (int id = 0; id < 5; ++id)
                {
                    if (result.Join[id].size() > 48)
                        return {};
                    for (auto pair : result.Join[id])
                        for (int side = 0; side < 2; ++side)
                            if (pair[side] < 0 || pair[side] >= int(result.Cuts[id][side].size()))
                                return {};
                }
            }
            if (data.contains("stitches") && data["stitches"].is_array() && data["stitches"].size() <= 16)
                for (const auto& raw : data["stitches"])
                {
                    const auto seam = raw.get<Stitch>();
                    if (seam.From >= 0 && seam.From < 5 && seam.To >= 0 && seam.To < 5 && seam.From != seam.To &&
                        seam.Source >= 0 && seam.Source <= 1 && seam.Target >= 0 && seam.Target <= 1 &&
                        seam.Strength >= 0 && seam.Strength <= 1)
                        result.Stitches.push_back(seam);
                }
            return result;
        }
        catch (const Json::exception&)
        {
            return {};
        }
    }

    int Layer(int id) const { return int(std::find(Order.begin(), Order.end(), id) - Order.begin()); }

    glm::vec3 Fit(int id, glm::vec3 point) const
    {
        const auto& pair = Panels[id];
        const float u = glm::clamp((TopY[id] - point.y) / Height[id], 0.f, 1.f);
        // Both half panels meet at the side seam. Blend panel dimensions
        // there to keep corresponding vertices coincident.
        const float front = glm::smoothstep(-.008f - .06f * Seam[id], .008f + .06f * Seam[id], point.z);
        auto width = [u](Panel panel) {
            return u < .5f ? glm::mix(panel.Top,panel.Waist,2.f*u) : glm::mix(panel.Waist,panel.Hem,2.f*u-1.f);
        };
        const float factor = glm::mix(width(pair[1]), width(pair[0]), front);
        const float gap = Spacing * Layer(id);
        const float center = id == 3 && point.y < .74f ? std::copysign(.11f,point.x) : 0.f;
        point.x += (point.x - center) * (factor + gap / Width[id]);
        point.z += point.z * (factor + gap / Depth[id]);
        point.y -= Height[id] * u * glm::mix(pair[1].Length, pair[0].Length, front);
        for (const auto& seam : Stitches)
        {
            if (seam.From != id || std::abs(point.x) > .3f)
                continue;
            const auto& target = Panels[seam.To];
            const float length = glm::mix(target[1].Length, target[0].Length, front);
            const float y = TopY[seam.To] - Height[seam.To] * seam.Target * (1.f + length);
            const float source = TopY[id] - Height[id] * seam.Source *
                (1.f + glm::mix(pair[1].Length, pair[0].Length, front));
            const float w = seam.Strength * (1.f - glm::smoothstep(0.f, .25f, std::abs(u - seam.Source)));
            point.y += (y - source) * w;
            const float waistWidth = .5f * (target[0].Waist + target[1].Waist);
            point.x *= glm::mix(1.f, (1.f + waistWidth) * Width[seam.To] / Width[id], w);
            point.z *= glm::mix(1.f, (1.f + waistWidth) * Depth[seam.To] / Depth[id], w);
        }
        return point;
    }
};

/// A periodic grid wraps each garment. Adjacent columns share the seam.
/// Project stretch constraints, then keep the moving layer outside inner layers.
class DrapedCloth
{
    static constexpr int Columns = 24, Rows = 9, Frames = 48;
    using Grid = std::array<glm::vec3, Columns * Rows>;
    std::vector<Grid> m_Cache;
    Tailoring m_Pattern;
    float m_Wind = 0;
    int m_Id = -1;

public:
    void Solve(const Tailoring& pattern, int id, float wind)
    {
        if (m_Id == id && m_Wind == wind && m_Pattern == pattern)
            return;
        m_Id = id;
        m_Wind = wind;
        m_Pattern = pattern;
        m_Cache.resize(Frames);
        const auto& fabric = Tailoring::Fabrics[pattern.Material[id]];
        Grid rest{};
        for (int j = 0; j < Rows; ++j)
            for (int i = 0; i < Columns; ++i)
            {
                const float u = float(j) / (Rows-1), angle = i * 6.283185f / Columns;
                rest[j*Columns+i] = pattern.Fit(id, {
                    (Tailoring::Width[id] + (id == 4 ? .084f*u : 0)) * std::cos(angle),
                    Tailoring::TopY[id] - u * Tailoring::Height[id],
                    (Tailoring::Depth[id] + (id == 4 ? .09f*u : 0)) * std::sin(angle)});
            }
        Grid p = rest, previous = rest;
        for (int frame = -Frames; frame < Frames; ++frame)
        {
            const float time = frame * 6.283185f / Frames;
            for (int k = Columns; k < int(p.size()); ++k)
            {
                const float u = float(k/Columns) / (Rows-1);
                const auto velocity = (p[k] - previous[k]) * fabric.Damping;
                previous[k] = p[k];
                const glm::vec3 force(.004f * wind * std::sin(time), -.002f, .0015f * std::cos(2.f*time));
                p[k] += velocity + u * force + (.06f + .12f * fabric.Stiffness) * (rest[k]-p[k]);
            }
            auto link = [&](int a, int b, float stiffness) {
                const auto d = p[b]-p[a];
                const float length = glm::length(d);
                if (length <= 1.e-6f)
                    return;
                const auto correction = stiffness * d * (1.f - glm::distance(rest[a],rest[b])/length);
                if (a >= Columns)
                    p[a] += .5f * correction;
                p[b] -= (a < Columns ? 1.f : .5f) * correction;
            };
            for (int pass = 0; pass < 4; ++pass)
                for (int k = Columns; k < int(p.size()); ++k)
                {
                    link(k-Columns,k,fabric.Stiffness);
                    const bool seam = k % (Columns/2) == 0;
                    link(k%Columns ? k-1 : k+Columns-1,k,seam ? pattern.Seam[id] : fabric.Stiffness);
                    const float gap = pattern.Layer(id) * pattern.Spacing;
                    const float x = Tailoring::Width[id] * .88f + gap;
                    const float z = Tailoring::Depth[id] * .88f + gap;
                    const float r = glm::length(glm::vec2(p[k].x/x,p[k].z/z));
                    if (r > .0001f && r < 1.f)
                    {
                        p[k].x /= r;
                        p[k].z /= r;
                    }
                }
            if (frame >= 0)
                for (size_t k = 0; k < p.size(); ++k)
                    m_Cache[frame][k] = p[k] - rest[k];
        }
    }

    glm::vec3 Sample(glm::vec3 point, float phase) const
    {
        if (m_Cache.empty())
            return point;
        const float t = glm::fract(phase / 6.283185f) * Frames;
        const float y = glm::clamp((Tailoring::TopY[m_Id] - point.y) / Tailoring::Height[m_Id], 0.f, 1.f) * (Rows - 1);
        const float x = glm::fract(std::atan2(point.z,point.x)/6.283185f + 1.f) * Columns;
        auto sample = [&](const Grid& grid) {
            auto row = [&](int j) {
                return glm::mix(grid[j*Columns+int(x)%Columns], grid[j*Columns+(int(x)+1)%Columns], glm::fract(x));
            };
            return glm::mix(row(int(y)),row(std::min(Rows-1,int(y)+1)),glm::fract(y));
        };
        return point + glm::mix(sample(m_Cache[int(t)%Frames]),sample(m_Cache[(int(t)+1)%Frames]),glm::fract(t));
    }
};
}
