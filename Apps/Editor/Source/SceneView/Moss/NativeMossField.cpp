// Native C++20 port of WeedsJS surface net, field, tuft archetypes, and grain generator.
// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See THIRD_PARTY_NOTICES.md.

#include "SceneView/Moss/NativeMossBaker.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <queue>
#include <utility>

#include <glm/geometric.hpp>

namespace GameEngine::Editor::NativeMossDetail
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 2.0 * kPi;
constexpr size_t kMaxSurfaceVertices = 131072;
constexpr size_t kLocalBoundsVertexThreshold = 4500;
constexpr size_t kSurfaceNetCacheCapacity = 8;

inline double SrgbToLinear(double c) noexcept
{
    return (c < 0.04045) ? (c * 0.0773993808) : std::pow(c * 0.9478672986 + 0.0521327014, 2.4);
}

inline glm::dvec3 HexToLinear(uint32_t hex) noexcept
{
    const double r = static_cast<double>((hex >> 16) & 0xff) / 255.0;
    const double g = static_cast<double>((hex >> 8) & 0xff) / 255.0;
    const double b = static_cast<double>(hex & 0xff) / 255.0;
    return {SrgbToLinear(r), SrgbToLinear(g), SrgbToLinear(b)};
}

struct Rng
{
    uint32_t State = 0;
    explicit Rng(int32_t seed) noexcept : State(static_cast<uint32_t>(seed)) {}
    double operator()() noexcept
    {
        State = GameEngine::Hashing::PcgHash32(State);
        return static_cast<double>(State) / 4294967296.0;
    }
};

struct SpeciesProfile
{
    glm::dvec3 Base;
    glm::dvec3 Tip;
    glm::dvec3 Straw;
    double Height;
    double Speed;
    double Thirst;
};

const std::array<SpeciesProfile, 6>& SpeciesProfiles()
{
    static const std::array<SpeciesProfile, 6> kProfiles = {{
        {HexToLinear(0x214618), HexToLinear(0xacc948), HexToLinear(0x8c7139), 0.042, 0.82, 0.44},  // 0 cushionMoss
        {HexToLinear(0x0d402b), HexToLinear(0x73ad43), HexToLinear(0x977044), 0.023, 1.18, 0.39},  // 1 featherMoss
        {HexToLinear(0x113920), HexToLinear(0x8ebe3b), HexToLinear(0xb78036), 0.022, 1.00, 0.43},  // 2 starMoss
        {HexToLinear(0x737e72), HexToLinear(0xd4d8c6), HexToLinear(0xbfb8a4), 0.0032, 0.42, 0.09}, // 3 silverLichen
        {HexToLinear(0x9d5616), HexToLinear(0xf5bd29), HexToLinear(0xc38932), 0.0037, 0.49, 0.11}, // 4 goldenLichen
        {HexToLinear(0x556950), HexToLinear(0xc2ceb0), HexToLinear(0xbfb491), 0.017, 0.62, 0.19},  // 5 reindeerLichen
    }};
    return kProfiles;
}

inline uint64_t EdgeKey(uint32_t a, uint32_t b) noexcept
{
    const uint32_t lo = std::min(a, b);
    const uint32_t hi = std::max(a, b);
    return (static_cast<uint64_t>(lo) << 32) | static_cast<uint64_t>(hi);
}

struct QuantizedPointKey
{
    int64_t X = 0;
    int64_t Y = 0;
    int64_t Z = 0;
    bool operator==(const QuantizedPointKey&) const = default;
};

struct QuantizedPointKeyDigest
{
    size_t operator()(const QuantizedPointKey& k) const noexcept
    {
        uint64_t h = GameEngine::Hashing::kFnv1a64OffsetBasis;
        h = GameEngine::Hashing::Fnv1a64Value(h, k.X);
        h = GameEngine::Hashing::Fnv1a64Value(h, k.Y);
        h = GameEngine::Hashing::Fnv1a64Value(h, k.Z);
        return static_cast<size_t>(h);
    }
};

// ---------------------------------------------------------------------------
// Surface-map grain (surface-map.js)
// ---------------------------------------------------------------------------
void EncodeSlopes(std::vector<uint8_t>& data, uint32_t n, const std::vector<float>& relief)
{
    const auto toByte = [](double v) -> uint8_t
    { return static_cast<uint8_t>(std::max(0L, std::min(255L, std::lround(v)))); };
    for (uint32_t y = 0; y < n; ++y)
    {
        for (uint32_t x = 0; x < n; ++x)
        {
            const uint32_t i = y * n + x;
            const double a = relief[y * n + (x + 1) % n] - relief[y * n + (x + n - 1) % n];
            const double b = relief[((y + 1) % n) * n + x] - relief[((y + n - 1) % n) * n + x];
            data[4 * i + 2] = toByte(128.0 + 216.0 * a);
            data[4 * i + 3] = toByte(128.0 + 216.0 * b);
        }
    }
}

SurfaceGrain GenerateSurfacePixels()
{
    constexpr uint32_t kSize = 256;
    SurfaceGrain grain;
    grain.Width = kSize;
    grain.Height = kSize;
    grain.Data.assign(kSize * kSize * 4, 0);
    std::vector<float> relief(kSize * kSize, 0.0f);
    Rng rng(2113);
    std::array<glm::dvec3, 1024> cells{};
    for (auto& cell : cells)
        cell = {0.124 + 0.752 * rng(), 0.124 + 0.752 * rng(), rng()};

    auto patch = [&](double u, double v, int n, bool crust) -> double
    {
        const double x = u * n;
        const double y = v * n;
        const int i = static_cast<int>(std::floor(x));
        const int j = static_cast<int>(std::floor(y));
        double a = 8.0, b = 8.0, dx = 0.0, dy = 0.0, phase = 0.0;
        for (int k = j - 1; k <= j + 1; ++k)
        {
            for (int l = i - 1; l <= i + 1; ++l)
            {
                const int ky = ((k % n) + n) % n;
                const int lx = ((l % n) + n) % n;
                const auto& p = cells[static_cast<size_t>(ky * 32 + lx)];
                const double h = l + p[0] - x;
                const double t = k + p[1] - y;
                const double d = h * h + t * t;
                if (d < a)
                {
                    b = a;
                    a = d;
                    dx = h;
                    dy = t;
                    phase = p[2];
                }
                else if (d < b)
                {
                    b = d;
                }
            }
        }
        const double r = std::sqrt(a);
        const double rim = std::sqrt(b) - r;
        if (crust)
        {
            const double crack = Math::SmoothStep(0.018, 0.117, rim);
            const double lip = 1.0 - Math::SmoothStep(0.0, 0.072, std::abs(rim - 0.109));
            const double cup = (phase > 0.646) ? Math::SmoothStep(0.086, 0.138, r) : 1.0;
            return 0.089 + crack * (0.318 + 0.197 * phase) * cup + 0.292 * lip;
        }
        const double angle = std::atan2(dy, dx);
        const double petal = std::sin(angle * (6.0 + std::floor(phase * 4.0)) + 0.81 * r + phase * 6.0);
        return (0.323 + 0.433 * Math::SmoothStep(-0.459, 0.946, petal) + 0.211 * phase) *
               (1.0 - 0.574 * Math::SmoothStep(0.274, 0.677, r));
    };

    for (uint32_t y = 0, k = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x, k += 4)
        {
            const double u = static_cast<double>(x) / kSize;
            const double v = static_cast<double>(y) / kSize;
            const double a = 6.28318530718 * u;
            const double b = 6.28318530718 * v;
            const double warp = 0.019 * std::sin(a * 2.0 + std::cos(b * 4.0)) + 0.006 * std::cos(b * 7.0 - a * 3.0);
            const double pores = rng() - 0.5;
            const double mottle = 0.194 * std::cos(3.0 * a + std::cos(b * 7.0)) + 0.172 * std::sin(5.0 * b - 2.0 * a);
            const double g = 0.179 * pores + 0.339 * mottle;
            const double moss = Math::Clamp01(patch(u + warp, v - warp, 32, false) + g);
            const double lichen = Math::Clamp01(patch(u - warp, v + warp, 17, true) + g);
            grain.Data[k] = static_cast<uint8_t>(std::clamp(moss * 255.0, 0.0, 255.0));
            grain.Data[k + 1] = static_cast<uint8_t>(std::clamp(lichen * 255.0, 0.0, 255.0));
            relief[k / 4] = static_cast<float>(0.716 * moss + 0.284 * lichen);
        }
    }
    EncodeSlopes(grain.Data, kSize, relief);
    return grain;
}

