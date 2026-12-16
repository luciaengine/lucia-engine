// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).

#include "MeshClusterLODThinning.h"

#include "Assets/ClusterLOD/MeshClusterLODGenerator.h"
#include "Mathematics/Vector3F64.h"

#include <glm/mat3x3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <utility>

namespace GameEngine::ClusterLODInternal
{
namespace
{

using Mathematics::Vector3;
using Mathematics::Vector3F64;

constexpr size_t kMinPieces = 8;
constexpr float kMaxPieceShare = 0.125f;
constexpr double kWidePieceFactor = 3.0;
constexpr double kTubeNormalCancelRatio = 0.3;

uint32 FindRoot(Vector<uint32>& parent, uint32 node)
{
    while (parent[node] != node)
    {
        parent[node] = parent[parent[node]];
        node = parent[node];
    }
    return node;
}

void UnionNodes(Vector<uint32>& parent, uint32 a, uint32 b)
{
    const uint32 ra = FindRoot(parent, a);
    const uint32 rb = FindRoot(parent, b);
    parent[rb] = ra;
}

Vector3F64 VertexPositionF64(const Vertex& vertex)
{
    return Vector3F64(static_cast<double>(vertex.Position[0]),
                      static_cast<double>(vertex.Position[1]),
                      static_cast<double>(vertex.Position[2]));
}

Vector3 VertexPositionF32(const Vertex& vertex)
{
    return Vector3(vertex.Position[0], vertex.Position[1], vertex.Position[2]);
}

Vector3F64 NormalizeOr(const Vector3F64& v, const Vector3F64& fallback)
{
    const double lenSq = v.LengthSquared();
    if (lenSq <= 1.0e-24)
        return fallback;
    return v * (1.0 / std::sqrt(lenSq));
}

// Finds the unit eigenvector corresponding to the largest eigenvalue of a symmetric 3x3 matrix
// via Jacobi rotations (deterministic and independent of starting-vector alignment).
Vector3F64 DominantEigenvector(glm::dmat3 a)
{
    glm::dmat3 v(1.0);
    for (int iter = 0; iter < 16; ++iter)
    {
        int p = 0;
        int q = 1;
        double maxOff = std::abs(a[0][1]);
        if (std::abs(a[0][2]) > maxOff)
        {
            maxOff = std::abs(a[0][2]);
            p = 0;
            q = 2;
        }
        if (std::abs(a[1][2]) > maxOff)
        {
            maxOff = std::abs(a[1][2]);
            p = 1;
            q = 2;
        }
        if (maxOff <= 1.0e-18)
            break;
        const double diff = a[q][q] - a[p][p];
        const double apq = a[p][q];
        double t = 0.0;
        if (std::abs(apq) > 0.0)
        {
            const double tau = diff / (2.0 * apq);
            t = (tau >= 0.0 ? 1.0 : -1.0) / (std::abs(tau) + std::sqrt(1.0 + tau * tau));
        }
        const double c = 1.0 / std::sqrt(1.0 + t * t);
        const double s = t * c;
        const double app = a[p][p];
        const double aqq = a[q][q];
        a[p][p] = app - t * apq;
        a[q][q] = aqq + t * apq;
        a[p][q] = 0.0;
        a[q][p] = 0.0;
        for (int r = 0; r < 3; ++r)
        {
            if (r == p || r == q)
                continue;
            const double arp = a[r][p];
            const double arq = a[r][q];
            a[r][p] = c * arp - s * arq;
            a[p][r] = a[r][p];
            a[r][q] = s * arp + c * arq;
            a[q][r] = a[r][q];
        }
        for (int r = 0; r < 3; ++r)
        {
            const double vrp = v[p][r];
            const double vrq = v[q][r];
            v[p][r] = c * vrp - s * vrq;
            v[q][r] = s * vrp + c * vrq;
        }
    }
    int best = 0;
    if (a[1][1] > a[best][best])
        best = 1;
    if (a[2][2] > a[best][best])
        best = 2;
    return NormalizeOr(Vector3F64(v[best].x, v[best].y, v[best].z), Vector3F64(1.0, 0.0, 0.0));
}

Vector3F64 AnyOrthonormal(const Vector3F64& unitNormal)
{
    const Vector3F64 ref = std::abs(unitNormal.Z) < 0.9 ? Vector3F64(0.0, 0.0, 1.0) : Vector3F64(1.0, 0.0, 0.0);
    return NormalizeOr(Vector3F64::Cross(unitNormal, ref), Vector3F64(1.0, 0.0, 0.0));
}

struct PieceShape
{
    Vector3F64 Center;
    Vector3F64 Across;
    double Length = 0.0;
    double Width = 1.0e-9;
};

struct UniquePiecePosition
{
    uint32 PositionId = 0;
    Vector3F64 Point;
};

void GatherUniquePiecePositions(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                                std::span<const uint32> positions, std::span<const uint32> pieceTriangles,
                                Vector<UniquePiecePosition>& outPoints)
{
    outPoints.clear();
    for (const uint32 tri : pieceTriangles)
    {
        for (uint32 corner = 0; corner < 3; ++corner)
        {
            const uint32 v = mergedIndices[static_cast<size_t>(tri) * 3 + corner];
            outPoints.push_back({positions[v], VertexPositionF64(vertices[v])});
        }
    }
    std::sort(outPoints.begin(), outPoints.end(),
              [](const UniquePiecePosition& a, const UniquePiecePosition& b) { return a.PositionId < b.PositionId; });
    outPoints.erase(std::unique(outPoints.begin(), outPoints.end(),
                                [](const UniquePiecePosition& a, const UniquePiecePosition& b)
                                { return a.PositionId == b.PositionId; }),
                    outPoints.end());
}

PieceShape ComputePieceShape(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                               std::span<const uint32> pieceTriangles,
                               std::span<const UniquePiecePosition> points)
{
    Vector3F64 center;
    for (const auto& entry : points)
        center = center + entry.Point;
    if (!points.empty())
        center = center / static_cast<double>(points.size());

    Vector3F64 normalSum;
    for (const uint32 tri : pieceTriangles)
    {
        const Vector3F64 a = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 0]]);
        const Vector3F64 b = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 1]]);
        const Vector3F64 c = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 2]]);
        normalSum = normalSum + Vector3F64::Cross(b - a, c - a);
    }
    const Vector3F64 normal = NormalizeOr(normalSum, Vector3F64(0.0, 1.0, 0.0));

    glm::dmat3 cov(0.0);
    for (const auto& entry : points)
    {
        Vector3F64 d = entry.Point - center;
        d = d - normal * Vector3F64::Dot(d, normal);
        cov[0][0] += d.X * d.X;
        cov[0][1] += d.X * d.Y;
        cov[0][2] += d.X * d.Z;
        cov[1][1] += d.Y * d.Y;
        cov[1][2] += d.Y * d.Z;
        cov[2][2] += d.Z * d.Z;
    }
    cov[1][0] = cov[0][1];
    cov[2][0] = cov[0][2];
    cov[2][1] = cov[1][2];

    Vector3F64 axis = DominantEigenvector(cov);
    axis = NormalizeOr(axis - normal * Vector3F64::Dot(axis, normal), AnyOrthonormal(normal));
    const Vector3F64 across = NormalizeOr(Vector3F64::Cross(normal, axis), AnyOrthonormal(normal));

    auto extent = [&](const Vector3F64& dir)
    {
        double lo = std::numeric_limits<double>::max();
        double hi = std::numeric_limits<double>::lowest();
        for (const auto& entry : points)
        {
            const double proj = Vector3F64::Dot(entry.Point - center, dir);
            lo = std::min(lo, proj);
            hi = std::max(hi, proj);
        }
        return hi - lo;
    };

    return {center, across, extent(axis), std::max(extent(across), 1.0e-9)};
}

