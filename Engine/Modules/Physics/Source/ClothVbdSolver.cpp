#include "Physics/ClothVbdSolver.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_set>

namespace GameEngine::Physics
{
namespace
{

constexpr float32 kEpsilon = 1.0e-7f;
constexpr float32 kMinBarrierRatio = 1.0e-4f;

struct Vec3Aabb
{
    Vector3 Min{};
    Vector3 Max{};

    void Expand(const Vector3& p)
    {
        Min.x = std::min(Min.x, p.x);
        Min.y = std::min(Min.y, p.y);
        Min.z = std::min(Min.z, p.z);
        Max.x = std::max(Max.x, p.x);
        Max.y = std::max(Max.y, p.y);
        Max.z = std::max(Max.z, p.z);
    }

    void Pad(float32 margin)
    {
        Min.x -= margin;
        Min.y -= margin;
        Min.z -= margin;
        Max.x += margin;
        Max.y += margin;
        Max.z += margin;
    }

    bool Overlaps(const Vec3Aabb& other) const
    {
        return Min.x <= other.Max.x && Max.x >= other.Min.x &&
               Min.y <= other.Max.y && Max.y >= other.Min.y &&
               Min.z <= other.Max.z && Max.z >= other.Min.z;
    }
};

Vec3Aabb MakePointAabb(const Vector3& p, float32 margin)
{
    Vec3Aabb box{p, p};
    box.Pad(margin);
    return box;
}

Vec3Aabb MakeTriangleAabb(const Vector3& a, const Vector3& b, const Vector3& c, float32 margin)
{
    Vec3Aabb box{a, a};
    box.Expand(b);
    box.Expand(c);
    box.Pad(margin);
    return box;
}

Vec3Aabb MakeSegmentAabb(const Vector3& a, const Vector3& b, float32 margin)
{
    Vec3Aabb box{a, a};
    box.Expand(b);
    box.Pad(margin);
    return box;
}

Vector3 Negate(const Vector3& v)
{
    return Vector3{-v.x, -v.y, -v.z};
}

void ClosestPointOnTriangle(const Vector3& p,
                            const Vector3& a,
                            const Vector3& b,
                            const Vector3& c,
                            float32& outU,
                            float32& outV,
                            float32& outW,
                            Vector3& outClosest)
{
    const Vector3 ab = b - a;
    const Vector3 ac = c - a;
    const Vector3 ap = p - a;

    const float32 d1 = Vector3::Dot(ab, ap);
    const float32 d2 = Vector3::Dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
    {
        outU = 1.0f;
        outV = 0.0f;
        outW = 0.0f;
        outClosest = a;
        return;
    }

    const Vector3 bp = p - b;
    const float32 d3 = Vector3::Dot(ab, bp);
    const float32 d4 = Vector3::Dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3)
    {
        outU = 0.0f;
        outV = 1.0f;
        outW = 0.0f;
        outClosest = b;
        return;
    }

    const float32 vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
    {
        const float32 v = d1 / std::max(d1 - d3, kEpsilon);
        outU = 1.0f - v;
        outV = v;
        outW = 0.0f;
        outClosest = a + ab * v;
        return;
    }

    const Vector3 cp = p - c;
    const float32 d5 = Vector3::Dot(ab, cp);
    const float32 d6 = Vector3::Dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6)
    {
        outU = 0.0f;
        outV = 0.0f;
        outW = 1.0f;
        outClosest = c;
        return;
    }

    const float32 vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
    {
        const float32 w = d2 / std::max(d2 - d6, kEpsilon);
        outU = 1.0f - w;
        outV = 0.0f;
        outW = w;
        outClosest = a + ac * w;
        return;
    }

    const float32 va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
    {
        const float32 w = (d4 - d3) / std::max((d4 - d3) + (d5 - d6), kEpsilon);
        outU = 0.0f;
        outV = 1.0f - w;
        outW = w;
        outClosest = Mathematics::Lerp(b, c, w);
        return;
    }

    const float32 denom = 1.0f / std::max(va + vb + vc, kEpsilon);
    const float32 v = vb * denom;
    const float32 w = vc * denom;
    const float32 u = 1.0f - v - w;
    outU = u;
    outV = v;
    outW = w;
    outClosest = a * u + b * v + c * w;
}

void ClosestPointsBetweenSegments(const Vector3& p1,
                                  const Vector3& q1,
                                  const Vector3& p2,
                                  const Vector3& q2,
                                  float32& outS,
                                  float32& outT,
                                  Vector3& outC1,
                                  Vector3& outC2)
{
    const Vector3 d1 = q1 - p1;
    const Vector3 d2 = q2 - p2;
    const Vector3 r = p1 - p2;
    const float32 a = Vector3::Dot(d1, d1);
    const float32 e = Vector3::Dot(d2, d2);
    const float32 f = Vector3::Dot(d2, r);

    float32 s = 0.0f;
    float32 t = 0.0f;

    if (a <= kEpsilon && e <= kEpsilon)
    {
        s = 0.0f;
        t = 0.0f;
    }
    else if (a <= kEpsilon)
    {
        s = 0.0f;
        t = Math::Clamp01(f / e);
    }
    else
    {
        const float32 c = Vector3::Dot(d1, r);
        if (e <= kEpsilon)
        {
            t = 0.0f;
            s = Math::Clamp01(-c / a);
        }
        else
        {
            const float32 b = Vector3::Dot(d1, d2);
            const float32 denom = a * e - b * b;
            if (std::abs(denom) > 1.0e-12f)
                s = Math::Clamp01((b * f - c * e) / denom);
            else
                s = 0.0f;

            t = (b * s + f) / e;
            if (t < 0.0f)
            {
                t = 0.0f;
                s = Math::Clamp01(-c / a);
            }
            else if (t > 1.0f)
            {
                t = 1.0f;
                s = Math::Clamp01((b - c) / a);
            }
        }
    }

    outS = s;
    outT = t;
    outC1 = p1 + d1 * s;
    outC2 = p2 + d2 * t;
}

uint64_t PackEdgeKey(uint32 a, uint32 b)
{
    const uint32 lo = std::min(a, b);
    const uint32 hi = std::max(a, b);
    return (static_cast<uint64_t>(lo) << 32u) | static_cast<uint64_t>(hi);
}

