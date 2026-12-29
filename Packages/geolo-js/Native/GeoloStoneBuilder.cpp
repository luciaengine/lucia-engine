#include "GeoloStoneBuilder.h"

#include "GeoloGeology.h"
#include "GeoloNoise.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

namespace GameEngine::GeoloJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPhi = 1.61803398874989484820f;

using Vec3 = std::array<float, 3>;

Vec3 Add(const Vec3& a, const Vec3& b) noexcept { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Sub(const Vec3& a, const Vec3& b) noexcept { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Mul(const Vec3& a, float s) noexcept { return {a[0] * s, a[1] * s, a[2] * s}; }
float Dot(const Vec3& a, const Vec3& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 Cross(const Vec3& a, const Vec3& b) noexcept
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float Len(const Vec3& v) noexcept { return std::sqrt(Dot(v, v)); }
Vec3 Unit(const Vec3& v) noexcept
{
    const float l = Len(v);
    if (l <= 1e-8f)
        return {0.0f, 1.0f, 0.0f};
    return {v[0] / l, v[1] / l, v[2] / l};
}

struct RawTopology
{
    std::vector<Vec3> Directions;
    std::vector<std::array<uint32_t, 3>> Faces;
};

struct PreparedTopology
{
    std::vector<Vec3> Directions;
    std::vector<std::array<uint32_t, 2>> Edges;
    std::array<std::size_t, 3> EdgeCounts{0u, 0u, 0u}; // Near, Mid, Far
    std::array<std::vector<uint32_t>, 3> Indices;
};

RawTopology MakeIcosahedronTopology()
{
    const std::array<Vec3, 12> baseDirs{{
        {-1, kPhi, 0}, {1, kPhi, 0}, {-1, -kPhi, 0}, {1, -kPhi, 0},
        {0, -1, kPhi}, {0, 1, kPhi}, {0, -1, -kPhi}, {0, 1, -kPhi},
        {kPhi, 0, -1}, {kPhi, 0, 1}, {-kPhi, 0, -1}, {-kPhi, 0, 1},
    }};
    const std::array<std::array<uint32_t, 3>, 20> baseFaces{{
        {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
        {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
        {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1},
    }};

    RawTopology topo;
    topo.Directions.reserve(24u);
    for (const Vec3& d : baseDirs)
        topo.Directions.push_back(Unit(d));
    topo.Faces.assign(baseFaces.begin(), baseFaces.end());

    // Select 11 well-separated edges to bisect for an organic base hull matching upstream piece.js.
    struct Candidate
    {
        uint32_t A = 0u;
        uint32_t B = 0u;
        Vec3 Dir{};
        bool Used = false;
    };
    FlatMap<uint64_t, Candidate> edgeMap;
    for (const auto& f : topo.Faces)
    {
        for (int i = 0; i < 3; ++i)
        {
            uint32_t a = f[static_cast<std::size_t>(i)];
            uint32_t b = f[static_cast<std::size_t>((i + 1) % 3)];
            if (a > b)
                std::swap(a, b);
            const uint64_t key = (static_cast<uint64_t>(a) << 32u) | b;
            if (!edgeMap.Contains(key))
            {
                edgeMap.InsertOrAssign(key, Candidate{a, b, Unit(Add(topo.Directions[a], topo.Directions[b])), false});
            }
        }
    }

    std::vector<Vec3> chosenDirs;
    std::vector<std::array<uint32_t, 2>> chosenEdges;
    for (int pick = 0; pick < 11; ++pick)
    {
        uint64_t bestKey = 0u;
        Candidate* best = nullptr;
        float bestSep = -std::numeric_limits<float>::infinity();
        for (auto& [key, cand] : edgeMap)
        {
            if (cand.Used)
                continue;
            float sep = cand.Dir[1];
            if (!chosenDirs.empty())
            {
                float maxDot = -std::numeric_limits<float>::infinity();
                for (const Vec3& cd : chosenDirs)
                    maxDot = std::max(maxDot, Dot(cand.Dir, cd));
                sep = -maxDot;
            }
            if (sep > bestSep)
            {
                bestSep = sep;
                best = &cand;
                bestKey = key;
            }
        }
        (void)bestKey;
        if (!best)
            break;
        best->Used = true;
        chosenDirs.push_back(best->Dir);
        chosenEdges.push_back({best->A, best->B});
    }

    for (std::size_t i = 0u; i < chosenEdges.size(); ++i)
    {
        const uint32_t a = chosenEdges[i][0];
        const uint32_t b = chosenEdges[i][1];
        const uint32_t mid = static_cast<uint32_t>(topo.Directions.size());
        topo.Directions.push_back(chosenDirs[i]);
        std::vector<std::array<uint32_t, 3>> updated;
        updated.reserve(topo.Faces.size() + 2u);
        for (const auto& f : topo.Faces)
        {
            int splitAt = -1;
            for (int k = 0; k < 3; ++k)
            {
                const uint32_t from = f[static_cast<std::size_t>(k)];
                const uint32_t to = f[static_cast<std::size_t>((k + 1) % 3)];
                if ((from == a && to == b) || (from == b && to == a))
                {
                    splitAt = k;
                    break;
                }
            }
            if (splitAt < 0)
            {
                updated.push_back(f);
            }
            else
            {
                const uint32_t from = f[static_cast<std::size_t>(splitAt)];
                const uint32_t to = f[static_cast<std::size_t>((splitAt + 1) % 3)];
                const uint32_t opp = f[static_cast<std::size_t>((splitAt + 2) % 3)];
                updated.push_back({from, mid, opp});
                updated.push_back({mid, to, opp});
            }
        }
        topo.Faces.swap(updated);
    }
    return topo;
}

RawTopology MakeFlatStoneTopology(StoneKind kind)
{
    struct RingSpec
    {
        int Count;
        float Radius;
        float Y;
        float Phase;
    };
    RingSpec topSpec{7, 0.94f, 0.35f, 0.0f};
    RingSpec waistSpec{9, 1.00f, 0.00f, kPi / 9.0f};
    RingSpec botSpec{7, 0.93f, -0.36f, kPi / 7.0f};
    if (kind == StoneKind::Capstone)
    {
        topSpec = {7, 0.96f, 0.35f, 0.0f};
        waistSpec = {9, 1.00f, 0.00f, kPi / 9.0f};
        botSpec = {7, 0.91f, -0.43f, kPi / 7.0f};
    }
    else if (kind == StoneKind::Menhir)
    {
        topSpec = {7, 0.50f, 0.91f, 0.0f};
        waistSpec = {9, 0.76f, 0.00f, kPi / 9.0f};
        botSpec = {7, 0.67f, -0.91f, kPi / 7.0f};
    }

    RawTopology topo;
    auto addRing = [&](const RingSpec& r) -> std::pair<uint32_t, int> {
        const uint32_t start = static_cast<uint32_t>(topo.Directions.size());
        for (int i = 0; i < r.Count; ++i)
        {
            const float a = r.Phase + kTwoPi * static_cast<float>(i) / static_cast<float>(r.Count);
            topo.Directions.push_back({r.Radius * std::cos(a), r.Y, r.Radius * std::sin(a)});
        }
        return {start, r.Count};
    };

    const auto top = addRing(topSpec);
    const auto waist = addRing(waistSpec);
    const auto bot = addRing(botSpec);

    auto cap = [&](std::pair<uint32_t, int> ring) {
        for (int i = 1; i < ring.second - 1; ++i)
            topo.Faces.push_back({ring.first, ring.first + static_cast<uint32_t>(i),
                                  ring.first + static_cast<uint32_t>(i + 1)});
    };
    auto stitch = [&](std::pair<uint32_t, int> a, std::pair<uint32_t, int> b) {
        int i = 0, j = 0;
        auto at = [](std::pair<uint32_t, int> r, int step) -> uint32_t {
            return r.first + static_cast<uint32_t>(step % r.second);
        };
        while (i < a.second || j < b.second)
        {
            const float nextA = i < a.second ? static_cast<float>(i + 1) / static_cast<float>(a.second)
                                             : std::numeric_limits<float>::infinity();
            const float nextB = j < b.second ? static_cast<float>(j + 1) / static_cast<float>(b.second)
                                             : std::numeric_limits<float>::infinity();
            if (nextA < nextB)
            {
                topo.Faces.push_back({at(a, i), at(a, i + 1), at(b, j)});
                ++i;
            }
            else if (nextB < nextA)
            {
                topo.Faces.push_back({at(a, i), at(b, j + 1), at(b, j)});
                ++j;
            }
            else
            {
                topo.Faces.push_back({at(a, i), at(a, i + 1), at(b, j + 1)});
                topo.Faces.push_back({at(a, i), at(b, j + 1), at(b, j)});
                ++i;
                ++j;
            }
        }
    };

    cap(top);
    stitch(top, waist);
    stitch(waist, bot);
    cap(bot);
    return topo;
}

bool BuildCleavageHull(uint32_t index, RawTopology& out)
{
    SeededStream rng(1729u, std::to_string(index), "cleavage");
    for (int pass = 0; pass <= 32; ++pass)
    {
        std::vector<Vec3> planes = {
            {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
        };
        const uint32_t omit = index % 8u;
        for (uint32_t k = 0u; k < 8u; ++k)
        {
            if (k == omit)
                continue;
            const Vec3 corner{
                (k & 1u) ? 1.0f : -1.0f,
                (k & 2u) ? 1.0f : -1.0f,
                (k & 4u) ? 1.0f : -1.0f,
            };
            Vec3 normal{};
            float divisor = 2.45f;
            if (pass == 32)
            {
                normal = corner;
            }
            else
            {
                normal = {
                    corner[0] * (0.31f + rng.Next() * 0.95f),
                    corner[1] * (0.31f + rng.Next() * 0.95f),
                    corner[2] * (0.31f + rng.Next() * 0.95f),
                };
                divisor = Dot(normal, corner) * (0.59f + rng.Next() * 0.22f);
            }
            if (std::fabs(divisor) < 1e-6f)
                divisor = 1.0f;
            planes.push_back({normal[0] / divisor, normal[1] / divisor, normal[2] / divisor});
        }

        std::vector<Vec3> dirs;
        std::vector<std::vector<uint32_t>> polygons(planes.size());
        bool valid = true;
        for (std::size_t i = 0u; i < planes.size() && valid; ++i)
        {
            for (std::size_t j = 0u; j < i && valid; ++j)
            {
                for (std::size_t k = 0u; k < j && valid; ++k)
                {
                    const Vec3& a = planes[i];
                    const Vec3& b = planes[j];
                    const Vec3& c = planes[k];
                    const Vec3 bc = Cross(b, c);
                    const float d = Dot(a, bc);
                    if (std::fabs(d) < 1e-8f)
                        continue;
                    const Vec3 ca = Cross(c, a);
                    const Vec3 ab = Cross(a, b);
                    const Vec3 p{(bc[0] + ca[0] + ab[0]) / d,
                                 (bc[1] + ca[1] + ab[1]) / d,
                                 (bc[2] + ca[2] + ab[2]) / d};
                    bool clipped = false;
                    for (const Vec3& q : planes)
                    {
                        if (Dot(q, p) > 1.0000001f)
                        {
                            clipped = true;
                            break;
                        }
                    }
                    if (clipped)
                        continue;
                    for (const Vec3& existing : dirs)
                    {
                        if (Len(Sub(p, existing)) < 0.099f)
                        {
                            valid = false;
                            break;
                        }
                    }
                    if (!valid)
                        break;
                    const uint32_t id = static_cast<uint32_t>(dirs.size());
                    dirs.push_back(p);
                    polygons[i].push_back(id);
                    polygons[j].push_back(id);
                    polygons[k].push_back(id);
                }
            }
        }
        if (!valid || dirs.size() != 22u)
            continue;
        bool badPoly = false;
        for (const auto& poly : polygons)
        {
            if (poly.size() < 3u)
            {
                badPoly = true;
                break;
            }
        }
        if (badPoly)
            continue;

        int largest = -1;
        float bestSpan = -1.0f;
        std::vector<Vec3> centers(planes.size());
        for (std::size_t i = 0u; i < polygons.size(); ++i)
        {
            auto& poly = polygons[i];
            Vec3 origin{0.0f, 0.0f, 0.0f};
            for (uint32_t id : poly)
                origin = Add(origin, dirs[id]);
            origin = Mul(origin, 1.0f / static_cast<float>(poly.size()));
            const Vec3 u = Unit(Sub(dirs[poly[0]], origin));
            const Vec3 v = Cross(Unit(planes[i]), u);
            std::sort(poly.begin(), poly.end(), [&](uint32_t a, uint32_t b) {
                const Vec3 ra = Sub(dirs[a], origin);
                const Vec3 rb = Sub(dirs[b], origin);
                return std::atan2(Dot(v, ra), Dot(u, ra)) < std::atan2(Dot(v, rb), Dot(u, rb));
            });
            float area = 0.0f;
            for (std::size_t j = 0u; j < poly.size(); ++j)
            {
                area += Len(Cross(Sub(dirs[poly[j]], origin),
                                  Sub(dirs[poly[(j + 1u) % poly.size()]], origin)));
            }
            if (area > bestSpan)
            {
                bestSpan = area;
                largest = static_cast<int>(i);
            }
            centers[i] = origin;
        }

        std::vector<std::array<uint32_t, 3>> faces;
        for (std::size_t i = 0u; i < polygons.size(); ++i)
        {
            const auto& poly = polygons[i];
            if (static_cast<int>(i) == largest)
            {
                const uint32_t centerIdx = static_cast<uint32_t>(dirs.size());
                dirs.push_back(Mul(centers[i], 1.059f));
                for (std::size_t j = 0u; j < poly.size(); ++j)
                    faces.push_back({poly[j], poly[(j + 1u) % poly.size()], centerIdx});
            }
            else
            {
                float bestScore = -1.0f;
                std::size_t at = 0u;
                for (std::size_t j = 0u; j < poly.size(); ++j)
                {
                    const Vec3& a = dirs[poly[j]];
                    float score = std::numeric_limits<float>::infinity();
                    for (std::size_t k = 1u; k + 1u < poly.size(); ++k)
                    {
                        const Vec3& b = dirs[poly[(j + k) % poly.size()]];
                        const Vec3& c = dirs[poly[(j + k + 1u) % poly.size()]];
                        score = std::min(score, Len(Cross(Sub(b, a), Sub(c, a))));
                    }
                    if (score > bestScore)
                    {
                        bestScore = score;
                        at = j;
                    }
                }
                for (std::size_t k = 1u; k + 1u < poly.size(); ++k)
                    faces.push_back({poly[at], poly[(at + k) % poly.size()], poly[(at + k + 1u) % poly.size()]});
            }
        }

        out.Directions = std::move(dirs);
        out.Faces = std::move(faces);
        return true;
    }
    out = MakeIcosahedronTopology();
    return false;
}

PreparedTopology PrepareTopology(const RawTopology& raw)
{
    PreparedTopology prep;
    prep.Directions = raw.Directions;
    std::vector<Vec3> pts = raw.Directions;
    std::vector<std::array<uint32_t, 3>> mesh;
    mesh.reserve(raw.Faces.size());
    for (const auto& f : raw.Faces)
    {
        const Vec3& a = pts[f[0]];
        const Vec3& b = pts[f[1]];
        const Vec3& c = pts[f[2]];
        if (Dot(a, Cross(b, c)) < 0.0f)
            mesh.push_back({f[0], f[2], f[1]});
        else
            mesh.push_back(f);
    }

    auto storeTier = [&](LodTier tier) {
        const auto t = static_cast<std::size_t>(tier);
        prep.EdgeCounts[t] = prep.Edges.size();
        prep.Indices[t].clear();
        prep.Indices[t].reserve(mesh.size() * 3u);
        for (const auto& f : mesh)
        {
            prep.Indices[t].push_back(f[0]);
            prep.Indices[t].push_back(f[1]);
            prep.Indices[t].push_back(f[2]);
        }
    };

    storeTier(LodTier::Far);

    struct EdgeInfo
    {
        uint32_t A = 0u;
        uint32_t B = 0u;
        float DistSq = 0.0f;
    };
    auto longestEdges = [&]() {
        FlatMap<uint64_t, EdgeInfo> map;
        const uint64_t stride = static_cast<uint64_t>(pts.size());
        for (const auto& f : mesh)
        {
            for (int k = 0; k < 3; ++k)
            {
                uint32_t a = f[static_cast<std::size_t>(k)];
                uint32_t b = f[static_cast<std::size_t>((k + 1) % 3)];
                if (a > b)
                    std::swap(a, b);
                const uint64_t key = static_cast<uint64_t>(a) * stride + b;
                if (map.Contains(key))
                    continue;
                const Vec3 d = Sub(pts[a], pts[b]);
                map.InsertOrAssign(key, EdgeInfo{a, b, Dot(d, d)});
            }
        }
        std::vector<EdgeInfo> list;
        list.reserve(map.Size());
        for (const auto& [key, info] : map)
        {
            (void)key;
            list.push_back(info);
        }
        std::sort(list.begin(), list.end(),
                  [](const EdgeInfo& x, const EdgeInfo& y) { return x.DistSq > y.DistSq; });
        return list;
    };

    auto splitEdge = [&](uint32_t a, uint32_t b) {
        const uint32_t idx = static_cast<uint32_t>(pts.size());
        pts.push_back(Mul(Add(pts[a], pts[b]), 0.5f));
        prep.Edges.push_back({a, b});
        std::vector<std::array<uint32_t, 3>> next;
        next.reserve(mesh.size() + 2u);
        for (const auto& tri : mesh)
        {
            int first = -1, second = -1;
            for (int k = 0; k < 3; ++k)
            {
                if (tri[static_cast<std::size_t>(k)] == a)
                    first = k;
                else if (tri[static_cast<std::size_t>(k)] == b)
                    second = k;
            }
            if (first < 0 || second < 0)
            {
                next.push_back(tri);
                continue;
            }
            const int start = ((first + 1) % 3 == second) ? first : second;
            const int end = (start + 1) % 3;
            const int last = (start + 2) % 3;
            next.push_back({tri[static_cast<std::size_t>(start)], idx, tri[static_cast<std::size_t>(last)]});
            next.push_back({idx, tri[static_cast<std::size_t>(end)], tri[static_cast<std::size_t>(last)]});
        }
        mesh.swap(next);
    };

    const auto pass1 = longestEdges();
    for (const EdgeInfo& e : pass1)
    {
        splitEdge(e.A, e.B);
        if (prep.Edges.size() == 34u)
            storeTier(LodTier::Mid);
    }
    if (prep.Indices[static_cast<std::size_t>(LodTier::Mid)].empty())
        storeTier(LodTier::Mid);

    const auto pass2 = longestEdges();
    const std::size_t cap2 = std::min<std::size_t>(76u, pass2.size());
    for (std::size_t i = 0u; i < cap2; ++i)
        splitEdge(pass2[i].A, pass2[i].B);
    storeTier(LodTier::Near);
    return prep;
}

GeoloMeshData BuildBasaltDrum(const StoneBuildParams& params)
{
    SeededStream rng(params.Seed, params.Id, "basalt-drum");
    const int sides = (params.Lod == LodTier::Far) ? 5 : 6;
    const int rings = (params.Lod == LodTier::Near) ? 4 : 2;
    const float rx = std::max(0.05f, params.Size[0] * 0.5f);
    const float ry = std::max(0.04f, params.Size[1] * 0.5f);
    const float rz = std::max(0.05f, params.Size[2] * 0.5f);
    const float phase = rng.Range(0.0f, kTwoPi);
    const float bevel = (params.Lod == LodTier::Near) ? 0.93f : 0.98f;

    std::vector<float> cornerAngles(static_cast<std::size_t>(sides));
    std::vector<float> cornerRadii(static_cast<std::size_t>(sides));
    for (int i = 0; i < sides; ++i)
    {
        const float baseA = phase + kTwoPi * static_cast<float>(i) / static_cast<float>(sides);
        cornerAngles[static_cast<std::size_t>(i)] = baseA + rng.Range(-0.14f, 0.14f);
        cornerRadii[static_cast<std::size_t>(i)] = rng.Range(0.86f, 1.08f);
    }

    GeoloMeshData mesh;
    mesh.Rock = params.Rock;
    auto pushV = [&](float x, float y, float z) -> uint32_t {
        const uint32_t id = static_cast<uint32_t>(mesh.Positions.size() / 3u);
        mesh.Positions.push_back(x);
        mesh.Positions.push_back(y);
        mesh.Positions.push_back(z);
        return id;
    };

    std::vector<std::vector<uint32_t>> ringVerts;
    for (int r = 0; r <= rings; ++r)
    {
        const float t = static_cast<float>(r) / static_cast<float>(rings);
        const float y = -ry + 2.0f * ry * t;
        const float s = (r == 0 || r == rings) ? bevel : 1.0f;
        std::vector<uint32_t> rv;
        rv.reserve(static_cast<std::size_t>(sides));
        for (int i = 0; i < sides; ++i)
        {
            const float a = cornerAngles[static_cast<std::size_t>(i)];
            const float cr = cornerRadii[static_cast<std::size_t>(i)] * s;
            const float chip = (r == rings ? -1.0f : 1.0f) * params.Weathering * 0.04f * rng.Next();
            rv.push_back(pushV(std::cos(a) * rx * cr, y + chip * ry, std::sin(a) * rz * cr));
        }
        ringVerts.push_back(std::move(rv));
    }

    for (int r = 0; r < rings; ++r)
    {
        const auto& lo = ringVerts[static_cast<std::size_t>(r)];
        const auto& hi = ringVerts[static_cast<std::size_t>(r + 1)];
        for (int i = 0; i < sides; ++i)
        {
            const int ni = (i + 1) % sides;
            mesh.Indices.push_back(lo[static_cast<std::size_t>(i)]);
            mesh.Indices.push_back(hi[static_cast<std::size_t>(i)]);
            mesh.Indices.push_back(hi[static_cast<std::size_t>(ni)]);
            mesh.Indices.push_back(lo[static_cast<std::size_t>(i)]);
            mesh.Indices.push_back(hi[static_cast<std::size_t>(ni)]);
            mesh.Indices.push_back(lo[static_cast<std::size_t>(ni)]);
        }
    }

    // Shallow ball-and-socket cross-joint caps.
    const float dish = rng.Range(-0.14f, 0.14f) * ry;
    const uint32_t botCenter = pushV(0.0f, -ry - dish * 0.4f, 0.0f);
    const uint32_t topCenter = pushV(0.0f, ry + dish, 0.0f);
    const auto& lo = ringVerts.front();
    const auto& hi = ringVerts.back();
    for (int i = 0; i < sides; ++i)
    {
        const int ni = (i + 1) % sides;
        mesh.Indices.push_back(botCenter);
        mesh.Indices.push_back(lo[static_cast<std::size_t>(i)]);
        mesh.Indices.push_back(lo[static_cast<std::size_t>(ni)]);

        mesh.Indices.push_back(topCenter);
        mesh.Indices.push_back(hi[static_cast<std::size_t>(ni)]);
        mesh.Indices.push_back(hi[static_cast<std::size_t>(i)]);
    }

    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

const PreparedTopology& GetBaseTopology()
{
    static const PreparedTopology s_Base = PrepareTopology(MakeIcosahedronTopology());
    return s_Base;
}

const PreparedTopology& GetFlatTopology(StoneKind kind)
{
    static const PreparedTopology s_Slab = PrepareTopology(MakeFlatStoneTopology(StoneKind::Slab));
    static const PreparedTopology s_Capstone = PrepareTopology(MakeFlatStoneTopology(StoneKind::Capstone));
    static const PreparedTopology s_Menhir = PrepareTopology(MakeFlatStoneTopology(StoneKind::Menhir));
    if (kind == StoneKind::Capstone)
        return s_Capstone;
    if (kind == StoneKind::Menhir)
        return s_Menhir;
    return s_Slab;
}

const PreparedTopology& GetCleavageTopology(uint32_t index)
{
    static FlatMap<uint32_t, PreparedTopology> s_Cache;
    if (const PreparedTopology* found = s_Cache.Find(index))
        return *found;
    RawTopology raw;
    BuildCleavageHull(index, raw);
    return s_Cache.InsertOrAssign(index, PrepareTopology(raw));
}

} // namespace

GeoloMeshData BuildGeoloStone(const StoneBuildParams& params)
{
    StoneBuildParams p = params;
    p.Size[0] = ClampFinite(p.Size[0], 0.02f, 32.0f, 1.0f);
    p.Size[1] = ClampFinite(p.Size[1], 0.02f, 32.0f, 0.6f);
    p.Size[2] = ClampFinite(p.Size[2], 0.02f, 32.0f, 0.8f);
    p.Age = ClampFinite(p.Age, 0.0f, 1.0f, 0.3f);
    p.Weathering = ClampFinite(p.Weathering, 0.0f, 1.0f, 0.3f);
    p.Transport = ClampFinite(p.Transport, 0.0f, 1.0f, 0.0f);

    if (p.Kind == StoneKind::Drum)
        return BuildBasaltDrum(p);

    const bool flatStone = (p.Kind == StoneKind::Slab || p.Kind == StoneKind::Capstone || p.Kind == StoneKind::Menhir);
    const bool angular = (p.Kind == StoneKind::Field || p.Kind == StoneKind::Talus || p.Kind == StoneKind::Chip);
    const bool canLean = (p.Kind == StoneKind::Field || p.Kind == StoneKind::Boulder ||
                          p.Kind == StoneKind::Talus || p.Kind == StoneKind::Chip);

    SeededStream formRng(p.Seed, p.Id, "piece-form");
    SeededStream fracRng(p.Seed, p.Id, "piece-fractures");
    SeededStream toolRng(p.Seed, p.Id, "piece-tools");

    const uint32_t cleavageIdx = static_cast<uint32_t>(std::floor(fracRng.Next() * 16.0f));
    const PreparedTopology& baseMesh = angular
                                           ? GetCleavageTopology(cleavageIdx)
                                           : (flatStone ? GetFlatTopology(p.Kind) : GetBaseTopology());

    const float yaw = formRng.Next() * kTwoPi;
    const float cosYaw = std::cos(yaw), sinYaw = std::sin(yaw);
    const float pitch = canLean ? (formRng.Next() - 0.5f) * 0.22f : 0.0f;
    const float roll = canLean ? (formRng.Next() - 0.5f) * 0.20f : 0.0f;
    const float cosPitch = std::cos(pitch), sinPitch = std::sin(pitch);
    const float cosRoll = std::cos(roll), sinRoll = std::sin(roll);
    const std::array<Vec3, 3> axes{formRng.RandomUnit(), formRng.RandomUnit(), formRng.RandomUnit()};
    const float phase = formRng.Next() * kTwoPi;

    const float fractureKeep = (p.Kind == StoneKind::Pebble)
                                   ? std::max(0.055f, (1.0f - 0.72f * p.Weathering - 0.8f * p.Transport) * 0.14f)
                                   : ClampF(1.0f - 0.55f * p.Weathering - 0.65f * p.Transport + 0.08f * (p.Age - 0.5f),
                                            0.12f, 1.0f);

    struct CutPlane
    {
        Vec3 Normal{};
        float Offset = 1.0f;
    };
    std::vector<CutPlane> cuts;
    auto addCut = [&](const Vec3& normal, float offset) {
        cuts.push_back({Unit(normal), 1.0f - (1.0f - offset) * fractureKeep});
    };
    auto addBeveledCut = [&](const Vec3& normal, float offset, float bevel = 0.07f) {
        const Vec3 n = Unit(normal);
        const Vec3 ra = fracRng.RandomUnit();
        Vec3 tangent = Sub(ra, Mul(n, Dot(ra, n)));
        if (Len(tangent) < 1e-6f)
            tangent = Cross(n, std::fabs(n[1]) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0});
        tangent = Unit(tangent);
        const float bevelAngle = 0.12f;
        addCut(n, offset);
        addCut(Unit(Add(n, Mul(tangent, bevelAngle))), offset + bevel);
        addCut(Unit(Sub(n, Mul(tangent, bevelAngle))), offset + bevel);
    };
    auto sideNormal = [&]() -> Vec3 {
        Vec3 n = fracRng.RandomUnit();
        n[1] *= flatStone ? 0.18f : 0.72f;
        return Unit(n);
    };

    if (!angular && p.Rock == Lithology::Limestone)
    {
        addBeveledCut(sideNormal(), 0.61f, 0.07f);
        addCut(sideNormal(), 0.78f);
    }
    else if (!angular && (p.Rock == Lithology::Sandstone || p.Rock == Lithology::Gohrisch))
    {
        addBeveledCut(sideNormal(), 0.66f, 0.075f);
        addCut(sideNormal(), 0.82f);
    }
    else if (!angular)
    {
        addBeveledCut(sideNormal(), 0.70f, 0.06f);
        addCut(sideNormal(), 0.84f);
    }

    if (p.Kind == StoneKind::Slab || p.Kind == StoneKind::Capstone)
        addBeveledCut(sideNormal(), p.Kind == StoneKind::Slab ? 0.64f : 0.70f, 0.055f);
    else if (p.Kind == StoneKind::Menhir)
        addBeveledCut(sideNormal(), 0.63f, 0.06f);
    else if (p.Kind == StoneKind::Boulder)
        addBeveledCut(sideNormal(), 0.70f, 0.055f);
    else if (p.Kind == StoneKind::Pebble)
        addCut(sideNormal(), 0.86f);

    const Vec3 toolNormal = toolRng.RandomUnit();
    const float toolOffset = 0.27f + toolRng.Next() * 0.22f;
    const float toolWidth = 0.035f + toolRng.Next() * 0.018f;
    const float roughness = (p.Kind == StoneKind::Pebble)
                                ? 0.018f
                                : (p.Kind == StoneKind::Boulder ? 0.08f : 0.055f);
    const float roughnessFactor = roughness * (1.0f - 0.55f * p.Transport - 0.22f * p.Weathering);

    std::vector<Vec3> rawBase;
    rawBase.reserve(baseMesh.Directions.size());
    for (const Vec3& raw : baseMesh.Directions)
    {
        const Vec3 coord{
            raw[0] * cosYaw - raw[2] * sinYaw,
            raw[1],
            raw[0] * sinYaw + raw[2] * cosYaw,
        };
        Vec3 d = Unit(coord);
        if (canLean)
        {
            const Vec3 pitched{d[0], d[1] * cosPitch - d[2] * sinPitch, d[1] * sinPitch + d[2] * cosPitch};
            d = Unit({pitched[0] * cosRoll - pitched[1] * sinRoll,
                      pitched[0] * sinRoll + pitched[1] * cosRoll,
                      pitched[2]});
        }

        float radius = 1.0f + roughnessFactor * (formRng.Next() * 2.0f - 1.0f) +
                       0.085f * Dot(d, axes[0]) +
                       0.055f * std::sin(3.4f * Dot(d, axes[1]) + phase) +
                       0.032f * std::sin(6.2f * Dot(d, axes[2]) - phase * 0.7f);

        if (p.Rock == Lithology::Sandstone || p.Rock == Lithology::Gohrisch)
        {
            const float bedding = d[1] + 0.18f * d[0] - 0.12f * d[2];
            radius += 0.035f * (1.0f - 0.45f * p.Weathering) * std::sin(11.0f * bedding + phase);
            radius += 0.018f * std::sin(23.0f * bedding + phase * 0.6f);
            if (p.Rock == Lithology::Gohrisch &&
                (p.Kind == StoneKind::Field || p.Kind == StoneKind::Boulder ||
                 p.Kind == StoneKind::Slab || p.Kind == StoneKind::Capstone))
            {
                const float maxSize = std::max({p.Size[0], p.Size[1], p.Size[2]});
                const float blockScale = ClampF((maxSize - 0.48f) / 0.7f, 0.0f, 1.0f);
                const float worn = p.Weathering * blockScale * (1.0f - 0.35f * p.Transport);
                const float sideExposure = std::pow(1.0f - std::fabs(d[1]), 0.65f);
                const float layer = 8.6f * bedding + phase * 0.72f;
                const float shelf = std::sin(layer) - 0.28f * std::sin(2.0f * layer + 0.35f);
                const float undercut = std::max(0.0f, 1.0f - std::fabs(std::sin(layer)) * 3.4f);
                radius += sideExposure * worn * (0.012f * shelf - 0.016f * undercut);
            }
        }
        else if (p.Rock == Lithology::Limestone)
        {
            radius += 0.026f * (1.0f - p.Weathering) * std::sin(8.0f * Dot(d, axes[1]) + phase);
        }
        else
        {
            radius += 0.042f * std::sin(3.2f * Dot(d, axes[2]) + phase) +
                      0.022f * std::sin(6.1f * Dot(d, axes[0]) - phase);
        }

        if (angular)
        {
            const float retain = ClampF(1.0f - 0.27f * p.Weathering - 0.68f * p.Transport - 0.16f * p.Age, 0.06f, 1.0f);
            const float plane = Len(raw);
            radius = (1.0f + (plane - 1.0f) * retain) * (1.0f + (radius - 1.0f) * 0.52f);
        }
        if (p.Kind == StoneKind::Field) radius *= 1.0f - 0.08f * std::fabs(d[1]);
        if (p.Kind == StoneKind::Talus) radius *= 1.0f + 0.12f * d[1] - 0.045f * d[0];
        if (p.Kind == StoneKind::Menhir) radius *= 1.0f + 0.12f * d[1] - 0.04f * std::fabs(d[0]);
        if (p.Kind == StoneKind::Chip) radius *= 1.0f - 0.08f * std::max(0.0f, d[1]);
        if (p.Kind == StoneKind::Pebble) radius = 1.0f + (radius - 1.0f) * 0.62f;

        for (const CutPlane& cut : cuts)
        {
            const float proj = Dot(d, cut.Normal);
            if (proj > 1e-4f)
                radius = std::min(radius, cut.Offset / proj);
        }

        if (p.ToolMarks)
        {
            for (int mark = 0; mark < 3; ++mark)
            {
                const float off = toolOffset + static_cast<float>(mark) * 0.047f;
                const float dist = std::fabs(Dot(d, toolNormal) - off);
                if (dist < toolWidth)
                    radius -= 0.035f * (1.0f - dist / toolWidth) * (1.0f - 0.4f * p.Transport);
            }
        }

        radius = std::max(0.55f, radius);
        const float rim = (flatStone && coord[1] == 0.0f)
                              ? std::sin(2.31f * d[0] + 3.7f * d[2] + phase) * (p.Kind == StoneKind::Menhir ? 0.27f : 0.115f)
                              : coord[1];
        if (flatStone)
            rawBase.push_back({coord[0] * radius, rim, coord[2] * radius});
        else
            rawBase.push_back({d[0] * radius, d[1] * radius, d[2] * radius});
    }

    Vec3 minB = rawBase[0];
    Vec3 maxB = rawBase[0];
    for (const Vec3& pt : rawBase)
    {
        for (std::size_t k = 0u; k < 3u; ++k)
        {
            minB[k] = std::min(minB[k], pt[k]);
            maxB[k] = std::max(maxB[k], pt[k]);
        }
    }
    const Vec3 center{(minB[0] + maxB[0]) * 0.5f, (minB[1] + maxB[1]) * 0.5f, (minB[2] + maxB[2]) * 0.5f};
    const Vec3 scale{
        p.Size[0] / std::max(1e-6f, maxB[0] - minB[0]),
        p.Size[1] / std::max(1e-6f, maxB[1] - minB[1]),
        p.Size[2] / std::max(1e-6f, maxB[2] - minB[2]),
    };

    std::vector<Vec3> outPts;
    outPts.reserve(rawBase.size() + baseMesh.EdgeCounts[static_cast<std::size_t>(p.Lod)]);
    for (const Vec3& pt : rawBase)
        outPts.push_back({(pt[0] - center[0]) * scale[0],
                          (pt[1] - center[1]) * scale[1],
                          (pt[2] - center[2]) * scale[2]});

    const auto tierIdx = static_cast<std::size_t>(p.Lod);
    const std::size_t edgeCount = baseMesh.EdgeCounts[tierIdx];
    const float intensity = (0.022f + 0.033f * p.Age) * (1.0f - 0.68f * p.Transport) * (p.Kind == StoneKind::Chip ? 1.24f : 1.0f);

    for (std::size_t i = 0u; i < edgeCount; ++i)
    {
        const uint32_t a = baseMesh.Edges[i][0];
        const uint32_t b = baseMesh.Edges[i][1];
        Vec3 pt = Mul(Add(outPts[a], outPts[b]), 0.5f);
        const bool fine = (i >= 63u);
        if (p.Kind == StoneKind::Pebble)
        {
            const float w = fine ? 0.22f : 0.47f;
            const float rad = std::sqrt(
                std::pow(pt[0] * 2.0f / p.Size[0], 2.0f) +
                std::pow(pt[1] * 2.0f / p.Size[1], 2.0f) +
                std::pow(pt[2] * 2.0f / p.Size[2], 2.0f));
            const float factor = 1.0f + w * (1.0f / std::max(1e-4f, rad) - 1.0f);
            pt = Mul(pt, factor);
        }
        else if (!flatStone || std::fabs(outPts[a][1] - outPts[b][1]) > 1e-6f)
        {
            const float x = pt[0] * 2.0f / p.Size[0];
            const float y = pt[1] * 2.0f / p.Size[1];
            const float z = pt[2] * 2.0f / p.Size[2];
            const float parting = (p.Rock == Lithology::Sandstone || p.Rock == Lithology::Gohrisch)
                                      ? std::sin(11.0f * (y - 0.15f * x + 0.09f * z) + phase)
                                      : std::sin(Dot({x, y, z}, axes[1]) * (p.Rock == Lithology::Limestone ? 8.0f : 4.0f) + phase);
            const float flake = std::max(0.0f, std::sin(5.3f * x + 4.0f * z + phase) * 0.72f + 0.57f * parting);
            const float contact = (p.Kind == StoneKind::Field) ? ClampF((y - 0.04f) * 3.0f, 0.0f, 1.0f) : 1.0f;
            const float recess = intensity * (0.16f + 0.84f * flake) * (fine ? 0.42f : 1.0f) * contact;
            pt = Mul(pt, 1.0f - recess);
        }
        outPts.push_back(pt);
    }

    GeoloMeshData mesh;
    mesh.Rock = p.Rock;
    mesh.Positions.reserve(outPts.size() * 3u);
    for (const Vec3& pt : outPts)
    {
        mesh.Positions.push_back(pt[0]);
        mesh.Positions.push_back(pt[1]);
        mesh.Positions.push_back(pt[2]);
    }
    mesh.Indices = baseMesh.Indices[tierIdx];
    FinishGeoloMesh(mesh, p.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildGeoloGravelCluster(const GravelClusterParams& params)
{
    GravelClusterParams p = params;
    p.Count = std::clamp(p.Count, 1, 160);
    p.Spread = ClampFinite(p.Spread, 0.4f, 16.0f, 2.4f);
    p.MinSize = ClampFinite(p.MinSize, 0.03f, 1.0f, 0.08f);
    p.MaxSize = ClampFinite(p.MaxSize, p.MinSize, 2.0f, 0.32f);
    p.Transport = ClampFinite(p.Transport, 0.0f, 1.0f, 0.45f);
    p.Weathering = ClampFinite(p.Weathering, 0.0f, 1.0f, 0.35f);

    SeededStream rng(p.Seed, "gravel-cluster", "scatter");
    GeoloMeshData combined;
    combined.Rock = p.Rock;

    for (int i = 0; i < p.Count; ++i)
    {
        const float angle = rng.Next() * kTwoPi;
        const float radius = std::sqrt(rng.Next()) * p.Spread;
        const float cx = std::cos(angle) * radius;
        const float cz = std::sin(angle) * radius;
        const float yaw = rng.Next() * kTwoPi;
        const float cy = std::cos(yaw), sy = std::sin(yaw);

        const float diam = MixF(p.MinSize, p.MaxSize, rng.Next() * rng.Next());
        const bool isCobble = (p.Transport > 0.35f && rng.Next() < p.Transport);
        StoneBuildParams sp{};
        sp.Seed = p.Seed;
        sp.Id = "g/" + std::to_string(i);
        sp.Rock = p.Rock;
        sp.Kind = isCobble ? StoneKind::Pebble : StoneKind::Chip;
        sp.Lod = p.Lod;
        sp.Size = {diam * rng.Range(0.85f, 1.25f),
                   diam * rng.Range(0.32f, 0.62f),
                   diam * rng.Range(0.65f, 1.15f)};
        sp.Weathering = p.Weathering;
        sp.Transport = isCobble ? ClampF(p.Transport + 0.25f, 0.0f, 1.0f) : p.Transport * 0.4f;
        sp.Age = rng.Range(0.1f, 0.6f);

        const GeoloMeshData stone = BuildGeoloStone(sp);
        const uint32_t baseV = static_cast<uint32_t>(combined.Positions.size() / 3u);
        const float sink = -stone.MinBounds[1] - sp.Size[1] * 0.12f;
        const float tint = isCobble ? rng.Range(0.68f, 0.88f) : rng.Range(0.82f, 1.16f);

        for (std::size_t k = 0u; k + 2u < stone.Positions.size(); k += 3u)
        {
            const float lx = stone.Positions[k + 0u];
            const float ly = stone.Positions[k + 1u];
            const float lz = stone.Positions[k + 2u];
            combined.Positions.push_back(cx + cy * lx - sy * lz);
            combined.Positions.push_back(ly + sink);
            combined.Positions.push_back(cz + sy * lx + cy * lz);
            combined.RockPositions.push_back(lx + static_cast<float>(i) * 0.37f);
            combined.RockPositions.push_back(ly);
            combined.RockPositions.push_back(lz);
            combined.Pigment.push_back(tint);
            combined.Pigment.push_back(tint);
            combined.Pigment.push_back(tint);
        }
        for (uint32_t idx : stone.Indices)
            combined.Indices.push_back(baseV + idx);
    }

    FinishGeoloMesh(combined, p.Rock, 1.0f, true);
    return combined;
}

GravelTileData GenerateGravelTile(uint32_t seed,
                                  Lithology rock,
                                  uint32_t resolution,
                                  float tileMeters,
                                  const std::vector<float>& sampleDiameters)
{
    GravelTileData out{};
    out.Resolution = std::clamp(resolution, 8u, 1024u);
    out.TileMeters = ClampFinite(tileMeters, 0.05f, 32.0f, 1.0f);
    out.Rock = rock;

    const std::size_t n = out.Resolution;
    const std::size_t count = n * n;
    std::vector<float> samples = sampleDiameters;
    if (samples.empty())
        samples.push_back(0.035f);

    float avgSample = 0.0f;
    for (float d : samples)
        avgSample += std::max(0.002f, d);
    avgSample /= static_cast<float>(samples.size());
    const float pitch = avgSample * static_cast<float>(n) / out.TileMeters;

    const auto& spec = GetLithologySpec(rock);
    std::vector<float> heights(count, 0.0f);
    out.Albedo.assign(count * 4u, 255u);
    out.Normals.assign(count * 4u, 255u);

    SeededStream rng(seed, spec.Key, "gravel");
    SeededStream texRng(seed, spec.Key, "grit");

    std::vector<GeoloMeshData> prototypes;
    prototypes.reserve(18u);
    for (int k = 0; k < 18; ++k)
    {
        StoneBuildParams sp{};
        sp.Seed = seed;
        sp.Id = "crushed/" + std::to_string(k);
        sp.Rock = rock;
        sp.Kind = StoneKind::Chip;
        sp.Lod = LodTier::Far;
        sp.Size = {1.0f, 0.43f + 0.28f * rng.Next(), 0.47f + 0.49f * rng.Next()};
        sp.Weathering = 0.03f;
        sp.Age = 0.0f;
        prototypes.push_back(BuildGeoloStone(sp));
    }

    auto toByte = [](float v) -> uint8_t {
        return static_cast<uint8_t>(std::round(ClampF(v, 0.0f, 1.0f) * 255.0f));
    };
    auto setPigment = [&](std::size_t index, float value, float bleach) {
        const std::size_t k = index * 4u;
        out.Albedo[k + 0u] = toByte(spec.Color[0] * value);
        out.Albedo[k + 1u] = toByte(spec.Color[1] * value * (1.0f + 0.47f * bleach));
        out.Albedo[k + 2u] = toByte(spec.Color[2] * value * (1.0f + 0.66f * bleach));
        out.Albedo[k + 3u] = 255u;
    };

    for (std::size_t k = 0u; k < count; ++k)
    {
        const float t = texRng.Next();
        heights[k] = 0.26f * t;
        setPigment(k, 0.34f + 0.32f * t, 0.55f);
    }

    std::vector<float> scaled;
    auto stamp = [&](const GeoloMeshData& shape, float scale) {
        scaled.resize(shape.Positions.size());
        const float x = rng.Next() * static_cast<float>(n);
        const float z = rng.Next() * static_cast<float>(n);
        const float theta = rng.Next() * kTwoPi;
        const float c = std::cos(theta) * scale;
        const float s = std::sin(theta) * scale;
        const float tilt = (rng.Next() - 0.5f) * 0.49f;
        const float sink = 0.046f + rng.Next() * 0.14f;
        const float value = 0.51f + 0.66f * rng.Next();
        const float rBleach = rng.Next();
        const float bleach = (rock == Lithology::Sandstone || rock == Lithology::Gohrisch)
                                 ? (rBleach * rBleach * rBleach)
                                 : (0.06f * rBleach);

        for (std::size_t k = 0u; k + 2u < shape.Positions.size(); k += 3u)
        {
            const float px = shape.Positions[k + 0u];
            const float py = shape.Positions[k + 1u];
            const float pz = shape.Positions[k + 2u];
            scaled[k + 0u] = x + c * px - s * pz;
            scaled[k + 1u] = (py + tilt * px - sink) * scale;
            scaled[k + 2u] = z + s * px + c * pz;
        }

        const int ni = static_cast<int>(n);
        for (std::size_t k = 0u; k + 2u < shape.Indices.size(); k += 3u)
        {
            const std::size_t a = static_cast<std::size_t>(shape.Indices[k + 0u]) * 3u;
            const std::size_t b = static_cast<std::size_t>(shape.Indices[k + 1u]) * 3u;
            const std::size_t d = static_cast<std::size_t>(shape.Indices[k + 2u]) * 3u;
            const float x0 = scaled[a], z0 = scaled[a + 2u], h0 = scaled[a + 1u];
            const float ux = scaled[b] - x0, uz = scaled[b + 2u] - z0, uy = scaled[b + 1u] - h0;
            const float vx = scaled[d] - x0, vz = scaled[d + 2u] - z0, vy = scaled[d + 1u] - h0;
            const float det = ux * vz - uz * vx;
            if (det >= -1e-8f)
                continue;

            const int xmin = static_cast<int>(std::ceil(std::min({x0, scaled[b], scaled[d]}) - 0.5f));
            const int xmax = static_cast<int>(std::floor(std::max({x0, scaled[b], scaled[d]}) - 0.5f));
            const int zmin = static_cast<int>(std::ceil(std::min({z0, scaled[b + 2u], scaled[d + 2u]}) - 0.5f));
            const int zmax = static_cast<int>(std::floor(std::max({z0, scaled[b + 2u], scaled[d + 2u]}) - 0.5f));

            for (int row = zmin; row <= zmax; ++row)
            {
                for (int col = xmin; col <= xmax; ++col)
                {
                    const float dx = static_cast<float>(col) + 0.5f - x0;
                    const float dz = static_cast<float>(row) + 0.5f - z0;
                    const float u = (dx * vz - dz * vx) / det;
                    const float v = (dz * ux - dx * uz) / det;
                    if (u < 0.0f || v < 0.0f || u + v > 1.0f)
                        continue;
                    const float h = h0 + u * uy + v * vy;
                    const int wr = ((row % ni) + ni) % ni;
                    const int wc = ((col % ni) + ni) % ni;
                    const std::size_t m = static_cast<std::size_t>(wr) * n + static_cast<std::size_t>(wc);
                    if (h <= heights[m])
                        continue;
                    heights[m] = h;
                    setPigment(m, value, bleach);
                }
            }
        }
    };

    const std::array<std::pair<float, float>, 3> fractions{{{0.18f, 1.3f}, {0.44f, 0.82f}, {1.0f, 0.77f}}};
    for (const auto& [factor, coverage] : fractions)
    {
        const float mean = std::max(2.6f, std::min(static_cast<float>(n) * 0.64f, pitch * factor));
        const int stones = static_cast<int>(std::ceil(static_cast<float>(count) * coverage / (mean * mean)));
        for (int j = 0; j < stones; ++j)
        {
            const float d = samples[static_cast<std::size_t>(std::floor(rng.Next() * samples.size()))] *
                            static_cast<float>(n) / out.TileMeters;
            const float scale = std::min(static_cast<float>(n) * 0.66f,
                                         std::max(2.1f, d * factor) * (0.82f + 0.53f * rng.Next()));
            const std::size_t pi = static_cast<std::size_t>(std::floor(rng.Next() * prototypes.size()));
            stamp(prototypes[std::min(pi, prototypes.size() - 1u)], scale);
        }
    }

    for (std::size_t y = 0u; y < n; ++y)
    {
        for (std::size_t x = 0u; x < n; ++x)
        {
            const std::size_t m = y * n + x;
            const std::size_t k = m * 4u;
            const float a = heights[y * n + (x + n - 1u) % n];
            const float b = heights[y * n + (x + 1u) % n];
            const float c = heights[((y + n - 1u) % n) * n + x];
            const float d = heights[((y + 1u) % n) * n + x];
            const float u = (a - b) * 0.47f;
            const float v = (c - d) * 0.47f;
            const float inv = 1.0f / std::sqrt(1.0f + u * u + v * v);
            out.Normals[k + 0u] = toByte(0.5f + 0.5f * u * inv);
            out.Normals[k + 1u] = toByte(0.5f + 0.5f * v * inv);
            out.Normals[k + 2u] = toByte(0.5f + 0.5f * inv);
            out.Normals[k + 3u] = 255u;

            const float dark = std::min(0.48f, std::max(0.0f, (a + b + c + d - 4.0f * heights[m]) * 0.079f));
            const float shade = (1.0f - dark) * (0.83f + 0.33f * texRng.Next());
            for (std::size_t axis = 0u; axis < 3u; ++axis)
            {
                out.Albedo[k + axis] = static_cast<uint8_t>(
                    std::min(255.0f, std::round(static_cast<float>(out.Albedo[k + axis]) * shade)));
            }
        }
    }
    return out;
}

} // namespace GameEngine::GeoloJs
