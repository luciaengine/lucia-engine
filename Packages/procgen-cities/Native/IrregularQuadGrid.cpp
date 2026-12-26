#include "IrregularQuadGrid.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;
constexpr float kSqrt3 = 1.7320508075688772f;

std::uint64_t MakeEdgeKey(std::uint32_t a, std::uint32_t b)
{
    const std::uint32_t lo = std::min(a, b);
    const std::uint32_t hi = std::max(a, b);
    return (static_cast<std::uint64_t>(lo) << 32u) | static_cast<std::uint64_t>(hi);
}

std::uint64_t MakeAxialKey(int q, int r)
{
    const std::uint32_t uq = static_cast<std::uint32_t>(q + 32768);
    const std::uint32_t ur = static_cast<std::uint32_t>(r + 32768);
    return (static_cast<std::uint64_t>(uq) << 32u) | static_cast<std::uint64_t>(ur);
}

struct TriangleFace
{
    std::uint32_t V[3] = {0, 0, 0};
};

struct EdgeAdjacency
{
    std::uint32_t TriA = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t TriB = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t EdgeV0 = 0;
    std::uint32_t EdgeV1 = 0;
};

std::uint32_t OppositeVertex(const TriangleFace& tri, std::uint32_t e0, std::uint32_t e1)
{
    for (std::uint32_t v : tri.V)
    {
        if (v != e0 && v != e1)
            return v;
    }
    return tri.V[0];
}

void EnsureQuadCCW(const std::vector<Mathematics::Vector2>& vertices, QuadFace& quad)
{
    const std::vector<Mathematics::Vector2> poly = {
        vertices[quad.Vertices[0]],
        vertices[quad.Vertices[1]],
        vertices[quad.Vertices[2]],
        vertices[quad.Vertices[3]]};
    if (PolygonSignedArea(poly) < 0.0f)
        std::swap(quad.Vertices[1], quad.Vertices[3]);
}

void MarkBoundaryVertices(IrregularQuadMesh& mesh)
{
    mesh.IsBoundary.assign(mesh.Vertices.size(), false);
    FlatMap<std::uint64_t, int> edgeCounts;
    for (const QuadFace& q : mesh.Quads)
    {
        for (int i = 0; i < 4; ++i)
        {
            const std::uint64_t key = MakeEdgeKey(q.Vertices[i], q.Vertices[(i + 1) % 4]);
            if (int* count = edgeCounts.Find(key))
                *count += 1;
            else
                edgeCounts.InsertOrAssign(key, 1);
        }
    }
    edgeCounts.ForEach([&](std::uint64_t key, int count) {
        if (count == 1)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(key >> 32u);
            const std::uint32_t b = static_cast<std::uint32_t>(key & 0xFFFFFFFFull);
            mesh.IsBoundary[a] = true;
            mesh.IsBoundary[b] = true;
        }
    });
}