void AccumulateSpringHessian(const Vector3& dir,
                             float32 currentLength,
                             float32 restLength,
                             float32 stiffness,
                             float32 outH[3][3])
{
    if (stiffness <= 0.0f || currentLength <= kEpsilon)
        return;

    const float32 stretchTerm = std::max(0.0f, 1.0f - restLength / currentLength);
    const float32 tangentCoeff = stiffness * stretchTerm;
    const float32 normalCoeff = stiffness * (1.0f - stretchTerm);

    for (uint32 r = 0; r < 3u; ++r)
    {
        for (uint32 c = 0; c < 3u; ++c)
        {
            const float32 diag = (r == c) ? tangentCoeff : 0.0f;
            outH[r][c] += diag + normalCoeff * dir[r] * dir[c];
        }
    }
}

void AddScaledOuterProduct(float32 scale, const Vector3& v, float32 outH[3][3])
{
    for (uint32 r = 0; r < 3u; ++r)
        for (uint32 c = 0; c < 3u; ++c)
            outH[r][c] += scale * v[r] * v[c];
}

Vector3 MultiplyMatrix3x3(const float32 m[3][3], const Vector3& v)
{
    return Vector3{
        m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z,
        m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
        m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z
    };
}

} // namespace

ClothBarrierEvaluation EvaluateOffsetBarrier(float32 distance, float32 contactRadius, float32 stiffness)
{
    ClothBarrierEvaluation result{};
    if (!(contactRadius > 0.0f) || !(stiffness > 0.0f) || distance >= contactRadius)
        return result;

    const double r = static_cast<double>(contactRadius);
    const double rawT = static_cast<double>(distance) / r;
    const double t = std::max(rawT, static_cast<double>(kMinBarrierRatio));
    const double oneMinusT = 1.0 - t;
    const double logT = std::log(t);

    // phi(t)   = -(1 - t)^2 * ln(t)
    // phi'(t)  =  2(1 - t) * ln(t) - (1 - t)^2 / t
    // phi''(t) = -2 * ln(t) + 4(1 - t) / t + (1 - t)^2 / t^2
    const double phi = -oneMinusT * oneMinusT * logT;
    const double phiPrime = 2.0 * oneMinusT * logT - (oneMinusT * oneMinusT) / t;
    const double phiSecond = -2.0 * logT + (4.0 * oneMinusT) / t + (oneMinusT * oneMinusT) / (t * t);

    const double k = static_cast<double>(stiffness);
    result.Energy = static_cast<float32>(k * phi);
    result.FirstDerivative = static_cast<float32>((k / r) * phiPrime);
    result.SecondDerivative = static_cast<float32>((k / (r * r)) * phiSecond);
    return result;
}

float32 ComputeMotionBallRadius(float32 nearestDistance, float32 gamma, float32 safetyMargin)
{
    const float32 clampedGamma = std::clamp(gamma, 0.01f, 0.99f);
    const float32 clearance = std::max(nearestDistance - std::max(safetyMargin, 0.0f), 0.0f);
    return clampedGamma * clearance;
}

bool SolveSymmetric3x3(const float32 a[3][3], const float32 b[3], float32 outX[3])
{
    // Cholesky factorization A = L * L^T with progressive diagonal regularization fallback.
    float32 diagShift = 0.0f;
    for (int attempt = 0; attempt < 5; ++attempt)
    {
        float32 l[3][3]{};
        bool spd = true;
        for (int i = 0; i < 3; ++i)
        {
            for (int j = 0; j <= i; ++j)
            {
                double sum = static_cast<double>(a[i][j]);
                if (i == j)
                    sum += static_cast<double>(diagShift);
                for (int k = 0; k < j; ++k)
                    sum -= static_cast<double>(l[i][k]) * static_cast<double>(l[j][k]);

                if (i == j)
                {
                    if (!(sum > 1.0e-12))
                    {
                        spd = false;
                        break;
                    }
                    l[i][j] = static_cast<float32>(std::sqrt(sum));
                }
                else
                {
                    l[i][j] = static_cast<float32>(sum / static_cast<double>(l[j][j]));
                }
            }
            if (!spd)
                break;
        }

        if (spd)
        {
            // Forward substitution L * y = b.
            float32 y[3]{};
            for (int i = 0; i < 3; ++i)
            {
                double sum = static_cast<double>(b[i]);
                for (int k = 0; k < i; ++k)
                    sum -= static_cast<double>(l[i][k]) * static_cast<double>(y[k]);
                y[i] = static_cast<float32>(sum / static_cast<double>(l[i][i]));
            }
            // Back substitution L^T * x = y.
            for (int i = 2; i >= 0; --i)
            {
                double sum = static_cast<double>(y[i]);
                for (int k = i + 1; k < 3; ++k)
                    sum -= static_cast<double>(l[k][i]) * static_cast<double>(outX[k]);
                outX[i] = static_cast<float32>(sum / static_cast<double>(l[i][i]));
            }
            return std::isfinite(outX[0]) && std::isfinite(outX[1]) && std::isfinite(outX[2]);
        }

        diagShift = (diagShift == 0.0f) ? 1.0e-4f : diagShift * 10.0f;
    }

    outX[0] = 0.0f;
    outX[1] = 0.0f;
    outX[2] = 0.0f;
    return false;
}

