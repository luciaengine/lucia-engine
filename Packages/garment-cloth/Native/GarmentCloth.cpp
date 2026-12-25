#include "GarmentCloth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace GameEngine::GarmentCloth
{
namespace
{

constexpr float kFloatEpsilon = 1.0e-7f;
constexpr double kPi = 3.14159265358979323846;

// -----------------------------------------------------------------------------
// Exact-sign floating-point expansion arithmetic (Shewchuk-style, portable IEEE 754)
// -----------------------------------------------------------------------------

struct TwoVal
{
    double Hi = 0.0;
    double Lo = 0.0;
};

inline TwoVal TwoSum(double a, double b)
{
    const double x = a + b;
    const double bVirtual = x - a;
    const double aVirtual = x - bVirtual;
    const double bRound = b - bVirtual;
    const double aRound = a - aVirtual;
    return TwoVal{x, aRound + bRound};
}

inline TwoVal TwoDiff(double a, double b)
{
    const double x = a - b;
    const double bVirtual = a - x;
    const double aVirtual = x + bVirtual;
    const double bRound = bVirtual - b;
    const double aRound = a - aVirtual;
    return TwoVal{x, aRound + bRound};
}

inline TwoVal TwoProd(double a, double b)
{
    const double x = a * b;
    const double y = std::fma(a, b, -x);
    return TwoVal{x, y};
}

inline void GrowExpansion(std::vector<double>& e, double b)
{
    double q = b;
    for (double& ei : e)
    {
        const TwoVal s = TwoSum(q, ei);
        q = s.Hi;
        ei = s.Lo;
    }
    if (q != 0.0)
        e.push_back(q);
}

inline std::vector<double> ExpansionSum(const std::vector<double>& a, const std::vector<double>& b)
{
    std::vector<double> out = a;
    out.reserve(a.size() + b.size());
    for (double v : b)
        GrowExpansion(out, v);
    return out;
}

inline std::vector<double> ExpansionNegate(const std::vector<double>& a)
{
    std::vector<double> out(a.size());
    for (size_t i = 0; i < a.size(); ++i)
        out[i] = -a[i];
    return out;
}

inline std::vector<double> ExpansionScale(const std::vector<double>& a, double b)
{
    std::vector<double> out;
    if (a.empty() || b == 0.0)
        return out;
    out.reserve(a.size() * 2u);
    double q = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const TwoVal p = TwoProd(a[i], b);
        if (i == 0u)
        {
            if (p.Lo != 0.0)
                out.push_back(p.Lo);
            q = p.Hi;
        }
        else
        {
            const TwoVal s1 = TwoSum(q, p.Lo);
            if (s1.Lo != 0.0)
                out.push_back(s1.Lo);
            const TwoVal s2 = TwoSum(s1.Hi, p.Hi);
            if (s2.Lo != 0.0)
                out.push_back(s2.Lo);
            q = s2.Hi;
        }
    }
    if (q != 0.0)
        out.push_back(q);
    return out;
}

inline std::vector<double> ExpansionMul(const std::vector<double>& a, const std::vector<double>& b)
{
    std::vector<double> out;
    for (double bv : b)
    {
        const std::vector<double> scaled = ExpansionScale(a, bv);
        out = ExpansionSum(out, scaled);
    }
    return out;
}

inline std::vector<double> MakeTwoDiffExpansion(double a, double b)
{
    const TwoVal d = TwoDiff(a, b);
    std::vector<double> out;
    if (d.Lo != 0.0)
        out.push_back(d.Lo);
    if (d.Hi != 0.0)
        out.push_back(d.Hi);
    return out;
}

inline double ExpansionSignValue(const std::vector<double>& e)
{
    // Non-overlapping expansion grows from least significant to most significant; the last non-zero entry sets the sign.
    for (size_t i = e.size(); i > 0u; --i)
    {
        if (e[i - 1u] != 0.0)
            return e[i - 1u];
    }
    return 0.0;
}

inline double ExactDet2x2(const std::vector<double>& a, const std::vector<double>& b,
                          const std::vector<double>& c, const std::vector<double>& d)
{
    return ExpansionSignValue(ExpansionSum(ExpansionMul(a, d), ExpansionNegate(ExpansionMul(b, c))));
}

inline std::vector<double> ExactDet2x2Expansion(const std::vector<double>& a, const std::vector<double>& b,
                                                const std::vector<double>& c, const std::vector<double>& d)
{
    return ExpansionSum(ExpansionMul(a, d), ExpansionNegate(ExpansionMul(b, c)));
}

// -----------------------------------------------------------------------------
// Geometry helpers
// -----------------------------------------------------------------------------

Vector3 NegateVec3(const Vector3& v)
{
    return Vector3{-v.x, -v.y, -v.z};
}

float ComputeBoneWeightDistance(const VertexBoneWeights& a, const VertexBoneWeights& b)
{
    float overlap = 0.0f;
    for (std::uint32_t i = 0u; i < kMaxBonesPerVertex; ++i)
    {
        if (a.Weights[i] <= 0.0f)
            continue;
        for (std::uint32_t j = 0u; j < kMaxBonesPerVertex; ++j)
        {
            if (b.Weights[j] <= 0.0f)
                continue;
            if (a.BoneIndices[i] == b.BoneIndices[j])
                overlap += std::min(a.Weights[i], b.Weights[j]);
        }
    }
    // L1 distance between normalized weight distributions lies in [0, 2].
    return std::max(0.0f, 2.0f * (1.0f - overlap));
}

float ComputePatchNormalDistance(const Vector3& na, const Vector3& nb)
{
    const float dot = std::clamp(Vector3::Dot(na, nb), -1.0f, 1.0f);
    return 1.0f - dot;
}

struct TriangleFrame
{
    Vector3 Tangent1{1.0f, 0.0f, 0.0f};
    Vector3 Tangent2{0.0f, 0.0f, 1.0f};
    Vector3 Normal{0.0f, 1.0f, 0.0f};
};

TriangleFrame BuildTriangleFrame(const Vector3& a, const Vector3& b, const Vector3& c)
{
    TriangleFrame frame{};
    const Vector3 e1 = b - a;
    const Vector3 e2 = c - a;
    frame.Normal = Vector3::Cross(e1, e2).NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
    frame.Tangent1 = e1.NormalizeOr(Vector3{1.0f, 0.0f, 0.0f});
    frame.Tangent2 = Vector3::Cross(frame.Normal, frame.Tangent1).NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
    // Ensure strict orthonormality.
    frame.Tangent1 = Vector3::Cross(frame.Tangent2, frame.Normal).NormalizeOr(frame.Tangent1);
    return frame;
}

Vector3 WorldToFrame(const Vector3& v, const TriangleFrame& frame)
{
    return Vector3{
        Vector3::Dot(v, frame.Tangent1),
        Vector3::Dot(v, frame.Tangent2),
        Vector3::Dot(v, frame.Normal)
    };
}

Vector3 FrameToWorld(const Vector3& local, const TriangleFrame& frame)
{
    return frame.Tangent1 * local.x + frame.Tangent2 * local.y + frame.Normal * local.z;
}

void ClosestPointOnTriangle(const Vector3& p,
                            const Vector3& a,
                            const Vector3& b,
                            const Vector3& c,
                            float& outU,
                            float& outV,
                            float& outW,
                            Vector3& outClosest)
{
    const Vector3 ab = b - a;
    const Vector3 ac = c - a;
    const Vector3 ap = p - a;

    const float d1 = Vector3::Dot(ab, ap);
    const float d2 = Vector3::Dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
    {
        outU = 1.0f;
        outV = 0.0f;
        outW = 0.0f;
        outClosest = a;
        return;
    }

    const Vector3 bp = p - b;
    const float d3 = Vector3::Dot(ab, bp);
    const float d4 = Vector3::Dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3)
    {
        outU = 0.0f;
        outV = 1.0f;
        outW = 0.0f;
        outClosest = b;
        return;
    }

    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
    {
        const float v = d1 / std::max(d1 - d3, kFloatEpsilon);
        outU = 1.0f - v;
        outV = v;
        outW = 0.0f;
        outClosest = a + ab * v;
        return;
    }

    const Vector3 cp = p - c;
    const float d5 = Vector3::Dot(ab, cp);
    const float d6 = Vector3::Dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6)
    {
        outU = 0.0f;
        outV = 0.0f;
        outW = 1.0f;
        outClosest = c;
        return;
    }

    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
    {
        const float w = d2 / std::max(d2 - d6, kFloatEpsilon);
        outU = 1.0f - w;
        outV = 0.0f;
        outW = w;
        outClosest = a + ac * w;
        return;
    }

    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
    {
        const float w = (d4 - d3) / std::max((d4 - d3) + (d5 - d6), kFloatEpsilon);
        outU = 0.0f;
        outV = 1.0f - w;
        outW = w;
        outClosest = b + (c - b) * w;
        return;
    }

    const float denom = 1.0f / std::max(va + vb + vc, kFloatEpsilon);
    const float v = vb * denom;
    const float w = vc * denom;
    const float u = 1.0f - v - w;
    outU = u;
    outV = v;
    outW = w;
    outClosest = a * u + b * v + c * w;
}

std::uint64_t PackUndirectedEdge(std::uint32_t a, std::uint32_t b)
{
    const std::uint32_t lo = std::min(a, b);
    const std::uint32_t hi = std::max(a, b);
    return (static_cast<std::uint64_t>(lo) << 32u) | static_cast<std::uint64_t>(hi);
}

// -----------------------------------------------------------------------------
// 2D Planar Straight-Line Graph + Constrained Delaunay + Ruppert Refinement
// -----------------------------------------------------------------------------

struct Point2D
{
    double x = 0.0;
    double y = 0.0;
};

