#include "Engine/Weather/SnowGeometry.h"
#include "Mathematics/MatrixOps.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/type_ptr.hpp>
#include <limits>
#include <vector>

namespace GameEngine::Engine
{
const GUID& SnowCoverMaterial()
{
    static const GUID id = GUID::Derive(GUID::Null(), "weather/snow/cover");
    return id;
}

namespace
{
using Mathematics::Vector3;

struct CoverBuilder
{
    Mesh Result;
    Mathematics::Matrix3x3 Inverse;
    Mathematics::Matrix3x3 Normal;

    void Point(Vector3 p, Vector3 normal, float lift, float anchor)
    {
        const auto v = Inverse.Transform(p);
        const auto n = Normal.Transform(normal).NormalizeOr({0, 1, 0});
        Vertex vertex{{v.x, v.y, v.z}, {n.x, n.y, n.z}, {lift, anchor}};
        for (int i = 0; i < 3; ++i)
        {
            Result.MinBounds[i] = std::min(Result.MinBounds[i], vertex.Position[i]);
            Result.MaxBounds[i] = std::max(Result.MaxBounds[i], vertex.Position[i]);
        }
        Result.Vertices.push_back(vertex);
    }

    // Split each edge once across both adjacent triangles before relaxation.
    // The short adjacency lists avoid a hash-table allocation per edge.
    void Refine()
    {
        struct Edge
        {
            uint32 End, Midpoint, Next;
        };
        std::vector<uint32> first(Result.Vertices.size(), 0);
        std::vector<Edge> edges(1);
        auto coarse = std::move(Result.Indices);
        edges.reserve(coarse.size() / 2 + 1);
        Result.Indices.clear();
        Result.Indices.reserve(coarse.size() * 4);
        Result.Vertices.reserve(first.size() + coarse.size() / 2);
        Result.Color0.reserve((first.size() + coarse.size() / 2) * 4);
        auto split = [&](uint32 a, uint32 b)
        {
            if (a > b)
                std::swap(a, b);
            for (uint32 i = first[a]; i; i = edges[i].Next)
                if (edges[i].End == b)
                    return edges[i].Midpoint;
            const auto midpoint = static_cast<uint32>(Result.Vertices.size());
            edges.push_back({b, midpoint, first[a]});
            first[a] = static_cast<uint32>(edges.size() - 1);
            const auto& u = Result.Vertices[a];
            const auto& v = Result.Vertices[b];
            Vertex m{};
            for (int d = 0; d < 3; ++d)
            {
                m.Position[d] = 0.5f * (u.Position[d] + v.Position[d]);
                m.Normal[d] = 0.5f * (u.Normal[d] + v.Normal[d]);
            }
            m.TexCoords[0] = 0.5f * (u.TexCoords[0] + v.TexCoords[0]);
            m.TexCoords[1] = 1;
            for (int d = 0; d < 4; ++d)
                Result.Color0.push_back(0.5f * (Result.Color0[4 * a + d] + Result.Color0[4 * b + d]));
            Result.Vertices.push_back(m);
            return midpoint;
        };
        for (size_t i = 0; i < coarse.size(); i += 3)
        {
            const auto a = coarse[i], b = coarse[i + 1], c = coarse[i + 2];
            const auto ab = split(a, b), bc = split(b, c), ca = split(c, a);
            Triangle(a, ab, ca);
            Triangle(b, bc, ab);
            Triangle(c, ca, bc);
            Triangle(ab, bc, ca);
        }
    }

