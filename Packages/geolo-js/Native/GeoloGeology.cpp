#include "GeoloGeology.h"

#include "GeoloNoise.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::GeoloJs
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;

struct EdgeKey
{
    uint64_t A = 0u;
    uint64_t B = 0u;

    bool operator<(const EdgeKey& other) const noexcept
    {
        return (A != other.A) ? (A < other.A) : (B < other.B);
    }
};

struct EdgeCount
{
    uint32_t Forward = 0u;
    uint32_t Backward = 0u;
    uint32_t Total() const noexcept { return Forward + Backward; }
};

constexpr std::array<std::array<int32_t, 3>, 8> kCubeCorners{{
    {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0},
    {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1},
}};

constexpr std::array<std::array<int32_t, 4>, 6> kTets{{
    {0, 5, 1, 6}, {0, 1, 2, 6}, {0, 2, 3, 6},
    {0, 3, 7, 6}, {0, 7, 4, 6}, {0, 4, 5, 6},
}};

float CornerValue(const ScalarGrid3D& g, int32_t x, int32_t y, int32_t z) noexcept
{
    const std::size_t idx =
        static_cast<std::size_t>(x) +
        static_cast<std::size_t>(g.Nx) *
            (static_cast<std::size_t>(y) + static_cast<std::size_t>(g.Ny) * static_cast<std::size_t>(z));
    return g.Values[idx];
}

uint64_t GridVertexId(const ScalarGrid3D& g, int32_t x, int32_t y, int32_t z) noexcept
{
    return static_cast<uint64_t>(x) +
           static_cast<uint64_t>(g.Nx) *
               (static_cast<uint64_t>(y) + static_cast<uint64_t>(g.Ny) * static_cast<uint64_t>(z));
}

struct TetVertex
{
    int32_t X = 0;
    int32_t Y = 0;
    int32_t Z = 0;
    float Val = 0.0f;
};

} // namespace

float BedHeight(float x, float y, float z) noexcept
{
    return y - 0.085f * x + 0.04f * z + 0.035f * std::sin(0.82f * x + 0.63f * z) +
           0.011f * std::sin(2.4f * x - 0.71f * z);
}

float SedimentHeight(float x, float y, float z) noexcept
{
    const float h = BedHeight(x, y, z);
    return h + 0.022f * std::sin(h * 3.1f + x * 0.79f + z * 0.66f) +
           0.014f * std::sin(2.2f * x + z * 1.41f);
}

float ElbeBedHeight(float x, float y, float z) noexcept
{
    return y - 0.045f * x + 0.023f * z + 0.037f * std::sin(1.7f * x - 0.51f * z) +
           0.011f * std::sin(3.9f * x + 0.93f * z);
}

float GrainShade(Lithology rock, float x, float y, float z, float h) noexcept
{
    const float fine = std::sin(58.0f * x + 137.0f * y + 31.0f * z) * std::cos(111.0f * z - 41.0f * x);
    switch (rock)
    {
    case Lithology::Gohrisch:
        return 0.97f + 0.044f * fine + 0.052f * std::sin(16.0f * h + 0.61f * std::sin(7.0f * x + 4.0f * z));
    case Lithology::Basalt:
        return 1.0f + 0.05f * fine;
    case Lithology::Concretion:
    case Lithology::Badland:
    case Lithology::Karst:
    case Lithology::Tufa:
        return 0.99f + 0.035f * fine;
    case Lithology::Granite:
        return 1.0f + 0.056f * fine + 0.09f * std::sin(x * 2.7f - z * 2.1f + y * 0.64f);
    case Lithology::Limestone:
        return 0.95f + 0.065f * std::sin(11.0f * h) + 0.07f * fine;
    case Lithology::Sandstone:
    case Lithology::Count:
        break;
    }
    const float phase = (h + 0.125f * std::sin(h * 3.13f + 0.47f)) * kTwoPi / 0.47f;
    return 1.034f - 0.058f * std::cos(phase) + 0.033f * std::sin(h * 36.0f + 0.5f) +
           0.028f * std::cos(h * 95.0f) + 0.037f * fine;
}