double Orient2DDouble(const Point2D& a, const Point2D& b, const Point2D& c)
{
    const double detLeft = (b.x - a.x) * (c.y - a.y);
    const double detRight = (b.y - a.y) * (c.x - a.x);
    const double det = detLeft - detRight;
    double detSum = 0.0;
    if (detLeft > 0.0)
    {
        if (detRight <= 0.0)
            return det;
        detSum = detLeft + detRight;
    }
    else if (detLeft < 0.0)
    {
        if (detRight >= 0.0)
            return det;
        detSum = -detLeft - detRight;
    }
    else
    {
        return det;
    }

    constexpr double kOrientErrBound = 3.3306690738754716e-16;
    if (std::abs(det) > kOrientErrBound * detSum)
        return det;

    // Exact expansion fallback.
    const std::vector<double> ax = MakeTwoDiffExpansion(b.x, a.x);
    const std::vector<double> ay = MakeTwoDiffExpansion(b.y, a.y);
    const std::vector<double> bx = MakeTwoDiffExpansion(c.x, a.x);
    const std::vector<double> by = MakeTwoDiffExpansion(c.y, a.y);
    return ExactDet2x2(ax, ay, bx, by);
}

double InCircle2DDouble(const Point2D& a, const Point2D& b, const Point2D& c, const Point2D& d)
{
    const double adx = a.x - d.x;
    const double ady = a.y - d.y;
    const double bdx = b.x - d.x;
    const double bdy = b.y - d.y;
    const double cdx = c.x - d.x;
    const double cdy = c.y - d.y;

    const double bdxcdy = bdx * cdy;
    const double cdxbdy = cdx * bdy;
    const double alift = adx * adx + ady * ady;

    const double cdxady = cdx * ady;
    const double adxcdy = adx * cdy;
    const double blift = bdx * bdx + bdy * bdy;

    const double adxbdy = adx * bdy;
    const double bdxady = bdx * ady;
    const double clift = cdx * cdx + cdy * cdy;

    const double det = alift * (bdxcdy - cdxbdy) +
                       blift * (cdxady - adxcdy) +
                       clift * (adxbdy - bdxady);
    const double permanent = (std::abs(bdxcdy) + std::abs(cdxbdy)) * alift +
                             (std::abs(cdxady) + std::abs(adxcdy)) * blift +
                             (std::abs(adxbdy) + std::abs(bdxady)) * clift;

    constexpr double kInCircleErrBound = 1.1102230246251565e-15;
    if (std::abs(det) > kInCircleErrBound * permanent)
        return det;

    // Exact expansion fallback.
    const std::vector<double> eAdx = MakeTwoDiffExpansion(a.x, d.x);
    const std::vector<double> eAdy = MakeTwoDiffExpansion(a.y, d.y);
    const std::vector<double> eBdx = MakeTwoDiffExpansion(b.x, d.x);
    const std::vector<double> eBdy = MakeTwoDiffExpansion(b.y, d.y);
    const std::vector<double> eCdx = MakeTwoDiffExpansion(c.x, d.x);
    const std::vector<double> eCdy = MakeTwoDiffExpansion(c.y, d.y);

    const std::vector<double> eAlift = ExpansionSum(ExpansionMul(eAdx, eAdx), ExpansionMul(eAdy, eAdy));
    const std::vector<double> eBlift = ExpansionSum(ExpansionMul(eBdx, eBdx), ExpansionMul(eBdy, eBdy));
    const std::vector<double> eClift = ExpansionSum(ExpansionMul(eCdx, eCdx), ExpansionMul(eCdy, eCdy));

    const std::vector<double> termA = ExpansionMul(eAlift, ExactDet2x2Expansion(eBdx, eBdy, eCdx, eCdy));
    const std::vector<double> termB = ExpansionMul(eBlift, ExactDet2x2Expansion(eCdx, eCdy, eAdx, eAdy));
    const std::vector<double> termC = ExpansionMul(eClift, ExactDet2x2Expansion(eAdx, eAdy, eBdx, eBdy));

    return ExpansionSignValue(ExpansionSum(ExpansionSum(termA, termB), termC));
}

bool PointInPolygonEvenOdd(const Point2D& p, const std::vector<Point2D>& polygon)
{
    if (polygon.size() < 3u)
        return false;
    bool inside = false;
    for (size_t i = 0, j = polygon.size() - 1u; i < polygon.size(); j = i++)
    {
        const Point2D& a = polygon[i];
        const Point2D& b = polygon[j];
        const bool crosses = (a.y > p.y) != (b.y > p.y);
        if (crosses)
        {
            const double xIntersect = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
            if (p.x < xIntersect)
                inside = !inside;
        }
    }
    return inside;
}

bool SegmentsProperlyCross(const Point2D& a, const Point2D& b, const Point2D& c, const Point2D& d)
{
    const double o1 = Orient2DDouble(a, b, c);
    const double o2 = Orient2DDouble(a, b, d);
    const double o3 = Orient2DDouble(c, d, a);
    const double o4 = Orient2DDouble(c, d, b);
    return ((o1 > 0.0 && o2 < 0.0) || (o1 < 0.0 && o2 > 0.0)) &&
           ((o3 > 0.0 && o4 < 0.0) || (o3 < 0.0 && o4 > 0.0));
}

bool PointStrictlyInSegmentDiametralCircle(const Point2D& p, const Point2D& a, const Point2D& b)
{
    const double dxA = a.x - p.x;
    const double dyA = a.y - p.y;
    const double dxB = b.x - p.x;
    const double dyB = b.y - p.y;
    // Strictly inside diametral circle iff angle APB > 90 degrees (dot < 0).
    const double lenSqA = dxA * dxA + dyA * dyA;
    const double lenSqB = dxB * dxB + dyB * dyB;
    if (lenSqA <= 1.0e-18 || lenSqB <= 1.0e-18)
        return false;
    const double dot = dxA * dxB + dyA * dyB;
    return dot < -1.0e-12 * std::sqrt(lenSqA * lenSqB);
}

bool ComputeTriangleCircumcenter(const Point2D& a, const Point2D& b, const Point2D& c, Point2D& outCenter)
{
    const double ax = b.x - a.x;
    const double ay = b.y - a.y;
    const double bx = c.x - a.x;
    const double by = c.y - a.y;
    const double denom = 2.0 * (ax * by - ay * bx);
    if (std::abs(denom) <= 1.0e-15)
        return false;
    const double aLenSq = ax * ax + ay * ay;
    const double bLenSq = bx * bx + by * by;
    outCenter.x = a.x + (by * aLenSq - ay * bLenSq) / denom;
    outCenter.y = a.y + (ax * bLenSq - bx * aLenSq) / denom;
    return std::isfinite(outCenter.x) && std::isfinite(outCenter.y);
}

double TriangleMinAngleDegrees(const Point2D& a, const Point2D& b, const Point2D& c)
{
    const auto distSq = [](const Point2D& p, const Point2D& q) {
        const double dx = p.x - q.x;
        const double dy = p.y - q.y;
        return dx * dx + dy * dy;
    };
    const double la2 = distSq(b, c);
    const double lb2 = distSq(a, c);
    const double lc2 = distSq(a, b);
    if (la2 <= 1.0e-20 || lb2 <= 1.0e-20 || lc2 <= 1.0e-20)
        return 0.0;

    const double la = std::sqrt(la2);
    const double lb = std::sqrt(lb2);
    const double lc = std::sqrt(lc2);
    const double cosA = std::clamp((lb2 + lc2 - la2) / (2.0 * lb * lc), -1.0, 1.0);
    const double cosB = std::clamp((la2 + lc2 - lb2) / (2.0 * la * lc), -1.0, 1.0);
    const double cosC = std::clamp((la2 + lb2 - lc2) / (2.0 * la * lb), -1.0, 1.0);
    const double minRad = std::min({std::acos(cosA), std::acos(cosB), std::acos(cosC)});
    return minRad * (180.0 / kPi);
}

double TriangleArea(const Point2D& a, const Point2D& b, const Point2D& c)
{
    return 0.5 * std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
}

bool PointInTriangleInclusive(const Point2D& p, const Point2D& a, const Point2D& b, const Point2D& c)
{
    const double o1 = Orient2DDouble(a, b, p);
    const double o2 = Orient2DDouble(b, c, p);
    const double o3 = Orient2DDouble(c, a, p);
    return o1 >= -1.0e-14 && o2 >= -1.0e-14 && o3 >= -1.0e-14;
}

std::uint32_t FindOrInsertPoint(std::vector<Point2D>& points, const Point2D& p, double tol)
{
    const double tolSq = tol * tol;
    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(points.size()); ++i)
    {
        const double dx = points[i].x - p.x;
        const double dy = points[i].y - p.y;
        if (dx * dx + dy * dy <= tolSq)
            return i;
    }
    const std::uint32_t id = static_cast<std::uint32_t>(points.size());
    points.push_back(p);
    return id;
}

struct Tri2D
{
    std::uint32_t V[3]{0u, 0u, 0u};
    bool Alive = true;

    bool ContainsVertex(std::uint32_t idx) const { return V[0] == idx || V[1] == idx || V[2] == idx; }

    bool HasEdge(std::uint32_t a, std::uint32_t b) const
    {
        return (V[0] == a && V[1] == b) || (V[1] == a && V[2] == b) || (V[2] == a && V[0] == b) ||
               (V[1] == a && V[0] == b) || (V[2] == a && V[1] == b) || (V[0] == a && V[2] == b);
    }

    std::uint32_t OppositeVertex(std::uint32_t a, std::uint32_t b) const
    {
        for (int k = 0; k < 3; ++k)
        {
            if (V[k] != a && V[k] != b)
                return V[k];
        }
        return V[0];
    }
};

void EnsureCcw(const std::vector<Point2D>& points, Tri2D& tri)
{
    if (Orient2DDouble(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]]) < 0.0)
        std::swap(tri.V[1], tri.V[2]);
}