    void Smooth()
    {
        // Relax the shared surface and its gradients together. Use the same
        // weights for the support offsets to keep them aligned during melt.
        struct Sum
        {
            glm::vec3 Position{0}, Normal{0}, Offset{0};
            int Count = 0;
        };
        std::vector<Sum> sums(Result.Vertices.size());
        for (size_t i = 0; i < Result.Indices.size(); ++i)
        {
            auto& sum = sums[Result.Indices[i]];
            const auto next = Result.Indices[i % 3 == 2 ? i - 2 : i + 1];
            const auto& v = Result.Vertices[next];
            sum.Position += glm::make_vec3(v.Position);
            sum.Normal += glm::make_vec3(v.Normal);
            sum.Offset += glm::vec3(Result.Color0[4 * next], v.TexCoords[0], Result.Color0[4 * next + 1]);
            ++sum.Count;
        }
        for (size_t i = 0; i < sums.size(); ++i)
        {
            const auto& sum = sums[i];
            if (!sum.Count)
                continue;
            auto& v = Result.Vertices[i];
            const float w = 0.55f / sum.Count;
            const auto n = glm::make_vec3(v.Normal) * 0.45f + sum.Normal * w;
            const auto p = glm::make_vec3(v.Position) * 0.45f + sum.Position * w;
            const float scale = 1 / std::max(0.001f, glm::length(n));
            for (int d = 0; d < 3; ++d)
            {
                v.Position[d] = p[d];
                v.Normal[d] = n[d] * scale;
            }
            Result.Color0[4 * i] = 0.45f * Result.Color0[4 * i] + sum.Offset.x * w;
            v.TexCoords[0] = 0.45f * v.TexCoords[0] + sum.Offset.y * w;
            Result.Color0[4 * i + 1] = 0.45f * Result.Color0[4 * i + 1] + sum.Offset.z * w;
        }
    }

    void Triangle(uint32 a, uint32 b, uint32 c)
    {
        Result.Indices.push_back(a);
        Result.Indices.push_back(b);
        Result.Indices.push_back(c);
    }
};

// Accumulate support in a bounded volume. A single isolated leaf sample is too
// weak to hold a deposit. Overlapping sprays share one continuous snow surface.
struct SnowVolume
{
    Vector3 Origin;
    float Cell;
    int Width;
    int Height;
    struct Sample
    {
        float Weight = 0;
        Vector3 Moment{0, 0, 0};
    };
    std::vector<Sample> Field;
    std::vector<float> Hits;
    struct Ledge
    {
        float Height = -std::numeric_limits<float>::infinity();
        float Strength = 0;
    };
    std::vector<Ledge> Ledges;

    SnowVolume(Vector3 lo, float span, float height)
        : Cell(std::max({span / 108, height / 200, 0.045f})),
          Width(int(std::ceil(span / Cell)) + 15), Height(int(std::ceil(height / Cell)) + 15),
          Field(Width * Height * Width), Hits(Field.size(), -std::numeric_limits<float>::infinity()), Ledges(Width * Width)
    {
        Origin = lo - Vector3(7, 7, 7) * Cell;
    }

    // Bin triangle hits by height so overlapping cards in a dense spray do
    // not catch the same snowfall repeatedly.
    void Hit(int x, int z, float y, float strength)
    {
        const int row = int((y - Origin.y) / Cell);
        auto& hit = Hits[x + 7 + Width * (row + Height * (z + 7))];
        hit = std::max(hit, y);
        auto& ledge = Ledges[x + 7 + Width * (z + 7)];
        if (y > ledge.Height)
            ledge = {y, strength};
    }

    // Estimate slope over a patch wider than a single rock triangle. A small
    // horizontal facet on a cliff is insufficient support for a deep cap.
    float LedgeSupport(int i) const
    {
        const auto& center = Ledges[i];
        if (!std::isfinite(center.Height))
            return 0;
        float support = 0;
        for (int d : {-3, 3, -3 * Width, 3 * Width, -2 * Width - 2, -2 * Width + 2, 2 * Width - 2, 2 * Width + 2})
        {
            const float slope = std::abs(Ledges[i + d].Height - center.Height) / (3 * Cell);
            support += 1 - glm::smoothstep(0.55f, 1.35f, slope);
        }
        return glm::smoothstep(3.5f, 6.8f, support) * (0.65f + 0.35f * center.Strength);
    }