bool ComputeTubeRadius(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                       std::span<const uint32> pieceTriangles,
                       std::span<const UniquePiecePosition> points, double& outRadius)
{
    Vector3F64 faceSum;
    double area = 0.0;
    for (const uint32 tri : pieceTriangles)
    {
        const Vector3F64 a = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 0]]);
        const Vector3F64 b = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 1]]);
        const Vector3F64 c = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 2]]);
        const Vector3F64 face = Vector3F64::Cross(b - a, c - a);
        faceSum = faceSum + face;
        area += face.Length() * 0.5;
    }
    if (faceSum.Length() * 0.5 > area * kTubeNormalCancelRatio)
        return false;

    Vector3F64 center;
    for (const auto& entry : points)
        center = center + entry.Point;
    if (!points.empty())
        center = center / static_cast<double>(points.size());

    glm::dmat3 cov(0.0);
    for (const auto& entry : points)
    {
        const Vector3F64 d = entry.Point - center;
        cov[0][0] += d.X * d.X;
        cov[0][1] += d.X * d.Y;
        cov[0][2] += d.X * d.Z;
        cov[1][1] += d.Y * d.Y;
        cov[1][2] += d.Y * d.Z;
        cov[2][2] += d.Z * d.Z;
    }
    cov[1][0] = cov[0][1];
    cov[2][0] = cov[0][2];
    cov[2][1] = cov[1][2];

    const Vector3F64 axis = DominantEigenvector(cov);
    double lo = std::numeric_limits<double>::max();
    double hi = std::numeric_limits<double>::lowest();
    for (const auto& entry : points)
    {
        const double proj = Vector3F64::Dot(entry.Point - center, axis);
        lo = std::min(lo, proj);
        hi = std::max(hi, proj);
    }
    const double length = std::max(hi - lo, 1.0e-9);
    outRadius = area / (2.0 * std::numbers::pi * length);
    return true;
}

