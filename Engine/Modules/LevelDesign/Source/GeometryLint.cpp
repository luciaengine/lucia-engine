#include "LevelDesign/GeometryLint.h"

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3F64.h"
#include "Types/DisjointSets.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <utility>

namespace GameEngine::LevelDesign
{
namespace
{

using Mathematics::Vector3;
using Mathematics::Vector3F64;

struct Vec2d
{
    double X = 0.0;
    double Y = 0.0;
};

Vector3 TransformPoint(const Mathematics::Matrix4x4& transform, const Vector3& point)
{
    return transform.TransformPoint(point);
}

struct QuantizedVertex
{
    int64_t X = 0;
    int64_t Y = 0;
    int64_t Z = 0;

    bool operator==(const QuantizedVertex& other) const = default;
};

struct QuantizedVertexHash
{
    std::size_t operator()(const QuantizedVertex& v) const noexcept
    {
        uint64_t h = Hashing::kFnv1a64OffsetBasis;
        h = Hashing::Fnv1a64Value(h, v.X);
        h = Hashing::Fnv1a64Value(h, v.Y);
        h = Hashing::Fnv1a64Value(h, v.Z);
        return static_cast<std::size_t>(h);
    }
};

struct EdgeKey
{
    uint64_t A = 0;
    uint64_t B = 0;