    // Estimate the tangent of this spray from the nearest supported height
    // on either side. Ignore hits on a different tier of the canopy.
    float SpraySlope(int i, int stride, float hit) const
    {
        float rise = 0;
        int count = 0;
        for (int side : {-1, 1})
        {
            float nearest = 2 * Cell;
            for (int row = -2; row <= 2; ++row)
            {
                const float delta = Hits[i + side * stride + row * Width] - hit;
                if (std::abs(delta) < std::abs(nearest))
                    nearest = delta;
            }
            if (std::abs(nearest) < 1.5f * Cell)
            {
                rise += nearest * side;
                ++count;
            }
        }
        return count ? rise / (Cell * count) : 0;
    }

    void Accumulate(bool foliage)
    {
        for (int z = 7; z < Width - 7; ++z)
            for (int x = 7; x < Width - 7; ++x)
            {
                float exposure = foliage ? 1 : LedgeSupport(x + Width * z);
                if (exposure <= 0)
                    continue;
                int last = Height + 10;
                for (int y = Height - 7; y >= 7; --y)
                {
                    const float hit = Hits[x + Width * (y + Height * z)];
                    if (!std::isfinite(hit) || last - y < 3)
                        continue;
                    // Thin outer cards are mostly air. Move the load inside the
                    // spray, then let some of the snowfall reach lower levels.
                    Vector3 support(Origin.x + x * Cell, hit, Origin.z + z * Cell);
                    if (foliage)
                        support.y -= 0.52f * Cell;
                    const float variation = std::sin(3.2f * support.x + 2.7f * support.z + support.y) *
                                            std::cos(5.3f * support.z - 1.7f * support.y);
                    const int index = x + Width * (y + Height * z);
                    const float slopeX = foliage ? SpraySlope(index, 1, hit) : 0;
                    const float slopeZ = foliage ? SpraySlope(index, Width * Height, hit) : 0;
                    const float slope = slopeX * slopeX + slopeZ * slopeZ;
                    const float retention = 1 - 0.68f * glm::smoothstep(0.45f, 1.8f, slope);
                    const float amount = exposure * (foliage ? retention * (1.44f + 0.39f * variation) : 1 + 0.16f * variation);
                    const float center = (support.y - Origin.y) / Cell + (foliage ? 0.25f : 1.05f);
                    const float radius = foliage ? 1.76f : 3.1f;
                    const float thickness = foliage ? 1.55f : 3.5f;
                    // Reconstruct a continuous density from neighboring samples,
                    // retaining their weighted support positions for the thaw.
                    for (int dz = -3; dz <= 3; ++dz)
                        for (int dy = -4; dy <= 5; ++dy)
                            for (int dx = -3; dx <= 3; ++dx)
                            {
                                const float h = (y + dy - center - std::clamp(dx * slopeX + dz * slopeZ, -1.5f, 1.5f)) / thickness;
                                const float k = 1 - (dx * dx + dz * dz) / (radius * radius) - h * h;
                                if (k <= 0)
                                    continue;
                                auto& sample = Field[x + dx + Width * (y + dy + Height * (z + dz))];
                                const float w = k * k * amount;
                                sample.Weight += w;
                                sample.Moment = sample.Moment + support * w;
                            }
                    if (!foliage)
                        break;
                    last = y;
                    exposure *= 0.46f;
                    if (exposure < 0.13f)
                        break;
                }
            }
    }

    static constexpr float threshold = 1.18f;

    // Opposite occupied corners on a voxel face would put four triangles on
    // one edge. Join the pair through the better-supported empty corner and
    // revisit its neighbors. Each sample can cross the threshold only once.
    void ResolveDiagonals()
    {
        const int stride[] = {1, Width, Width * Height};
        std::vector<int> pending;
        for (int i = 0; i < static_cast<int>(Field.size()); ++i)
            if (Field[i].Weight >= threshold)
                pending.push_back(i);
        while (!pending.empty())
        {
            const int i = pending.back();
            pending.pop_back();
            for (int d = 0; d < 3; ++d)
                for (int a : {-stride[d], stride[d]})
                    for (int b : {-stride[(d + 1) % 3], stride[(d + 1) % 3]})
                    {
                        if (Field[i + a].Weight >= threshold || Field[i + b].Weight >= threshold || Field[i + a + b].Weight < threshold)
                            continue;
                        const int fill = Field[i + a].Weight > Field[i + b].Weight ? i + a : i + b;
                        const auto& opposite = Field[i + a + b];
                        Field[fill].Weight = threshold + 0.02f;
                        Field[fill].Moment = (Field[i].Moment + opposite.Moment) * (Field[fill].Weight / (Field[i].Weight + opposite.Weight));
                        pending.push_back(fill);
                    }
        }
    }