void RelaxQuadMesh(IrregularQuadMesh& mesh, const IrregularGridParams& params)
{
    const std::size_t vertCount = mesh.Vertices.size();
    if (vertCount == 0 || mesh.Quads.empty() || params.RelaxationIterations <= 0)
        return;

    std::vector<std::vector<std::uint32_t>> neighbors(vertCount);
    FlatMap<std::uint64_t, bool> seenEdge;
    for (const QuadFace& q : mesh.Quads)
    {
        for (int i = 0; i < 4; ++i)
        {
            const std::uint32_t a = q.Vertices[i];
            const std::uint32_t b = q.Vertices[(i + 1) % 4];
            const std::uint64_t key = MakeEdgeKey(a, b);
            if (!seenEdge.Contains(key))
            {
                seenEdge.InsertOrAssign(key, true);
                neighbors[a].push_back(b);
                neighbors[b].push_back(a);
            }
        }
    }

    std::vector<Mathematics::Vector2> nextPositions(vertCount);
    for (int iter = 0; iter < params.RelaxationIterations; ++iter)
    {
        // Compute current mean edge length so spring forces preserve overall scale.
        double edgeSum = 0.0;
        std::size_t edgeCount = 0;
        for (std::size_t v = 0; v < vertCount; ++v)
        {
            for (std::uint32_t nb : neighbors[v])
            {
                if (nb > v)
                {
                    edgeSum += Distance2(mesh.Vertices[v], mesh.Vertices[nb]);
                    ++edgeCount;
                }
            }
        }
        const float targetEdge = edgeCount > 0 ? static_cast<float>(edgeSum / static_cast<double>(edgeCount)) : 1.0f;

        for (std::size_t v = 0; v < vertCount; ++v)
        {
            const Mathematics::Vector2 p = mesh.Vertices[v];
            if ((params.PinBoundary && mesh.IsBoundary[v]) || neighbors[v].empty())
            {
                nextPositions[v] = p;
                continue;
            }

            Mathematics::Vector2 avg(0.0f, 0.0f);
            Mathematics::Vector2 springForce(0.0f, 0.0f);
            for (std::uint32_t nb : neighbors[v])
            {
                const Mathematics::Vector2 q = mesh.Vertices[nb];
                avg = avg + q;
                const Mathematics::Vector2 diff = q - p;
                const float len = Length2(diff);
                if (len > 1e-5f)
                {
                    const float stretch = (len - targetEdge) / len;
                    springForce = springForce + diff * stretch;
                }
            }
            const float invDeg = 1.0f / static_cast<float>(neighbors[v].size());
            const Mathematics::Vector2 laplacianDelta = (avg * invDeg) - p;
            const Mathematics::Vector2 springDelta = springForce * invDeg;
            nextPositions[v] = p + laplacianDelta * params.LaplacianWeight + springDelta * params.EdgeLengthWeight;
        }

        mesh.Vertices.swap(nextPositions);
    }
}

} // namespace

QuadGridQuality EvaluateQuadGridQuality(
    const std::vector<Mathematics::Vector2>& vertices,
    const std::vector<QuadFace>& quads)
{
    QuadGridQuality quality;
    if (vertices.empty() || quads.empty())
    {
        quality.MinAngleDegrees = 0.0f;
        quality.MaxAngleDegrees = 0.0f;
        quality.MeanAngleErrorDegrees = 0.0f;
        return quality;
    }

    float minAngle = 180.0f;
    float maxAngle = 0.0f;
    double angleErrSum = 0.0;
    std::size_t angleCount = 0;
    float minEdge = std::numeric_limits<float>::max();
    float maxEdge = 0.0f;

    for (const QuadFace& q : quads)
    {
        for (int i = 0; i < 4; ++i)
        {
            const Mathematics::Vector2& prev = vertices[q.Vertices[(i + 3) % 4]];
            const Mathematics::Vector2& curr = vertices[q.Vertices[i]];
            const Mathematics::Vector2& next = vertices[q.Vertices[(i + 1) % 4]];

            const Mathematics::Vector2 e0 = prev - curr;
            const Mathematics::Vector2 e1 = next - curr;
            const float len0 = Length2(e0);
            const float len1 = Length2(e1);
            minEdge = std::min(minEdge, len1);
            maxEdge = std::max(maxEdge, len1);

            if (len0 > 1e-6f && len1 > 1e-6f)
            {
                const float cosTheta = std::clamp(Dot2(e0, e1) / (len0 * len1), -1.0f, 1.0f);
                const float deg = std::acos(cosTheta) * kRadToDeg;
                minAngle = std::min(minAngle, deg);
                maxAngle = std::max(maxAngle, deg);
                angleErrSum += std::fabs(deg - 90.0f);
                ++angleCount;
            }
        }
    }

    quality.MinAngleDegrees = angleCount > 0 ? minAngle : 0.0f;
    quality.MaxAngleDegrees = angleCount > 0 ? maxAngle : 0.0f;
    quality.MeanAngleErrorDegrees = angleCount > 0
        ? static_cast<float>(angleErrSum / static_cast<double>(angleCount))
        : 0.0f;
    quality.MinEdgeLength = minEdge < std::numeric_limits<float>::max() ? minEdge : 0.0f;
    quality.MaxEdgeLength = maxEdge;
    return quality;
}