    bool operator==(const EdgeKey& other) const = default;
};

struct EdgeKeyHash
{
    std::size_t operator()(const EdgeKey& e) const noexcept
    {
        uint64_t h = Hashing::kFnv1a64OffsetBasis;
        h = Hashing::Fnv1a64Value(h, e.A);
        h = Hashing::Fnv1a64Value(h, e.B);
        return static_cast<std::size_t>(h);
    }
};

QuantizedVertex QuantizePosition(const Vector3& p, double quantum = 1e-4)
{
    const double inv = 1.0 / quantum;
    return {
        static_cast<int64_t>(std::llround(static_cast<double>(p.x) * inv)),
        static_cast<int64_t>(std::llround(static_cast<double>(p.y) * inv)),
        static_cast<int64_t>(std::llround(static_cast<double>(p.z) * inv)),
    };
}

struct PrecomputedTri
{
    std::array<Vector3F64, 3> P{};
    Vector3F64 Normal{};
    Vector3F64 Min{};
    Vector3F64 Max{};
    double Area = 0.0;
    double PlaneD = 0.0;
    bool Valid = false;
};

PrecomputedTri PrecomputeTriangle(const LintTriangle& tri)
{
    PrecomputedTri out{};
    out.P[0] = Vector3F64(tri.Positions[0]);
    out.P[1] = Vector3F64(tri.Positions[1]);
    out.P[2] = Vector3F64(tri.Positions[2]);

    const Vector3F64 e1 = out.P[1] - out.P[0];
    const Vector3F64 e2 = out.P[2] - out.P[0];
    const Vector3F64 cross = Vector3F64::Cross(e1, e2);
    const double len = cross.Length();
    if (len <= 1e-12)
    {
        return out;
    }

    out.Normal = cross / len;
    out.Area = 0.5 * len;
    out.PlaneD = Vector3F64::Dot(out.Normal, out.P[0]);
    out.Min = Vector3F64(
        std::min({out.P[0].X, out.P[1].X, out.P[2].X}),
        std::min({out.P[0].Y, out.P[1].Y, out.P[2].Y}),
        std::min({out.P[0].Z, out.P[1].Z, out.P[2].Z}));
    out.Max = Vector3F64(
        std::max({out.P[0].X, out.P[1].X, out.P[2].X}),
        std::max({out.P[0].Y, out.P[1].Y, out.P[2].Y}),
        std::max({out.P[0].Z, out.P[1].Z, out.P[2].Z}));
    out.Valid = true;
    return out;
}

bool RayIntersectsTriangle(
    const Vector3F64& origin,
    const Vector3F64& dir,
    const PrecomputedTri& tri,
    double maxDistance,
    double& outT)
{
    if (!tri.Valid)
    {
        return false;
    }
    const double kEps = 1e-9;
    const Vector3F64 e1 = tri.P[1] - tri.P[0];
    const Vector3F64 e2 = tri.P[2] - tri.P[0];
    const Vector3F64 h = Vector3F64::Cross(dir, e2);
    const double a = Vector3F64::Dot(e1, h);
    if (std::abs(a) < kEps)
    {
        return false;
    }
    const double f = 1.0 / a;
    const Vector3F64 s = origin - tri.P[0];
    const double u = f * Vector3F64::Dot(s, h);
    if (u < -1e-7 || u > 1.0 + 1e-7)
    {
        return false;
    }
    const Vector3F64 q = Vector3F64::Cross(s, e1);
    const double v = f * Vector3F64::Dot(dir, q);
    if (v < -1e-7 || u + v > 1.0 + 1e-7)
    {
        return false;
    }
    const double t = f * Vector3F64::Dot(e2, q);
    if (t > 1e-6 && t <= maxDistance)
    {
        outT = t;
        return true;
    }
    return false;
}

void BuildOrthonormalBasis(const Vector3F64& n, Vector3F64& outU, Vector3F64& outV)
{
    const Vector3F64 ref = (std::abs(n.Y) < 0.9) ? Vector3F64(0.0, 1.0, 0.0) : Vector3F64(1.0, 0.0, 0.0);
    outU = Vector3F64::Cross(ref, n).Normalize();
    outV = Vector3F64::Cross(n, outU).Normalize();
}

Vec2d ProjectTo2D(const Vector3F64& p, const Vector3F64& origin, const Vector3F64& u, const Vector3F64& v)
{
    const Vector3F64 d = p - origin;
    return {Vector3F64::Dot(d, u), Vector3F64::Dot(d, v)};
}

double Cross2D(const Vec2d& a, const Vec2d& b)
{
    return a.X * b.Y - a.Y * b.X;
}

double SignedPolygonArea2D(const std::vector<Vec2d>& poly)
{
    if (poly.size() < 3)
    {
        return 0.0;
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < poly.size(); ++i)
    {
        const Vec2d& a = poly[i];
        const Vec2d& b = poly[(i + 1) % poly.size()];
        sum += Cross2D(a, b);
    }
    return 0.5 * sum;
}

std::vector<Vec2d> ClipPolygonAgainstEdge(
    const std::vector<Vec2d>& subject,
    const Vec2d& edgeA,
    const Vec2d& edgeB)
{
    if (subject.empty())
    {
        return {};
    }
    const Vec2d edge{edgeB.X - edgeA.X, edgeB.Y - edgeA.Y};
    auto inside = [&](const Vec2d& p) {
        return Cross2D(edge, Vec2d{p.X - edgeA.X, p.Y - edgeA.Y}) >= -1e-12;
    };
    auto intersect = [&](const Vec2d& s, const Vec2d& e) {
        const Vec2d se{e.X - s.X, e.Y - s.Y};
        const double denom = Cross2D(se, edge);
        if (std::abs(denom) < 1e-15)
        {
            return s;
        }
        const Vec2d sa{edgeA.X - s.X, edgeA.Y - s.Y};
        const double t = Cross2D(sa, edge) / denom;
        return Vec2d{s.X + se.X * t, s.Y + se.Y * t};
    };

    std::vector<Vec2d> output;
    output.reserve(subject.size() + 1);
    Vec2d s = subject.back();
    bool sIn = inside(s);
    for (const Vec2d& e : subject)
    {
        const bool eIn = inside(e);
        if (eIn)
        {
            if (!sIn)
            {
                output.push_back(intersect(s, e));
            }
            output.push_back(e);
        }
        else if (sIn)
        {
            output.push_back(intersect(s, e));
        }
        s = e;
        sIn = eIn;
    }
    return output;
}

bool ComputeCoplanarOverlap(
    const PrecomputedTri& a,
    const PrecomputedTri& b,
    double& outArea,
    Vector3F64& outCentroid)
{
    Vector3F64 u{};
    Vector3F64 v{};
    BuildOrthonormalBasis(a.Normal, u, v);
    const Vector3F64 origin = a.P[0];

    std::vector<Vec2d> poly = {
        ProjectTo2D(a.P[0], origin, u, v),
        ProjectTo2D(a.P[1], origin, u, v),
        ProjectTo2D(a.P[2], origin, u, v),
    };
    if (SignedPolygonArea2D(poly) < 0.0)
    {
        std::reverse(poly.begin(), poly.end());
    }

    std::vector<Vec2d> clip = {
        ProjectTo2D(b.P[0], origin, u, v),
        ProjectTo2D(b.P[1], origin, u, v),
        ProjectTo2D(b.P[2], origin, u, v),
    };
    if (SignedPolygonArea2D(clip) < 0.0)
    {
        std::reverse(clip.begin(), clip.end());
    }

    for (std::size_t i = 0; i < clip.size() && !poly.empty(); ++i)
    {
        poly = ClipPolygonAgainstEdge(poly, clip[i], clip[(i + 1) % clip.size()]);
    }

    const double area = std::abs(SignedPolygonArea2D(poly));
    if (area <= 1e-12 || poly.size() < 3)
    {
        return false;
    }

    Vec2d c2d{};
    double signedArea2 = 0.0;
    for (std::size_t i = 0; i < poly.size(); ++i)
    {
        const Vec2d& p0 = poly[i];
        const Vec2d& p1 = poly[(i + 1) % poly.size()];
        const double cross = Cross2D(p0, p1);
        signedArea2 += cross;
        c2d.X += (p0.X + p1.X) * cross;
        c2d.Y += (p0.Y + p1.Y) * cross;
    }
    if (std::abs(signedArea2) <= 1e-15)
    {
        return false;
    }
    c2d.X /= (3.0 * signedArea2);
    c2d.Y /= (3.0 * signedArea2);

    outArea = area;
    outCentroid = origin + u * c2d.X + v * c2d.Y;
    return true;
}

struct ClosedShell
{
    uint32 SourceId = 0;
    std::vector<uint32> TriangleIndices;
    Vector3F64 Min{};
    Vector3F64 Max{};
    Vector3F64 Centroid{};
    double SignedVolume = 0.0;
};

std::vector<ClosedShell> BuildClosedShells(
    std::span<const LintTriangle> triangles,
    const std::vector<PrecomputedTri>& precomputed)
{
    std::unordered_map<uint32, std::vector<uint32>> bySource;
    for (uint32 i = 0; i < static_cast<uint32>(triangles.size()); ++i)
    {
        if (precomputed[i].Valid)
        {
            bySource[triangles[i].SourceId].push_back(i);
        }
    }

    std::vector<ClosedShell> shells;
    for (const auto& [sourceId, indices] : bySource)
    {
        const std::size_t count = indices.size();
        if (count < 4)
        {
            continue;
        }

        // Quantize vertices within this source to form topological edges.
        std::unordered_map<QuantizedVertex, uint64_t, QuantizedVertexHash> vertexIds;
        uint64_t nextVid = 0;
        auto getVid = [&](const Vector3& p) {
            const QuantizedVertex q = QuantizePosition(p);
            const auto [it, inserted] = vertexIds.emplace(q, nextVid);
            if (inserted)
            {
                ++nextVid;
            }
            return it->second;
        };

        std::unordered_map<EdgeKey, std::vector<uint32>, EdgeKeyHash> edgeOwners;
        DisjointSets dsu(count);
        for (uint32 local = 0; local < static_cast<uint32>(count); ++local)
        {
            const LintTriangle& tri = triangles[indices[local]];
            const std::array<uint64_t, 3> vids = {
                getVid(tri.Positions[0]),
                getVid(tri.Positions[1]),
                getVid(tri.Positions[2]),
            };
            for (int e = 0; e < 3; ++e)
            {
                uint64_t a = vids[e];
                uint64_t b = vids[(e + 1) % 3];
                if (a == b)
                {
                    continue;
                }
                if (a > b)
                {
                    std::swap(a, b);
                }
                auto& owners = edgeOwners[EdgeKey{a, b}];
                for (uint32 other : owners)
                {
                    dsu.Join(local, other);
                }
                owners.push_back(local);
            }
        }

        std::unordered_map<uint32, std::vector<uint32>> components;
        for (uint32 local = 0; local < static_cast<uint32>(count); ++local)
        {
            components[dsu.Find(local)].push_back(local);
        }

        std::unordered_map<uint32, bool> componentOpen;
        for (const auto& [edge, owners] : edgeOwners)
        {
            (void)edge;
            if (owners.size() < 2)
            {
                componentOpen[dsu.Find(owners[0])] = true;
            }
        }

        for (const auto& [root, localList] : components)
        {
            if (componentOpen.contains(root) || localList.size() < 4)
            {
                continue;
            }

            ClosedShell shell{};
            shell.SourceId = sourceId;
            shell.TriangleIndices.reserve(localList.size());

            Vector3F64 minP(
                std::numeric_limits<double>::infinity(),
                std::numeric_limits<double>::infinity(),
                std::numeric_limits<double>::infinity());
            Vector3F64 maxP(
                -std::numeric_limits<double>::infinity(),
                -std::numeric_limits<double>::infinity(),
                -std::numeric_limits<double>::infinity());
            Vector3F64 centroidSum{};
            double volumeSum = 0.0;

            for (uint32 local : localList)
            {
                const uint32 globalIdx = indices[local];
                const PrecomputedTri& pt = precomputed[globalIdx];
                shell.TriangleIndices.push_back(globalIdx);
                minP = Vector3F64(std::min(minP.X, pt.Min.X), std::min(minP.Y, pt.Min.Y), std::min(minP.Z, pt.Min.Z));
                maxP = Vector3F64(std::max(maxP.X, pt.Max.X), std::max(maxP.Y, pt.Max.Y), std::max(maxP.Z, pt.Max.Z));
                centroidSum = centroidSum + (pt.P[0] + pt.P[1] + pt.P[2]) / 3.0;
                volumeSum += Vector3F64::Dot(pt.P[0], Vector3F64::Cross(pt.P[1], pt.P[2])) / 6.0;
            }

            shell.Min = minP;
            shell.Max = maxP;
            shell.Centroid = centroidSum / static_cast<double>(localList.size());
            shell.SignedVolume = volumeSum;
            shells.push_back(std::move(shell));
        }
    }
    return shells;
}

bool PointInsideShell(
    const Vector3F64& point,
    const ClosedShell& shell,
    const std::vector<PrecomputedTri>& precomputed)
{
    constexpr double kMargin = 1e-6;
    if (point.X <= shell.Min.X + kMargin || point.X >= shell.Max.X - kMargin ||
        point.Y <= shell.Min.Y + kMargin || point.Y >= shell.Max.Y - kMargin ||
        point.Z <= shell.Min.Z + kMargin || point.Z >= shell.Max.Z - kMargin)
    {
        return false;
    }

    // Use a skewed ray direction to minimize grazing hits on axis-aligned edges.
    const Vector3F64 dir = Vector3F64(0.577350269, 0.707106781, 0.408248290).Normalize();
    uint32 hits = 0;
    for (uint32 triIdx : shell.TriangleIndices)
    {
        double t = 0.0;
        if (RayIntersectsTriangle(point, dir, precomputed[triIdx], 1e9, t))
        {
            ++hits;
        }
    }
    return (hits % 2u) == 1u;
}

bool BoundsOverlapWithGap(const PrecomputedTri& a, const PrecomputedTri& b, double pad)
{
    return (a.Min.X - pad <= b.Max.X && a.Max.X + pad >= b.Min.X) &&
           (a.Min.Y - pad <= b.Max.Y && a.Max.Y + pad >= b.Min.Y) &&
           (a.Min.Z - pad <= b.Max.Z && a.Max.Z + pad >= b.Min.Z);
}

bool SameTriangleLook(const LintTriangle& a, const LintTriangle& b)
{
    return a.MaterialSlot == b.MaterialSlot && a.ColorRgba == b.ColorRgba;
}

} // namespace

std::vector<LintTriangle> ExtractLintTriangles(
    const PolyMesh& mesh,
    uint32 sourceId,
    const Mathematics::Matrix4x4& transform)
{
    std::vector<LintTriangle> result;
    for (const PolyFace& face : mesh.Faces)
    {
        if (face.CornerCount < 3 || face.FirstCorner + face.CornerCount > mesh.Corners.size())
        {
            continue;
        }
        const uint32 i0 = mesh.Corners[face.FirstCorner];
        if (i0 >= mesh.Positions.size())
        {
            continue;
        }
        const Vector3 p0 = TransformPoint(transform, mesh.Positions[i0]);
        const uint32 c0 = (i0 < mesh.VertexColors.size()) ? mesh.VertexColors[i0] : 0xFFFFFFFFu;
        for (uint32 k = 1; k + 1 < face.CornerCount; ++k)
        {
            const uint32 i1 = mesh.Corners[face.FirstCorner + k];
            const uint32 i2 = mesh.Corners[face.FirstCorner + k + 1];
            if (i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            {
                continue;
            }
            LintTriangle tri{};
            tri.Positions = {
                p0,
                TransformPoint(transform, mesh.Positions[i1]),
                TransformPoint(transform, mesh.Positions[i2]),
            };
            tri.MaterialSlot = face.MaterialSlot;
            tri.ColorRgba = c0;
            tri.SourceId = sourceId;
            result.push_back(tri);
        }
    }
    return result;
}

std::vector<LintTriangle> ExtractLintTriangles(
    const BuiltLevelMesh& mesh,
    uint32 sourceId,
    const Mathematics::Matrix4x4& transform)
{
    const std::size_t triCount = mesh.Indices.size() / 3u;
    std::vector<LintTriangle> result;
    result.reserve(triCount);
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const uint32 i0 = mesh.Indices[t * 3u];
        const uint32 i1 = mesh.Indices[t * 3u + 1u];
        const uint32 i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Vertices.size() || i1 >= mesh.Vertices.size() || i2 >= mesh.Vertices.size())
        {
            continue;
        }
        LintTriangle tri{};
        tri.Positions = {
            TransformPoint(transform, mesh.Vertices[i0].Position),
            TransformPoint(transform, mesh.Vertices[i1].Position),
            TransformPoint(transform, mesh.Vertices[i2].Position),
        };
        tri.MaterialSlot = (t < mesh.TriangleMaterialSlots.size()) ? mesh.TriangleMaterialSlots[t] : 0u;
        tri.ColorRgba = mesh.Vertices[i0].Color;
        tri.SourceId = sourceId;
        result.push_back(tri);
    }
    return result;
}