// ---------------------------------------------------------------------------
// Surface-net (surface-net.js)
// ---------------------------------------------------------------------------
std::vector<glm::dvec3> ClipFace(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c,
                                 const SurfaceBounds& bounds)
{
    std::vector<glm::dvec3> polygon{a, b, c};
    std::vector<glm::dvec3> out;
    for (int axis = 0; axis < 3; ++axis)
    {
        for (int sign : {-1, 1})
        {
            const double edge = (sign < 0) ? bounds.Min[axis] : bounds.Max[axis];
            out.clear();
            glm::dvec3 p = polygon.back();
            double d = (p[axis] - edge) * sign;
            for (const auto& q : polygon)
            {
                const double e = (q[axis] - edge) * sign;
                if ((d < 0.0 && e > 0.0) || (d > 0.0 && e < 0.0))
                {
                    glm::dvec3 cross = p + (q - p) * (d / (d - e));
                    cross[axis] = edge;
                    out.push_back(cross);
                }
                if (e <= 0.0)
                    out.push_back(q);
                p = q;
                d = e;
            }
            if (out.size() < 3)
                return {};
            polygon.swap(out);
        }
    }
    return polygon;
}

struct SourceSurface
{
    std::vector<glm::dvec3> Vertices;
    std::vector<uint32_t> Faces;
    std::vector<uint32_t> Owners;
};

enum class SampleError
{
    None,
    BudgetExceeded,
    NoTriangles,
    InvalidGeometry,
};

SampleError BuildSource(const NativeMossHostMesh& host, const glm::dmat3& basis, bool flipWinding, size_t limit,
                        const SurfaceBounds* bounds, SourceSurface& out)
{
    const size_t vertexCount = host.Positions.size() / 3;
    if (vertexCount == 0 || host.Indices.size() < 3 || (host.Indices.size() % 3) != 0)
        return SampleError::InvalidGeometry;

    std::vector<glm::dvec3> points;
    std::vector<uint32_t> corner;
    std::vector<uint32_t> parents;
    std::vector<uint32_t> owners;
    std::vector<double> normals;
    FastHashMap<QuantizedPointKey, uint32_t, QuantizedPointKeyDigest> coords;
    FastHashMap<uint64_t, uint32_t> edges;
    FastHashMap<uint32_t, uint32_t> pending;

    auto readVertex = [&](uint32_t idx, glm::dvec3& v) -> bool
    {
        if (idx >= vertexCount)
            return false;
        const glm::dvec3 raw(host.Positions[3 * idx], host.Positions[3 * idx + 1], host.Positions[3 * idx + 2]);
        v = basis * raw;
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };

    auto internPoint = [&](const glm::dvec3& p) -> uint32_t
    {
        const QuantizedPointKey k{std::llround(p.x * 1e6), std::llround(p.y * 1e6), std::llround(p.z * 1e6)};
        auto [it, inserted] = coords.emplace(k, static_cast<uint32_t>(points.size()));
        if (inserted)
            points.push_back(p);
        return it->second;
    };

    auto findRoot = [&](uint32_t i) -> uint32_t
    {
        while (parents[i] != i)
        {
            parents[i] = parents[parents[i]];
            i = parents[i];
        }
        return i;
    };

    auto pairEdge = [&](uint32_t i, uint32_t j)
    {
        const uint32_t x = corner[i];
        const uint32_t y = corner[j];
        const uint64_t code = EdgeKey(x, y);
        auto edgeIt = edges.find(code);
        uint32_t candidate = (edgeIt != edges.end()) ? edgeIt->second : UINT32_MAX;
        uint32_t prior = UINT32_MAX;
        while (candidate != UINT32_MAX)
        {
            const uint32_t m = candidate;
            const uint32_t n = (m % 3 == 2) ? (m - 2) : (m + 1);
            const uint32_t u = i - (i % 3);
            const uint32_t v = m - (m % 3);
            const double ndot = normals[u] * normals[v] + normals[u + 1] * normals[v + 1] +
                                normals[u + 2] * normals[v + 2];
            if (corner[m] == y && corner[n] == x && ndot > -0.99999)
            {
                parents[findRoot(i)] = findRoot(n);
                parents[findRoot(j)] = findRoot(m);
                auto pendIt = pending.find(m);
                if (prior != UINT32_MAX)
                {
                    if (pendIt != pending.end())
                        pending[prior] = pendIt->second;
                    else
                        pending.erase(prior);
                }
                else if (pendIt == pending.end())
                {
                    edges.erase(code);
                }
                else
                {
                    edges[code] = pendIt->second;
                }
                return;
            }
            prior = m;
            auto pendIt = pending.find(m);
            candidate = (pendIt != pending.end()) ? pendIt->second : UINT32_MAX;
        }
        if (prior != UINT32_MAX)
            pending[i] = edges[code];
        edges[code] = i;
    };

    auto includeTri = [&](const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c, uint32_t owner) -> SampleError
    {
        glm::dvec3 dir = glm::cross(b - a, c - a);
        const double lenSq = glm::dot(dir, dir);
        if (lenSq < 1e-22)
            return SampleError::None;
        const uint32_t x = internPoint(a);
        const uint32_t y = internPoint(b);
        const uint32_t z = internPoint(c);
        if (x == y || x == z || y == z)
            return SampleError::None;
        if (points.size() > limit || owners.size() >= 4 * limit)
            return SampleError::BudgetExceeded;
        const uint32_t i = static_cast<uint32_t>(corner.size());
        owners.push_back(owner);
        dir /= std::sqrt(lenSq);
        normals.push_back(dir.x);
        normals.push_back(dir.y);
        normals.push_back(dir.z);
        corner.push_back(x);
        corner.push_back(y);
        corner.push_back(z);
        parents.push_back(i);
        parents.push_back(i + 1);
        parents.push_back(i + 2);
        pairEdge(i, i + 1);
        pairEdge(i + 1, i + 2);
        pairEdge(i + 2, i);
        return SampleError::None;
    };

    glm::dvec3 a, b, c;
    for (size_t k = 0; k < host.Indices.size(); k += 3)
    {
        const uint32_t i0 = host.Indices[k];
        const uint32_t i1 = flipWinding ? host.Indices[k + 2] : host.Indices[k + 1];
        const uint32_t i2 = flipWinding ? host.Indices[k + 1] : host.Indices[k + 2];
        if (!readVertex(i0, a) || !readVertex(i1, b) || !readVertex(i2, c))
            return SampleError::InvalidGeometry;
        if (bounds)
        {
            SurfaceBounds triBox;
            triBox.ExpandByPoint(a);
            triBox.ExpandByPoint(b);
            triBox.ExpandByPoint(c);
            if (!triBox.Intersects(*bounds))
                continue;
            if (!bounds->Contains(triBox))
            {
                const auto poly = ClipFace(a, b, c, *bounds);
                for (size_t i = 2; i < poly.size(); ++i)
                {
                    const auto err = includeTri(poly[0], poly[i - 1], poly[i], static_cast<uint32_t>(k / 3));
                    if (err != SampleError::None)
                        return err;
                }
                continue;
            }
        }
        const auto err = includeTri(a, b, c, static_cast<uint32_t>(k / 3));
        if (err != SampleError::None)
            return err;
    }

    if (owners.empty())
        return SampleError::NoTriangles;

    out.Vertices.clear();
    out.Faces.resize(corner.size());
    FastHashMap<uint32_t, uint32_t> rootToVertex;
    rootToVertex.reserve(points.size());
    for (size_t i = 0; i < corner.size(); ++i)
    {
        const uint32_t r = findRoot(static_cast<uint32_t>(i));
        auto [it, inserted] = rootToVertex.emplace(r, static_cast<uint32_t>(out.Vertices.size()));
        if (inserted)
            out.Vertices.push_back(points[corner[i]]);
        out.Faces[i] = it->second;
    }
    if (out.Vertices.size() > limit)
        return SampleError::BudgetExceeded;
    out.Owners = std::move(owners);
    return SampleError::None;
}

SampleError Subdivide(std::vector<glm::dvec3>& vertices, const std::vector<uint32_t>& faces, double spacing,
                      size_t limit, std::vector<uint32_t>& outIndex, std::vector<uint32_t>& outStarts,
                      std::vector<uint32_t>* outParents)
{
    FastHashMap<uint64_t, uint32_t> cache;
    outIndex.clear();
    outStarts.assign(faces.size() / 3 + 1, 0);
    const double threshold = spacing * spacing;

    auto visit = [&](auto& self, uint32_t i, uint32_t j, uint32_t k, int depth) -> SampleError
    {
        const glm::dvec3& a = vertices[i];
        const glm::dvec3& b = vertices[j];
        const glm::dvec3& c = vertices[k];
        const glm::dvec3 abv = a - b;
        const glm::dvec3 bcv = b - c;
        const glm::dvec3 cav = c - a;
        const double ab = glm::dot(abv, abv);
        const double bc = glm::dot(bcv, bcv);
        const double ca = glm::dot(cav, cav);
        if (std::max({ab, bc, ca}) <= threshold)
        {
            outIndex.push_back(i);
            outIndex.push_back(j);
            outIndex.push_back(k);
            if (outIndex.size() > limit * 12)
                return SampleError::BudgetExceeded;
            return SampleError::None;
        }
        if (depth > 56)
            return SampleError::BudgetExceeded;
        if (bc > ab && bc >= ca)
        {
            const uint32_t tmp = i;
            i = j;
            j = k;
            k = tmp;
        }
        else if (ca > ab && ca > bc)
        {
            const uint32_t tmp = i;
            i = k;
            k = j;
            j = tmp;
        }
        const uint64_t code = EdgeKey(i, j);
        auto it = cache.find(code);
        uint32_t m = 0;
        if (it == cache.end())
        {
            m = static_cast<uint32_t>(vertices.size());
            if (m >= limit)
                return SampleError::BudgetExceeded;
            vertices.push_back((vertices[i] + vertices[j]) * 0.5);
            cache.emplace(code, m);
            if (outParents)
            {
                outParents->push_back(i);
                outParents->push_back(j);
            }
        }
        else
        {
            m = it->second;
        }
        auto err = self(self, i, m, k, depth + 1);
        if (err != SampleError::None)
            return err;
        return self(self, m, j, k, depth + 1);
    };

    for (size_t j = 0; j < faces.size(); j += 3)
    {
        const auto err = visit(visit, faces[j], faces[j + 1], faces[j + 2], 0);
        if (err != SampleError::None)
            return err;
        outStarts[j / 3 + 1] = static_cast<uint32_t>(outIndex.size());
    }
    return SampleError::None;
}