IrregularQuadMesh GenerateIrregularQuadGrid(
    const IrregularGridParams& rawParams,
    std::uint32_t seed)
{
    IrregularGridParams params = rawParams;
    params.Sanitize();

    DeterministicRng rng(seed ^ 0xA9E3C11Dul);
    IrregularQuadMesh result;

    // 1. Concentric hexagonal ring vertex lattice using axial coordinates (q, r).
    FlatMap<std::uint64_t, std::uint32_t> axialToVertex;
    const int radius = params.RingCount;
    for (int q = -radius; q <= radius; ++q)
    {
        for (int r = -radius; r <= radius; ++r)
        {
            const int s = -q - r;
            if (std::abs(s) > radius)
                continue;
            const float x = params.CellRadius * (static_cast<float>(q) + 0.5f * static_cast<float>(r));
            const float y = params.CellRadius * (0.5f * kSqrt3 * static_cast<float>(r));
            const std::uint32_t id = static_cast<std::uint32_t>(result.Vertices.size());
            result.Vertices.emplace_back(x, y);
            const std::uint64_t key = MakeAxialKey(q, r);
            axialToVertex.InsertOrAssign(key, id);
        }
    }

    // 2. Equilateral triangle subdivision covering the hex lattice.
    std::vector<TriangleFace> triangles;
    auto tryAddTri = [&](int q0, int r0, int q1, int r1, int q2, int r2) {
        const std::uint32_t* v0 = axialToVertex.Find(MakeAxialKey(q0, r0));
        const std::uint32_t* v1 = axialToVertex.Find(MakeAxialKey(q1, r1));
        const std::uint32_t* v2 = axialToVertex.Find(MakeAxialKey(q2, r2));
        if (v0 && v1 && v2)
            triangles.push_back({{*v0, *v1, *v2}});
    };

    for (int q = -radius; q <= radius; ++q)
    {
        for (int r = -radius; r <= radius; ++r)
        {
            tryAddTri(q, r, q + 1, r, q, r + 1);
            tryAddTri(q + 1, r, q + 1, r + 1, q, r + 1);
        }
    }

    // 3. Build edge adjacency and randomly merge adjacent triangle pairs into quads.
    FlatMap<std::uint64_t, EdgeAdjacency> edgeAdj;
    for (std::uint32_t ti = 0; ti < static_cast<std::uint32_t>(triangles.size()); ++ti)
    {
        const TriangleFace& tri = triangles[ti];
        for (int e = 0; e < 3; ++e)
        {
            const std::uint32_t a = tri.V[e];
            const std::uint32_t b = tri.V[(e + 1) % 3];
            const std::uint64_t key = MakeEdgeKey(a, b);
            if (EdgeAdjacency* adj = edgeAdj.Find(key))
                adj->TriB = ti;
            else
                edgeAdj.InsertOrAssign(key, EdgeAdjacency{ti, std::numeric_limits<std::uint32_t>::max(), a, b});
        }
    }

    std::vector<EdgeAdjacency> candidatePairs;
    edgeAdj.ForEach([&](std::uint64_t, const EdgeAdjacency& adj) {
        if (adj.TriB != std::numeric_limits<std::uint32_t>::max())
            candidatePairs.push_back(adj);
    });

    // Deterministic Fisher-Yates shuffle.
    for (std::size_t i = candidatePairs.size(); i > 1; --i)
    {
        const std::size_t j = static_cast<std::size_t>(rng.NextU64() % i);
        std::swap(candidatePairs[i - 1], candidatePairs[j]);
    }

    std::vector<bool> triMerged(triangles.size(), false);
    std::vector<QuadFace> coarseQuads;
    coarseQuads.reserve(triangles.size() / 2);

    for (const EdgeAdjacency& pair : candidatePairs)
    {
        if (triMerged[pair.TriA] || triMerged[pair.TriB])
            continue;
        if (rng.NextFloat01() > params.PairMergeProbability)
            continue;

        const std::uint32_t oppA = OppositeVertex(triangles[pair.TriA], pair.EdgeV0, pair.EdgeV1);
        const std::uint32_t oppB = OppositeVertex(triangles[pair.TriB], pair.EdgeV0, pair.EdgeV1);
        QuadFace quad{{pair.EdgeV0, oppA, pair.EdgeV1, oppB}};
        EnsureQuadCCW(result.Vertices, quad);
        coarseQuads.push_back(quad);
        triMerged[pair.TriA] = true;
        triMerged[pair.TriB] = true;
        ++result.MergedTrianglePairs;
    }

    // 4. Midpoint all-quad refinement (each coarse quad -> 4 quads, each leftover triangle -> 3 quads).
    FlatMap<std::uint64_t, std::uint32_t> midpointCache;
    auto getEdgeMidpoint = [&](std::uint32_t a, std::uint32_t b) -> std::uint32_t {
        const std::uint64_t key = MakeEdgeKey(a, b);
        if (const std::uint32_t* existing = midpointCache.Find(key))
            return *existing;
        const std::uint32_t id = static_cast<std::uint32_t>(result.Vertices.size());
        result.Vertices.push_back((result.Vertices[a] + result.Vertices[b]) * 0.5f);
        midpointCache.InsertOrAssign(key, id);
        return id;
    };

    for (const QuadFace& q : coarseQuads)
    {
        const std::uint32_t v0 = q.Vertices[0];
        const std::uint32_t v1 = q.Vertices[1];
        const std::uint32_t v2 = q.Vertices[2];
        const std::uint32_t v3 = q.Vertices[3];
        const std::uint32_t m0 = getEdgeMidpoint(v0, v1);
        const std::uint32_t m1 = getEdgeMidpoint(v1, v2);
        const std::uint32_t m2 = getEdgeMidpoint(v2, v3);
        const std::uint32_t m3 = getEdgeMidpoint(v3, v0);
        const std::uint32_t center = static_cast<std::uint32_t>(result.Vertices.size());
        result.Vertices.push_back((result.Vertices[v0] + result.Vertices[v1] + result.Vertices[v2] + result.Vertices[v3]) * 0.25f);

        result.Quads.push_back({{v0, m0, center, m3}});
        result.Quads.push_back({{m0, v1, m1, center}});
        result.Quads.push_back({{center, m1, v2, m2}});
        result.Quads.push_back({{m3, center, m2, v3}});
    }

    for (std::size_t ti = 0; ti < triangles.size(); ++ti)
    {
        if (triMerged[ti])
            continue;
        ++result.UnpairedTriangles;
        const TriangleFace& t = triangles[ti];
        const std::uint32_t v0 = t.V[0];
        const std::uint32_t v1 = t.V[1];
        const std::uint32_t v2 = t.V[2];
        const std::uint32_t m0 = getEdgeMidpoint(v0, v1);
        const std::uint32_t m1 = getEdgeMidpoint(v1, v2);
        const std::uint32_t m2 = getEdgeMidpoint(v2, v0);
        const std::uint32_t center = static_cast<std::uint32_t>(result.Vertices.size());
        result.Vertices.push_back((result.Vertices[v0] + result.Vertices[v1] + result.Vertices[v2]) / 3.0f);

        result.Quads.push_back({{v0, m0, center, m2}});
        result.Quads.push_back({{v1, m1, center, m0}});
        result.Quads.push_back({{v2, m2, center, m1}});
    }

    for (QuadFace& q : result.Quads)
        EnsureQuadCCW(result.Vertices, q);

    MarkBoundaryVertices(result);
    result.InitialQuality = EvaluateQuadGridQuality(result.Vertices, result.Quads);
    RelaxQuadMesh(result, params);
    result.RelaxedQuality = EvaluateQuadGridQuality(result.Vertices, result.Quads);
    return result;
}

} // namespace GameEngine::ProcgenCities