std::size_t ZFightLintResult::VisibleClashCount() const
{
    return static_cast<std::size_t>(std::count_if(
        Clashes.begin(), Clashes.end(), [](const ZFightClash& c) { return !c.SameLook; }));
}

std::size_t ZFightLintResult::SameLookClashCount() const
{
    return static_cast<std::size_t>(std::count_if(
        Clashes.begin(), Clashes.end(), [](const ZFightClash& c) { return c.SameLook; }));
}

ZFightLintResult FindZFighting(
    std::span<const LintTriangle> triangles,
    const ZFightLintOptions& options)
{
    ZFightLintResult result;
    const std::size_t count = triangles.size();
    if (count < 2)
    {
        return result;
    }

    std::vector<PrecomputedTri> precomputed(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        precomputed[i] = PrecomputeTriangle(triangles[i]);
    }

    std::vector<ClosedShell> positiveShells;
    if (options.IgnoreBuried)
    {
        for (ClosedShell& shell : BuildClosedShells(triangles, precomputed))
        {
            if (shell.SignedVolume > 1e-6)
            {
                positiveShells.push_back(std::move(shell));
            }
        }
    }

    const double maxGap = static_cast<double>(options.MaxPlaneGap);
    const double minArea = static_cast<double>(options.MinOverlapArea);
    const double minAlign = static_cast<double>(options.MinNormalAlignment);
    const double hiddenY = static_cast<double>(options.HiddenBelowY);

    std::vector<uint32> order;
    order.reserve(count);
    for (uint32 i = 0; i < static_cast<uint32>(count); ++i)
    {
        const PrecomputedTri& pt = precomputed[i];
        if (!pt.Valid)
        {
            continue;
        }
        if (pt.Normal.Y < -0.5 && pt.Max.Y <= hiddenY)
        {
            continue;
        }
        order.push_back(i);
    }

    std::sort(order.begin(), order.end(), [&](uint32 a, uint32 b) {
        return precomputed[a].Min.X < precomputed[b].Min.X;
    });

    for (std::size_t oi = 0; oi < order.size(); ++oi)
    {
        const uint32 ia = order[oi];
        const PrecomputedTri& a = precomputed[ia];
        for (std::size_t oj = oi + 1; oj < order.size(); ++oj)
        {
            const uint32 ib = order[oj];
            const PrecomputedTri& b = precomputed[ib];
            if (b.Min.X > a.Max.X + maxGap)
            {
                break;
            }
            if (!BoundsOverlapWithGap(a, b, maxGap))
            {
                continue;
            }
            if (Vector3F64::Dot(a.Normal, b.Normal) < minAlign)
            {
                continue;
            }

            const double gap0 = std::abs(Vector3F64::Dot(a.Normal, b.P[0]) - a.PlaneD);
            const double gap1 = std::abs(Vector3F64::Dot(a.Normal, b.P[1]) - a.PlaneD);
            const double gap2 = std::abs(Vector3F64::Dot(a.Normal, b.P[2]) - a.PlaneD);
            const double planeGap = std::max({gap0, gap1, gap2});
            if (planeGap >= maxGap)
            {
                continue;
            }

            double overlapArea = 0.0;
            Vector3F64 centroid{};
            if (!ComputeCoplanarOverlap(a, b, overlapArea, centroid) || overlapArea < minArea)
            {
                continue;
            }

            if (options.IgnoreBuried)
            {
                bool buried = false;
                for (const ClosedShell& shell : positiveShells)
                {
                    if (PointInsideShell(centroid, shell, precomputed))
                    {
                        buried = true;
                        break;
                    }
                }
                if (buried)
                {
                    continue;
                }
            }

            ++result.TotalClashes;
            if (result.Clashes.size() < options.MaxClashes)
            {
                ZFightClash clash{};
                clash.Centroid = static_cast<Vector3>(centroid);
                clash.Normal = static_cast<Vector3>(a.Normal);
                clash.OverlapArea = static_cast<float>(overlapArea);
                clash.PlaneGap = static_cast<float>(planeGap);
                clash.Triangles = {ia, ib};
                clash.Sources = {triangles[ia].SourceId, triangles[ib].SourceId};
                clash.SameLook = SameTriangleLook(triangles[ia], triangles[ib]);
                result.Clashes.push_back(clash);
            }
        }
    }

    return result;
}