    void Extract(CoverBuilder& cover, bool foliage) const
    {
        // Surface nets: share one vertex per intersected cell. An edge that
        // changes sign connects the four surrounding cells in cyclic order.
        const int stride[] = {1, Width, Width * Height};
        const int offset[] = {0, 1, Width, Width + 1, stride[2], stride[2] + 1, stride[2] + Width, stride[2] + Width + 1};
        std::vector<uint32> ids(Field.size());
        for (int z = 0; z < Width - 1; ++z)
            for (int y = 0; y < Height - 1; ++y)
                for (int x = 0; x < Width - 1; ++x)
                {
                    const int i = x + y * Width + z * stride[2];
                    int mask = 0;
                    for (int a = 0; a < 8; ++a)
                        if (Field[i + offset[a]].Weight >= threshold)
                            mask |= 1 << a;
                    if (mask == 0 || mask == 255)
                        continue;
                    glm::vec3 normal(0), sum(0);
                    Vector3 moment(0, 0, 0);
                    float total = 0;
                    int hits = 0;
                    for (int a = 0; a < 8; ++a)
                    {
                        const auto& sample = Field[i + offset[a]];
                        moment = moment + sample.Moment;
                        total += sample.Weight;
                        for (int d = 0; d < 3; ++d)
                        {
                            if (a & (1 << d))
                                continue;
                            const float u = sample.Weight, v = Field[i + offset[a] + stride[d]].Weight;
                            normal[d] += u - v;
                            if ((u >= threshold) == (v >= threshold))
                                continue;
                            sum += glm::vec3(a & 1, (a >> 1) & 1, (a >> 2) & 1);
                            sum[d] += (threshold - u) / (v - u);
                            ++hits;
                        }
                    }
                    const auto location = glm::vec3(x, y, z) + sum / float(hits);
                    const auto support = moment * (1 / total);
                    auto delta = Origin + Vector3(location.x, location.y, location.z) * Cell - support;
                    // Bound the overhang in meters even on large trees. Collapse
                    // toward the sloping support rather than a horizontal plane.
                    if (foliage)
                    {
                        delta.x *= 0.62f;
                        delta.z *= 0.62f;
                        delta.y *= std::min(0.52f, 0.032f / Cell);
                    }
                    const auto p = support + delta;
                    ids[i] = static_cast<uint32>(cover.Result.Vertices.size());
                    cover.Point(p, Vector3(normal.x, normal.y, normal.z), delta.y, foliage ? 1.0f : 0.0f);
                    // Collapse toward the supporting sprays during a thaw.
                    for (float c : {delta.x, delta.z})
                        cover.Result.Color0.push_back(0.5f + 0.5f * std::clamp(c, -1.0f, 1.0f));
                    cover.Result.Color0.push_back(1);
                    cover.Result.Color0.push_back(1);
                    for (int d = 0; d < 3; ++d)
                    {
                        if ((mask & 1) == ((mask >> (1 << d)) & 1))
                            continue;
                        int a = stride[(d + 1) % 3], b = stride[(d + 2) % 3];
                        if (!(mask & 1))
                            std::swap(a, b);
                        cover.Triangle(ids[i], ids[i - a], ids[i - a - b]);
                        cover.Triangle(ids[i], ids[i - a - b], ids[i - b]);
                    }
                }
    }
};
} // namespace

Mesh BuildSnowCover(const Mesh& source, const Mathematics::Matrix3x3& basis, bool foliage)
{
    if (source.Vertices.empty() || source.IsSkinned() || source.Indices.empty() ||
        std::abs(glm::determinant(basis.GetGLM())) < 1e-8f)
        return {};
    CoverBuilder cover{{}, Mathematics::Inverse(basis), Mathematics::Matrix3x3(glm::transpose(basis.GetGLM()))};
    auto position = [&](uint32 index)
    {
        const auto& p = source.Vertices[index].Position;
        return basis.Transform({p[0], p[1], p[2]});
    };
    Vector3 lo = position(0), hi = lo;
    for (uint32 i = 1; i < source.Vertices.size(); ++i)
    {
        const auto v = position(i);
        lo.x = std::min(lo.x, v.x);
        lo.y = std::min(lo.y, v.y);
        lo.z = std::min(lo.z, v.z);
        hi.x = std::max(hi.x, v.x);
        hi.y = std::max(hi.y, v.y);
        hi.z = std::max(hi.z, v.z);
    }
    const float span = std::max(hi.x - lo.x, hi.z - lo.z);
    if (!(span > 0.25f && span < 32.0f) || hi.y - lo.y < 0.14f)
        return {};
    SnowVolume volume(lo, span, hi.y - lo.y);
    const int size = volume.Width - 14;
    const float step = volume.Cell;
    // Rasterize the upper envelope of the triangles. A vertical face cannot catch snow.
    for (size_t i = 2; i < source.Indices.size(); i += 3)
    {
        if (std::max({source.Indices[i - 2], source.Indices[i - 1], source.Indices[i]}) >= source.Vertices.size())
            continue;
        const auto a = position(source.Indices[i - 2]);
        const auto b = position(source.Indices[i - 1]);
        const auto c = position(source.Indices[i]);
        const auto u = b - a, v = c - a;
        const float area = u.x * v.z - u.z * v.x;
        if (std::abs(area) < 1e-8f)
            continue;
        const float strength = foliage ? 1.0f : glm::smoothstep(0.39f, 0.84f, std::abs(Vector3::Cross(u, v).Normalize().y));
        const int x0 = std::max(0, static_cast<int>((std::min({a.x, b.x, c.x}) - lo.x) / step));
        const int z0 = std::max(0, static_cast<int>((std::min({a.z, b.z, c.z}) - lo.z) / step));
        const int x1 = std::min(size - 1, static_cast<int>((std::max({a.x, b.x, c.x}) - lo.x) / step));
        const int z1 = std::min(size - 1, static_cast<int>((std::max({a.z, b.z, c.z}) - lo.z) / step));
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
            {
                const float dx = lo.x + x * step - a.x, dz = lo.z + z * step - a.z;
                const float s = (dx * v.z - dz * v.x) / area;
                const float t = (dz * u.x - dx * u.z) / area;
                // Allow roundoff on shared edges. A lost row of hits can
                // puncture an otherwise solid sheet after thresholding.
                constexpr float tolerance = 1e-5f;
                if (s >= -tolerance && t >= -tolerance && s + t <= 1.0f + tolerance)
                {
                    if (foliage)
                    {
                        // The rectangular margins of a leaf card are mostly
                        // transparent. Keep the core of each broad spray.
                        const auto* ua = source.Vertices[source.Indices[i - 2]].TexCoords;
                        const auto* ub = source.Vertices[source.Indices[i - 1]].TexCoords;
                        const auto* uc = source.Vertices[source.Indices[i]].TexCoords;
                        if (std::max({ua[0], ub[0], uc[0]}) - std::min({ua[0], ub[0], uc[0]}) > 0.5f)
                        {
                            const float du = ua[0] * (1 - s - t) + ub[0] * s + uc[0] * t - 0.5f;
                            const float dv = ua[1] * (1 - s - t) + ub[1] * s + uc[1] * t - 0.5f;
                            if (du * du * 1.6f + dv * dv > 0.20f)
                                continue;
                        }
                    }
                    volume.Hit(x, z, std::clamp(a.y + s * u.y + t * v.y, lo.y, hi.y), strength);
                }
            }
    }
    volume.Accumulate(foliage);
    volume.ResolveDiagonals();
    volume.Extract(cover, foliage);
    cover.Smooth();
    if (foliage && cover.Result.Vertices.size() < 120000)
        cover.Refine();
    cover.Smooth();
    cover.Smooth();
    return std::move(cover.Result);
}
} // namespace GameEngine::Engine