std::vector<float> ComputeMounting(size_t count, std::vector<float>& normal, const std::vector<float>& position,
                                   const std::vector<uint32_t>& offset, const std::vector<uint32_t>& adjacent,
                                   const std::vector<float>& length, double spacing)
{
    std::vector<float> directions = normal;
    std::vector<float> cap(count, std::numeric_limits<float>::infinity());
    const double reach = std::min(0.042, spacing);
    for (int pass = 0; pass < 2; ++pass)
    {
        for (size_t i = 0; i < count; ++i)
        {
            const glm::dvec3 n(normal[3 * i], normal[3 * i + 1], normal[3 * i + 2]);
            glm::dvec3 sum = n * 2.0;
            for (uint32_t k = offset[i]; k < offset[i + 1]; ++k)
            {
                const size_t j = 3 * static_cast<size_t>(adjacent[k]);
                const double w = std::min(8.0, reach / length[k]);
                const glm::dvec3 nj(normal[j], normal[j + 1], normal[j + 2]);
                if (glm::dot(nj, n) < -0.24)
                    continue;
                sum += nj * w;
            }
            const double l = glm::length(sum);
            if (l > 0.0)
                sum /= l;
            directions[3 * i] = static_cast<float>(sum.x);
            directions[3 * i + 1] = static_cast<float>(sum.y);
            directions[3 * i + 2] = static_cast<float>(sum.z);
        }
        normal = directions;
    }
    for (size_t i = 0; i < count; ++i)
    {
        const size_t a = 3 * i;
        for (uint32_t k = offset[i]; k < offset[i + 1]; ++k)
        {
            const size_t j = adjacent[k];
            if (j <= i)
                continue;
            const size_t b = 3 * j;
            const double closing =
                (static_cast<double>(normal[a]) - normal[b]) * (static_cast<double>(position[b]) - position[a]) +
                (static_cast<double>(normal[a + 1]) - normal[b + 1]) *
                    (static_cast<double>(position[b + 1]) - position[a + 1]) +
                (static_cast<double>(normal[a + 2]) - normal[b + 2]) *
                    (static_cast<double>(position[b + 2]) - position[a + 2]);
            if (closing <= 0.0)
                continue;
            const float h = static_cast<float>(0.68 * length[k] * length[k] / closing);
            cap[i] = std::min(cap[i], h);
            cap[j] = std::min(cap[j], h);
        }
    }
    return cap;
}

SampleError SampleSurface(const NativeMossHostMesh& host, const glm::dmat3& basis, bool flipWinding, double spacing,
                          const SurfaceBounds* bounds, std::shared_ptr<SurfaceNet>& outNet)
{
    SourceSurface src;
    auto err = BuildSource(host, basis, flipWinding, kMaxSurfaceVertices, bounds, src);
    if (err != SampleError::None)
        return err;

    std::vector<uint32_t> coarseIndex;
    std::vector<uint32_t> coarseStarts;
    err = Subdivide(src.Vertices, src.Faces, spacing * 3.47, kMaxSurfaceVertices, coarseIndex, coarseStarts, nullptr);
    if (err != SampleError::None)
        return err;

    const size_t baseCount = src.Vertices.size();
    std::vector<uint32_t> parents;
    std::vector<uint32_t> index;
    std::vector<uint32_t> starts;
    err = Subdivide(src.Vertices, coarseIndex, spacing, kMaxSurfaceVertices, index, starts, &parents);
    if (err != SampleError::None)
        return err;

    auto net = std::make_shared<SurfaceNet>();
    const size_t count = src.Vertices.size();
    net->Count = count;
    net->BaseCount = baseCount;
    net->Spacing = spacing;
    net->Position.assign(count * 3, 0.0f);
    net->Normal.assign(count * 3, 0.0f);
    net->Area.assign(count, 0.0f);
    net->Cavity.assign(count, 0.0f);
    net->CoarseIndex = std::move(coarseIndex);
    net->Index = std::move(index);
    net->Parents = std::move(parents);

    for (size_t i = 0; i < src.Owners.size(); ++i)
    {
        const uint32_t face = src.Owners[i];
        const size_t end = starts[coarseStarts[i + 1] / 3];
        if (i > 0 && src.Owners[i - 1] == face)
            net->Range[face].second = end;
        else
            net->Range[face] = {starts[coarseStarts[i] / 3], end};
    }

    std::vector<std::vector<uint32_t>> links(count);
    std::vector<double> total(count * 3, 0.0);
    double surfaceArea = 0.0;
    auto joinEdge = [&](uint32_t i, uint32_t j)
    {
        auto& li = links[i];
        if (std::find(li.begin(), li.end(), j) == li.end())
        {
            li.push_back(j);
            links[j].push_back(i);
        }
    };
    for (size_t t = 0; t < net->Index.size(); t += 3)
    {
        const uint32_t i = net->Index[t];
        const uint32_t j = net->Index[t + 1];
        const uint32_t k = net->Index[t + 2];
        const glm::dvec3 q = glm::cross(src.Vertices[j] - src.Vertices[i], src.Vertices[k] - src.Vertices[i]);
        const double a = glm::length(q) / 6.0;
        surfaceArea += a * 3.0;
        for (uint32_t v : {i, j, k})
        {
            total[3 * v] += q.x;
            total[3 * v + 1] += q.y;
            total[3 * v + 2] += q.z;
            net->Area[v] += static_cast<float>(a);
        }
        joinEdge(i, j);
        joinEdge(j, k);
        joinEdge(k, i);
    }
    net->SurfaceArea = surfaceArea;

    net->Offset.assign(count + 1, 0);
    for (size_t i = 0; i < count; ++i)
        net->Offset[i + 1] = net->Offset[i] + static_cast<uint32_t>(links[i].size());
    net->Adjacent.assign(net->Offset[count], 0);
    net->Length.assign(net->Offset[count], 0.0f);

    for (size_t i = 0; i < count; ++i)
    {
        const glm::dvec3& p = src.Vertices[i];
        net->Position[3 * i] = static_cast<float>(p.x);
        net->Position[3 * i + 1] = static_cast<float>(p.y);
        net->Position[3 * i + 2] = static_cast<float>(p.z);
        net->Bounds.ExpandByPoint(p);
        glm::dvec3 n(total[3 * i], total[3 * i + 1], total[3 * i + 2]);
        const double nLenSq = glm::dot(n, n);
        if (nLenSq < 1e-30)
            n = {0.0, 1.0, 0.0};
        else
            n /= std::sqrt(nLenSq);
        if (glm::dot(n, n) < 0.5)
            n = {0.0, 1.0, 0.0};
        net->Normal[3 * i] = static_cast<float>(n.x);
        net->Normal[3 * i + 1] = static_cast<float>(n.y);
        net->Normal[3 * i + 2] = static_cast<float>(n.z);

        double mean = 0.0;
        const size_t deg = links[i].size();
        for (size_t j = 0; j < deg; ++j)
        {
            const uint32_t b = links[i][j];
            const size_t slot = net->Offset[i] + j;
            const glm::dvec3 delta = src.Vertices[b] - p;
            const double len = glm::length(delta);
            net->Adjacent[slot] = b;
            net->Length[slot] = static_cast<float>(len);
            mean += glm::dot(n, delta) / std::max(1e-9, len);
        }
        net->Cavity[i] = deg > 0 ? static_cast<float>(Math::Clamp01(mean * 3.2 / static_cast<double>(deg))) : 0.0f;
    }

    net->Cap = ComputeMounting(count, net->Normal, net->Position, net->Offset, net->Adjacent, net->Length, spacing);
    outNet = std::move(net);
    return SampleError::None;
}