InsideOutLintResult FindInsideOutBodies(
    std::span<const LintTriangle> triangles,
    const InsideOutLintOptions& options)
{
    InsideOutLintResult result;
    std::vector<PrecomputedTri> precomputed(triangles.size());
    for (std::size_t i = 0; i < triangles.size(); ++i)
    {
        precomputed[i] = PrecomputeTriangle(triangles[i]);
    }

    const std::vector<ClosedShell> shells = BuildClosedShells(triangles, precomputed);
    const double minVol = static_cast<double>(options.MinAbsVolume);

    for (std::size_t i = 0; i < shells.size(); ++i)
    {
        const ClosedShell& shell = shells[i];
        if (shell.SignedVolume >= -minVol)
        {
            continue;
        }

        if (options.AllowEnclosedHollows)
        {
            bool enclosed = false;
            for (std::size_t j = 0; j < shells.size(); ++j)
            {
                if (i == j || shells[j].SourceId != shell.SourceId)
                {
                    continue;
                }
                if (shells[j].SignedVolume > -shell.SignedVolume &&
                    PointInsideShell(shell.Centroid, shells[j], precomputed))
                {
                    enclosed = true;
                    break;
                }
            }
            if (enclosed)
            {
                continue;
            }
        }

        InsideOutBodyIssue issue{};
        issue.SourceId = shell.SourceId;
        issue.TriangleCount = static_cast<uint32>(shell.TriangleIndices.size());
        issue.SignedVolume = shell.SignedVolume;
        issue.Centroid = static_cast<Vector3>(shell.Centroid);
        result.Issues.push_back(issue);
    }

    return result;
}