void InsertVertexBowyerWatson(const std::vector<Point2D>& points,
                              std::vector<Tri2D>& triangles,
                              std::uint32_t vertexIndex,
                              const std::unordered_set<std::uint64_t>* lockedEdges)
{
    const Point2D& p = points[vertexIndex];
    std::vector<std::uint32_t> badTriangles;

    if (!lockedEdges)
    {
        for (std::uint32_t t = 0u; t < static_cast<std::uint32_t>(triangles.size()); ++t)
        {
            const Tri2D& tri = triangles[t];
            if (!tri.Alive)
                continue;
            if (InCircle2DDouble(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]], p) > 0.0)
                badTriangles.push_back(t);
        }
    }
    else
    {
        // Constrained cavity Bowyer-Watson: start at containing triangle and expand only
        // across unconstrained edges so every existing boundary/constraint edge stays intact.
        std::uint32_t seedTri = std::numeric_limits<std::uint32_t>::max();
        for (std::uint32_t t = 0u; t < static_cast<std::uint32_t>(triangles.size()); ++t)
        {
            if (!triangles[t].Alive)
                continue;
            if (PointInTriangleInclusive(p,
                                         points[triangles[t].V[0]],
                                         points[triangles[t].V[1]],
                                         points[triangles[t].V[2]]))
            {
                seedTri = t;
                break;
            }
        }
        if (seedTri == std::numeric_limits<std::uint32_t>::max())
            return;

        // Build edge -> incident triangle map for alive triangles.
        std::unordered_map<std::uint64_t, std::array<std::uint32_t, 2>> edgeTris;
        constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
        edgeTris.reserve(triangles.size() * 3u);
        for (std::uint32_t t = 0u; t < static_cast<std::uint32_t>(triangles.size()); ++t)
        {
            if (!triangles[t].Alive)
                continue;
            for (int k = 0; k < 3; ++k)
            {
                const std::uint64_t key = PackUndirectedEdge(triangles[t].V[k], triangles[t].V[(k + 1) % 3]);
                auto [it, inserted] = edgeTris.emplace(key, std::array<std::uint32_t, 2>{t, kNone});
                if (!inserted)
                    it->second[1] = t;
            }
        }

        std::queue<std::uint32_t> frontier;
        std::unordered_set<std::uint32_t> visited;
        frontier.push(seedTri);
        visited.insert(seedTri);
        badTriangles.push_back(seedTri);

        while (!frontier.empty())
        {
            const std::uint32_t curr = frontier.front();
            frontier.pop();
            const Tri2D& tri = triangles[curr];
            for (int k = 0; k < 3; ++k)
            {
                const std::uint64_t key = PackUndirectedEdge(tri.V[k], tri.V[(k + 1) % 3]);
                if (lockedEdges->count(key) > 0u)
                    continue;
                const auto it = edgeTris.find(key);
                if (it == edgeTris.end())
                    continue;
                for (std::uint32_t nbr : it->second)
                {
                    if (nbr == kNone || nbr == curr || visited.count(nbr) > 0u)
                        continue;
                    const Tri2D& nt = triangles[nbr];
                    if (!nt.Alive)
                        continue;
                    if (InCircle2DDouble(points[nt.V[0]], points[nt.V[1]], points[nt.V[2]], p) > 0.0)
                    {
                        visited.insert(nbr);
                        frontier.push(nbr);
                        badTriangles.push_back(nbr);
                    }
                }
            }
        }
    }

    if (badTriangles.empty())
        return;

    // Collect directed boundary edges of the cavity (edges belonging to exactly 1 bad triangle).
    std::unordered_map<std::uint64_t, std::pair<std::uint32_t, std::uint32_t>> boundary;
    std::unordered_set<std::uint64_t> duplicate;
    for (std::uint32_t tIdx : badTriangles)
    {
        const Tri2D& tri = triangles[tIdx];
        for (int k = 0; k < 3; ++k)
        {
            const std::uint32_t a = tri.V[k];
            const std::uint32_t b = tri.V[(k + 1) % 3];
            const std::uint64_t key = PackUndirectedEdge(a, b);
            if (duplicate.count(key) > 0u)
                continue;
            const auto it = boundary.find(key);
            if (it != boundary.end())
            {
                boundary.erase(it);
                duplicate.insert(key);
            }
            else
            {
                boundary.emplace(key, std::make_pair(a, b));
            }
        }
        triangles[tIdx].Alive = false;
    }

    for (const auto& [key, edge] : boundary)
    {
        (void)key;
        if (edge.first == vertexIndex || edge.second == vertexIndex)
            continue;
        const double orient = Orient2DDouble(points[edge.first], points[edge.second], p);
        if (orient <= 0.0)
            continue;
        Tri2D created{};
        created.V[0] = edge.first;
        created.V[1] = edge.second;
        created.V[2] = vertexIndex;
        created.Alive = true;
        triangles.push_back(created);
    }
}

void SplitConstraintEdgeInTriangulation(const std::vector<Point2D>& points,
                                        std::vector<Tri2D>& triangles,
                                        std::uint32_t segA,
                                        std::uint32_t segB,
                                        std::uint32_t midIdx,
                                        std::unordered_set<std::uint64_t>& constraintSet)
{
    // Replace each alive triangle containing edge (segA, segB) by two CCW triangles sharing midIdx.
    const std::uint32_t oldCount = static_cast<std::uint32_t>(triangles.size());
    for (std::uint32_t t = 0u; t < oldCount; ++t)
    {
        if (!triangles[t].Alive || !triangles[t].HasEdge(segA, segB))
            continue;
        const std::uint32_t opp = triangles[t].OppositeVertex(segA, segB);
        triangles[t].Alive = false;

        Tri2D t1{{segA, midIdx, opp}, true};
        Tri2D t2{{midIdx, segB, opp}, true};
        EnsureCcw(points, t1);
        EnsureCcw(points, t2);
        if (Orient2DDouble(points[t1.V[0]], points[t1.V[1]], points[t1.V[2]]) > 0.0)
            triangles.push_back(t1);
        if (Orient2DDouble(points[t2.V[0]], points[t2.V[1]], points[t2.V[2]]) > 0.0)
            triangles.push_back(t2);
    }

    constraintSet.erase(PackUndirectedEdge(segA, segB));
    constraintSet.insert(PackUndirectedEdge(segA, midIdx));
    constraintSet.insert(PackUndirectedEdge(midIdx, segB));
}

void RestoreDelaunayFlips(const std::vector<Point2D>& points,
                          std::vector<Tri2D>& triangles,
                          const std::unordered_set<std::uint64_t>& lockedEdges)
{
    const std::uint32_t maxPasses = 16u;
    for (std::uint32_t pass = 0u; pass < maxPasses; ++pass)
    {
        bool flippedAny = false;
        std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> edgeMap;
        edgeMap.reserve(triangles.size() * 2u);
        for (std::uint32_t t = 0u; t < static_cast<std::uint32_t>(triangles.size()); ++t)
        {
            if (!triangles[t].Alive)
                continue;
            for (int k = 0; k < 3; ++k)
                edgeMap[PackUndirectedEdge(triangles[t].V[k], triangles[t].V[(k + 1) % 3])].push_back(t);
        }

        for (const auto& [key, tris] : edgeMap)
        {
            if (tris.size() != 2u || lockedEdges.count(key) > 0u)
                continue;
            Tri2D& t0 = triangles[tris[0]];
            Tri2D& t1 = triangles[tris[1]];
            if (!t0.Alive || !t1.Alive)
                continue;

            const std::uint32_t a = static_cast<std::uint32_t>(key >> 32u);
            const std::uint32_t b = static_cast<std::uint32_t>(key & 0xFFFFFFFFu);
            const std::uint32_t c = t0.OppositeVertex(a, b);
            const std::uint32_t d = t1.OppositeVertex(a, b);
            if (c == d)
                continue;

            // Ensure strictly convex quad before flipping.
            if (!SegmentsProperlyCross(points[a], points[b], points[c], points[d]))
                continue;

            if (InCircle2DDouble(points[t0.V[0]], points[t0.V[1]], points[t0.V[2]], points[d]) > 0.0)
            {
                t0 = Tri2D{{a, c, d}, true};
                t1 = Tri2D{{b, d, c}, true};
                EnsureCcw(points, t0);
                EnsureCcw(points, t1);
                flippedAny = true;
            }
        }

        if (!flippedAny)
            break;
    }
}

void EnforceConstraintSegment(const std::vector<Point2D>& points,
                              std::vector<Tri2D>& triangles,
                              std::uint32_t segU,
                              std::uint32_t segV,
                              const std::unordered_set<std::uint64_t>& lockedEdges)
{
    auto edgeExists = [&]() {
        for (const Tri2D& tri : triangles)
        {
            if (tri.Alive && tri.HasEdge(segU, segV))
                return true;
        }
        return false;
    };

    if (edgeExists())
        return;

    const std::uint32_t maxAttempts = static_cast<std::uint32_t>(triangles.size() * 4u + 16u);
    for (std::uint32_t attempt = 0u; attempt < maxAttempts; ++attempt)
    {
        if (edgeExists())
            return;

        // Collect all alive internal edges strictly crossing (segU, segV).
        std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> edgeMap;
        for (std::uint32_t t = 0u; t < static_cast<std::uint32_t>(triangles.size()); ++t)
        {
            if (!triangles[t].Alive)
                continue;
            for (int k = 0; k < 3; ++k)
                edgeMap[PackUndirectedEdge(triangles[t].V[k], triangles[t].V[(k + 1) % 3])].push_back(t);
        }

        bool flipped = false;
        for (const auto& [key, tris] : edgeMap)
        {
            if (tris.size() != 2u || lockedEdges.count(key) > 0u)
                continue;
            const std::uint32_t a = static_cast<std::uint32_t>(key >> 32u);
            const std::uint32_t b = static_cast<std::uint32_t>(key & 0xFFFFFFFFu);
            if (a == segU || a == segV || b == segU || b == segV)
                continue;
            if (!SegmentsProperlyCross(points[segU], points[segV], points[a], points[b]))
                continue;

            Tri2D& t0 = triangles[tris[0]];
            Tri2D& t1 = triangles[tris[1]];
            const std::uint32_t c = t0.OppositeVertex(a, b);
            const std::uint32_t d = t1.OppositeVertex(a, b);
            if (c == d)
                continue;

            // Only flip if the quadrilateral (a, c, b, d) is strictly convex.
            if (!SegmentsProperlyCross(points[a], points[b], points[c], points[d]))
                continue;

            t0 = Tri2D{{a, c, d}, true};
            t1 = Tri2D{{b, d, c}, true};
            EnsureCcw(points, t0);
            EnsureCcw(points, t1);
            flipped = true;
            break;
        }

        if (!flipped)
            break;
    }
}