// ---------------------------------------------------------------------------
// Surface-field noise & prepare (surface-field.js)
// ---------------------------------------------------------------------------
double ValueNoise(int32_t seed, double x, double y, double z) noexcept
{
    const int32_t u = static_cast<int32_t>(std::floor(x));
    const int32_t v = static_cast<int32_t>(std::floor(y));
    const int32_t w = static_cast<int32_t>(std::floor(z));
    const double px = Math::SmoothStep(0.0, 1.0, x - u);
    const double py = Math::SmoothStep(0.0, 1.0, y - v);
    const double pz = Math::SmoothStep(0.0, 1.0, z - w);
    auto slice = [&](int32_t k) -> double
    {
        const int32_t s = static_cast<int32_t>(static_cast<uint32_t>(seed) ^
                                               (static_cast<uint32_t>(k) * 0x923a1d2bu));
        return Math::Lerp(
            Math::Lerp(static_cast<double>(CellSeed(s, u, v)), static_cast<double>(CellSeed(s, u + 1, v)), px),
            Math::Lerp(static_cast<double>(CellSeed(s, u, v + 1)), static_cast<double>(CellSeed(s, u + 1, v + 1)), px),
            py);
    };
    return 0.5 + Math::Lerp(slice(w), slice(w + 1), pz) / 4294967296.0;
}

SurfaceSites PrepareSites(const SurfaceNet& net, int32_t seed)
{
    const size_t count = net.Count;
    SurfaceSites sites;
    sites.Damp.resize(count);
    sites.Shelter.resize(count);
    sites.Potential.resize(count);
    sites.Mask.resize(count);
    sites.Pillow.resize(count);
    sites.Tone.resize(count);
    sites.Wear.assign(count, 0.0f);
    sites.Kind.resize(count);

    for (size_t i = 0; i < count; ++i)
    {
        const double x = net.Position[3 * i];
        const double y = net.Position[3 * i + 1];
        const double z = net.Position[3 * i + 2];
        const double up = net.Normal[3 * i + 1];
        const double crease = net.Cavity[i];
        auto sample = [&](int32_t id, double f) { return ValueNoise(seed ^ id, x * f, y * f, z * f); };
        const double group = sample(131, 2.4);
        const double drift = sample(531, 5.6);
        const double fleck = sample(154, 13.2);
        const double domes = sample(715, 9.3);
        const double tips = sample(57, 21.9);
        const double a = sample(437, 3.8) * 0.72 + 0.28 * sample(323, 9.33);
        const double b = sample(97, 3.47) * 0.787 + 0.213 * sample(503, 10.0);

        const double shelter = crease * 0.4 - 0.219 * up + 0.312 * (sample(62, 2.16) - 0.5);
        const double damp = crease * 0.46 + 0.425 * (sample(115, 2.91) - 0.5) + 0.295 * shelter;
        const double potential = Math::Clamp01((0.301 + 0.39 * up + 0.37 * group + 0.49 * crease) * 1.32);
        const double overhang = Math::SmoothStep(0.178, 0.948, -up - 0.645 * crease);
        const double mask = Math::Clamp01(0.495 - 0.352 * overhang + 0.9 * (group - 0.5) + 0.48 * (drift - 0.5) +
                                          0.317 * (fleck - 0.5) + 0.215 * up + 0.338 * crease + 0.188 * damp);
        const double pillow = Math::Clamp01(0.072 + 0.754 * domes + 0.293 * tips - 0.106 * fleck);
        const double tone = Math::Clamp01(0.063 + 0.48 * drift + 0.217 * fleck + 0.339 * tips);
        const double crust = b - 0.205 * damp - 0.098 * up - 0.094 * shelter;
        uint8_t kind = 0;
        if (crust > 0.603)
            kind = (a > 0.548) ? 4 : 3;
        else if (crust > 0.527 && a < 0.55)
            kind = 5;
        else if (a > 0.58)
            kind = 1;
        else if (a < 0.379)
            kind = 2;

        sites.Shelter[i] = static_cast<float>(shelter);
        sites.Damp[i] = static_cast<float>(damp);
        sites.Potential[i] = static_cast<float>(potential);
        sites.Mask[i] = static_cast<float>(mask);
        sites.Pillow[i] = static_cast<float>(pillow);
        sites.Tone[i] = static_cast<float>(tone);
        sites.Kind[i] = kind;
    }
    return sites;
}

// ---------------------------------------------------------------------------
// SurfaceNet LRU Cache (capacity 8, mutex-protected)
// ---------------------------------------------------------------------------
struct NetCacheKey
{
    GUID MeshGuid{};
    uint64_t GeometryRevision = 0;
    std::array<int32_t, 9> QuantizedBasis{};
    double SpacingMicros = 0.0;

    bool operator==(const NetCacheKey& o) const noexcept
    {
        return MeshGuid == o.MeshGuid && GeometryRevision == o.GeometryRevision &&
               QuantizedBasis == o.QuantizedBasis && SpacingMicros == o.SpacingMicros;
    }
};

struct NetCacheEntry
{
    NetCacheKey Key;
    std::shared_ptr<const SurfaceNet> Net;
};

class SurfaceNetCache
{
  public:
    std::shared_ptr<const SurfaceNet> Find(const NetCacheKey& key)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (auto it = m_Entries.begin(); it != m_Entries.end(); ++it)
        {
            if (it->Key == key)
            {
                std::rotate(m_Entries.begin(), it, it + 1);
                return m_Entries.front().Net;
            }
        }
        return nullptr;
    }

    void Put(const NetCacheKey& key, std::shared_ptr<const SurfaceNet> net)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (auto it = m_Entries.begin(); it != m_Entries.end(); ++it)
        {
            if (it->Key == key)
            {
                it->Net = std::move(net);
                std::rotate(m_Entries.begin(), it, it + 1);
                return;
            }
        }
        m_Entries.insert(m_Entries.begin(), {key, std::move(net)});
        while (m_Entries.size() > kSurfaceNetCacheCapacity)
            m_Entries.pop_back();
    }

  private:
    std::mutex m_Mutex;
    std::vector<NetCacheEntry> m_Entries;
};

SurfaceNetCache& GetNetCache()
{
    static SurfaceNetCache s_Cache;
    return s_Cache;
}

// ---------------------------------------------------------------------------
// Surface-geometry helpers (surface-geometry.js)
// ---------------------------------------------------------------------------
std::vector<float> ComputeLiftLimit(const SurfaceNet& net, double thickness)
{
    const size_t count = net.Count;
    std::vector<float> limit(count);
    const double maxLift = 0.055 * thickness + 0.00079;
    for (size_t i = 0; i < count; ++i)
        limit[i] = static_cast<float>(std::min(static_cast<double>(net.Cap[i]), maxLift));

    auto safeFactor = [](double linear, double quad) -> double
    {
        const double t = -0.5 * linear;
        const double d = t * t - 0.931 * quad;
        return d <= 0.0 ? 1.0 : std::max(1.0, (t + std::sqrt(d)) / 0.931);
    };

    for (size_t k = 0; k < net.Index.size(); k += 3)
    {
        const uint32_t x = net.Index[k];
        const uint32_t y = net.Index[k + 1];
        const uint32_t z = net.Index[k + 2];
        const glm::dvec3 a(net.Position[3 * x], net.Position[3 * x + 1], net.Position[3 * x + 2]);
        const glm::dvec3 b = glm::dvec3(net.Position[3 * y], net.Position[3 * y + 1], net.Position[3 * y + 2]) - a;
        const glm::dvec3 c = glm::dvec3(net.Position[3 * z], net.Position[3 * z + 1], net.Position[3 * z + 2]) - a;
        glm::dvec3 q = glm::cross(b, c);
        const double den = glm::dot(q, q);
        if (den <= 1e-26)
            continue;
        q /= den;
        const double lx = std::min(maxLift, static_cast<double>(net.Cap[x]));
        const double ly = std::min(maxLift, static_cast<double>(net.Cap[y]));
        const double lz = std::min(maxLift, static_cast<double>(net.Cap[z]));
        const glm::dvec3 da = glm::dvec3(net.Normal[3 * x], net.Normal[3 * x + 1], net.Normal[3 * x + 2]) * lx;
        const glm::dvec3 db = glm::dvec3(net.Normal[3 * y], net.Normal[3 * y + 1], net.Normal[3 * y + 2]) * ly;
        const glm::dvec3 dc = glm::dvec3(net.Normal[3 * z], net.Normal[3 * z + 1], net.Normal[3 * z + 2]) * lz;
        auto triple = [&](const glm::dvec3& u, const glm::dvec3& v) { return glm::dot(glm::cross(u, v), q); };
        const double u = triple(da, b - c);
        const double v = triple(db, c);
        const double w = triple(b, dc);
        const double ab = triple(da, db);
        const double bc = triple(db, dc);
        const double ca = triple(dc, da);
        const double r = std::max({1.0, -u / 0.931, -v / 0.931, -w / 0.931, safeFactor(u + v, ab),
                                   safeFactor(v + w, bc), safeFactor(w + u, ca),
                                   safeFactor(u + v + w, ab + bc + ca)});
        if (r > 1.0)
        {
            limit[x] = static_cast<float>(std::min(static_cast<double>(limit[x]), lx / r));
            limit[y] = static_cast<float>(std::min(static_cast<double>(limit[y]), ly / r));
            limit[z] = static_cast<float>(std::min(static_cast<double>(limit[z]), lz / r));
        }
    }
    return limit;
}

} // namespace