TurnedOverLintResult FindTurnedOverSurfaces(
    std::span<const LintTriangle> triangles,
    const TurnedOverLintOptions& options)
{
    TurnedOverLintResult result;
    const std::size_t count = triangles.size();
    std::vector<PrecomputedTri> precomputed(count);
    std::unordered_map<uint32, std::vector<uint32>> bySource;
    for (uint32 i = 0; i < static_cast<uint32>(count); ++i)
    {
        precomputed[i] = PrecomputeTriangle(triangles[i]);
        if (precomputed[i].Valid)
        {
            bySource[triangles[i].SourceId].push_back(i);
        }
    }

    const Vector3F64 up(0.0, 1.0, 0.0);
    const double minDown = static_cast<double>(options.MinDownwardDot);
    const double minArea = static_cast<double>(options.MinArea);
    const double maxDist = static_cast<double>(options.RayMaxDistance);

    for (uint32 i = 0; i < static_cast<uint32>(count); ++i)
    {
        const PrecomputedTri& pt = precomputed[i];
        if (!pt.Valid || pt.Area < minArea || pt.Normal.Y > -minDown)
        {
            continue;
        }

        const Vector3F64 centroid = (pt.P[0] + pt.P[1] + pt.P[2]) / 3.0;
        const Vector3F64 origin = centroid + up * 1e-4;
        bool hasCoverAbove = false;
        const auto& sameSource = bySource[triangles[i].SourceId];
        for (uint32 j : sameSource)
        {
            if (j == i)
            {
                continue;
            }
            const PrecomputedTri& other = precomputed[j];
            if (other.Normal.Y <= 0.0)
            {
                continue;
            }
            double t = 0.0;
            if (RayIntersectsTriangle(origin, up, other, maxDist, t))
            {
                hasCoverAbove = true;
                break;
            }
        }

        if (!hasCoverAbove)
        {
            ++result.TotalIssues;
            if (result.Issues.size() < options.MaxIssues)
            {
                TurnedOverSurfaceIssue issue{};
                issue.TriangleIndex = i;
                issue.SourceId = triangles[i].SourceId;
                issue.Centroid = static_cast<Vector3>(centroid);
                issue.Normal = static_cast<Vector3>(pt.Normal);
                issue.Area = static_cast<float>(pt.Area);
                result.Issues.push_back(issue);
            }
        }
    }

    return result;
}