void AppendQuadMesh(GarmentMesh& mesh,
                    std::uint32_t cols,
                    std::uint32_t rows,
                    bool wrapHorizontal)
{
    for (std::uint32_t r = 0u; r + 1u < rows; ++r)
    {
        const std::uint32_t colEnd = wrapHorizontal ? cols : (cols - 1u);
        for (std::uint32_t c = 0u; c < colEnd; ++c)
        {
            const std::uint32_t nextC = (c + 1u) % cols;
            const std::uint32_t i00 = r * cols + c;
            const std::uint32_t i10 = r * cols + nextC;
            const std::uint32_t i01 = (r + 1u) * cols + c;
            const std::uint32_t i11 = (r + 1u) * cols + nextC;
            mesh.Indices.push_back(i00);
            mesh.Indices.push_back(i10);
            mesh.Indices.push_back(i11);
            mesh.Indices.push_back(i00);
            mesh.Indices.push_back(i11);
            mesh.Indices.push_back(i01);
        }
    }
}

} // namespace

// -----------------------------------------------------------------------------
// VertexBoneWeights / GarmentMesh / Settings
// -----------------------------------------------------------------------------

void VertexBoneWeights::Normalize()
{
    float sum = 0.0f;
    for (float& w : Weights)
    {
        w = std::max(0.0f, w);
        sum += w;
    }
    if (sum > kFloatEpsilon)
    {
        const float inv = 1.0f / sum;
        for (float& w : Weights)
            w *= inv;
    }
    else
    {
        BoneIndices = {};
        Weights = {1.0f, 0.0f, 0.0f, 0.0f};
    }
}

void GarmentMesh::RecomputeNormals()
{
    Normals.assign(Positions.size(), Vector3{0.0f, 0.0f, 0.0f});
    const std::uint32_t count = static_cast<std::uint32_t>(Positions.size());
    for (size_t i = 0; i + 2u < Indices.size(); i += 3u)
    {
        const std::uint32_t i0 = Indices[i + 0u];
        const std::uint32_t i1 = Indices[i + 1u];
        const std::uint32_t i2 = Indices[i + 2u];
        if (i0 >= count || i1 >= count || i2 >= count)
            continue;
        const Vector3 fn = Vector3::Cross(Positions[i1] - Positions[i0], Positions[i2] - Positions[i0]);
        Normals[i0] = Normals[i0] + fn;
        Normals[i1] = Normals[i1] + fn;
        Normals[i2] = Normals[i2] + fn;
    }
    for (Vector3& n : Normals)
        n = n.NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
}

void ClothRigSettings::Sanitize()
{
    TargetHandleCount = std::clamp(TargetHandleCount, 4u, 256u);
    BoneWeightMetricScale = std::clamp(BoneWeightMetricScale, 0.0f, 4.0f);
    PatchNormalMetricScale = std::clamp(PatchNormalMetricScale, 0.0f, 4.0f);
    BindingFalloffSharpness = std::clamp(BindingFalloffSharpness, 0.5f, 8.0f);
}

void PatternTriangulationSettings::Sanitize()
{
    MinAngleDegrees = std::clamp(MinAngleDegrees, 1.0f, 34.0f);
    MaxArea = std::clamp(MaxArea, 1.0e-4f, 100.0f);
    MaxSteinerPoints = std::clamp(MaxSteinerPoints, 0u, 2000u);
    MergeTolerance = std::clamp(MergeTolerance, 1.0e-9, 1.0e-2);
}

void GarmentClothSettings::Sanitize()
{
    HandleCount = std::clamp(HandleCount, 6u, 96u);
    VbdIterations = std::clamp(VbdIterations, 1u, 32u);
    StretchStiffness = std::clamp(StretchStiffness, 20.0f, 5000.0f);
    ContactRadius = std::clamp(ContactRadius, 0.002f, 0.25f);
    PatternMinAngleDegrees = std::clamp(PatternMinAngleDegrees, 5.0f, 32.0f);
    PatternMaxArea = std::clamp(PatternMaxArea, 0.01f, 0.5f);
    HandProbeStrength = std::clamp(HandProbeStrength, 0.0f, 1.5f);
}

// -----------------------------------------------------------------------------
// 1. Automatic Cloth Rig Building
// -----------------------------------------------------------------------------

ClothRig BuildAutomaticClothRig(const GarmentMesh& garment, const ClothRigSettings& rawSettings)
{
    ClothRigSettings settings = rawSettings;
    settings.Sanitize();

    ClothRig rig{};
    const std::uint32_t vertexCount = garment.GetVertexCount();
    if (vertexCount == 0u)
        return rig;

    std::vector<Vector3> normals = garment.Normals;
    if (normals.size() != vertexCount)
        normals.assign(vertexCount, Vector3{0.0f, 0.0f, 1.0f});

    std::vector<VertexBoneWeights> weights = garment.BoneWeights;
    if (weights.size() != vertexCount)
    {
        weights.resize(vertexCount);
        for (auto& bw : weights)
            bw.Normalize();
    }

    const std::uint32_t handleCount = std::min(settings.TargetHandleCount, vertexCount);

    auto skinAwareDistance = [&](std::uint32_t a, std::uint32_t b) -> float {
        const float spatialSq = (garment.Positions[a] - garment.Positions[b]).LengthSquared();
        const float skinDist = ComputeBoneWeightDistance(weights[a], weights[b]);
        const float patchDist = ComputePatchNormalDistance(normals[a], normals[b]);
        return std::sqrt(spatialSq +
                         settings.BoneWeightMetricScale * skinDist * skinDist +
                         settings.PatchNormalMetricScale * patchDist * patchDist);
    };

    // Seed with a pinned vertex if available, otherwise the vertex farthest from centroid.
    std::uint32_t firstHandle = 0u;
    bool foundPinned = false;
    for (std::uint32_t v = 0u; v < vertexCount; ++v)
    {
        if (v < garment.Pinned.size() && garment.Pinned[v])
        {
            firstHandle = v;
            foundPinned = true;
            break;
        }
    }
    if (!foundPinned)
    {
        Vector3 centroid{};
        for (const Vector3& p : garment.Positions)
            centroid = centroid + p;
        centroid = centroid * (1.0f / static_cast<float>(vertexCount));
        float bestDistSq = -1.0f;
        for (std::uint32_t v = 0u; v < vertexCount; ++v)
        {
            const float dSq = (garment.Positions[v] - centroid).LengthSquared();
            if (dSq > bestDistSq)
            {
                bestDistSq = dSq;
                firstHandle = v;
            }
        }
    }

    std::vector<bool> selected(vertexCount, false);
    std::vector<float> minDist(vertexCount, std::numeric_limits<float>::max());
    rig.HandleSourceVertices.reserve(handleCount);

    auto commitHandle = [&](std::uint32_t v) {
        selected[v] = true;
        rig.HandleSourceVertices.push_back(v);
        rig.HandleRestPositions.push_back(garment.Positions[v]);
        rig.HandleRestNormals.push_back(normals[v]);
        rig.HandleBoneWeights.push_back(weights[v]);
        rig.HandlePinned.push_back(v < garment.Pinned.size() ? garment.Pinned[v] : false);

        for (std::uint32_t u = 0u; u < vertexCount; ++u)
        {
            if (selected[u])
                minDist[u] = 0.0f;
            else
                minDist[u] = std::min(minDist[u], skinAwareDistance(u, v));
        }
    };

    commitHandle(firstHandle);

    // Ensure at least one additional pinned vertex is sampled when present so seams remain anchored.
    while (rig.GetHandleCount() < handleCount)
    {
        std::uint32_t bestCandidate = vertexCount;
        float bestDist = -1.0f;
        for (std::uint32_t v = 0u; v < vertexCount; ++v)
        {
            if (selected[v])
                continue;
            float score = minDist[v];
            if (v < garment.Pinned.size() && garment.Pinned[v])
                score *= 1.15f;
            if (score > bestDist)
            {
                bestDist = score;
                bestCandidate = v;
            }
        }
        if (bestCandidate >= vertexCount)
            break;
        commitHandle(bestCandidate);
    }

    // Compute spatial spacing metrics across selected handles.
    const std::uint32_t hCount = rig.GetHandleCount();
    if (hCount >= 2u)
    {
        float minSpacing = std::numeric_limits<float>::max();
        float sumSpacing = 0.0f;
        for (std::uint32_t i = 0u; i < hCount; ++i)
        {
            float nearest = std::numeric_limits<float>::max();
            for (std::uint32_t j = 0u; j < hCount; ++j)
            {
                if (i == j)
                    continue;
                nearest = std::min(nearest, (rig.HandleRestPositions[i] - rig.HandleRestPositions[j]).Length());
            }
            minSpacing = std::min(minSpacing, nearest);
            sumSpacing += nearest;
        }
        rig.MinHandleSpacing = minSpacing;
        rig.MeanHandleSpacing = sumSpacing / static_cast<float>(hCount);
    }

    // Build sparse proxy net triangles by projecting handles onto their UV (or dominant-axis) 2D chart
    // and running constrained-free Delaunay triangulation over the handle set.
    if (hCount >= 3u)
    {
        std::vector<Point2D> pts2d(hCount);
        const bool hasUvs = garment.UVs.size() == vertexCount;
        if (hasUvs)
        {
            for (std::uint32_t i = 0u; i < hCount; ++i)
            {
                const Vector2& uv = garment.UVs[rig.HandleSourceVertices[i]];
                pts2d[i] = Point2D{static_cast<double>(uv.x), static_cast<double>(uv.y)};
            }
        }
        else
        {
            for (std::uint32_t i = 0u; i < hCount; ++i)
            {
                const Vector3& p = rig.HandleRestPositions[i];
                pts2d[i] = Point2D{static_cast<double>(p.x), static_cast<double>(p.y)};
            }
        }

        double minX = pts2d[0].x;
        double maxX = pts2d[0].x;
        double minY = pts2d[0].y;
        double maxY = pts2d[0].y;
        for (const Point2D& p : pts2d)
        {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y);
            maxY = std::max(maxY, p.y);
        }
        const double span = std::max({maxX - minX, maxY - minY, 1.0});
        const double cx = 0.5 * (minX + maxX);
        const double cy = 0.5 * (minY + maxY);
        const double superScale = span * 20.0;

        pts2d.push_back(Point2D{cx - superScale, cy - superScale});
        pts2d.push_back(Point2D{cx + superScale, cy - superScale});
        pts2d.push_back(Point2D{cx, cy + superScale});

        std::vector<Tri2D> tris;
        tris.push_back(Tri2D{{hCount, hCount + 1u, hCount + 2u}, true});

        for (std::uint32_t i = 0u; i < hCount; ++i)
            InsertVertexBowyerWatson(pts2d, tris, i, nullptr);

        for (const Tri2D& t : tris)
        {
            if (!t.Alive)
                continue;
            if (t.V[0] >= hCount || t.V[1] >= hCount || t.V[2] >= hCount)
                continue;
            if (TriangleArea(pts2d[t.V[0]], pts2d[t.V[1]], pts2d[t.V[2]]) <= 1.0e-10)
                continue;
            rig.ProxyIndices.push_back(t.V[0]);
            rig.ProxyIndices.push_back(t.V[1]);
            rig.ProxyIndices.push_back(t.V[2]);
        }
    }

    // Bind each render vertex to up to 4 nearest handles using normalized inverse-distance weights.
    rig.VertexBindings.resize(vertexCount);
    const std::uint32_t maxBind = std::min(kMaxHandlesPerVertex, hCount);
    std::vector<std::pair<float, std::uint32_t>> candidates(hCount);

    for (std::uint32_t v = 0u; v < vertexCount; ++v)
    {
        for (std::uint32_t h = 0u; h < hCount; ++h)
            candidates[h] = {skinAwareDistance(v, rig.HandleSourceVertices[h]), h};

        std::partial_sort(candidates.begin(),
                          candidates.begin() + static_cast<std::ptrdiff_t>(maxBind),
                          candidates.end(),
                          [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });

        VertexHandleBinding binding{};
        binding.Count = maxBind;

        if (candidates[0].first <= kFloatEpsilon)
        {
            binding.HandleIndices[0] = candidates[0].second;
            binding.Weights[0] = 1.0f;
            binding.Count = 1u;
        }
        else
        {
            float weightSum = 0.0f;
            for (std::uint32_t k = 0u; k < maxBind; ++k)
            {
                const float d = std::max(candidates[k].first, 1.0e-5f);
                const float w = 1.0f / std::pow(d, settings.BindingFalloffSharpness);
                binding.HandleIndices[k] = candidates[k].second;
                binding.Weights[k] = w;
                weightSum += w;
            }
            const float invSum = 1.0f / std::max(weightSum, kFloatEpsilon);
            for (std::uint32_t k = 0u; k < maxBind; ++k)
                binding.Weights[k] *= invSum;
        }
        rig.VertexBindings[v] = binding;
    }

    return rig;
}