std::array<float, 3> ElbeMineralTint(float x, float h, float z) noexcept
{
    const float u = x + 0.34f * z;
    const float wash = 0.5f + 0.5f * std::sin(2.16f * u + 0.55f * std::cos(4.1f * h) + std::sin(z * 1.67f));
    const float pale = std::max(0.0f, 1.0f - std::fabs(h - 1.23f + 0.055f * std::sin(3.0f * u)) / 0.205f) *
                       (0.38f + 0.62f * wash);
    const float oxide = std::max(0.0f, 1.0f - std::fabs(h - 0.66f - 0.11f * std::sin(2.0f * u)) / 0.112f) * wash;
    const float stain = 0.655f + 0.353f * wash + 0.25f * pale;
    return {
        stain + 0.18f * oxide + 0.021f,
        stain - 0.119f * oxide + 0.104f * pale + 0.07f,
        stain - 0.22f * oxide + 0.14f * pale + 0.101f * (1.0f - wash),
    };
}

std::array<float, 3> SandstoneMineralTint(float x, float h, float z) noexcept
{
    const float u = x + 0.46f * z;
    auto broad = [](float v, float r) { return ClampF((r - std::fabs(v)) / 0.074f, 0.0f, 1.0f); };
    const float top = h - 2.67f - 0.112f * std::sin(1.09f * u) + 0.054f * std::sin(0.63f * u + 2.18f * h);
    const float lower = h - 0.85f - 0.058f * std::sin(1.67f * u - 1.0f) - 0.116f * std::cos(0.64f * u);
    const float pale = broad(top, 0.158f + 0.128f * std::cos(u * 0.81f)) * 0.74f +
                       broad(lower, 0.102f + 0.103f * std::sin(u * 0.87f + 0.3f)) * 0.84f +
                       broad(h - 1.92f - 0.07f * std::sin(u * 0.61f), 0.058f + 0.048f * std::cos(u * 0.48f)) * 0.56f;
    const float oxide = 0.5f + 0.5f * std::sin(4.6f * h + 1.06f * std::sin(0.91f * u + h));
    return {
        1.0f + 0.15f * pale + 0.083f * oxide,
        1.0f + 0.58f * pale - 0.076f * oxide,
        1.0f + 0.72f * pale - 0.083f * oxide,
    };
}

void ComputeMeshBounds(GeoloMeshData& mesh) noexcept
{
    if (mesh.Positions.size() < 3u)
    {
        mesh.MinBounds = {0.0f, 0.0f, 0.0f};
        mesh.MaxBounds = {0.0f, 0.0f, 0.0f};
        return;
    }
    mesh.MinBounds = {mesh.Positions[0], mesh.Positions[1], mesh.Positions[2]};
    mesh.MaxBounds = mesh.MinBounds;
    for (std::size_t i = 3u; i + 2u < mesh.Positions.size(); i += 3u)
    {
        for (std::size_t k = 0u; k < 3u; ++k)
        {
            mesh.MinBounds[k] = std::min(mesh.MinBounds[k], mesh.Positions[i + k]);
            mesh.MaxBounds[k] = std::max(mesh.MaxBounds[k], mesh.Positions[i + k]);
        }
    }
}