ClothVbdColoring ComputeVbdGraphColoring(uint32 vertexCount,
                                         std::span<const float32> masses,
                                         std::span<const ClothVbdSpring> springs)
{
    ClothVbdColoring coloring{};
    constexpr uint32 kUncolored = std::numeric_limits<uint32>::max();
    coloring.VertexColors.assign(vertexCount, kUncolored);

    std::vector<std::vector<uint32>> adjacency(vertexCount);
    for (const ClothVbdSpring& s : springs)
    {
        if (s.VertexA >= vertexCount || s.VertexB >= vertexCount || s.VertexA == s.VertexB)
            continue;
        adjacency[s.VertexA].push_back(s.VertexB);
        adjacency[s.VertexB].push_back(s.VertexA);
    }

    // Order free vertices by descending degree (largest-first Welsh-Powell greedy coloring).
    std::vector<uint32> order;
    order.reserve(vertexCount);
    for (uint32 v = 0; v < vertexCount; ++v)
    {
        if (v < masses.size() && masses[v] > 0.0f)
            order.push_back(v);
    }
    std::sort(order.begin(), order.end(), [&adjacency](uint32 a, uint32 b) {
        if (adjacency[a].size() != adjacency[b].size())
            return adjacency[a].size() > adjacency[b].size();
        return a < b;
    });

    std::vector<uint8_t> usedColors;
    for (uint32 v : order)
    {
        usedColors.assign(usedColors.size(), 0u);
        for (uint32 neighbor : adjacency[v])
        {
            const uint32 c = coloring.VertexColors[neighbor];
            if (c != kUncolored && c < usedColors.size())
                usedColors[c] = 1u;
        }

        uint32 chosenColor = 0u;
        while (chosenColor < usedColors.size() && usedColors[chosenColor] != 0u)
            ++chosenColor;

        if (chosenColor >= usedColors.size())
            usedColors.resize(chosenColor + 1u, 0u);

        coloring.VertexColors[v] = chosenColor;
        if (chosenColor >= coloring.Batches.size())
            coloring.Batches.resize(chosenColor + 1u);
        coloring.Batches[chosenColor].push_back(v);
    }

    return coloring;
}

void DetectOffsetContactPairs(std::span<const Vector3> positions,
                              std::span<const uint32> triangleIndices,
                              float32 queryRadius,
                              std::vector<ClothContactPair>& outPairs,
                              uint32* outVertexTriangleCount,
                              uint32* outEdgeEdgeCount)
{
    outPairs.clear();
    uint32 vtCount = 0u;
    uint32 eeCount = 0u;
    if (outVertexTriangleCount)
        *outVertexTriangleCount = 0u;
    if (outEdgeEdgeCount)
        *outEdgeEdgeCount = 0u;

    const uint32 vertexCount = static_cast<uint32>(positions.size());
    const uint32 triCount = static_cast<uint32>(triangleIndices.size() / 3u);
    if (vertexCount == 0u || triCount == 0u || !(queryRadius > 0.0f))
        return;

    const float32 queryRadiusSq = queryRadius * queryRadius;
    const float32 halfPad = queryRadius * 0.5f;

    // 1. Vertex-Triangle proximity detection (skipping triangles incident to the vertex).
    std::vector<Vec3Aabb> triBoxes(triCount);
    for (uint32 t = 0; t < triCount; ++t)
    {
        const uint32 i0 = triangleIndices[t * 3u + 0u];
        const uint32 i1 = triangleIndices[t * 3u + 1u];
        const uint32 i2 = triangleIndices[t * 3u + 2u];
        if (i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount)
            continue;
        triBoxes[t] = MakeTriangleAabb(positions[i0], positions[i1], positions[i2], halfPad);
    }

    for (uint32 v = 0; v < vertexCount; ++v)
    {
        const Vector3& p = positions[v];
        const Vec3Aabb pBox = MakePointAabb(p, halfPad);
        for (uint32 t = 0; t < triCount; ++t)
        {
            const uint32 i0 = triangleIndices[t * 3u + 0u];
            const uint32 i1 = triangleIndices[t * 3u + 1u];
            const uint32 i2 = triangleIndices[t * 3u + 2u];
            if (i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount)
                continue;
            if (v == i0 || v == i1 || v == i2)
                continue;
            if (!pBox.Overlaps(triBoxes[t]))
                continue;

            float32 u = 0.0f;
            float32 bv = 0.0f;
            float32 w = 0.0f;
            Vector3 closest{};
            ClosestPointOnTriangle(p, positions[i0], positions[i1], positions[i2], u, bv, w, closest);
            const Vector3 diff = p - closest;
            const float32 distSq = diff.LengthSquared();
            if (distSq >= queryRadiusSq)
                continue;

            const float32 dist = std::sqrt(std::max(distSq, 0.0f));
            Vector3 triNormal = Vector3::Cross(positions[i1] - positions[i0], positions[i2] - positions[i0])
                                    .NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
            const Vector3 normal = (dist > kEpsilon) ? (diff * (1.0f / dist)) : triNormal;

            ClothContactPair pair{};
            pair.Kind = ClothContactKind::VertexTriangle;
            pair.Indices[0] = v;
            pair.Indices[1] = i0;
            pair.Indices[2] = i1;
            pair.Indices[3] = i2;
            pair.Weights[0] = 1.0f;
            pair.Weights[1] = -u;
            pair.Weights[2] = -bv;
            pair.Weights[3] = -w;
            pair.Normal = normal;
            pair.Distance = dist;
            outPairs.push_back(pair);
            ++vtCount;
        }
    }

    // 2. Build unique edge list for Edge-Edge proximity detection.
    struct UniqueEdge
    {
        uint32 A = 0u;
        uint32 B = 0u;
        Vec3Aabb Box{};
    };
    std::vector<UniqueEdge> edges;
    std::unordered_set<uint64_t> seenEdges;
    seenEdges.reserve(static_cast<size_t>(triCount) * 3u);

    auto pushEdge = [&](uint32 a, uint32 b) {
        if (a >= vertexCount || b >= vertexCount || a == b)
            return;
        const uint64_t key = PackEdgeKey(a, b);
        if (seenEdges.insert(key).second)
        {
            const uint32 lo = std::min(a, b);
            const uint32 hi = std::max(a, b);
            edges.push_back(UniqueEdge{lo, hi, MakeSegmentAabb(positions[lo], positions[hi], halfPad)});
        }
    };

    for (uint32 t = 0; t < triCount; ++t)
    {
        const uint32 i0 = triangleIndices[t * 3u + 0u];
        const uint32 i1 = triangleIndices[t * 3u + 1u];
        const uint32 i2 = triangleIndices[t * 3u + 2u];
        pushEdge(i0, i1);
        pushEdge(i1, i2);
        pushEdge(i2, i0);
    }

    for (size_t i = 0; i < edges.size(); ++i)
    {
        const UniqueEdge& e0 = edges[i];
        for (size_t j = i + 1u; j < edges.size(); ++j)
        {
            const UniqueEdge& e1 = edges[j];
            if (e0.A == e1.A || e0.A == e1.B || e0.B == e1.A || e0.B == e1.B)
                continue;
            if (!e0.Box.Overlaps(e1.Box))
                continue;

            float32 s = 0.0f;
            float32 t = 0.0f;
            Vector3 c0{};
            Vector3 c1{};
            ClosestPointsBetweenSegments(positions[e0.A], positions[e0.B],
                                         positions[e1.A], positions[e1.B],
                                         s, t, c0, c1);
            const Vector3 diff = c0 - c1;
            const float32 distSq = diff.LengthSquared();
            if (distSq >= queryRadiusSq)
                continue;

            const float32 dist = std::sqrt(std::max(distSq, 0.0f));
            const Vector3 fallbackNormal = Vector3::Cross(positions[e0.B] - positions[e0.A],
                                                          positions[e1.B] - positions[e1.A])
                                               .NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
            const Vector3 normal = (dist > kEpsilon) ? (diff * (1.0f / dist)) : fallbackNormal;

            ClothContactPair pair{};
            pair.Kind = ClothContactKind::EdgeEdge;
            pair.Indices[0] = e0.A;
            pair.Indices[1] = e0.B;
            pair.Indices[2] = e1.A;
            pair.Indices[3] = e1.B;
            pair.Weights[0] = 1.0f - s;
            pair.Weights[1] = s;
            pair.Weights[2] = -(1.0f - t);
            pair.Weights[3] = -t;
            pair.Normal = normal;
            pair.Distance = dist;
            outPairs.push_back(pair);
            ++eeCount;
        }
    }

    if (outVertexTriangleCount)
        *outVertexTriangleCount = vtCount;
    if (outEdgeEdgeCount)
        *outEdgeEdgeCount = eeCount;
}