// -----------------------------------------------------------------------------
// 2. Cloth Proxy Mesh Skinning
// -----------------------------------------------------------------------------

ProxyMeshSkinningBinding BindMeshToProxy(std::span<const Vector3> renderRestPositions,
                                         std::span<const Vector3> renderRestNormals,
                                         std::span<const Vector3> proxyRestPositions,
                                         std::span<const std::uint32_t> proxyIndices)
{
    ProxyMeshSkinningBinding binding{};
    binding.RestProxyPositions.assign(proxyRestPositions.begin(), proxyRestPositions.end());
    binding.ProxyIndices.assign(proxyIndices.begin(), proxyIndices.end());

    const std::uint32_t renderCount = static_cast<std::uint32_t>(renderRestPositions.size());
    const std::uint32_t proxyVertCount = static_cast<std::uint32_t>(proxyRestPositions.size());
    const std::uint32_t proxyTriCount = static_cast<std::uint32_t>(proxyIndices.size() / 3u);
    binding.VertexBindings.resize(renderCount);

    if (renderCount == 0u || proxyTriCount == 0u)
        return binding;

    std::vector<TriangleFrame> frames(proxyTriCount);
    for (std::uint32_t t = 0u; t < proxyTriCount; ++t)
    {
        const std::uint32_t i0 = proxyIndices[t * 3u + 0u];
        const std::uint32_t i1 = proxyIndices[t * 3u + 1u];
        const std::uint32_t i2 = proxyIndices[t * 3u + 2u];
        if (i0 < proxyVertCount && i1 < proxyVertCount && i2 < proxyVertCount)
            frames[t] = BuildTriangleFrame(proxyRestPositions[i0], proxyRestPositions[i1], proxyRestPositions[i2]);
    }

    struct Candidate
    {
        float DistSq = 0.0f;
        std::uint32_t TriIndex = 0u;
        float U = 1.0f;
        float V = 0.0f;
        float W = 0.0f;
        Vector3 Closest{};
    };

    const std::uint32_t maxBind = std::min(kMaxProxyTrianglesPerVertex, proxyTriCount);
    std::vector<Candidate> candidates;
    candidates.reserve(proxyTriCount);

    for (std::uint32_t v = 0u; v < renderCount; ++v)
    {
        const Vector3& p = renderRestPositions[v];
        const Vector3 n = (v < renderRestNormals.size())
                              ? renderRestNormals[v].NormalizeOr(Vector3{0.0f, 0.0f, 1.0f})
                              : Vector3{0.0f, 0.0f, 1.0f};

        candidates.clear();
        for (std::uint32_t t = 0u; t < proxyTriCount; ++t)
        {
            const std::uint32_t i0 = proxyIndices[t * 3u + 0u];
            const std::uint32_t i1 = proxyIndices[t * 3u + 1u];
            const std::uint32_t i2 = proxyIndices[t * 3u + 2u];
            if (i0 >= proxyVertCount || i1 >= proxyVertCount || i2 >= proxyVertCount)
                continue;

            float bu = 0.0f;
            float bv = 0.0f;
            float bw = 0.0f;
            Vector3 closest{};
            ClosestPointOnTriangle(p,
                                   proxyRestPositions[i0],
                                   proxyRestPositions[i1],
                                   proxyRestPositions[i2],
                                   bu,
                                   bv,
                                   bw,
                                   closest);
            candidates.push_back(Candidate{(p - closest).LengthSquared(), t, bu, bv, bw, closest});
        }

        const std::uint32_t take = std::min(maxBind, static_cast<std::uint32_t>(candidates.size()));
        if (take == 0u)
            continue;

        std::partial_sort(candidates.begin(),
                          candidates.begin() + static_cast<std::ptrdiff_t>(take),
                          candidates.end(),
                          [](const Candidate& lhs, const Candidate& rhs) { return lhs.DistSq < rhs.DistSq; });

        ProxyVertexBinding vb{};
        vb.Count = take;
        float weightSum = 0.0f;
        for (std::uint32_t k = 0u; k < take; ++k)
        {
            const Candidate& c = candidates[k];
            const TriangleFrame& frame = frames[c.TriIndex];
            ProxyTriangleInfluence inf{};
            inf.TriangleIndex = c.TriIndex;
            inf.BaryU = c.U;
            inf.BaryV = c.V;
            inf.BaryW = c.W;
            inf.LocalPositionOffset = WorldToFrame(p - c.Closest, frame);
            inf.LocalNormal = WorldToFrame(n, frame);
            inf.Weight = 1.0f / (std::sqrt(std::max(c.DistSq, 0.0f)) + 1.0e-3f);
            vb.Influences[k] = inf;
            weightSum += inf.Weight;
        }
        const float invSum = 1.0f / std::max(weightSum, kFloatEpsilon);
        for (std::uint32_t k = 0u; k < take; ++k)
            vb.Influences[k].Weight *= invSum;
        binding.VertexBindings[v] = vb;
    }

    return binding;
}

void DeformMeshFromProxy(const ProxyMeshSkinningBinding& binding,
                         std::span<const Vector3> deformedProxyPositions,
                         std::vector<Vector3>& outPositions,
                         std::vector<Vector3>& outNormals)
{
    const std::uint32_t renderCount = static_cast<std::uint32_t>(binding.VertexBindings.size());
    const std::uint32_t proxyVertCount = static_cast<std::uint32_t>(deformedProxyPositions.size());
    const std::uint32_t proxyTriCount = static_cast<std::uint32_t>(binding.ProxyIndices.size() / 3u);

    outPositions.resize(renderCount);
    outNormals.resize(renderCount);
    if (renderCount == 0u || proxyTriCount == 0u)
        return;

    std::vector<TriangleFrame> deformedFrames(proxyTriCount);
    for (std::uint32_t t = 0u; t < proxyTriCount; ++t)
    {
        const std::uint32_t i0 = binding.ProxyIndices[t * 3u + 0u];
        const std::uint32_t i1 = binding.ProxyIndices[t * 3u + 1u];
        const std::uint32_t i2 = binding.ProxyIndices[t * 3u + 2u];
        if (i0 < proxyVertCount && i1 < proxyVertCount && i2 < proxyVertCount)
            deformedFrames[t] = BuildTriangleFrame(deformedProxyPositions[i0],
                                                   deformedProxyPositions[i1],
                                                   deformedProxyPositions[i2]);
    }

    for (std::uint32_t v = 0u; v < renderCount; ++v)
    {
        const ProxyVertexBinding& vb = binding.VertexBindings[v];
        if (vb.Count == 0u)
            continue;

        Vector3 blendedPos{};
        Vector3 blendedNormal{};
        for (std::uint32_t k = 0u; k < vb.Count; ++k)
        {
            const ProxyTriangleInfluence& inf = vb.Influences[k];
            if (inf.TriangleIndex >= proxyTriCount)
                continue;
            const std::uint32_t i0 = binding.ProxyIndices[inf.TriangleIndex * 3u + 0u];
            const std::uint32_t i1 = binding.ProxyIndices[inf.TriangleIndex * 3u + 1u];
            const std::uint32_t i2 = binding.ProxyIndices[inf.TriangleIndex * 3u + 2u];
            if (i0 >= proxyVertCount || i1 >= proxyVertCount || i2 >= proxyVertCount)
                continue;

            const Vector3 anchor = deformedProxyPositions[i0] * inf.BaryU +
                                   deformedProxyPositions[i1] * inf.BaryV +
                                   deformedProxyPositions[i2] * inf.BaryW;
            const TriangleFrame& frame = deformedFrames[inf.TriangleIndex];
            const Vector3 deformedPos = anchor + FrameToWorld(inf.LocalPositionOffset, frame);
            const Vector3 deformedNormal = FrameToWorld(inf.LocalNormal, frame);

            blendedPos = blendedPos + deformedPos * inf.Weight;
            blendedNormal = blendedNormal + deformedNormal * inf.Weight;
        }

        outPositions[v] = blendedPos;
        outNormals[v] = blendedNormal.NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
    }
}