void FinishGeoloMesh(GeoloMeshData& mesh, Lithology rock, float tint, bool runAudit)
{
    mesh.Rock = rock;
    const std::size_t posLen = mesh.Positions.size();
    mesh.Normals.assign(posLen, 0.0f);
    mesh.Colors.assign(posLen, 0.0f);

    const auto& spec = GetLithologySpec(rock);
    const std::vector<float>& p = mesh.Positions;
    const std::vector<float>& q = (mesh.RockPositions.size() == posLen) ? mesh.RockPositions : mesh.Positions;
    const bool hasPigment = (mesh.Pigment.size() == posLen);
    const bool angleWeighted = (rock == Lithology::Gohrisch);

    for (std::size_t f = 0u; f + 2u < mesh.Indices.size(); f += 3u)
    {
        const std::size_t a = static_cast<std::size_t>(mesh.Indices[f + 0u]) * 3u;
        const std::size_t b = static_cast<std::size_t>(mesh.Indices[f + 1u]) * 3u;
        const std::size_t c = static_cast<std::size_t>(mesh.Indices[f + 2u]) * 3u;
        if (a + 2u >= posLen || b + 2u >= posLen || c + 2u >= posLen)
            continue;

        const float ux = p[b] - p[a], uy = p[b + 1u] - p[a + 1u], uz = p[b + 2u] - p[a + 2u];
        const float vx = p[c] - p[a], vy = p[c + 1u] - p[a + 1u], vz = p[c + 2u] - p[a + 2u];
        const float nx = uy * vz - uz * vy;
        const float ny = uz * vx - ux * vz;
        const float nz = ux * vy - uy * vx;

        if (angleWeighted)
        {
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (len <= 1e-12f)
                continue;
            const float dot = ux * vx + uy * vy + uz * vz;
            const float u2 = ux * ux + uy * uy + uz * uz;
            const float angA = std::atan2(len, dot);
            const float angB = std::atan2(len, u2 - dot);
            const float angC = std::max(0.0f, kPi - angA - angB);
            const std::array<std::size_t, 3> verts{a, b, c};
            const std::array<float, 3> weights{angA / len, angB / len, angC / len};
            for (std::size_t idx = 0u; idx < 3u; ++idx)
            {
                mesh.Normals[verts[idx] + 0u] += nx * weights[idx];
                mesh.Normals[verts[idx] + 1u] += ny * weights[idx];
                mesh.Normals[verts[idx] + 2u] += nz * weights[idx];
            }
        }
        else
        {
            for (const std::size_t k : {a, b, c})
            {
                mesh.Normals[k + 0u] += nx;
                mesh.Normals[k + 1u] += ny;
                mesh.Normals[k + 2u] += nz;
            }
        }
    }

    for (std::size_t j = 0u; j + 2u < posLen; j += 3u)
    {
        float nx = mesh.Normals[j + 0u];
        float ny = mesh.Normals[j + 1u];
        float nz = mesh.Normals[j + 2u];
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len > 1e-8f)
        {
            mesh.Normals[j + 0u] = nx / len;
            mesh.Normals[j + 1u] = ny / len;
            mesh.Normals[j + 2u] = nz / len;
        }
        else
        {
            mesh.Normals[j + 0u] = 0.0f;
            mesh.Normals[j + 1u] = 1.0f;
            mesh.Normals[j + 2u] = 0.0f;
        }

        const float x = q[j + 0u];
        const float y = q[j + 1u];
        const float z = q[j + 2u];
        const float h = (rock == Lithology::Gohrisch) ? ElbeBedHeight(x, y, z) : SedimentHeight(x, y, z);
        const float base = GrainShade(rock, x, y, z, h) * tint;
        std::array<float, 3> band{1.0f, 1.0f, 1.0f};
        if (rock == Lithology::Sandstone)
            band = SandstoneMineralTint(x, h, z);
        else if (rock == Lithology::Gohrisch)
            band = ElbeMineralTint(x, h, z);

        for (std::size_t k = 0u; k < 3u; ++k)
        {
            const float pig = hasPigment ? mesh.Pigment[j + k] : 1.0f;
            mesh.Colors[j + k] = ClampF(spec.Color[k] * base * band[k] * pig, 0.0f, 1.0f);
        }
    }

    ComputeMeshBounds(mesh);
    if (runAudit)
        mesh.Audit = ComputeTopologyAudit(mesh.Positions, mesh.Indices);
}