// ---------------------------------------------------------------------------
// SurfaceBounds
// ---------------------------------------------------------------------------
void SurfaceBounds::ExpandByPoint(const glm::dvec3& p)
{
    if (Empty)
    {
        Min = p;
        Max = p;
        Empty = false;
    }
    else
    {
        Min = glm::min(Min, p);
        Max = glm::max(Max, p);
    }
}

void SurfaceBounds::ExpandByScalar(double s)
{
    if (Empty)
        return;
    Min -= glm::dvec3(s);
    Max += glm::dvec3(s);
}

bool SurfaceBounds::Intersects(const SurfaceBounds& other) const
{
    if (Empty || other.Empty)
        return false;
    return other.Max.x >= Min.x && other.Min.x <= Max.x && other.Max.y >= Min.y && other.Min.y <= Max.y &&
           other.Max.z >= Min.z && other.Min.z <= Max.z;
}

bool SurfaceBounds::Contains(const SurfaceBounds& other) const
{
    if (Empty || other.Empty)
        return false;
    return Min.x <= other.Min.x && other.Max.x <= Max.x && Min.y <= other.Min.y && other.Max.y <= Max.y &&
           Min.z <= other.Min.z && other.Max.z <= Max.z;
}

double SurfaceBounds::DistanceToPoint(const glm::dvec3& p) const
{
    if (Empty)
        return std::numeric_limits<double>::infinity();
    const glm::dvec3 clamped = glm::clamp(p, Min, Max);
    return glm::length(clamped - p);
}

// ---------------------------------------------------------------------------
// Public detail helpers
// ---------------------------------------------------------------------------
int32_t CellSeed(int32_t seed, int32_t x, int32_t z) noexcept
{
    uint64_t h = GameEngine::Hashing::kFnv1a64OffsetBasis;
    h = GameEngine::Hashing::Fnv1a64Value(h, seed);
    h = GameEngine::Hashing::Fnv1a64Value(h, x);
    h = GameEngine::Hashing::Fnv1a64Value(h, z);
    return static_cast<int32_t>(GameEngine::Hashing::SplitMix64(h));
}

const SurfaceGrain& CachedSurfacePixels()
{
    static const SurfaceGrain s_Grain = GenerateSurfacePixels();
    return s_Grain;
}

std::shared_ptr<const SurfaceNet> GetOrBuildSurfaceNet(const NativeMossHostMesh& host, const SurfaceBounds& stampBounds,
                                                       double spacing, std::string* outError)
{
    glm::dmat3 basis(1.0);
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row)
            basis[col][row] = static_cast<double>(host.HostBasis[col][row]);
    const double det = glm::determinant(basis);
    if (!std::isfinite(det) || det == 0.0)
    {
        if (outError)
            *outError = "Invalid host basis determinant";
        return nullptr;
    }
    const bool flipWinding = det < 0.0;

    NetCacheKey key{};
    key.MeshGuid = host.MeshGuid;
    key.GeometryRevision = host.GeometryRevision;
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row)
            key.QuantizedBasis[col * 3 + row] = static_cast<int32_t>(std::lround(host.HostBasis[col][row] * 1000.0f));
    key.SpacingMicros = std::round(spacing * 1e6);

    const bool canCache = !host.MeshGuid.IsNull();
    if (canCache)
    {
        if (auto cached = GetNetCache().Find(key))
            return cached;
    }

    const size_t srcVertexCount = host.Positions.size() / 3;
    std::shared_ptr<SurfaceNet> net;
    SampleError err = SampleError::None;
    if (srcVertexCount > kLocalBoundsVertexThreshold && !stampBounds.Empty)
    {
        err = SampleSurface(host, basis, flipWinding, spacing, &stampBounds, net);
    }
    else
    {
        err = SampleSurface(host, basis, flipWinding, spacing, nullptr, net);
        if (err == SampleError::BudgetExceeded && !stampBounds.Empty)
            err = SampleSurface(host, basis, flipWinding, spacing, &stampBounds, net);
        else if (err == SampleError::None && canCache)
            GetNetCache().Put(key, net);
    }

    if (err != SampleError::None || !net)
    {
        if (outError)
        {
            switch (err)
            {
            case SampleError::BudgetExceeded:
                *outError = "Surface sample budget exceeded";
                break;
            case SampleError::NoTriangles:
                *outError = "No non-degenerate triangles in surface region";
                break;
            default:
                *outError = "Invalid surface geometry";
                break;
            }
        }
        return nullptr;
    }
    return net;
}