// -----------------------------------------------------------------------------
// 3. Hand-Cloth Interaction Probes
// -----------------------------------------------------------------------------

void UpdateHandProbeFromBonePose(HandClothProbe& probe,
                                 const Vector3& bonePosition,
                                 const Quaternion& boneRotation,
                                 const Vector3& localOutwardDirection)
{
    const Quaternion rot = boneRotation.Normalized();
    probe.Center = bonePosition + rot.Rotate(probe.LocalOffset);
    probe.OutwardFromBodyDirection = rot.Rotate(localOutwardDirection).NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
}

HandProbePushResult ApplyHandClothProbes(std::span<const HandClothProbe> probes,
                                         std::span<const std::uint8_t> pinnedHandles,
                                         std::span<Vector3> handlePositions)
{
    HandProbePushResult result{};
    const std::uint32_t count = static_cast<std::uint32_t>(handlePositions.size());
    if (count == 0u || probes.empty())
        return result;

    for (const HandClothProbe& probe : probes)
    {
        if (!probe.Enabled || !(probe.Radius > 0.0f) || !(probe.Strength > 0.0f) || !(probe.MaxPushDistance > 0.0f))
            continue;

        const Vector3 outwardDir = probe.OutwardFromBodyDirection.NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
        const Vector3 inwardDir = NegateVec3(outwardDir);
        const float rSq = probe.Radius * probe.Radius;

        for (std::uint32_t i = 0u; i < count; ++i)
        {
            if (i < pinnedHandles.size() && pinnedHandles[i] != 0u)
                continue;

            const Vector3 rel = handlePositions[i] - probe.Center;
            const float distSq = rel.LengthSquared();
            if (distSq >= rSq)
                continue;

            // Project onto the probe's outward-from-body axis so displacement is strictly toward the body.
            const float outwardCoord = Vector3::Dot(rel, outwardDir);
            const float perpSq = std::max(distSq - outwardCoord * outwardCoord, 0.0f);
            const float capDepth = std::sqrt(std::max(rSq - perpSq, 0.0f));
            const float penetration = outwardCoord + capDepth;
            if (penetration <= 0.0f)
                continue;

            const float radialFalloff = 1.0f - std::sqrt(std::max(distSq, 0.0f)) / probe.Radius;
            const float pushAmount = std::min(probe.MaxPushDistance, penetration * probe.Strength * (0.35f + 0.65f * radialFalloff));
            if (pushAmount <= kFloatEpsilon)
                continue;

            handlePositions[i] = handlePositions[i] + inwardDir * pushAmount;
            ++result.AffectedHandleCount;
            result.TotalDisplacement += pushAmount;
            result.MaxDisplacement = std::max(result.MaxDisplacement, pushAmount);
        }
    }

    return result;
}

// -----------------------------------------------------------------------------
// 4. Sewing Pattern Triangulation
// -----------------------------------------------------------------------------

double RobustOrient2D(const Vector2& a, const Vector2& b, const Vector2& c)
{
    return Orient2DDouble(Point2D{a.x, a.y}, Point2D{b.x, b.y}, Point2D{c.x, c.y});
}

double RobustInCircle2D(const Vector2& a, const Vector2& b, const Vector2& c, const Vector2& d)
{
    return InCircle2DDouble(Point2D{a.x, a.y}, Point2D{b.x, b.y}, Point2D{c.x, c.y}, Point2D{d.x, d.y});
}