double PieceArea(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                 std::span<const uint32> pieceTriangles)
{
    double total = 0.0;
    for (const uint32 tri : pieceTriangles)
    {
        const Vector3F64 a = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 0]]);
        const Vector3F64 b = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 1]]);
        const Vector3F64 c = VertexPositionF64(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + 2]]);
        total += Vector3F64::Cross(b - a, c - a).Length() * 0.5;
    }
    return total;
}

uint32 FloatBits(float value)
{
    const float normalized = value == 0.0f ? 0.0f : value;
    uint32 bits = 0;
    std::memcpy(&bits, &normalized, sizeof(bits));
    return bits;
}

uint64 RotateLeft64(uint64 value, unsigned int shift)
{
    return (value << shift) | (value >> (64u - shift));
}

uint64 PlacementHash(const Vector3& p)
{
    uint64 x = static_cast<uint64>(FloatBits(p.x)) ^
        RotateLeft64(static_cast<uint64>(FloatBits(p.y)), 21) ^
        RotateLeft64(static_cast<uint64>(FloatBits(p.z)), 42);
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

Vector3 PieceCentroid(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                      std::span<const uint32> pieceTriangles)
{
    Vector3 sum;
    for (const uint32 tri : pieceTriangles)
    {
        for (uint32 corner = 0; corner < 3; ++corner)
            sum = sum + VertexPositionF32(vertices[mergedIndices[static_cast<size_t>(tri) * 3 + corner]]);
    }
    return sum / static_cast<float>(pieceTriangles.size() * 3);
}

} // namespace

ThinPieceSet FindThinPieces(std::span<const uint32> mergedIndices, std::span<const uint32> positions,
                            std::span<const uint8> groupBorderLocks, std::span<uint32> scratchPositionToLocal)
{
    ThinPieceSet result;
    const size_t triangleCount = mergedIndices.size() / 3;
    if (triangleCount == 0)
        return result;

    Vector<uint32> touchedPositions;
    touchedPositions.reserve(mergedIndices.size());
    uint32 localCount = 0;
    for (const uint32 vertex : mergedIndices)
    {
        const uint32 pos = positions[vertex];
        if (scratchPositionToLocal[pos] == kMeshClusterLODUnusedVertex)
        {
            scratchPositionToLocal[pos] = localCount++;
            touchedPositions.push_back(pos);
        }
    }

    Vector<uint32> parent(localCount);
    for (uint32 i = 0; i < localCount; ++i)
        parent[i] = i;

    for (size_t tri = 0; tri < triangleCount; ++tri)
    {
        const uint32 la = scratchPositionToLocal[positions[mergedIndices[tri * 3 + 0]]];
        const uint32 lb = scratchPositionToLocal[positions[mergedIndices[tri * 3 + 1]]];
        const uint32 lc = scratchPositionToLocal[positions[mergedIndices[tri * 3 + 2]]];
        UnionNodes(parent, la, lb);
        UnionNodes(parent, la, lc);
    }

    Vector<uint32> rootToSlot(localCount, kMeshClusterLODUnusedVertex);
    Vector<Vector<uint32>> members;
    Vector<uint8> touchesLock;
    for (uint32 tri = 0; tri < static_cast<uint32>(triangleCount); ++tri)
    {
        const uint32 p0 = positions[mergedIndices[static_cast<size_t>(tri) * 3 + 0]];
        const uint32 p1 = positions[mergedIndices[static_cast<size_t>(tri) * 3 + 1]];
        const uint32 p2 = positions[mergedIndices[static_cast<size_t>(tri) * 3 + 2]];
        const uint32 root = FindRoot(parent, scratchPositionToLocal[p0]);
        uint32 slot = rootToSlot[root];
        if (slot == kMeshClusterLODUnusedVertex)
        {
            slot = static_cast<uint32>(members.size());
            rootToSlot[root] = slot;
            members.emplace_back();
            touchesLock.push_back(0);
        }
        members[slot].push_back(tri);
        if (groupBorderLocks[p0] != 0 || groupBorderLocks[p1] != 0 || groupBorderLocks[p2] != 0)
            touchesLock[slot] = 1;
    }

    for (const uint32 pos : touchedPositions)
        scratchPositionToLocal[pos] = kMeshClusterLODUnusedVertex;

    const size_t largest = std::max<size_t>(1, static_cast<size_t>(static_cast<float>(triangleCount) * kMaxPieceShare));
    for (size_t i = 0; i < members.size(); ++i)
    {
        if (touchesLock[i] == 0 && members[i].size() <= largest)
            result.Pieces.push_back(std::move(members[i]));
        else
            result.RestTriangles.insert(result.RestTriangles.end(), members[i].begin(), members[i].end());
    }
    if (result.Pieces.size() < kMinPieces)
    {
        for (const auto& piece : result.Pieces)
            result.RestTriangles.insert(result.RestTriangles.end(), piece.begin(), piece.end());
        result.Pieces.clear();
        std::sort(result.RestTriangles.begin(), result.RestTriangles.end());
    }
    return result;
}