// ---------------------------------------------------------------------------
// SurfaceTuft (surface-tuft.js)
// ---------------------------------------------------------------------------
TuftTemplate BuildSurfaceTuft(uint8_t speciesIndex)
{
    TuftTemplate out;
    Rng rng(567);

    auto ray = [](double a, double y = 0.0) { return glm::dvec3(std::cos(a), y, std::sin(a)); };
    auto step = [](const glm::dvec3& p, const glm::dvec3& d, double s) { return p + d * s; };

    auto addPoint = [&](const glm::dvec3& p, glm::dvec3 n, double v) -> uint16_t
    {
        const double l = glm::length(n);
        if (l > 0.0)
            n /= l;
        out.Position.push_back(static_cast<float>(p.x));
        out.Position.push_back(static_cast<float>(p.y));
        out.Position.push_back(static_cast<float>(p.z));
        out.Normal.push_back(static_cast<float>(n.x));
        out.Normal.push_back(static_cast<float>(n.y));
        out.Normal.push_back(static_cast<float>(n.z));
        const float fv = static_cast<float>(v);
        out.Color.push_back(fv);
        out.Color.push_back(fv);
        out.Color.push_back(fv);
        return static_cast<uint16_t>(out.Color.size() / 3 - 1);
    };

    auto pushIndices = [&](std::initializer_list<uint16_t> list)
    {
        for (uint16_t idx : list)
            out.Index.push_back(idx);
    };

    auto leaf = [&](const glm::dvec3& p, const glm::dvec3& tip, double width, double tone, bool fold = false)
    {
        const glm::dvec3 d = tip - p;
        const glm::dvec3 x = glm::normalize(glm::dvec3(-d.z, 0.0, d.x));
        const glm::dvec3 mid = Math::Lerp(0.0, 1.0, 0.423) * tip + (1.0 - 0.423) * p;
        glm::dvec3 n = glm::normalize(glm::cross(x, d));
        n.y += 0.39;
        n = glm::normalize(n);
        const uint16_t a = addPoint(step(mid, x, -width), step(n, x, -0.36), tone * 0.639);
        const uint16_t b = addPoint(p, n, tone * 0.267);
        const uint16_t c = addPoint(step(mid, x, width), step(n, x, 0.36), tone * 0.816);
        const uint16_t t = addPoint(tip, n, tone * 1.41);
        if (fold)
        {
            const uint16_t k = addPoint(step(mid, n, width * 0.521), n, tone * 1.115);
            pushIndices({a, b, k, k, b, c, c, t, k, k, t, a});
        }
        else
        {
            pushIndices({a, b, c, c, t, a});
        }
    };

    auto stem = [&](const glm::dvec3& p, const glm::dvec3& q, double lo, double hi, double tone = 1.0)
    {
        const glm::dvec3 d = glm::normalize(q - p);
        const glm::dvec3 u = glm::normalize(glm::cross(glm::dvec3(0.0, 0.0, 1.0), d));
        const glm::dvec3 v = glm::cross(d, u);
        const uint16_t tip = (hi == 0.0) ? addPoint(q, d, tone * 1.41) : 0;
        const uint16_t start = static_cast<uint16_t>(out.Position.size() / 3);
        for (int i = 0; i < 3; ++i)
        {
            const glm::dvec3 n = u * std::cos(i * kTau / 3.0) + v * std::sin(i * kTau / 3.0);
            addPoint(step(p, n, lo), n, tone * 0.61);
            if (hi != 0.0)
                addPoint(step(q, n, hi), n, tone * 1.23);
        }
        for (int i = 0; i < 3; ++i)
        {
            if (hi == 0.0)
            {
                pushIndices({static_cast<uint16_t>(start + i), static_cast<uint16_t>(start + (i + 1) % 3), tip});
                continue;
            }
            const uint16_t j = static_cast<uint16_t>(start + i * 2);
            const uint16_t k = static_cast<uint16_t>(start + ((i + 1) % 3) * 2);
            pushIndices({j, k, static_cast<uint16_t>(j + 1), static_cast<uint16_t>(j + 1), k,
                         static_cast<uint16_t>(k + 1)});
        }
    };

    auto stars = [&](bool cushion)
    {
        const int count = cushion ? 6 : 3;
        for (int i = 0; i < count; ++i)
        {
            const double th = i * 2.399;
            const glm::dvec3 p = ray(th) * (i ? 0.006 + 0.005 * rng() : 0.0);
            const double size = (0.78 + 0.51 * rng()) * (cushion ? 0.0089 : 0.018);
            const int leaves = cushion ? 4 : 8;
            for (int j = 0; j < leaves; ++j)
            {
                const double yaw = th + j * kTau / leaves + 0.173 * rng();
                const glm::dvec3 d = glm::normalize(ray(yaw, 0.67 + 1.47 * rng()));
                leaf(p, step(p, d, size * (0.71 + 0.49 * rng())), size * (cushion ? 0.164 : 0.107),
                     1.01 + 0.548 * rng(), !cushion && i == 0);
            }
        }
    };

    auto feather = [&]()
    {
        for (int i = 0; i < 3; ++i)
        {
            const double a = i * 2.399 + 0.17;
            const glm::dvec3 axis = ray(a);
            const glm::dvec3 side = ray(a + kPi / 2.0);
            const glm::dvec3 p = ray(a + 0.47) * (i ? 0.007 : 0.0);
            const double s = 0.026 + 0.014 * rng();
            auto at = [&](double t)
            { return step(p, axis, s * t * (0.24 + 0.64 * t)) + glm::dvec3(0.0, s * t * (1.31 - 0.722 * t), 0.0); };
            const glm::dvec3 m = at(0.481);
            const glm::dvec3 tip = at(1.0);
            leaf(p, m, 0.0011, 0.652);
            leaf(m, tip, 0.00079, 1.128);
            for (int j = 0; j < 5; ++j)
            {
                for (int sign : {-1, 1})
                {
                    const double t = 0.129 + 0.158 * j + (sign + 1) * 0.017;
                    const glm::dvec3 base = (t > 0.481) ? (m + (tip - m) * ((t - 0.481) / 0.519))
                                                        : (p + (m - p) * (t / 0.481));
                    const glm::dvec3 apex = step(at(t + 0.207), side, sign * s * (0.103 + 0.152 * std::sin(3.0 * t)));
                    leaf(base, apex, s * 0.042, 0.9 + 0.58 * t);
                }
            }
        }
    };

    auto coral = [&]()
    {
        for (int i = 0; i < 3; ++i)
        {
            const double a = kTau * i / 3.0 + 0.197 * rng();
            glm::dvec3 p = ray(a) * 0.005;
            p.y = 0.0;
            const glm::dvec3 q = step(p, ray(a, 1.71), 0.007 + 0.005 * rng());
            stem(p, q, 0.00186, 0.00133, 0.68);
            for (int sign : {-1, 1})
            {
                const double b = a + sign * (0.81 + 0.72 * rng());
                const glm::dvec3 joint = step(q, ray(b, 1.146), 0.0073 + 0.003 * rng());
                stem(q, joint, 0.00136, 0.00109, 0.876);
                for (int t : {-1, 1})
                {
                    const glm::dvec3 tip = step(joint, ray(b + t * 0.928, 0.569 + 1.174 * rng()),
                                                0.004 + 0.0056 * rng());
                    stem(joint, tip, 0.00145, 0.0, 1.283);
                }
            }
        }
    };

    auto disc = [&](const glm::dvec3& p, double r, double h, int n, bool cup)
    {
        const uint16_t core = addPoint(p, glm::dvec3(0.0, 1.0, 0.0), cup ? 0.194 : 0.576);
        const double phase = rng() * kTau;
        for (int i = 0; i < n; ++i)
        {
            const double a = phase - kTau * i / n;
            glm::dvec3 b = ray(a);
            const bool lobe = (i % 3) != 0;
            const double reach = r * (cup ? (0.81 + 0.294 * rng()) : ((lobe ? 0.897 : 0.56) + 0.262 * rng()));
            glm::dvec3 rim = step(p, b, reach);
            rim.y += h * (cup ? (0.65 + 0.59 * rng()) : (lobe ? (0.48 + 0.74 * rng()) : (0.164 + 0.444 * rng())));
            glm::dvec3 tilt = b * (cup ? -0.781 : (0.239 + 0.216 * rng()));
            tilt.y = 1.0;
            addPoint(rim, tilt, cup ? 1.378 : (lobe ? (1.05 + 0.236 * rng()) : 0.592));
        }
        for (int i = 0; i < n; ++i)
            pushIndices({core, static_cast<uint16_t>(core + 1 + i), static_cast<uint16_t>(core + 1 + (i + 1) % n)});
    };

    auto crust = [&](bool gold)
    {
        for (int i = 0; i < 4; ++i)
        {
            const glm::dvec3 p = ray(i * 2.399) * (0.006 * i);
            disc(p, 0.009 + 0.0042 * rng(), 0.0023, 15, false);
            if (gold)
            {
                glm::dvec3 q = step(p, ray(i * 2.399 + 1.0), 0.0032);
                q.y = 0.00106;
                disc(q, 0.00278 + 0.001 * rng(), 0.00159, 7, true);
            }
        }
    };

    switch (speciesIndex)
    {
    case 0: stars(true); break;
    case 1: feather(); break;
    case 2: stars(false); break;
    case 3: crust(false); break;
    case 4: crust(true); break;
    case 5: coral(); break;
    default: stars(true); break;
    }
    return out;
}

// ---------------------------------------------------------------------------
// SurfaceField (surface-field.js + surface-geometry.js)
// ---------------------------------------------------------------------------
SurfaceField::SurfaceField(std::shared_ptr<const SurfaceNet> net, int32_t seed)
    : m_Net(std::move(net)), m_Sites(PrepareSites(*m_Net, seed)), m_Seed(seed)
{
    const size_t count = m_Net->Count;
    m_Species = m_Sites.Kind;
    m_Amount.assign(count, 0.0f);
    m_Damage.assign(count, 0.0f);
}

double SurfaceField::Moisture(size_t i) const
{
    return Math::Clamp01(m_Wetness - m_Drought + m_Sites.Damp[i] + 0.191 * (m_Shade - 0.5));
}

double SurfaceField::LocalShade(size_t i) const
{
    return Math::Clamp01(m_Shade + m_Sites.Shelter[i]);
}

double SurfaceField::Mass(size_t i) const
{
    return static_cast<double>(m_Amount[i]) * m_Growth * (1.0 - 0.633 * m_Damage[i]);
}

double SurfaceField::Suitability(size_t i, double moist, double localShade) const
{
    const double niche = m_Sites.Mask[i] + 0.191 * (localShade - 0.5) + 0.158 * (moist - 0.5);
    return 0.049 + 0.951 * Math::SmoothStep(0.211, 0.625, niche);
}

const std::vector<SurfaceField::FaceChunkBox>* SurfaceField::GetOrBuildChunkBoxes(int64_t faceKey, size_t first,
                                                                                   size_t end, bool indexed) const
{
    constexpr size_t kStride = 192;
    if (end - first <= kStride * 6)
        return nullptr;
    auto it = m_ChunkBoxes.find(faceKey);
    if (it != m_ChunkBoxes.end())
        return &it->second;
    std::vector<FaceChunkBox> boxes;
    boxes.reserve((end - first + kStride - 1) / kStride);
    for (size_t i = first; i < end; i += kStride)
    {
        SurfaceBounds box;
        const size_t stop = std::min(end, i + kStride);
        for (size_t k = i; k < stop; ++k)
        {
            const uint32_t v = indexed ? m_Net->Index[k] : static_cast<uint32_t>(k);
            box.ExpandByPoint(glm::dvec3(m_Net->Position[3 * v], m_Net->Position[3 * v + 1], m_Net->Position[3 * v + 2]));
        }
        boxes.push_back({box});
    }
    auto [inserted, _] = m_ChunkBoxes.emplace(faceKey, std::move(boxes));
    return &inserted->second;
}