TopologyAudit ComputeTopologyAudit(const std::vector<float>& positions,
                                   const std::vector<uint32_t>& indices)
{
    TopologyAudit audit{};
    audit.Vertices = static_cast<uint32_t>(positions.size() / 3u);
    audit.Triangles = static_cast<uint32_t>(indices.size() / 3u);
    if (audit.Vertices == 0u || audit.Triangles == 0u)
        return audit;

    FlatMap<EdgeKey, EdgeCount> edges;
    edges.Reserve(audit.Triangles * 3u / 2u);

    auto addEdge = [&](uint32_t u, uint32_t v) {
        if (u < v)
            edges.GetOrInsert({u, v}).Forward++;
        else
            edges.GetOrInsert({v, u}).Backward++;
    };

    double volume6 = 0.0;
    for (std::size_t t = 0u; t + 2u < indices.size(); t += 3u)
    {
        const uint32_t i0 = indices[t + 0u];
        const uint32_t i1 = indices[t + 1u];
        const uint32_t i2 = indices[t + 2u];
        if (i0 >= audit.Vertices || i1 >= audit.Vertices || i2 >= audit.Vertices)
        {
            audit.DegenerateTriangles++;
            continue;
        }
        if (i0 == i1 || i1 == i2 || i2 == i0)
        {
            audit.DegenerateTriangles++;
            continue;
        }

        const double ax = positions[static_cast<std::size_t>(i0) * 3u + 0u];
        const double ay = positions[static_cast<std::size_t>(i0) * 3u + 1u];
        const double az = positions[static_cast<std::size_t>(i0) * 3u + 2u];
        const double bx = positions[static_cast<std::size_t>(i1) * 3u + 0u];
        const double by = positions[static_cast<std::size_t>(i1) * 3u + 1u];
        const double bz = positions[static_cast<std::size_t>(i1) * 3u + 2u];
        const double cx = positions[static_cast<std::size_t>(i2) * 3u + 0u];
        const double cy = positions[static_cast<std::size_t>(i2) * 3u + 1u];
        const double cz = positions[static_cast<std::size_t>(i2) * 3u + 2u];

        const double ux = bx - ax, uy = by - ay, uz = bz - az;
        const double vx = cx - ax, vy = cy - ay, vz = cz - az;
        const double nx = uy * vz - uz * vy;
        const double ny = uz * vx - ux * vz;
        const double nz = ux * vy - uy * vx;
        if (nx * nx + ny * ny + nz * nz < 1e-18)
            audit.DegenerateTriangles++;

        volume6 += ax * (by * cz - bz * cy) + ay * (bz * cx - bx * cz) + az * (bx * cy - by * cx);
        addEdge(i0, i1);
        addEdge(i1, i2);
        addEdge(i2, i0);
    }

    audit.SignedVolume = volume6 / 6.0;
    for (const auto& [key, count] : edges)
    {
        (void)key;
        const uint32_t total = count.Total();
        if (total == 1u)
            audit.BoundaryEdges++;
        else if (total > 2u)
            audit.NonManifoldEdges++;
        else if (count.Forward != 1u || count.Backward != 1u)
            audit.WindingConflicts++;
    }
    return audit;
}

void TaubinSmooth(std::vector<float>& positions,
                  const std::vector<uint32_t>& indices,
                  int iterations,
                  float lambda,
                  float mu)
{
    const std::size_t count = positions.size() / 3u;
    if (count == 0u || iterations <= 0)
        return;

    std::vector<float> accum(positions.size(), 0.0f);
    std::vector<uint32_t> degree(count, 0u);

    auto step = [&](float weight) {
        std::fill(accum.begin(), accum.end(), 0.0f);
        std::fill(degree.begin(), degree.end(), 0u);

        for (std::size_t t = 0u; t + 2u < indices.size(); t += 3u)
        {
            const uint32_t a = indices[t + 0u];
            const uint32_t b = indices[t + 1u];
            const uint32_t c = indices[t + 2u];
            if (a >= count || b >= count || c >= count)
                continue;
            const std::array<std::pair<uint32_t, uint32_t>, 3> pairs{{{a, b}, {b, c}, {c, a}}};
            for (const auto& [u, v] : pairs)
            {
                const std::size_t u3 = static_cast<std::size_t>(u) * 3u;
                const std::size_t v3 = static_cast<std::size_t>(v) * 3u;
                accum[u3 + 0u] += positions[v3 + 0u];
                accum[u3 + 1u] += positions[v3 + 1u];
                accum[u3 + 2u] += positions[v3 + 2u];
                accum[v3 + 0u] += positions[u3 + 0u];
                accum[v3 + 1u] += positions[u3 + 1u];
                accum[v3 + 2u] += positions[u3 + 2u];
                degree[u]++;
                degree[v]++;
            }
        }

        for (std::size_t i = 0u; i < count; ++i)
        {
            if (degree[i] == 0u)
                continue;
            const float inv = 1.0f / static_cast<float>(degree[i]);
            const std::size_t i3 = i * 3u;
            for (std::size_t k = 0u; k < 3u; ++k)
                positions[i3 + k] += weight * (accum[i3 + k] * inv - positions[i3 + k]);
        }
    };

    for (int it = 0; it < iterations; ++it)
    {
        step(lambda);
        step(mu);
    }
}