SeenFromBehindLintResult FindSeenFromBehind(
    std::span<const LintTriangle> triangles,
    std::span<const Mathematics::Vector3> eyePoints,
    const SeenFromBehindLintOptions& options)
{
    SeenFromBehindLintResult result;
    if (triangles.empty() || eyePoints.empty() || options.RaysPerEye == 0)
    {
        return result;
    }

    const std::size_t triCount = triangles.size();
    std::vector<PrecomputedTri> precomputed(triCount);
    for (std::size_t i = 0; i < triCount; ++i)
    {
        precomputed[i] = PrecomputeTriangle(triangles[i]);
    }

    // Deterministic golden-angle Fibonacci sphere directions.
    std::vector<Vector3F64> rays;
    rays.reserve(options.RaysPerEye);
    constexpr double kGoldenAngle = std::numbers::pi_v<double> * (3.0 - 2.23606797749979);
    for (uint32 r = 0; r < options.RaysPerEye; ++r)
    {
        const double y = 1.0 - (2.0 * (static_cast<double>(r) + 0.5)) / static_cast<double>(options.RaysPerEye);
        const double radius = std::sqrt(std::max(0.0, 1.0 - y * y));
        const double theta = kGoldenAngle * static_cast<double>(r);
        rays.emplace_back(std::cos(theta) * radius, y, std::sin(theta) * radius);
    }

    std::unordered_map<uint32, std::size_t> issueIndexByTri;
    const double maxDist = static_cast<double>(options.MaxDistance);
    const double minDot = static_cast<double>(options.MinBackfaceDot);

    for (std::size_t eyeIdx = 0; eyeIdx < eyePoints.size(); ++eyeIdx)
    {
        const Vector3F64 eye(eyePoints[eyeIdx]);
        for (const Vector3F64& dir : rays)
        {
            double closestT = maxDist;
            uint32 closestTri = UINT32_MAX;
            for (uint32 t = 0; t < static_cast<uint32>(triCount); ++t)
            {
                double hitT = 0.0;
                if (RayIntersectsTriangle(eye, dir, precomputed[t], closestT, hitT))
                {
                    closestT = hitT;
                    closestTri = t;
                }
            }
            if (closestTri == UINT32_MAX)
            {
                continue;
            }
            const PrecomputedTri& hit = precomputed[closestTri];
            if (Vector3F64::Dot(dir, hit.Normal) <= minDot)
            {
                continue;
            }

            auto it = issueIndexByTri.find(closestTri);
            if (it != issueIndexByTri.end())
            {
                ++result.Issues[it->second].HitCount;
            }
            else
            {
                ++result.TotalIssues;
                if (result.Issues.size() < options.MaxIssues)
                {
                    SeenFromBehindIssue issue{};
                    issue.TriangleIndex = closestTri;
                    issue.SourceId = triangles[closestTri].SourceId;
                    issue.HitCount = 1;
                    issue.FirstEyeIndex = eyeIdx;
                    issue.HitPoint = static_cast<Vector3>(eye + dir * closestT);
                    issue.Normal = static_cast<Vector3>(hit.Normal);
                    issueIndexByTri.emplace(closestTri, result.Issues.size());
                    result.Issues.push_back(issue);
                }
            }
        }
    }

    return result;
}

} // namespace GameEngine::LevelDesign