PatternTriangulationResult TriangulateSewingPattern(const SewingPattern& pattern,
                                                    const PatternTriangulationSettings& rawSettings)
{
    PatternTriangulationSettings settings = rawSettings;
    settings.Sanitize();

    PatternTriangulationResult result{};
    if (pattern.Boundary.size() < 3u)
        return result;

    // Ensure outer boundary polygon is CCW for consistent interior/exterior classification.
    std::vector<Point2D> boundaryPoly;
    boundaryPoly.reserve(pattern.Boundary.size());
    double signedArea = 0.0;
    for (size_t i = 0; i < pattern.Boundary.size(); ++i)
    {
        const Vector2& p0 = pattern.Boundary[i];
        const Vector2& p1 = pattern.Boundary[(i + 1u) % pattern.Boundary.size()];
        signedArea += static_cast<double>(p0.x) * static_cast<double>(p1.y) -
                      static_cast<double>(p1.x) * static_cast<double>(p0.y);
        boundaryPoly.push_back(Point2D{p0.x, p0.y});
    }
    if (signedArea < 0.0)
        std::reverse(boundaryPoly.begin(), boundaryPoly.end());

    // Step 1: Collect all raw pattern segments (outer boundary + internal dart/seam segments).
    struct RawSegment
    {
        Point2D A{};
        Point2D B{};
        bool IsBoundary = false;
    };
    std::vector<RawSegment> rawSegments;
    rawSegments.reserve(boundaryPoly.size() + pattern.InternalSegments.size());
    for (size_t i = 0; i < boundaryPoly.size(); ++i)
    {
        rawSegments.push_back(RawSegment{boundaryPoly[i], boundaryPoly[(i + 1u) % boundaryPoly.size()], true});
    }
    for (const PatternSegment& seg : pattern.InternalSegments)
    {
        const Point2D a{seg.Start.x, seg.Start.y};
        const Point2D b{seg.End.x, seg.End.y};
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        if (dx * dx + dy * dy > settings.MergeTolerance * settings.MergeTolerance)
            rawSegments.push_back(RawSegment{a, b, seg.IsBoundary});
    }

    // Step 2: Detect all pairwise intersections (crossings, T-junctions, collinear overlaps)
    // and split each segment into elementary non-crossing subsegments.
    std::vector<std::vector<double>> splitParams(rawSegments.size());
    for (size_t i = 0; i < rawSegments.size(); ++i)
    {
        splitParams[i].push_back(0.0);
        splitParams[i].push_back(1.0);
    }

    auto recordParam = [&](size_t idx, double t) {
        if (t > 1.0e-9 && t < 1.0 - 1.0e-9)
            splitParams[idx].push_back(t);
    };

    for (size_t i = 0; i < rawSegments.size(); ++i)
    {
        const Point2D& a = rawSegments[i].A;
        const Point2D& b = rawSegments[i].B;
        const double rX = b.x - a.x;
        const double rY = b.y - a.y;
        const double rLenSq = rX * rX + rY * rY;
        if (rLenSq <= 1.0e-18)
            continue;

        for (size_t j = i + 1u; j < rawSegments.size(); ++j)
        {
            const Point2D& c = rawSegments[j].A;
            const Point2D& d = rawSegments[j].B;
            const double sX = d.x - c.x;
            const double sY = d.y - c.y;
            const double sLenSq = sX * sX + sY * sY;
            if (sLenSq <= 1.0e-18)
                continue;

            const double denom = rX * sY - rY * sX;
            const double qpX = c.x - a.x;
            const double qpY = c.y - a.y;

            if (std::abs(denom) > 1.0e-12 * std::sqrt(rLenSq * sLenSq))
            {
                const double t = (qpX * sY - qpY * sX) / denom;
                const double u = (qpX * rY - qpY * rX) / denom;
                if (t >= -1.0e-9 && t <= 1.0 + 1.0e-9 && u >= -1.0e-9 && u <= 1.0 + 1.0e-9)
                {
                    recordParam(i, t);
                    recordParam(j, u);
                }
            }
            else
            {
                // Collinear check.
                const double cross = std::abs(qpX * rY - qpY * rX);
                if (cross <= 1.0e-9 * std::sqrt(rLenSq))
                {
                    recordParam(i, ((c.x - a.x) * rX + (c.y - a.y) * rY) / rLenSq);
                    recordParam(i, ((d.x - a.x) * rX + (d.y - a.y) * rY) / rLenSq);
                    recordParam(j, ((a.x - c.x) * sX + (a.y - c.y) * sY) / sLenSq);
                    recordParam(j, ((b.x - c.x) * sX + (b.y - c.y) * sY) / sLenSq);
                }
            }
        }
    }

    // Build deduplicated PSLG vertex and constraint edge lists.
    std::vector<Point2D> points;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> constraintList;
    std::unordered_set<std::uint64_t> constraintSet;
    std::uint32_t splitSegmentCount = 0u;

    for (size_t i = 0; i < rawSegments.size(); ++i)
    {
        auto& params = splitParams[i];
        std::sort(params.begin(), params.end());
        std::vector<double> uniqueParams;
        for (double t : params)
        {
            if (uniqueParams.empty() || std::abs(t - uniqueParams.back()) > 1.0e-8)
                uniqueParams.push_back(std::clamp(t, 0.0, 1.0));
        }

        if (uniqueParams.size() > 2u)
            splitSegmentCount += static_cast<std::uint32_t>(uniqueParams.size() - 2u);

        const Point2D& a = rawSegments[i].A;
        const Point2D& b = rawSegments[i].B;
        for (size_t k = 0; k + 1u < uniqueParams.size(); ++k)
        {
            const double t0 = uniqueParams[k];
            const double t1 = uniqueParams[k + 1u];
            const Point2D p0{a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0};
            const Point2D p1{a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1};

            const std::uint32_t u = FindOrInsertPoint(points, p0, settings.MergeTolerance);
            const std::uint32_t v = FindOrInsertPoint(points, p1, settings.MergeTolerance);
            if (u == v)
                continue;

            const std::uint64_t key = PackUndirectedEdge(u, v);
            if (constraintSet.insert(key).second)
                constraintList.emplace_back(u, v);
        }
    }

    const std::uint32_t pslgVertexCount = static_cast<std::uint32_t>(points.size());
    if (pslgVertexCount < 3u)
        return result;

    // Step 3: Build supertriangle enclosing all PSLG vertices and run Bowyer-Watson.
    double minX = points[0].x;
    double maxX = points[0].x;
    double minY = points[0].y;
    double maxY = points[0].y;
    for (const Point2D& p : points)
    {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    const double span = std::max({maxX - minX, maxY - minY, 1.0});
    const double cx = 0.5 * (minX + maxX);
    const double cy = 0.5 * (minY + maxY);
    const double superDist = span * 25.0;

    const std::uint32_t superA = static_cast<std::uint32_t>(points.size());
    points.push_back(Point2D{cx - superDist, cy - superDist});
    const std::uint32_t superB = static_cast<std::uint32_t>(points.size());
    points.push_back(Point2D{cx + superDist, cy - superDist});
    const std::uint32_t superC = static_cast<std::uint32_t>(points.size());
    points.push_back(Point2D{cx, cy + superDist});

    std::vector<Tri2D> triangles;
    triangles.push_back(Tri2D{{superA, superB, superC}, true});

    for (std::uint32_t v = 0u; v < pslgVertexCount; ++v)
        InsertVertexBowyerWatson(points, triangles, v, nullptr);

    // Step 4: Enforce all PSLG constraint segments via Sloan-style convex quad edge flipping.
    std::unordered_set<std::uint64_t> lockedEdges;
    for (const auto& [u, v] : constraintList)
    {
        EnforceConstraintSegment(points, triangles, u, v, lockedEdges);
        lockedEdges.insert(PackUndirectedEdge(u, v));
    }

    RestoreDelaunayFlips(points, triangles, lockedEdges);

    // Step 5: Remove supertriangle triangles AND classify interior faces strictly inside the boundary.
    std::vector<Tri2D> interiorTriangles;
    interiorTriangles.reserve(triangles.size());
    for (Tri2D tri : triangles)
    {
        if (!tri.Alive)
            continue;
        if (tri.V[0] >= pslgVertexCount || tri.V[1] >= pslgVertexCount || tri.V[2] >= pslgVertexCount)
            continue;
        const Point2D centroid{
            (points[tri.V[0]].x + points[tri.V[1]].x + points[tri.V[2]].x) / 3.0,
            (points[tri.V[0]].y + points[tri.V[1]].y + points[tri.V[2]].y) / 3.0
        };
        if (!PointInPolygonEvenOdd(centroid, boundaryPoly))
            continue;
        EnsureCcw(points, tri);
        if (Orient2DDouble(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]]) > 0.0)
            interiorTriangles.push_back(tri);
    }

    // Drop the 3 supertriangle vertices before Ruppert refinement.
    points.resize(pslgVertexCount);

    // Step 6: Ruppert-style refinement of interior faces only.
    std::uint32_t steinerCount = 0u;
    if (settings.EnableRefinement && settings.MaxSteinerPoints > 0u)
    {
        while (steinerCount < settings.MaxSteinerPoints)
        {
            // 6a. Check encroached constraint subsegments first (diametral circle test).
            int encroachedIdx = -1;
            for (size_t s = 0; s < constraintList.size(); ++s)
            {
                const auto [sa, sb] = constraintList[s];
                const Point2D& pa = points[sa];
                const Point2D& pb = points[sb];
                const double segDx = pb.x - pa.x;
                const double segDy = pb.y - pa.y;
                if (segDx * segDx + segDy * segDy <= (settings.MergeTolerance * 4.0) * (settings.MergeTolerance * 4.0))
                    continue;
                for (std::uint32_t v = 0u; v < static_cast<std::uint32_t>(points.size()); ++v)
                {
                    if (v == sa || v == sb)
                        continue;
                    if (PointStrictlyInSegmentDiametralCircle(points[v], pa, pb))
                    {
                        encroachedIdx = static_cast<int>(s);
                        break;
                    }
                }
                if (encroachedIdx >= 0)
                    break;
            }

            if (encroachedIdx >= 0)
            {
                const auto [sa, sb] = constraintList[static_cast<size_t>(encroachedIdx)];
                const Point2D mid{0.5 * (points[sa].x + points[sb].x), 0.5 * (points[sa].y + points[sb].y)};
                const std::uint32_t midIdx = static_cast<std::uint32_t>(points.size());
                points.push_back(mid);
                SplitConstraintEdgeInTriangulation(points, interiorTriangles, sa, sb, midIdx, lockedEdges);
                constraintList[static_cast<size_t>(encroachedIdx)] = {sa, midIdx};
                constraintList.emplace_back(midIdx, sb);
                RestoreDelaunayFlips(points, interiorTriangles, lockedEdges);
                ++steinerCount;
                continue;
            }

            // 6b. Pick the worst interior triangle violating MinAngleDegrees or MaxArea.
            int worstTri = -1;
            double worstScore = 0.0;
            for (int t = 0; t < static_cast<int>(interiorTriangles.size()); ++t)
            {
                const Tri2D& tri = interiorTriangles[static_cast<size_t>(t)];
                if (!tri.Alive)
                    continue;
                const double minAngle = TriangleMinAngleDegrees(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]]);
                const double area = TriangleArea(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]]);
                double score = 0.0;
                if (minAngle < static_cast<double>(settings.MinAngleDegrees))
                    score = std::max(score, (static_cast<double>(settings.MinAngleDegrees) - minAngle) + 10.0);
                if (area > static_cast<double>(settings.MaxArea))
                    score = std::max(score, area / static_cast<double>(settings.MaxArea));
                if (score > worstScore)
                {
                    worstScore = score;
                    worstTri = t;
                }
            }

            if (worstTri < 0)
                break;

            const Tri2D& bad = interiorTriangles[static_cast<size_t>(worstTri)];
            Point2D cc{};
            if (!ComputeTriangleCircumcenter(points[bad.V[0]], points[bad.V[1]], points[bad.V[2]], cc))
                break;

            // If circumcenter encroaches any constraint segment, split that segment instead.
            int ccEncroached = -1;
            for (size_t s = 0; s < constraintList.size(); ++s)
            {
                const auto [sa, sb] = constraintList[s];
                if (PointStrictlyInSegmentDiametralCircle(cc, points[sa], points[sb]))
                {
                    ccEncroached = static_cast<int>(s);
                    break;
                }
            }

            if (ccEncroached >= 0)
            {
                const auto [sa, sb] = constraintList[static_cast<size_t>(ccEncroached)];
                const Point2D mid{0.5 * (points[sa].x + points[sb].x), 0.5 * (points[sa].y + points[sb].y)};
                const std::uint32_t midIdx = static_cast<std::uint32_t>(points.size());
                points.push_back(mid);
                SplitConstraintEdgeInTriangulation(points, interiorTriangles, sa, sb, midIdx, lockedEdges);
                constraintList[static_cast<size_t>(ccEncroached)] = {sa, midIdx};
                constraintList.emplace_back(midIdx, sb);
                RestoreDelaunayFlips(points, interiorTriangles, lockedEdges);
                ++steinerCount;
                continue;
            }

            // Never insert outside the cloth boundary or too close to an existing vertex.
            if (!PointInPolygonEvenOdd(cc, boundaryPoly))
                break;

            bool tooClose = false;
            const double minSepSq = (settings.MergeTolerance * 10.0) * (settings.MergeTolerance * 10.0);
            for (const Point2D& existing : points)
            {
                const double dx = existing.x - cc.x;
                const double dy = existing.y - cc.y;
                if (dx * dx + dy * dy <= minSepSq)
                {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose)
                break;

            const std::uint32_t newIdx = static_cast<std::uint32_t>(points.size());
            points.push_back(cc);
            InsertVertexBowyerWatson(points, interiorTriangles, newIdx, &lockedEdges);
            RestoreDelaunayFlips(points, interiorTriangles, lockedEdges);
            ++steinerCount;
        }
    }

    // Step 7: Emit verified CCW interior triangles and quality metrics.
    result.Vertices.reserve(points.size());
    for (const Point2D& p : points)
        result.Vertices.emplace_back(static_cast<float>(p.x), static_cast<float>(p.y));

    result.ConstraintEdges = constraintList;
    result.SplitSegmentCount = splitSegmentCount;
    result.SteinerPointCount = steinerCount;

    double minAngleOverall = 180.0;
    double maxAreaOverall = 0.0;
    std::uint32_t invertedCount = 0u;

    for (const Tri2D& tri : interiorTriangles)
    {
        if (!tri.Alive)
            continue;
        const double orient = Orient2DDouble(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]]);
        if (orient <= 0.0)
        {
            ++invertedCount;
            continue;
        }
        result.Indices.push_back(tri.V[0]);
        result.Indices.push_back(tri.V[1]);
        result.Indices.push_back(tri.V[2]);
        minAngleOverall = std::min(minAngleOverall,
                                   TriangleMinAngleDegrees(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]]));
        maxAreaOverall = std::max(maxAreaOverall,
                                  TriangleArea(points[tri.V[0]], points[tri.V[1]], points[tri.V[2]]));
    }

    result.InvertedTriangleCount = invertedCount;
    result.MinAngleDegrees = result.GetTriangleCount() > 0u ? static_cast<float>(minAngleOverall) : 0.0f;
    result.MaxArea = static_cast<float>(maxAreaOverall);
    return result;
}

// -----------------------------------------------------------------------------
// Garment Presets & Live Simulation Session
// -----------------------------------------------------------------------------

const char* GarmentPresetLabel(GarmentPreset preset)
{
    switch (preset)
    {
    case GarmentPreset::PanelSkirt:
        return "Panel Skirt";
    case GarmentPreset::TunicCape:
        return "Tunic Cape";
    case GarmentPreset::FlowingBanner:
        return "Flowing Banner";
    case GarmentPreset::TailoredSleeve:
        return "Tailored Sleeve";
    }
    return "Panel Skirt";
}