void SetAsideWideThinPieces(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                            std::span<const uint32> positions, ThinPieceSet& set)
{
    if (set.Pieces.empty())
        return;

    Vector<double> widths;
    widths.reserve(set.Pieces.size());
    Vector<UniquePiecePosition> points;
    for (const auto& piece : set.Pieces)
    {
        GatherUniquePiecePositions(mergedIndices, vertices, positions, piece, points);
        double radius = 0.0;
        if (ComputeTubeRadius(mergedIndices, vertices, piece, points, radius))
            widths.push_back(radius * 2.0);
        else
            widths.push_back(ComputePieceShape(mergedIndices, vertices, piece, points).Width);
    }

    Vector<double> sorted = widths;
    std::sort(sorted.begin(), sorted.end());
    const double limit = sorted[sorted.size() / 2] * kWidePieceFactor;

    Vector<Vector<uint32>> kept;
    kept.reserve(set.Pieces.size());
    for (size_t i = 0; i < set.Pieces.size(); ++i)
    {
        if (widths[i] <= limit)
            kept.push_back(std::move(set.Pieces[i]));
        else
            set.RestTriangles.insert(set.RestTriangles.end(), set.Pieces[i].begin(), set.Pieces[i].end());
    }
    if (kept.size() < kMinPieces)
    {
        for (const auto& piece : kept)
            set.RestTriangles.insert(set.RestTriangles.end(), piece.begin(), piece.end());
        kept.clear();
    }
    set.Pieces = std::move(kept);
    std::sort(set.RestTriangles.begin(), set.RestTriangles.end());
}