size_t SurfaceField::Paint(const glm::dvec3& point, std::optional<uint32_t> faceIndex, double radius,
                           uint8_t speciesIndex, double strength)
{
    if (radius <= 0.0 || strength <= 0.0)
        return 0;
    const size_t count = m_Net->Count;
    size_t first = 0;
    size_t end = count;
    bool indexed = false;
    int64_t faceKey = -1;
    if (faceIndex.has_value())
    {
        auto rangeIt = m_Net->Range.find(*faceIndex);
        if (rangeIt == m_Net->Range.end())
            return 0;
        first = rangeIt->second.first;
        end = rangeIt->second.second;
        indexed = true;
        faceKey = static_cast<int64_t>(*faceIndex);
    }

    constexpr size_t kStride = 192;
    const auto* chunkBoxes = GetOrBuildChunkBoxes(faceKey, first, end, indexed);
    double best = std::numeric_limits<double>::infinity();
    int64_t anchor = -1;
    for (size_t j = first, slot = 0; j < end; j += kStride, ++slot)
    {
        if (chunkBoxes && (*chunkBoxes)[slot].Box.DistanceToPoint(point) > radius)
            continue;
        const size_t stop = std::min(end, j + kStride);
        for (size_t k = j; k < stop; ++k)
        {
            const uint32_t idx = indexed ? m_Net->Index[k] : static_cast<uint32_t>(k);
            const glm::dvec3 p(m_Net->Position[3 * idx], m_Net->Position[3 * idx + 1], m_Net->Position[3 * idx + 2]);
            const glm::dvec3 delta = p - point;
            const double d2 = glm::dot(delta, delta);
            if (d2 < best)
            {
                best = d2;
                anchor = static_cast<int64_t>(idx);
            }
        }
    }
    if (anchor < 0 || best > radius * radius)
        return 0;

    struct HeapNode
    {
        uint32_t Index;
        double Dist;
        bool operator>(const HeapNode& other) const noexcept { return Dist > other.Dist; }
    };
    std::vector<double> distance(count, std::numeric_limits<double>::infinity());
    std::priority_queue<HeapNode, std::vector<HeapNode>, std::greater<HeapNode>> heap;
    auto push = [&](uint32_t i, double d)
    {
        if (d >= distance[i])
            return;
        distance[i] = d;
        heap.push({i, d});
    };

    const uint32_t anchorIdx = static_cast<uint32_t>(anchor);
    push(anchorIdx, std::sqrt(best));
    for (uint32_t k = m_Net->Offset[anchorIdx]; k < m_Net->Offset[anchorIdx + 1]; ++k)
    {
        const uint32_t i = m_Net->Adjacent[k];
        const glm::dvec3 p(m_Net->Position[3 * i], m_Net->Position[3 * i + 1], m_Net->Position[3 * i + 2]);
        const double d = glm::length(p - point);
        if (d <= radius)
            push(i, d);
    }

    size_t edited = 0;
    while (!heap.empty())
    {
        const HeapNode node = heap.top();
        heap.pop();
        if (node.Dist > distance[node.Index])
            continue;
        const uint32_t i = node.Index;
        const double influence = 1.0 - Math::SmoothStep(0.36, 1.0, node.Dist / radius);
        if (influence > 0.0)
        {
            const double f = influence * strength;
            if (m_Sites.Potential[i] > 0.0f && f > 0.0)
            {
                const float before = m_Amount[i];
                const uint8_t type = m_Species[i];
                const float wear = m_Damage[i];
                if (f >= 0.31 || m_Amount[i] < static_cast<float>(f))
                    m_Species[i] = speciesIndex;
                m_Damage[i] = static_cast<float>(wear * (1.0 - f));
                const float target = static_cast<float>(f * 0.894 * std::sqrt(static_cast<double>(m_Sites.Potential[i])));
                m_Amount[i] = std::max(before, target);
                if (before != m_Amount[i] || type != m_Species[i] || wear != m_Damage[i])
                    ++edited;
            }
        }
        for (uint32_t j = m_Net->Offset[i]; j < m_Net->Offset[i + 1]; ++j)
        {
            const double next = node.Dist + m_Net->Length[j];
            if (next < radius)
                push(m_Net->Adjacent[j], next);
        }
    }
    return edited;
}

SurfaceFieldSnapshot SurfaceField::Snapshot() const
{
    return {m_Species, m_Amount, m_Damage, m_Growth, m_Wetness, m_Shade, m_Drought, m_Remainder};
}

void SurfaceField::Restore(const SurfaceFieldSnapshot& state)
{
    m_Species = state.Species;
    m_Amount = state.Amount;
    m_Damage = state.Damage;
    m_Growth = state.Growth;
    m_Wetness = state.Wetness;
    m_Shade = state.Shade;
    m_Drought = state.Drought;
    m_Remainder = state.Remainder;
}