void ClothVbdSolver::InitializeGrid(const ClothVbdSettings& settings, const Vector3& origin)
{
    m_Settings = settings;
    const uint32 cols = std::max(settings.Cols, 2u);
    const uint32 rows = std::max(settings.Rows, 2u);
    const float32 width = std::max(settings.Width, 1.0e-3f);
    const float32 height = std::max(settings.Height, 1.0e-3f);
    const uint32 vertexCount = cols * rows;
    const float32 vertexMass = std::max(settings.TotalMass, 1.0e-4f) / static_cast<float32>(vertexCount);

    std::vector<Vector3> positions(vertexCount);
    std::vector<float32> masses(vertexCount, vertexMass);
    std::vector<uint32> indices;
    indices.reserve(static_cast<size_t>(cols - 1u) * static_cast<size_t>(rows - 1u) * 6u);

    const float32 dx = width / static_cast<float32>(cols - 1u);
    const float32 dy = height / static_cast<float32>(rows - 1u);
    for (uint32 r = 0; r < rows; ++r)
    {
        for (uint32 c = 0; c < cols; ++c)
        {
            const uint32 idx = r * cols + c;
            positions[idx] = origin + Vector3{static_cast<float32>(c) * dx, -static_cast<float32>(r) * dy, 0.0f};
        }
    }

    for (uint32 r = 0; r + 1u < rows; ++r)
    {
        for (uint32 c = 0; c + 1u < cols; ++c)
        {
            const uint32 i00 = r * cols + c;
            const uint32 i10 = r * cols + (c + 1u);
            const uint32 i01 = (r + 1u) * cols + c;
            const uint32 i11 = (r + 1u) * cols + (c + 1u);

            indices.push_back(i00);
            indices.push_back(i10);
            indices.push_back(i11);
            indices.push_back(i00);
            indices.push_back(i11);
            indices.push_back(i01);
        }
    }

    InitializeCustomMesh(positions, indices, masses, settings);

    // Add explicit bending springs across grid diagonals/2-hop neighbors for crisp fabric response.
    for (uint32 r = 0; r < rows; ++r)
    {
        for (uint32 c = 0; c < cols; ++c)
        {
            const uint32 idx = r * cols + c;
            if (c + 2u < cols)
            {
                const float32 len = (m_Positions[idx + 2u] - m_Positions[idx]).Length();
                if (len > kEpsilon)
                    m_Springs.push_back(ClothVbdSpring{idx, idx + 2u, len, std::max(m_Settings.BendStiffness, 0.0f)});
            }
            if (r + 2u < rows)
            {
                const float32 len = (m_Positions[idx + 2u * cols] - m_Positions[idx]).Length();
                if (len > kEpsilon)
                    m_Springs.push_back(ClothVbdSpring{idx, idx + 2u * cols, len, std::max(m_Settings.BendStiffness, 0.0f)});
            }
        }
    }

    RebuildTopologyAndColoring();
}

void ClothVbdSolver::InitializeCustomMesh(std::span<const Vector3> positions,
                                          std::span<const uint32> triangleIndices,
                                          std::span<const float32> masses,
                                          const ClothVbdSettings& settings)
{
    m_Settings = settings;
    const uint32 vertexCount = static_cast<uint32>(positions.size());
    m_Positions.assign(positions.begin(), positions.end());
    m_PrevPositions = m_Positions;
    m_Velocities.assign(vertexCount, Vector3{});
    m_Normals.assign(vertexCount, Vector3{0.0f, 0.0f, 1.0f});
    m_Indices.assign(triangleIndices.begin(), triangleIndices.end());

    const float32 defaultMass = (vertexCount > 0u)
                                    ? std::max(settings.TotalMass, 1.0e-4f) / static_cast<float32>(vertexCount)
                                    : 1.0f;
    m_Masses.assign(vertexCount, defaultMass);
    m_RestMasses.assign(vertexCount, defaultMass);
    for (uint32 i = 0; i < vertexCount && i < static_cast<uint32>(masses.size()); ++i)
    {
        m_Masses[i] = std::max(masses[i], 0.0f);
        m_RestMasses[i] = (masses[i] > 0.0f) ? masses[i] : defaultMass;
    }

    m_Springs.clear();
    m_ActiveContacts.clear();
    m_MotionBallRadii.assign(vertexCount, std::numeric_limits<float32>::max());
    m_LastTelemetry = ClothVbdTelemetry{};

    // Extract unique structural/shear edges from triangle soup and dihedral bending pairs.
    struct EdgeTriangle
    {
        uint32 OppVertex = 0u;
        uint32 TriCount = 0u;
    };
    std::unordered_set<uint64_t> addedEdges;
    std::vector<std::pair<uint64_t, EdgeTriangle>> edgeRecords;
    edgeRecords.reserve(m_Indices.size());

    auto addUniqueEdge = [&](uint32 a, uint32 b, float32 stiffness) {
        if (a >= vertexCount || b >= vertexCount || a == b)
            return;
        const uint64_t key = PackEdgeKey(a, b);
        if (!addedEdges.insert(key).second)
            return;
        const float32 len = (m_Positions[b] - m_Positions[a]).Length();
        if (len > kEpsilon)
            m_Springs.push_back(ClothVbdSpring{a, b, len, std::max(stiffness, 0.0f)});
    };

    const uint32 triCount = static_cast<uint32>(m_Indices.size() / 3u);
    for (uint32 t = 0; t < triCount; ++t)
    {
        const uint32 i0 = m_Indices[t * 3u + 0u];
        const uint32 i1 = m_Indices[t * 3u + 1u];
        const uint32 i2 = m_Indices[t * 3u + 2u];
        addUniqueEdge(i0, i1, settings.StretchStiffness);
        addUniqueEdge(i1, i2, settings.StretchStiffness);
        addUniqueEdge(i2, i0, settings.ShearStiffness);

        const uint32 edges[3][3] = {{i0, i1, i2}, {i1, i2, i0}, {i2, i0, i1}};
        for (int e = 0; e < 3; ++e)
        {
            const uint64_t key = PackEdgeKey(edges[e][0], edges[e][1]);
            bool found = false;
            for (auto& rec : edgeRecords)
            {
                if (rec.first == key)
                {
                    if (rec.second.TriCount == 1u)
                        addUniqueEdge(rec.second.OppVertex, edges[e][2], settings.BendStiffness);
                    ++rec.second.TriCount;
                    found = true;
                    break;
                }
            }
            if (!found)
                edgeRecords.emplace_back(key, EdgeTriangle{edges[e][2], 1u});
        }
    }

    RebuildTopologyAndColoring();
    RecomputeNormals();
}