ThinnedPieceResult ThinClusterPieces(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                                     std::span<const uint32> positions, const ThinPieceSet& set,
                                     size_t targetTriangles, float areaScale)
{
    ThinnedPieceResult out;
    if (set.Pieces.empty())
        return out;

    Vector<std::pair<uint64, size_t>> order;
    order.reserve(set.Pieces.size());
    for (size_t i = 0; i < set.Pieces.size(); ++i)
        order.push_back({PlacementHash(PieceCentroid(mergedIndices, vertices, set.Pieces[i])), i});
    std::sort(order.begin(), order.end());

    Vector<size_t> kept;
    size_t keptTriangles = 0;
    for (const auto& [hash, idx] : order)
    {
        (void)hash;
        if (keptTriangles >= targetTriangles)
            break;
        kept.push_back(idx);
        keptTriangles += set.Pieces[idx].size();
    }

    double totalArea = 0.0;
    for (const auto& piece : set.Pieces)
        totalArea += PieceArea(mergedIndices, vertices, piece);
    double keptArea = 0.0;
    for (const size_t idx : kept)
        keptArea += PieceArea(mergedIndices, vertices, set.Pieces[idx]);
    const double clampedAreaScale = std::clamp(static_cast<double>(areaScale), 0.25, 4.0);
    const double growth = keptArea > 0.0 ? std::max(1.0, (totalArea / keptArea) * clampedAreaScale) : 1.0;

    out.Triangles.reserve(keptTriangles * 3);
    Vector<UniquePiecePosition> points;
    Vector<uint32> uniqueVertices;
    Vector<Vector3F64> movedByUniquePos;
    Vector<uint32> groupIdsByUniquePos;
    Vector<Vector3F64> outwardByUniquePos;

    for (const size_t idx : kept)
    {
        const auto& piece = set.Pieces[idx];
        GatherUniquePiecePositions(mergedIndices, vertices, positions, piece, points);

        double tubeRadius = 0.0;
        const bool isTube = ComputeTubeRadius(mergedIndices, vertices, piece, points, tubeRadius);
        PieceShape shape{};
        double widen = 1.0;
        double scale = 1.0;
        if (!isTube)
        {
            shape = ComputePieceShape(mergedIndices, vertices, piece, points);
            widen = std::min(growth, std::max(shape.Length / shape.Width, 1.0));
            scale = std::sqrt(growth / widen);
        }

        auto posSlot = [&](uint32 posId) -> size_t
        {
            auto it = std::lower_bound(points.begin(), points.end(), posId,
                                       [](const UniquePiecePosition& entry, uint32 id) { return entry.PositionId < id; });
            return static_cast<size_t>(it - points.begin());
        };

        if (isTube)
        {
            outwardByUniquePos.assign(points.size(), Vector3F64{});
            for (const uint32 tri : piece)
            {
                for (uint32 corner = 0; corner < 3; ++corner)
                {
                    const uint32 v = mergedIndices[static_cast<size_t>(tri) * 3 + corner];
                    const size_t slot = posSlot(positions[v]);
                    const auto& n = vertices[v].Normal;
                    outwardByUniquePos[slot] = outwardByUniquePos[slot] +
                        Vector3F64(static_cast<double>(n[0]), static_cast<double>(n[1]), static_cast<double>(n[2]));
                }
            }
        }

        movedByUniquePos.resize(points.size());
        groupIdsByUniquePos.resize(points.size());
        for (size_t i = 0; i < points.size(); ++i)
        {
            const Vector3F64& p = points[i].Point;
            Vector3F64 to;
            if (isTube)
            {
                const Vector3F64 dir = NormalizeOr(outwardByUniquePos[i], Vector3F64{});
                to = p + dir * (tubeRadius * (growth - 1.0));
            }
            else
            {
                const Vector3F64 d = p - shape.Center;
                to = shape.Center + (d + shape.Across * (Vector3F64::Dot(d, shape.Across) * (widen - 1.0))) * scale;
            }
            out.Error = std::max(out.Error, static_cast<float>((to - p).Length()));
            movedByUniquePos[i] = to;
            groupIdsByUniquePos[i] = out.PositionGroupCount++;
        }

        uniqueVertices.clear();
        for (const uint32 tri : piece)
        {
            for (uint32 corner = 0; corner < 3; ++corner)
                uniqueVertices.push_back(mergedIndices[static_cast<size_t>(tri) * 3 + corner]);
        }
        std::sort(uniqueVertices.begin(), uniqueVertices.end());
        uniqueVertices.erase(std::unique(uniqueVertices.begin(), uniqueVertices.end()), uniqueVertices.end());

        const uint32 baseNewVertex = static_cast<uint32>(out.NewVertices.size());
        for (const uint32 v : uniqueVertices)
        {
            const size_t slot = posSlot(positions[v]);
            const Vector3F64& moved = movedByUniquePos[slot];
            out.NewVertices.push_back({v, groupIdsByUniquePos[slot],
                                       Vector3(static_cast<float>(moved.X),
                                               static_cast<float>(moved.Y),
                                               static_cast<float>(moved.Z))});
        }

        for (const uint32 tri : piece)
        {
            for (uint32 corner = 0; corner < 3; ++corner)
            {
                const uint32 v = mergedIndices[static_cast<size_t>(tri) * 3 + corner];
                const auto it = std::lower_bound(uniqueVertices.begin(), uniqueVertices.end(), v);
                out.Triangles.push_back(baseNewVertex + static_cast<uint32>(it - uniqueVertices.begin()));
            }
        }
    }
    return out;
}

} // namespace GameEngine::ClusterLODInternal