SurfaceOutput SurfaceField::BuildNearData(uint32_t maxTufts, double detailDensity, double thickness) const
{
    const auto& profiles = SpeciesProfiles();
    const SurfaceNet& net = *m_Net;
    const size_t count = net.Count;

    SurfaceOutput out;
    out.Color.assign(count * 3, 0.0f);
    out.Layer.assign(count * 4, 0.0f);
    out.Position.assign(count * 3, 0.0f);
    out.Normal.assign(count * 3, 0.0f);
    out.Root = net.Position;
    out.BaseNormal = net.Normal;

    // 1. Stain
    for (size_t i = 0; i < count; ++i)
    {
        const uint8_t t = m_Species[i];
        const auto& p = profiles[t];
        const double wet = Moisture(i);
        const double moist = Math::SmoothStep(p.Thirst * 0.329, p.Thirst + 0.283, wet);
        const double mass = Mass(i);
        const double full = Math::SmoothStep(0.061, 0.927, mass);
        const bool soft = t < 3;
        const bool crust = (t == 3 || t == 4);
        const double dome = Math::SmoothStep(0.22, 0.84, static_cast<double>(m_Sites.Pillow[i]));
        const double tint = Math::Clamp01(0.071 + 0.331 * m_Sites.Tone[i] + 0.409 * dome + 0.15 * full +
                                          0.054 * net.Normal[3 * i + 1]);
        glm::dvec3 rgb = p.Base + (p.Tip - p.Base) * (tint * tint);
        rgb = rgb + (p.Straw - rgb) * ((1.0 - moist) * 0.864);
        const double occlusion = (0.6 + 0.4 * full) * (0.759 + 0.241 * dome) * (1.0 - 0.294 * net.Cavity[i]);
        rgb *= occlusion * (1.0 - 0.234 * wet) * (1.0 - 0.439 * m_Damage[i]);
        out.Color[3 * i] = static_cast<float>(rgb.x);
        out.Color[3 * i + 1] = static_cast<float>(rgb.y);
        out.Color[3 * i + 2] = static_cast<float>(rgb.z);
        out.Layer[4 * i] = static_cast<float>(mass);
        out.Layer[4 * i + 1] = static_cast<float>(wet);
        out.Layer[4 * i + 2] = crust ? 1.0f : 0.0f;
        out.Layer[4 * i + 3] = static_cast<float>(soft ? (1.0 - 0.64 * m_Damage[i]) : 0.22);
    }

    // 2. Lift limit + Raise
    const std::vector<float> cap = ComputeLiftLimit(net, thickness);
    std::vector<float> rawHeight(count, 0.0f);
    std::vector<float> height(count, 0.0f);
    for (size_t i = 0; i < count; ++i)
    {
        const auto& p = profiles[m_Species[i]];
        const double full = Math::SmoothStep(0.061, 0.927, static_cast<double>(out.Layer[4 * i]));
        const double moist = Math::SmoothStep(p.Thirst * 0.329, p.Thirst + 0.283, static_cast<double>(out.Layer[4 * i + 1]));
        const double dome = Math::SmoothStep(0.22, 0.84, static_cast<double>(m_Sites.Pillow[i]));
        const double h = thickness * p.Height * (0.21 + 1.093 * dome) * (0.56 + 0.44 * moist) * full *
                         (1.0 - 0.84 * m_Damage[i]);
        rawHeight[i] = static_cast<float>(std::min(static_cast<double>(cap[i]), h + 0.00079));
    }
    for (size_t i = 0; i < count; ++i)
    {
        double sum = 2.0 * rawHeight[i];
        double weight = 2.0;
        for (uint32_t k = net.Offset[i]; k < net.Offset[i + 1]; ++k)
        {
            const double d = net.Length[k];
            if (d < 0.024 && d > 0.0)
            {
                const double w = std::min(9.0, 0.024 / d - 1.0);
                sum += w * rawHeight[net.Adjacent[k]];
                weight += w;
            }
        }
        const float h = static_cast<float>(std::min(static_cast<double>(cap[i]), sum / weight));
        height[i] = h;
        const size_t a = 3 * i;
        out.Position[a] = net.Position[a] + net.Normal[a] * h;
        out.Position[a + 1] = net.Position[a + 1] + net.Normal[a + 1] * h;
        out.Position[a + 2] = net.Position[a + 2] + net.Normal[a + 2] * h;
    }
    for (size_t i = 0; i < count; ++i)
    {
        const size_t a = 3 * i;
        const uint32_t start = net.Offset[i];
        const uint32_t end = net.Offset[i + 1];
        double nx = net.Normal[a], ny = net.Normal[a + 1], nz = net.Normal[a + 2];
        double x = 0.0, y = 0.0, z = 0.0;
        const double px = net.Position[a], py = net.Position[a + 1], pz = net.Position[a + 2];
        for (uint32_t k = start; k < end; ++k)
        {
            const uint32_t other = net.Adjacent[k];
            const size_t b = 3 * static_cast<size_t>(other);
            const double l = net.Length[k];
            const double f = std::clamp((static_cast<double>(height[other]) - height[i]) / std::max(0.00005, l * l),
                                        -93.0, 93.0);
            x += (net.Position[b] - px) * f;
            y += (net.Position[b + 1] - py) * f;
            z += (net.Position[b + 2] - pz) * f;
        }
        const double d = nx * x + ny * y + nz * z;
        const double w = 1.86 / std::max(1.0, static_cast<double>(end - start));
        nx -= (x - d * nx) * w;
        ny -= (y - d * ny) * w;
        nz -= (z - d * nz) * w;
        const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (l > 0.0)
        {
            out.Normal[a] = static_cast<float>(nx / l);
            out.Normal[a + 1] = static_cast<float>(ny / l);
            out.Normal[a + 2] = static_cast<float>(nz / l);
        }
        else
        {
            out.Normal[a] = net.Normal[a];
            out.Normal[a + 1] = net.Normal[a + 1];
            out.Normal[a + 2] = net.Normal[a + 2];
        }
    }

    // 3. Trim (keep non-blank triangles)
    out.Index.reserve(net.Index.size());
    for (size_t i = 0; i < net.Index.size(); i += 3)
    {
        const uint32_t a = net.Index[i];
        const uint32_t b = net.Index[i + 1];
        const uint32_t c = net.Index[i + 2];
        if (std::max({out.Layer[4 * a], out.Layer[4 * b], out.Layer[4 * c]}) >= 0.047f)
        {
            out.Index.push_back(a);
            out.Index.push_back(b);
            out.Index.push_back(c);
        }
    }

    // 4. Anchors & Populate tufts
    const size_t n = std::min(static_cast<size_t>(maxTufts),
                              static_cast<size_t>(std::ceil(net.SurfaceArea * std::max(0.0, detailDensity))));
    if (n > 0 && !net.Index.empty())
    {
        const size_t triCount = net.Index.size() / 3;
        std::vector<double> weights(triCount, 0.0);
        double area = 0.0;
        for (size_t i = 0; i < net.Index.size(); i += 3)
        {
            const size_t i0 = 3 * static_cast<size_t>(net.Index[i]);
            const size_t i1 = 3 * static_cast<size_t>(net.Index[i + 1]);
            const size_t i2 = 3 * static_cast<size_t>(net.Index[i + 2]);
            const glm::dvec3 v(net.Position[i0], net.Position[i0 + 1], net.Position[i0 + 2]);
            const glm::dvec3 a = glm::dvec3(net.Position[i1], net.Position[i1 + 1], net.Position[i1 + 2]) - v;
            const glm::dvec3 b = glm::dvec3(net.Position[i2], net.Position[i2 + 1], net.Position[i2 + 2]) - v;
            area += glm::length(glm::cross(a, b));
            weights[i / 3] = area;
        }

        std::vector<uint32_t> slots(n);
        std::vector<float> bary(n * 2);
        std::vector<int8_t> ids(n, -1);
        std::array<uint32_t, 6> counts{};
        size_t t = 0;
        for (size_t i = 0; i < n; ++i)
        {
            Rng rng(CellSeed(m_Seed, static_cast<int32_t>(i), 6741));
            const double f = (static_cast<double>(i) + rng()) * area / static_cast<double>(n);
            while (t < triCount - 1 && weights[t] < f)
                ++t;
            const double u = std::sqrt(rng());
            const double v = rng();
            slots[i] = static_cast<uint32_t>(3 * t);
            bary[2 * i] = static_cast<float>(u * (1.0 - v));
            bary[2 * i + 1] = static_cast<float>(u * v);

            const uint32_t a = net.Index[slots[i]];
            const uint32_t b = net.Index[slots[i] + 1];
            const uint32_t c = net.Index[slots[i] + 2];
            const double y = bary[2 * i];
            const double d = bary[2 * i + 1];
            const double x = 1.0 - y - d;
            const double ua = x * out.Layer[4 * a];
            const double vb = y * out.Layer[4 * b];
            const double wc = d * out.Layer[4 * c];
            const double amount = (ua + vb + wc) * (1.0 - x * m_Damage[a] - y * m_Damage[b] - d * m_Damage[c]);
            const double threshold = 0.082 + 0.429 * static_cast<double>(static_cast<uint32_t>(
                                                         CellSeed(m_Seed, static_cast<int32_t>(i), 608))) /
                                                         4294967296.0;
            if (amount < threshold)
                continue;
            const uint8_t id = m_Species[(ua > vb && ua > wc) ? a : (vb > wc ? b : c)];
            ids[i] = static_cast<int8_t>(id);
            ++counts[id];
        }

        std::array<TuftBatch, 6> batches{};
        for (uint8_t s = 0; s < 6; ++s)
        {
            batches[s].SpeciesIndex = s;
            if (counts[s] > 0)
            {
                batches[s].Template = BuildSurfaceTuft(s);
                batches[s].Matrix.reserve(static_cast<size_t>(counts[s]) * 16);
                batches[s].Color.reserve(static_cast<size_t>(counts[s]) * 3);
            }
        }

        for (size_t i = 0; i < n; ++i)
        {
            const int8_t id = ids[i];
            if (id < 0)
                continue;
            auto& batch = batches[static_cast<size_t>(id)];
            const uint32_t a = net.Index[slots[i]];
            const uint32_t b = net.Index[slots[i] + 1];
            const uint32_t c = net.Index[slots[i] + 2];
            const double y = bary[2 * i];
            const double d = bary[2 * i + 1];
            const double x = 1.0 - y - d;
            const double mass = (x * out.Layer[4 * a] + y * out.Layer[4 * b] + d * out.Layer[4 * c]) *
                                (1.0 - x * m_Damage[a] - y * m_Damage[b] - d * m_Damage[c]);
            const double threshold = 0.082 + 0.429 * static_cast<double>(static_cast<uint32_t>(
                                                         CellSeed(m_Seed, static_cast<int32_t>(i), 608))) /
                                                         4294967296.0;
            const double age = Math::SmoothStep(threshold, threshold + 0.29, mass);
            Rng rng(CellSeed(m_Seed, static_cast<int32_t>(i), 7051));
            const double yaw = rng() * kTau;
            const double scale = (0.68 + 0.712 * rng()) * std::sqrt(age);
            const glm::dvec3 p = glm::dvec3(out.Position[3 * a], out.Position[3 * a + 1], out.Position[3 * a + 2]) * x +
                                 glm::dvec3(out.Position[3 * b], out.Position[3 * b + 1], out.Position[3 * b + 2]) * y +
                                 glm::dvec3(out.Position[3 * c], out.Position[3 * c + 1], out.Position[3 * c + 2]) * d;
            glm::dvec3 up = glm::dvec3(out.Normal[3 * a], out.Normal[3 * a + 1], out.Normal[3 * a + 2]) * x +
                            glm::dvec3(out.Normal[3 * b], out.Normal[3 * b + 1], out.Normal[3 * b + 2]) * y +
                            glm::dvec3(out.Normal[3 * c], out.Normal[3 * c + 1], out.Normal[3 * c + 2]) * d;
            const double upLen = glm::length(up);
            up = (upLen > 0.0) ? (up / upLen) : glm::dvec3(out.Normal[3 * a], out.Normal[3 * a + 1], out.Normal[3 * a + 2]);
            glm::dvec3 side = (std::abs(up.x) > 0.86) ? glm::dvec3(0.0, 0.0, 1.0) : glm::dvec3(1.0, 0.0, 0.0);
            side = glm::normalize(glm::cross(side, up));
            // Rodrigues rotation of side around unit axis up by yaw.
            side = side * std::cos(yaw) + glm::cross(up, side) * std::sin(yaw) + up * (glm::dot(up, side) * (1.0 - std::cos(yaw)));
            glm::dvec3 z = glm::cross(side, up);
            const double lift = 0.917 + 0.206 * rng();
            side *= scale;
            z *= scale;
            up *= scale * thickness * lift;

            batch.Matrix.push_back(static_cast<float>(side.x));
            batch.Matrix.push_back(static_cast<float>(side.y));
            batch.Matrix.push_back(static_cast<float>(side.z));
            batch.Matrix.push_back(0.0f);
            batch.Matrix.push_back(static_cast<float>(up.x));
            batch.Matrix.push_back(static_cast<float>(up.y));
            batch.Matrix.push_back(static_cast<float>(up.z));
            batch.Matrix.push_back(0.0f);
            batch.Matrix.push_back(static_cast<float>(z.x));
            batch.Matrix.push_back(static_cast<float>(z.y));
            batch.Matrix.push_back(static_cast<float>(z.z));
            batch.Matrix.push_back(0.0f);
            batch.Matrix.push_back(static_cast<float>(p.x));
            batch.Matrix.push_back(static_cast<float>(p.y));
            batch.Matrix.push_back(static_cast<float>(p.z));
            batch.Matrix.push_back(1.0f);

            const double vary = (0.754 + 0.526 * rng()) * (id < 3 ? 1.187 : 1.04);
            for (int k = 0; k < 3; ++k)
            {
                const double cVal = out.Color[3 * a + k] * x + out.Color[3 * b + k] * y + out.Color[3 * c + k] * d;
                batch.Color.push_back(static_cast<float>(vary * cVal));
            }
            ++batch.Count;
        }

        for (auto& batch : batches)
            if (batch.Count > 0)
                out.Tufts.push_back(std::move(batch));
    }
    return out;
}

} // namespace GameEngine::Editor::NativeMossDetail