void ClothVbdSolver::SetSettings(const ClothVbdSettings& settings)
{
    m_Settings = settings;
}

void ClothVbdSolver::RebuildTopologyAndColoring()
{
    const uint32 vertexCount = static_cast<uint32>(m_Positions.size());
    m_VertexSprings.assign(vertexCount, {});
    for (uint32 s = 0; s < static_cast<uint32>(m_Springs.size()); ++s)
    {
        const ClothVbdSpring& sp = m_Springs[s];
        if (sp.VertexA < vertexCount)
            m_VertexSprings[sp.VertexA].push_back(s);
        if (sp.VertexB < vertexCount)
            m_VertexSprings[sp.VertexB].push_back(s);
    }

    m_Coloring = ComputeVbdGraphColoring(vertexCount, m_Masses, m_Springs);
    m_LastTelemetry.ColorBatchCount = static_cast<uint32>(m_Coloring.Batches.size());
}

void ClothVbdSolver::PinVertex(uint32 index, bool pinned)
{
    if (index >= m_Masses.size())
        return;
    m_Masses[index] = pinned ? 0.0f : m_RestMasses[index];
    if (pinned)
        m_Velocities[index] = Vector3{};
    m_Coloring = ComputeVbdGraphColoring(static_cast<uint32>(m_Positions.size()), m_Masses, m_Springs);
    m_LastTelemetry.ColorBatchCount = static_cast<uint32>(m_Coloring.Batches.size());
}

void ClothVbdSolver::SetVertexPosition(uint32 index, const Vector3& position, bool clearVelocity)
{
    if (index >= m_Positions.size())
        return;
    m_Positions[index] = position;
    m_PrevPositions[index] = position;
    if (clearVelocity)
        m_Velocities[index] = Vector3{};
}

bool ClothVbdSolver::IsVertexPinned(uint32 index) const
{
    return index < m_Masses.size() && m_Masses[index] <= 0.0f;
}

float32 ClothVbdSolver::ComputeTotalEnergy(float32 substepDt, const Vector3& gravity) const
{
    const float32 h = std::max(substepDt, 1.0e-5f);
    const float32 invH2 = 1.0f / (h * h);
    double total = 0.0;

    for (uint32 i = 0; i < static_cast<uint32>(m_Positions.size()); ++i)
    {
        if (m_Masses[i] <= 0.0f)
            continue;
        const Vector3 target = m_PrevPositions[i] + m_Velocities[i] * h + gravity * (h * h);
        const Vector3 delta = m_Positions[i] - target;
        total += 0.5 * static_cast<double>(m_Masses[i] * invH2) * static_cast<double>(delta.LengthSquared());
    }

    for (const ClothVbdSpring& s : m_Springs)
    {
        const float32 len = (m_Positions[s.VertexB] - m_Positions[s.VertexA]).Length();
        const float32 stretch = len - s.RestLength;
        total += 0.5 * static_cast<double>(s.Stiffness) * static_cast<double>(stretch * stretch);
    }

    if (m_Settings.EnableGeometricContact && m_Settings.ContactRadius > 0.0f)
    {
        for (const ClothContactPair& c : m_ActiveContacts)
        {
            const ClothBarrierEvaluation eval =
                EvaluateOffsetBarrier(c.Distance, m_Settings.ContactRadius, m_Settings.ContactStiffness);
            total += static_cast<double>(eval.Energy);
        }
    }

    return static_cast<float32>(total);
}

float32 ClothVbdSolver::EvaluateContactDistance(const ClothContactPair& contact,
                                                 std::span<const Vector3> stepStartPositions,
                                                 uint32 overrideVertex,
                                                 const Vector3& overridePos) const
{
    float32 dist = contact.Distance;
    for (int k = 0; k < 4; ++k)
    {
        const uint32 v = contact.Indices[k];
        if (v >= m_Positions.size() || v >= stepStartPositions.size())
            continue;
        const Vector3& p = (v == overrideVertex) ? overridePos : m_Positions[v];
        dist += contact.Weights[k] * Vector3::Dot(contact.Normal, p - stepStartPositions[v]);
    }
    return dist;
}