GarmentMesh BuildGarmentPreset(GarmentPreset preset)
{
    GarmentMesh mesh{};
    const std::uint32_t cols = 12u;
    const std::uint32_t rows = 10u;

    mesh.Positions.reserve(static_cast<size_t>(cols) * static_cast<size_t>(rows));
    mesh.UVs.reserve(static_cast<size_t>(cols) * static_cast<size_t>(rows));
    mesh.BoneWeights.reserve(static_cast<size_t>(cols) * static_cast<size_t>(rows));
    mesh.Pinned.reserve(static_cast<size_t>(cols) * static_cast<size_t>(rows));

    for (std::uint32_t r = 0u; r < rows; ++r)
    {
        const float v = static_cast<float>(r) / static_cast<float>(rows - 1u);
        for (std::uint32_t c = 0u; c < cols; ++c)
        {
            const float u = static_cast<float>(c) / static_cast<float>(cols - 1u);
            Vector3 p{};
            VertexBoneWeights bw{};
            bool pinned = (r == 0u);

            if (preset == GarmentPreset::PanelSkirt)
            {
                const float angle = (u - 0.5f) * static_cast<float>(kPi * 1.1);
                const float radius = 0.22f + 0.18f * v + 0.02f * std::sin(u * static_cast<float>(kPi * 6.0));
                p = Vector3{std::sin(angle) * radius, 0.9f - 0.65f * v, std::cos(angle) * radius};
                bw.BoneIndices = {0u, 1u, 2u, 0u};
                bw.Weights = {1.0f - v, v * (1.0f - u), v * u, 0.0f};
            }
            else if (preset == GarmentPreset::TunicCape)
            {
                const float width = 0.45f + 0.45f * v;
                const float x = (u - 0.5f) * width;
                const float y = 1.45f - 0.95f * v;
                const float z = -0.15f - 0.08f * v * (1.0f - std::abs(u - 0.5f) * 2.0f);
                p = Vector3{x, y, z};
                bw.BoneIndices = {0u, 1u, 2u, 0u};
                bw.Weights = {std::max(0.0f, 1.0f - v * 1.3f), v * 0.65f, v * 0.35f, 0.0f};
            }
            else if (preset == GarmentPreset::FlowingBanner)
            {
                const float x = (u - 0.5f) * 0.65f;
                const float y = 1.6f - 1.1f * v;
                const float z = 0.03f * std::sin(v * static_cast<float>(kPi * 2.0));
                p = Vector3{x, y, z};
                bw.BoneIndices = {0u, 1u, 0u, 0u};
                bw.Weights = {1.0f - v, v, 0.0f, 0.0f};
            }
            else
            {
                const float angle = u * static_cast<float>(kPi * 2.0);
                const float radius = 0.14f - 0.04f * v;
                p = Vector3{std::cos(angle) * radius, 1.1f - 0.5f * v, std::sin(angle) * radius};
                bw.BoneIndices = {0u, 1u, 0u, 0u};
                bw.Weights = {1.0f - v, v, 0.0f, 0.0f};
            }

            bw.Normalize();
            mesh.Positions.push_back(p);
            mesh.UVs.emplace_back(u, v);
            mesh.BoneWeights.push_back(bw);
            mesh.Pinned.push_back(pinned);
        }
    }

    AppendQuadMesh(mesh, cols, rows, false);
    mesh.RecomputeNormals();
    return mesh;
}

SewingPattern BuildSewingPatternPreset(GarmentPreset preset, bool includeDartSeams)
{
    SewingPattern pattern{};
    if (preset == GarmentPreset::PanelSkirt)
    {
        pattern.Boundary = {
            Vector2{-0.35f, 0.0f},
            Vector2{0.35f, 0.0f},
            Vector2{0.55f, 0.75f},
            Vector2{-0.55f, 0.75f}
        };
    }
    else if (preset == GarmentPreset::TunicCape)
    {
        pattern.Boundary = {
            Vector2{-0.28f, 0.0f},
            Vector2{0.28f, 0.0f},
            Vector2{0.62f, 0.9f},
            Vector2{0.0f, 1.05f},
            Vector2{-0.62f, 0.9f}
        };
    }
    else if (preset == GarmentPreset::FlowingBanner)
    {
        pattern.Boundary = {
            Vector2{-0.32f, 0.0f},
            Vector2{0.32f, 0.0f},
            Vector2{0.32f, 0.85f},
            Vector2{0.0f, 1.05f},
            Vector2{-0.32f, 0.85f}
        };
    }
    else
    {
        pattern.Boundary = {
            Vector2{-0.3f, 0.0f},
            Vector2{0.3f, 0.0f},
            Vector2{0.22f, 0.7f},
            Vector2{-0.22f, 0.7f}
        };
    }

    if (includeDartSeams)
    {
        // Include crossing internal seam/dart lines to exercise planar segment splitting.
        pattern.InternalSegments.push_back(PatternSegment{Vector2{-0.18f, 0.15f}, Vector2{0.18f, 0.55f}, false});
        pattern.InternalSegments.push_back(PatternSegment{Vector2{0.18f, 0.15f}, Vector2{-0.18f, 0.55f}, false});
    }

    return pattern;
}

void GarmentClothSession::Rebuild(const GarmentClothSettings& rawSettings)
{
    m_Settings = rawSettings;
    m_Settings.Sanitize();
    m_TimeSeconds = 0.0f;

    m_RenderMesh = BuildGarmentPreset(m_Settings.Preset);

    ClothRigSettings rigSettings{};
    rigSettings.TargetHandleCount = m_Settings.HandleCount;
    m_Rig = BuildAutomaticClothRig(m_RenderMesh, rigSettings);

    m_ProxyBinding = BindMeshToProxy(m_RenderMesh.Positions,
                                     m_RenderMesh.Normals,
                                     m_Rig.HandleRestPositions,
                                     m_Rig.ProxyIndices);

    const SewingPattern pattern = BuildSewingPatternPreset(m_Settings.Preset, m_Settings.IncludeDartSeams);
    PatternTriangulationSettings triSettings{};
    triSettings.MinAngleDegrees = m_Settings.PatternMinAngleDegrees;
    triSettings.MaxArea = m_Settings.PatternMaxArea;
    m_PatternResult = TriangulateSewingPattern(pattern, triSettings);

    Physics::ClothVbdSettings vbdSettings{};
    vbdSettings.StretchStiffness = m_Settings.StretchStiffness;
    vbdSettings.ShearStiffness = m_Settings.StretchStiffness * 0.5f;
    vbdSettings.BendStiffness = m_Settings.StretchStiffness * 0.12f;
    vbdSettings.ContactRadius = m_Settings.ContactRadius;
    vbdSettings.IterationsPerSubstep = m_Settings.VbdIterations;
    vbdSettings.Substeps = 2u;

    std::vector<float> masses(m_Rig.GetHandleCount(), 0.05f);
    for (std::uint32_t i = 0u; i < m_Rig.GetHandleCount(); ++i)
    {
        if (m_Rig.HandlePinned[i])
            masses[i] = 0.0f;
    }

    m_Solver.InitializeCustomMesh(m_Rig.HandleRestPositions, m_Rig.ProxyIndices, masses, vbdSettings);

    m_HandProbe = HandClothProbe{};
    m_HandProbe.Center = Vector3{0.0f, 0.65f, 0.32f};
    m_HandProbe.OutwardFromBodyDirection = Vector3{0.0f, 0.0f, 1.0f};
    m_HandProbe.Radius = 0.22f;
    m_HandProbe.Strength = m_Settings.HandProbeStrength;
    m_HandProbe.Enabled = m_Settings.EnableHandProbe;

    m_DeformedPositions = m_RenderMesh.Positions;
    m_DeformedNormals = m_RenderMesh.Normals;

    StepSimulation(1.0f / 60.0f);
}

void GarmentClothSession::StepSimulation(float deltaTime)
{
    if (m_Rig.GetHandleCount() == 0u || !(deltaTime > 0.0f))
        return;

    m_TimeSeconds += deltaTime;
    const Vector3 wind{
        0.35f * std::sin(m_TimeSeconds * 1.8f),
        0.0f,
        0.55f * std::cos(m_TimeSeconds * 1.3f)
    };
    m_Solver.Step(deltaTime, Vector3{0.0f, -9.81f, 0.0f}, wind);

    std::uint32_t affectedHandles = 0u;
    if (m_Settings.EnableHandProbe)
    {
        m_HandProbe.Enabled = true;
        m_HandProbe.Strength = m_Settings.HandProbeStrength;
        const Vector3 bonePos{0.12f * std::sin(m_TimeSeconds * 2.0f), 0.72f, 0.24f};
        UpdateHandProbeFromBonePose(m_HandProbe, bonePos, Quaternion::Identity(), Vector3{0.0f, 0.0f, 1.0f});

        std::vector<Vector3> handlePositions = m_Solver.GetPositions();
        std::vector<std::uint8_t> pinnedFlags(m_Rig.HandlePinned.size(), 0u);
        for (std::size_t i = 0; i < m_Rig.HandlePinned.size(); ++i)
            pinnedFlags[i] = m_Rig.HandlePinned[i] ? 1u : 0u;
        const HandProbePushResult push = ApplyHandClothProbes(
            std::span<const HandClothProbe>(&m_HandProbe, 1u),
            pinnedFlags,
            handlePositions);
        affectedHandles = push.AffectedHandleCount;
        for (std::uint32_t i = 0u; i < m_Rig.GetHandleCount(); ++i)
        {
            if (!m_Rig.HandlePinned[i])
                m_Solver.SetVertexPosition(i, handlePositions[i], false);
        }
    }

    DeformMeshFromProxy(m_ProxyBinding, m_Solver.GetPositions(), m_DeformedPositions, m_DeformedNormals);

    const Physics::ClothVbdTelemetry& vbd = m_Solver.GetLastTelemetry();
    m_Telemetry.RenderVertexCount = m_RenderMesh.GetVertexCount();
    m_Telemetry.RenderTriangleCount = m_RenderMesh.GetTriangleCount();
    m_Telemetry.HandleCount = m_Rig.GetHandleCount();
    m_Telemetry.ProxyTriangleCount = m_Rig.GetProxyTriangleCount();
    m_Telemetry.PatternTriangleCount = m_PatternResult.GetTriangleCount();
    m_Telemetry.PatternSteinerPoints = m_PatternResult.SteinerPointCount;
    m_Telemetry.PatternSplitSegments = m_PatternResult.SplitSegmentCount;
    m_Telemetry.PatternInvertedTriangles = m_PatternResult.InvertedTriangleCount;
    m_Telemetry.VbdColorBatches = vbd.ColorBatchCount;
    m_Telemetry.VbdIterations = vbd.TotalIterations;
    m_Telemetry.ActiveBarrierContacts = vbd.ActiveBarrierCount;
    m_Telemetry.HandProbeAffectedHandles = affectedHandles;
    m_Telemetry.TotalEnergy = vbd.FinalEnergy;
    m_Telemetry.PatternMinAngleDegrees = m_PatternResult.MinAngleDegrees;
}

} // namespace GameEngine::GarmentCloth