void RetainLargestComponent(std::vector<uint32_t>& indices, std::size_t vertexCount)
{
    if (vertexCount == 0u || indices.size() < 3u)
        return;

    std::vector<uint32_t> parent(vertexCount);
    std::vector<uint32_t> size(vertexCount, 1u);
    for (std::size_t i = 0u; i < vertexCount; ++i)
        parent[i] = static_cast<uint32_t>(i);

    auto findRoot = [&](uint32_t x) {
        while (x != parent[x])
        {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };

    auto unite = [&](uint32_t a, uint32_t b) {
        a = findRoot(a);
        b = findRoot(b);
        if (a == b)
            return;
        if (size[b] > size[a])
            std::swap(a, b);
        parent[b] = a;
        size[a] += size[b];
    };

    for (std::size_t t = 0u; t + 2u < indices.size(); t += 3u)
    {
        unite(indices[t + 0u], indices[t + 1u]);
        unite(indices[t + 1u], indices[t + 2u]);
    }

    uint32_t mainRoot = 0u;
    uint32_t bestSize = 0u;
    for (std::size_t i = 0u; i < vertexCount; ++i)
    {
        const uint32_t r = findRoot(static_cast<uint32_t>(i));
        if (size[r] > bestSize)
        {
            bestSize = size[r];
            mainRoot = r;
        }
    }

    std::vector<uint32_t> filtered;
    filtered.reserve(indices.size());
    for (std::size_t t = 0u; t + 2u < indices.size(); t += 3u)
    {
        if (findRoot(indices[t]) == mainRoot)
        {
            filtered.push_back(indices[t + 0u]);
            filtered.push_back(indices[t + 1u]);
            filtered.push_back(indices[t + 2u]);
        }
    }
    indices.swap(filtered);
}

void CompactMesh(GeoloMeshData& mesh)
{
    const std::size_t oldCount = mesh.Positions.size() / 3u;
    if (oldCount == 0u || mesh.Indices.empty())
        return;

    std::vector<int32_t> remap(oldCount, -1);
    std::vector<float> newPos;
    std::vector<float> newPig;
    const bool hasPig = (mesh.Pigment.size() == mesh.Positions.size());
    newPos.reserve(mesh.Positions.size());
    if (hasPig)
        newPig.reserve(mesh.Pigment.size());

    std::vector<uint32_t> newIdx;
    newIdx.reserve(mesh.Indices.size());

    for (uint32_t old : mesh.Indices)
    {
        if (old >= oldCount)
            continue;
        if (remap[old] < 0)
        {
            remap[old] = static_cast<int32_t>(newPos.size() / 3u);
            const std::size_t o3 = static_cast<std::size_t>(old) * 3u;
            newPos.push_back(mesh.Positions[o3 + 0u]);
            newPos.push_back(mesh.Positions[o3 + 1u]);
            newPos.push_back(mesh.Positions[o3 + 2u]);
            if (hasPig)
            {
                newPig.push_back(mesh.Pigment[o3 + 0u]);
                newPig.push_back(mesh.Pigment[o3 + 1u]);
                newPig.push_back(mesh.Pigment[o3 + 2u]);
            }
        }
        newIdx.push_back(static_cast<uint32_t>(remap[old]));
    }

    mesh.Positions.swap(newPos);
    mesh.Indices.swap(newIdx);
    if (hasPig)
        mesh.Pigment.swap(newPig);
}

GeoloMeshData ExtractMarchingTetrahedra(const ScalarGrid3D& grid, Lithology rock)
{
    GeoloMeshData out{};
    out.Rock = rock;
    if (grid.Nx < 2 || grid.Ny < 2 || grid.Nz < 2)
        return out;

    const std::size_t expected =
        static_cast<std::size_t>(grid.Nx) * static_cast<std::size_t>(grid.Ny) * static_cast<std::size_t>(grid.Nz);
    if (grid.Values.size() != expected)
        return out;

    FlatMap<EdgeKey, uint32_t> edgeVertices;
    auto interpVertex = [&](const TetVertex& a, const TetVertex& b) -> uint32_t {
        uint64_t idA = GridVertexId(grid, a.X, a.Y, a.Z);
        uint64_t idB = GridVertexId(grid, b.X, b.Y, b.Z);
        const EdgeKey key = (idA < idB) ? EdgeKey{idA, idB} : EdgeKey{idB, idA};
        if (const uint32_t* found = edgeVertices.Find(key))
            return *found;

        const float denom = b.Val - a.Val;
        const float t = (std::fabs(denom) > 1e-8f) ? ClampF(-a.Val / denom, 0.0f, 1.0f) : 0.5f;
        const float x = grid.OriginX + (static_cast<float>(a.X) + t * static_cast<float>(b.X - a.X)) * grid.Cell;
        const float y = grid.OriginY + (static_cast<float>(a.Y) + t * static_cast<float>(b.Y - a.Y)) * grid.Cell;
        const float z = grid.OriginZ + (static_cast<float>(a.Z) + t * static_cast<float>(b.Z - a.Z)) * grid.Cell;

        const uint32_t index = static_cast<uint32_t>(out.Positions.size() / 3u);
        out.Positions.push_back(x);
        out.Positions.push_back(y);
        out.Positions.push_back(z);
        edgeVertices.InsertOrAssign(key, index);
        return index;
    };

    // Emit triangle oriented along the outward gradient (from negative inside to positive outside).
    auto emitTri = [&](uint32_t i0, uint32_t i1, uint32_t i2,
                       float gx, float gy, float gz) {
        if (i0 == i1 || i1 == i2 || i2 == i0)
            return;
        const std::size_t p0 = static_cast<std::size_t>(i0) * 3u;
        const std::size_t p1 = static_cast<std::size_t>(i1) * 3u;
        const std::size_t p2 = static_cast<std::size_t>(i2) * 3u;
        const float ux = out.Positions[p1] - out.Positions[p0];
        const float uy = out.Positions[p1 + 1u] - out.Positions[p0 + 1u];
        const float uz = out.Positions[p1 + 2u] - out.Positions[p0 + 2u];
        const float vx = out.Positions[p2] - out.Positions[p0];
        const float vy = out.Positions[p2 + 1u] - out.Positions[p0 + 1u];
        const float vz = out.Positions[p2 + 2u] - out.Positions[p0 + 2u];
        const float nx = uy * vz - uz * vy;
        const float ny = uz * vx - ux * vz;
        const float nz = ux * vy - uy * vx;
        if (nx * gx + ny * gy + nz * gz < 0.0f)
            std::swap(i1, i2);
        out.Indices.push_back(i0);
        out.Indices.push_back(i1);
        out.Indices.push_back(i2);
    };

    auto gradOf = [&](const TetVertex& v0, const TetVertex& v1, const TetVertex& v2, const TetVertex& v3,
                      float& gx, float& gy, float& gz) {
        // Compute linear gradient of scalar field in the tetrahedron using Cramer's rule.
        const float m00 = static_cast<float>(v1.X - v0.X);
        const float m01 = static_cast<float>(v1.Y - v0.Y);
        const float m02 = static_cast<float>(v1.Z - v0.Z);
        const float m10 = static_cast<float>(v2.X - v0.X);
        const float m11 = static_cast<float>(v2.Y - v0.Y);
        const float m12 = static_cast<float>(v2.Z - v0.Z);
        const float m20 = static_cast<float>(v3.X - v0.X);
        const float m21 = static_cast<float>(v3.Y - v0.Y);
        const float m22 = static_cast<float>(v3.Z - v0.Z);

        const float det = m00 * (m11 * m22 - m12 * m21) -
                          m01 * (m10 * m22 - m12 * m20) +
                          m02 * (m10 * m21 - m11 * m20);
        if (std::fabs(det) < 1e-8f)
        {
            gx = 0.0f;
            gy = 1.0f;
            gz = 0.0f;
            return;
        }
        const float d1 = v1.Val - v0.Val;
        const float d2 = v2.Val - v0.Val;
        const float d3 = v3.Val - v0.Val;

        const float invDet = 1.0f / det;
        gx = (d1 * (m11 * m22 - m12 * m21) - m01 * (d2 * m22 - m12 * d3) + m02 * (d2 * m21 - m11 * d3)) * invDet;
        gy = (m00 * (d2 * m22 - m12 * d3) - d1 * (m10 * m22 - m12 * m20) + m02 * (m10 * d3 - d2 * m20)) * invDet;
        gz = (m00 * (m11 * d3 - d2 * m21) - m01 * (m10 * d3 - d2 * m20) + d1 * (m10 * m21 - m11 * m20)) * invDet;
    };

    for (int32_t z = 0; z < grid.Nz - 1; ++z)
    {
        for (int32_t y = 0; y < grid.Ny - 1; ++y)
        {
            for (int32_t x = 0; x < grid.Nx - 1; ++x)
            {
                std::array<TetVertex, 8> corners{};
                bool anyNeg = false;
                bool anyPos = false;
                for (std::size_t c = 0u; c < 8u; ++c)
                {
                    const int32_t cx = x + kCubeCorners[c][0];
                    const int32_t cy = y + kCubeCorners[c][1];
                    const int32_t cz = z + kCubeCorners[c][2];
                    const float val = CornerValue(grid, cx, cy, cz);
                    corners[c] = {cx, cy, cz, val};
                    if (val < 0.0f)
                        anyNeg = true;
                    else
                        anyPos = true;
                }
                if (!anyNeg || !anyPos)
                    continue;

                for (const auto& tet : kTets)
                {
                    std::array<TetVertex, 4> ins{};
                    std::array<TetVertex, 4> outs{};
                    int nIn = 0;
                    int nOut = 0;
                    for (int32_t ci : tet)
                    {
                        const TetVertex& tv = corners[static_cast<std::size_t>(ci)];
                        if (tv.Val < 0.0f)
                            ins[static_cast<std::size_t>(nIn++)] = tv;
                        else
                            outs[static_cast<std::size_t>(nOut++)] = tv;
                    }
                    if (nIn == 0 || nIn == 4)
                        continue;

                    float gx = 0.0f, gy = 0.0f, gz = 0.0f;
                    gradOf(corners[static_cast<std::size_t>(tet[0])],
                           corners[static_cast<std::size_t>(tet[1])],
                           corners[static_cast<std::size_t>(tet[2])],
                           corners[static_cast<std::size_t>(tet[3])],
                           gx, gy, gz);

                    if (nIn == 1)
                    {
                        const uint32_t v0 = interpVertex(ins[0], outs[0]);
                        const uint32_t v1 = interpVertex(ins[0], outs[1]);
                        const uint32_t v2 = interpVertex(ins[0], outs[2]);
                        emitTri(v0, v1, v2, gx, gy, gz);
                    }
                    else if (nIn == 3)
                    {
                        const uint32_t v0 = interpVertex(outs[0], ins[0]);
                        const uint32_t v1 = interpVertex(outs[0], ins[1]);
                        const uint32_t v2 = interpVertex(outs[0], ins[2]);
                        emitTri(v0, v1, v2, gx, gy, gz);
                    }
                    else // nIn == 2 && nOut == 2
                    {
                        const uint32_t v00 = interpVertex(ins[0], outs[0]);
                        const uint32_t v01 = interpVertex(ins[0], outs[1]);
                        const uint32_t v10 = interpVertex(ins[1], outs[0]);
                        const uint32_t v11 = interpVertex(ins[1], outs[1]);
                        emitTri(v00, v01, v11, gx, gy, gz);
                        emitTri(v00, v11, v10, gx, gy, gz);
                    }
                }
            }
        }
    }

    return out;
}

} // namespace GameEngine::GeoloJs