float32 ClothVbdSolver::ComputeSubstepEnergy(std::span<const Vector3> stepStartPositions,
                                             std::span<const Vector3> inertiaTargets,
                                             float32 substepDt) const
{
    const float32 h = std::max(substepDt, 1.0e-5f);
    const float32 invH2 = 1.0f / (h * h);
    const float32 dampScale = std::max(m_Settings.RayleighDamping, 0.0f) / h;
    double total = 0.0;

    for (uint32 i = 0; i < static_cast<uint32>(m_Positions.size()); ++i)
    {
        if (m_Masses[i] <= 0.0f)
            continue;
        const Vector3 delta = m_Positions[i] - inertiaTargets[i];
        total += 0.5 * static_cast<double>(m_Masses[i] * invH2) * static_cast<double>(delta.LengthSquared());
    }

    for (const ClothVbdSpring& s : m_Springs)
    {
        const float32 len = (m_Positions[s.VertexB] - m_Positions[s.VertexA]).Length();
        const float32 stretch = len - s.RestLength;
        total += 0.5 * static_cast<double>(s.Stiffness) * static_cast<double>(stretch * stretch);

        // Exact symmetric lagged Rayleigh damping energy matching AccumulateVertexSystem.
        if (dampScale > 0.0f)
        {
            const Vector3 restDiff = stepStartPositions[s.VertexA] - stepStartPositions[s.VertexB];
            const float32 restLen = restDiff.Length();
            if (restLen > kEpsilon)
            {
                const Vector3 dir = restDiff * (1.0f / restLen);
                float32 hSpring[3][3]{};
                AccumulateSpringHessian(dir, restLen, s.RestLength, s.Stiffness, hSpring);
                const Vector3 relDisp = (m_Positions[s.VertexA] - stepStartPositions[s.VertexA]) -
                                        (m_Positions[s.VertexB] - stepStartPositions[s.VertexB]);
                const Vector3 hv = MultiplyMatrix3x3(hSpring, relDisp);
                total += 0.5 * static_cast<double>(dampScale) * static_cast<double>(Vector3::Dot(relDisp, hv));
            }
        }
    }

    if (m_Settings.EnableGeometricContact && m_Settings.ContactRadius > 0.0f)
    {
        constexpr uint32 kNoVertex = std::numeric_limits<uint32>::max();
        for (const ClothContactPair& c : m_ActiveContacts)
        {
            const float32 updatedDist = EvaluateContactDistance(c, stepStartPositions, kNoVertex, Vector3{});
            const ClothBarrierEvaluation eval =
                EvaluateOffsetBarrier(updatedDist, m_Settings.ContactRadius, m_Settings.ContactStiffness);
            total += static_cast<double>(eval.Energy);
        }
    }

    return static_cast<float32>(total);
}

float32 ClothVbdSolver::ComputeLocalVertexEnergy(uint32 vertexIndex,
                                                 const Vector3& candidatePos,
                                                 const Vector3& inertiaTarget,
                                                 std::span<const Vector3> stepStartPositions,
                                                 float32 substepDt) const
{
    const float32 h = std::max(substepDt, 1.0e-5f);
    const float32 invH2 = 1.0f / (h * h);
    const float32 mass = m_Masses[vertexIndex];
    const Vector3 dInertia = candidatePos - inertiaTarget;
    double energy = 0.5 * static_cast<double>(mass * invH2) * static_cast<double>(dInertia.LengthSquared());

    const float32 dampScale = std::max(m_Settings.RayleighDamping, 0.0f) / h;

    for (uint32 sIdx : m_VertexSprings[vertexIndex])
    {
        const ClothVbdSpring& s = m_Springs[sIdx];
        const uint32 other = (s.VertexA == vertexIndex) ? s.VertexB : s.VertexA;
        const Vector3 diff = candidatePos - m_Positions[other];
        const float32 len = diff.Length();
        const float32 stretch = len - s.RestLength;
        energy += 0.5 * static_cast<double>(s.Stiffness) * static_cast<double>(stretch * stretch);

        if (dampScale > 0.0f)
        {
            // Symmetric lagged Rayleigh quadratic energy evaluated at fixed step-start spring geometry.
            const Vector3 restDiff = stepStartPositions[vertexIndex] - stepStartPositions[other];
            const float32 restLen = restDiff.Length();
            if (restLen > kEpsilon)
            {
                const Vector3 dir = restDiff * (1.0f / restLen);
                float32 hSpring[3][3]{};
                AccumulateSpringHessian(dir, restLen, s.RestLength, s.Stiffness, hSpring);
                const Vector3 relDisp = (candidatePos - stepStartPositions[vertexIndex]) -
                                        (m_Positions[other] - stepStartPositions[other]);
                const Vector3 hv = MultiplyMatrix3x3(hSpring, relDisp);
                energy += 0.5 * static_cast<double>(dampScale) * static_cast<double>(Vector3::Dot(relDisp, hv));
            }
        }
    }

    if (m_Settings.EnableGeometricContact && m_Settings.ContactRadius > 0.0f && vertexIndex < m_VertexContacts.size())
    {
        for (uint32 cIdx : m_VertexContacts[vertexIndex])
        {
            const ClothContactPair& c = m_ActiveContacts[cIdx];
            const float32 updatedDist = EvaluateContactDistance(c, stepStartPositions, vertexIndex, candidatePos);
            const ClothBarrierEvaluation eval =
                EvaluateOffsetBarrier(updatedDist, m_Settings.ContactRadius, m_Settings.ContactStiffness);
            energy += static_cast<double>(eval.Energy);
        }
    }

    return static_cast<float32>(energy);
}

void ClothVbdSolver::AccumulateVertexSystem(uint32 vertexIndex,
                                            const Vector3& inertiaTarget,
                                            std::span<const Vector3> stepStartPositions,
                                            float32 substepDt,
                                            float32 outHessian[3][3],
                                            float32 outGradient[3]) const
{
    const float32 h = std::max(substepDt, 1.0e-5f);
    const float32 invH2 = 1.0f / (h * h);
    const float32 mass = m_Masses[vertexIndex];
    const float32 inertiaWeight = mass * invH2;

    const Vector3& x = m_Positions[vertexIndex];
    const Vector3 gInertia = (x - inertiaTarget) * inertiaWeight;

    outGradient[0] = gInertia.x;
    outGradient[1] = gInertia.y;
    outGradient[2] = gInertia.z;

    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            outHessian[r][c] = (r == c) ? (inertiaWeight + m_Settings.HessianRegularization) : 0.0f;

    const float32 dampScale = std::max(m_Settings.RayleighDamping, 0.0f) / h;

    for (uint32 sIdx : m_VertexSprings[vertexIndex])
    {
        const ClothVbdSpring& s = m_Springs[sIdx];
        const uint32 other = (s.VertexA == vertexIndex) ? s.VertexB : s.VertexA;
        const Vector3 diff = x - m_Positions[other];
        const float32 len = diff.Length();
        if (len > kEpsilon)
        {
            const Vector3 dir = diff * (1.0f / len);
            const float32 stretch = len - s.RestLength;
            const Vector3 gSpring = dir * (s.Stiffness * stretch);
            outGradient[0] += gSpring.x;
            outGradient[1] += gSpring.y;
            outGradient[2] += gSpring.z;
            AccumulateSpringHessian(dir, len, s.RestLength, s.Stiffness, outHessian);
        }

        // Symmetric lagged Rayleigh damping contribution matching ComputeSubstepEnergy.
        if (dampScale > 0.0f)
        {
            const Vector3 restDiff = stepStartPositions[vertexIndex] - stepStartPositions[other];
            const float32 restLen = restDiff.Length();
            if (restLen > kEpsilon)
            {
                const Vector3 dir = restDiff * (1.0f / restLen);
                float32 hSpring[3][3]{};
                AccumulateSpringHessian(dir, restLen, s.RestLength, s.Stiffness, hSpring);
                const Vector3 relDisp = (x - stepStartPositions[vertexIndex]) -
                                        (m_Positions[other] - stepStartPositions[other]);
                const Vector3 gDamp = MultiplyMatrix3x3(hSpring, relDisp) * dampScale;
                outGradient[0] += gDamp.x;
                outGradient[1] += gDamp.y;
                outGradient[2] += gDamp.z;
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        outHessian[r][c] += dampScale * hSpring[r][c];
            }
        }
    }

    if (m_Settings.EnableGeometricContact && m_Settings.ContactRadius > 0.0f && vertexIndex < m_VertexContacts.size())
    {
        constexpr uint32 kNoVertex = std::numeric_limits<uint32>::max();
        for (uint32 cIdx : m_VertexContacts[vertexIndex])
        {
            const ClothContactPair& c = m_ActiveContacts[cIdx];
            const float32 updatedDist = EvaluateContactDistance(c, stepStartPositions, kNoVertex, Vector3{});
            const ClothBarrierEvaluation eval =
                EvaluateOffsetBarrier(updatedDist, m_Settings.ContactRadius, m_Settings.ContactStiffness);
            if (!(eval.SecondDerivative > 0.0f) && !(std::abs(eval.FirstDerivative) > 0.0f))
                continue;

            float32 weight = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                if (c.Indices[k] == vertexIndex)
                {
                    weight = c.Weights[k];
                    break;
                }
            }
            if (std::abs(weight) <= kEpsilon)
                continue;

            const Vector3 gBarrier = c.Normal * (weight * eval.FirstDerivative);
            outGradient[0] += gBarrier.x;
            outGradient[1] += gBarrier.y;
            outGradient[2] += gBarrier.z;
            AddScaledOuterProduct(weight * weight * eval.SecondDerivative, c.Normal, outHessian);
        }
    }
}

void ClothVbdSolver::Step(float32 deltaTime, const Vector3& gravity, const Vector3& externalAcceleration)
{
    const uint32 vertexCount = static_cast<uint32>(m_Positions.size());
    if (vertexCount == 0u || !(deltaTime > 0.0f))
        return;

    const uint32 substeps = std::max(m_Settings.Substeps, 1u);
    const uint32 iterations = std::max(m_Settings.IterationsPerSubstep, 1u);
    const float32 h = deltaTime / static_cast<float32>(substeps);
    const Vector3 totalAccel = gravity + externalAcceleration;

    m_LastTelemetry = ClothVbdTelemetry{};
    m_LastTelemetry.ColorBatchCount = static_cast<uint32>(m_Coloring.Batches.size());
    m_LastTelemetry.MinContactDistance = std::numeric_limits<float32>::max();
    m_LastTelemetry.MinMotionBallRadius = std::numeric_limits<float32>::max();

    std::vector<Vector3> stepStartPositions(vertexCount);
    std::vector<Vector3> inertiaTargets(vertexCount);

    for (uint32 substep = 0; substep < substeps; ++substep)
    {
        for (uint32 i = 0; i < vertexCount; ++i)
        {
            stepStartPositions[i] = m_Positions[i];
            m_PrevPositions[i] = m_Positions[i];
            if (m_Masses[i] > 0.0f)
                inertiaTargets[i] = m_Positions[i] + m_Velocities[i] * h + totalAccel * (h * h);
            else
                inertiaTargets[i] = m_Positions[i];
        }

        // Detect offset geometric contact pairs and assign conservative motion ball radii.
        m_ActiveContacts.clear();
        m_VertexContacts.assign(vertexCount, {});
        m_MotionBallRadii.assign(vertexCount, std::numeric_limits<float32>::max());
        uint32 vtCount = 0u;
        uint32 eeCount = 0u;
        if (m_Settings.EnableGeometricContact && m_Settings.ContactRadius > 0.0f)
        {
            const float32 queryRadius = m_Settings.ContactRadius * 2.5f;
            DetectOffsetContactPairs(m_Positions, m_Indices, queryRadius, m_ActiveContacts, &vtCount, &eeCount);

            std::vector<float32> nearestDist(vertexCount, std::numeric_limits<float32>::max());
            uint32 activeBarriers = 0u;
            for (uint32 cIdx = 0; cIdx < static_cast<uint32>(m_ActiveContacts.size()); ++cIdx)
            {
                const ClothContactPair& pair = m_ActiveContacts[cIdx];
                if (pair.Distance < m_Settings.ContactRadius)
                    ++activeBarriers;
                if (pair.Distance < m_LastTelemetry.MinContactDistance)
                    m_LastTelemetry.MinContactDistance = pair.Distance;

                for (int k = 0; k < 4; ++k)
                {
                    const uint32 v = pair.Indices[k];
                    if (v < vertexCount)
                    {
                        m_VertexContacts[v].push_back(cIdx);
                        nearestDist[v] = std::min(nearestDist[v], pair.Distance);
                    }
                }
            }

            for (uint32 v = 0; v < vertexCount; ++v)
            {
                if (nearestDist[v] < std::numeric_limits<float32>::max())
                {
                    m_MotionBallRadii[v] = ComputeMotionBallRadius(
                        nearestDist[v], m_Settings.MotionBallGamma, m_Settings.ContactSafetyMargin);
                    m_LastTelemetry.MinMotionBallRadius =
                        std::min(m_LastTelemetry.MinMotionBallRadius, m_MotionBallRadii[v]);
                }
            }

            m_LastTelemetry.VertexTriangleContactCount = vtCount;
            m_LastTelemetry.EdgeEdgeContactCount = eeCount;
            m_LastTelemetry.ActiveBarrierCount = activeBarriers;
        }

        // Warm-start free vertices toward the inertial target clamped inside motion balls.
        for (uint32 i = 0; i < vertexCount; ++i)
        {
            if (m_Masses[i] <= 0.0f)
                continue;
            const Vector3 delta = inertiaTargets[i] - stepStartPositions[i];
            const float32 dist = delta.Length();
            const float32 maxStep = m_MotionBallRadii[i];
            if (dist > maxStep && dist > kEpsilon)
                m_Positions[i] = stepStartPositions[i] + delta * (maxStep / dist);
            else
                m_Positions[i] = inertiaTargets[i];
        }

        if (substep + 1u == substeps)
            m_LastTelemetry.InitialEnergy = ComputeSubstepEnergy(stepStartPositions, inertiaTargets, h);

        // Vertex Block Descent sweeps over conflict-free graph-colored batches.
        for (uint32 iter = 0; iter < iterations; ++iter)
        {
            ++m_LastTelemetry.TotalIterations;
            for (const std::vector<uint32>& batch : m_Coloring.Batches)
            {
                for (uint32 v : batch)
                {
                    if (m_Masses[v] <= 0.0f)
                        continue;

                    float32 hessian[3][3]{};
                    float32 gradient[3]{};
                    AccumulateVertexSystem(v, inertiaTargets[v], stepStartPositions, h, hessian, gradient);

                    const float32 negGrad[3] = {-gradient[0], -gradient[1], -gradient[2]};
                    float32 stepArr[3]{};
                    if (!SolveSymmetric3x3(hessian, negGrad, stepArr))
                        continue;

                    Vector3 stepDir{stepArr[0], stepArr[1], stepArr[2]};
                    // Guarantee descent direction relative to current gradient.
                    const Vector3 gradVec{gradient[0], gradient[1], gradient[2]};
                    if (Vector3::Dot(stepDir, gradVec) >= 0.0f)
                        stepDir = Negate(gradVec) * (1.0f / std::max(hessian[0][0] + hessian[1][1] + hessian[2][2], 1.0f));

                    // Enforce conservative motion ball relative to substep start position.
                    const Vector3 currentPos = m_Positions[v];
                    Vector3 targetPos = currentPos + stepDir;
                    const float32 ballRadius = m_MotionBallRadii[v];
                    if (ballRadius < std::numeric_limits<float32>::max())
                    {
                        const Vector3 fromStart = targetPos - stepStartPositions[v];
                        const float32 fromStartLen = fromStart.Length();
                        if (fromStartLen > ballRadius && fromStartLen > kEpsilon)
                        {
                            targetPos = stepStartPositions[v] + fromStart * (ballRadius / fromStartLen);
                            stepDir = targetPos - currentPos;
                        }
                    }

                    // Energy-checked backtracking line search.
                    const float32 baseEnergy =
                        ComputeLocalVertexEnergy(v, currentPos, inertiaTargets[v], stepStartPositions, h);
                    float32 alpha = 1.0f;
                    bool accepted = false;
                    for (uint32 bt = 0; bt <= m_Settings.MaxBacktrackSteps; ++bt)
                    {
                        const Vector3 candidate = currentPos + stepDir * alpha;
                        const float32 candidateEnergy =
                            ComputeLocalVertexEnergy(v, candidate, inertiaTargets[v], stepStartPositions, h);
                        if (candidateEnergy <= baseEnergy + m_Settings.BacktrackEnergyTolerance)
                        {
                            m_Positions[v] = candidate;
                            accepted = true;
                            if (bt > 0u)
                                ++m_LastTelemetry.BacktrackCount;
                            break;
                        }
                        alpha *= 0.5f;
                    }
                    if (!accepted)
                        ++m_LastTelemetry.BacktrackCount;
                }
            }
        }

        // Update implicit-Euler velocities from the accepted substep positions.
        if (substep + 1u == substeps)
            m_LastTelemetry.FinalEnergy = ComputeSubstepEnergy(stepStartPositions, inertiaTargets, h);

        const float32 invH = 1.0f / h;
        for (uint32 i = 0; i < vertexCount; ++i)
        {
            if (m_Masses[i] > 0.0f)
                m_Velocities[i] = (m_Positions[i] - stepStartPositions[i]) * invH;
            else
                m_Velocities[i] = Vector3{};
        }
    }

    if (m_LastTelemetry.MinContactDistance == std::numeric_limits<float32>::max())
        m_LastTelemetry.MinContactDistance = 0.0f;
    if (m_LastTelemetry.MinMotionBallRadius == std::numeric_limits<float32>::max())
        m_LastTelemetry.MinMotionBallRadius = 0.0f;

    RecomputeNormals();
}

void ClothVbdSolver::RecomputeNormals()
{
    std::fill(m_Normals.begin(), m_Normals.end(), Vector3{0.0f, 0.0f, 0.0f});
    const uint32 vertexCount = static_cast<uint32>(m_Positions.size());
    for (size_t i = 0; i + 2u < m_Indices.size(); i += 3u)
    {
        const uint32 i0 = m_Indices[i + 0u];
        const uint32 i1 = m_Indices[i + 1u];
        const uint32 i2 = m_Indices[i + 2u];
        if (i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount)
            continue;
        const Vector3 fn = Vector3::Cross(m_Positions[i1] - m_Positions[i0], m_Positions[i2] - m_Positions[i0]);
        m_Normals[i0] = m_Normals[i0] + fn;
        m_Normals[i1] = m_Normals[i1] + fn;
        m_Normals[i2] = m_Normals[i2] + fn;
    }
    for (Vector3& n : m_Normals)
        n = n.NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
}

} // namespace GameEngine::Physics
