#include "RoadJunction.h"

#include "Mathematics/Triangulation.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

float Cross2D(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    return a.x * b.y - a.y * b.x;
}

Mathematics::Vector2 SafeNormalize2D(const Mathematics::Vector2& v, const Mathematics::Vector2& fallback)
{
    const float lenSq = v.x * v.x + v.y * v.y;
    if (!std::isfinite(lenSq) || lenSq < 1.0e-10f)
        return fallback;
    const float invLen = 1.0f / std::sqrt(lenSq);
    return Mathematics::Vector2(v.x * invLen, v.y * invLen);
}

Mathematics::Vector2 LeftPerp(const Mathematics::Vector2& d)
{
    return Mathematics::Vector2(-d.y, d.x);
}

Mathematics::Vector2 RightPerp(const Mathematics::Vector2& d)
{
    return Mathematics::Vector2(d.y, -d.x);
}

Mathematics::Vector2 EvalQuadraticBezier(const Mathematics::Vector2& p0,
                                         const Mathematics::Vector2& p1,
                                         const Mathematics::Vector2& p2,
                                         float t)
{
    const float u = 1.0f - t;
    return p0 * (u * u) + p1 * (2.0f * u * t) + p2 * (t * t);
}

float ComputeSignedArea2D(const std::vector<Mathematics::Vector2>& polygon)
{
    double area2 = 0.0;
    const std::size_t n = polygon.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const Mathematics::Vector2& a = polygon[i];
        const Mathematics::Vector2& b = polygon[(i + 1u) % n];
        area2 += static_cast<double>(a.x) * static_cast<double>(b.y) -
                 static_cast<double>(b.x) * static_cast<double>(a.y);
    }
    return static_cast<float>(area2 * 0.5);
}

struct CornerInfo
{
    bool HasIntersection = false;
    Mathematics::Vector2 Intersection = Mathematics::Vector2(0.0f, 0.0f);
    float ParamI = 0.0f;
    float ParamJ = 0.0f;
};

} // namespace

void RoadJunctionSettings::Sanitize()
{
    ArmCount = std::clamp(ArmCount, 2u, 8u);
    RoadHalfWidth = ClampFloat(RoadHalfWidth, 0.5f, 12.0f);
    SidewalkWidth = ClampFloat(SidewalkWidth, 0.25f, 6.0f);
    SidewalkHeight = ClampFloat(SidewalkHeight, 0.0f, 0.5f);
    KerbRadius = ClampFloat(KerbRadius, 0.2f, 8.0f);
    KerbSegments = std::clamp(KerbSegments, 2u, 24u);
    StubLength = ClampFloat(StubLength, 0.0f, 20.0f);
    ElevationY = ClampFloat(ElevationY, -50.0f, 50.0f);
    BaseAngleDeg = SanitizeFloat(BaseAngleDeg, 0.0f);
}

std::vector<RoadArmInput> BuildRoadArms(const RoadJunctionSettings& rawSettings)
{
    RoadJunctionSettings settings = rawSettings;
    settings.Sanitize();

    std::vector<RoadArmInput> arms;
    arms.reserve(settings.ArmCount);

    const float baseRad = settings.BaseAngleDeg * kDegToRad;
    for (std::uint32_t i = 0; i < settings.ArmCount; ++i)
    {
        float angle = baseRad + (static_cast<float>(i) / static_cast<float>(settings.ArmCount)) * kTwoPi;
        float widthScale = 1.0f;
        if (settings.Asymmetric && settings.ArmCount >= 3u)
        {
            if (i == 0u)
                widthScale = 1.25f;
            else if (i == 1u)
            {
                angle += 0.22f;
                widthScale = 0.85f;
            }
        }
        RoadArmInput arm;
        arm.DirectionXZ = Mathematics::Vector2(std::cos(angle), std::sin(angle));
        arm.HalfWidth = settings.RoadHalfWidth * widthScale;
        arm.SidewalkWidth = settings.SidewalkWidth;
        arms.push_back(arm);
    }
    return arms;
}

RoadJunctionResult BuildRoadJunction(const std::vector<RoadArmInput>& inputArms,
                                     const RoadJunctionSettings& rawSettings)
{
    RoadJunctionResult result;
    RoadJunctionSettings settings = rawSettings;
    settings.Sanitize();

    if (inputArms.size() < 2u)
        return result;

    struct SortedArm
    {
        Mathematics::Vector2 Dir;
        Mathematics::Vector2 Left;
        float HalfWidth;
        float SidewalkWidth;
        float Setback;
        float Angle;
    };

    std::vector<SortedArm> arms;
    arms.reserve(inputArms.size());
    for (const RoadArmInput& arm : inputArms)
    {
        const Mathematics::Vector2 dir = SafeNormalize2D(arm.DirectionXZ, Mathematics::Vector2(1.0f, 0.0f));
        SortedArm s;
        s.Dir = dir;
        s.Left = LeftPerp(dir);
        s.HalfWidth = ClampFloat(arm.HalfWidth, 0.35f, 20.0f);
        s.SidewalkWidth = ClampFloat(arm.SidewalkWidth, 0.1f, 10.0f);
        s.Setback = std::max(arm.SetbackOverride, 0.0f);
        s.Angle = std::atan2(dir.y, dir.x);
        arms.push_back(s);
    }

    std::sort(arms.begin(), arms.end(), [](const SortedArm& a, const SortedArm& b) {
        return a.Angle < b.Angle;
    });

    const std::size_t n = arms.size();
    std::vector<CornerInfo> corners(n);

    // Step 1: Compute adjacent road-edge line intersections and required setback per arm.
    for (std::size_t i = 0; i < n; ++i)
    {
        const std::size_t j = (i + 1u) % n;
        const SortedArm& a = arms[i];
        const SortedArm& b = arms[j];

        const Mathematics::Vector2 p0 = a.Left * a.HalfWidth;
        const Mathematics::Vector2 p1 = b.Left * (-b.HalfWidth);
        const float det = Cross2D(a.Dir, b.Dir);

        if (std::abs(det) > 1.0e-3f)
        {
            const Mathematics::Vector2 rhs = p1 - p0;
            const float t = Cross2D(rhs, b.Dir) / det;
            const float u = Cross2D(rhs, a.Dir) / det;
            corners[i].HasIntersection = true;
            corners[i].Intersection = p0 + a.Dir * t;
            corners[i].ParamI = t;
            corners[i].ParamJ = u;

            const float reqI = std::max(0.0f, t) + settings.KerbRadius;
            const float reqJ = std::max(0.0f, u) + settings.KerbRadius;
            arms[i].Setback = std::max(arms[i].Setback, reqI);
            arms[j].Setback = std::max(arms[j].Setback, reqJ);
        }
        else
        {
            const float fallbackSetback = settings.KerbRadius + std::max(a.HalfWidth, b.HalfWidth) * 0.25f;
            arms[i].Setback = std::max(arms[i].Setback, fallbackSetback);
            arms[j].Setback = std::max(arms[j].Setback, fallbackSetback);
        }
    }

    result.ArmSetbacks.reserve(n);
    for (const SortedArm& arm : arms)
        result.ArmSetbacks.push_back(arm.Setback);

    // Step 2: Build quadratic Bezier kerb corners and assemble the flat closed CCW junction polygon.
    result.KerbCurves.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const std::size_t j = (i + 1u) % n;
        const SortedArm& a = arms[i];
        const SortedArm& b = arms[j];

        const Mathematics::Vector2 rightEdgeA = a.Dir * a.Setback - a.Left * a.HalfWidth;
        const Mathematics::Vector2 leftEdgeA = a.Dir * a.Setback + a.Left * a.HalfWidth;
        const Mathematics::Vector2 rightEdgeB = b.Dir * b.Setback - b.Left * b.HalfWidth;

        result.JunctionPolygon.push_back(rightEdgeA);
        result.JunctionPolygon.push_back(leftEdgeA);

        Mathematics::Vector2 control = (leftEdgeA + rightEdgeB) * 0.5f;
        if (corners[i].HasIntersection)
        {
            const Mathematics::Vector2 mid = (leftEdgeA + rightEdgeB) * 0.5f;
            const float chord = (rightEdgeB - leftEdgeA).Length();
            const Mathematics::Vector2 offset = corners[i].Intersection - mid;
            const float maxOffset = std::max(chord * 0.9f, settings.KerbRadius * 1.25f);
            const float offsetLen = offset.Length();
            if (offsetLen > maxOffset && offsetLen > 1.0e-5f)
                control = mid + offset * (maxOffset / offsetLen);
            else
                control = corners[i].Intersection;
        }

        std::vector<Mathematics::Vector2> curve;
        curve.reserve(static_cast<std::size_t>(settings.KerbSegments) + 1u);
        for (std::uint32_t s = 0; s <= settings.KerbSegments; ++s)
        {
            const float t = static_cast<float>(s) / static_cast<float>(settings.KerbSegments);
            const Mathematics::Vector2 pt = EvalQuadraticBezier(leftEdgeA, control, rightEdgeB, t);
            curve.push_back(pt);
            if (s > 0u && s < settings.KerbSegments)
                result.JunctionPolygon.push_back(pt);
        }
        result.KerbCurves.push_back(std::move(curve));
    }

    // Ensure counter-clockwise 2D winding before ear-clipping.
    float area = ComputeSignedArea2D(result.JunctionPolygon);
    if (area < 0.0f)
    {
        std::reverse(result.JunctionPolygon.begin(), result.JunctionPolygon.end());
        area = -area;
    }
    result.PolygonArea = area;

    // Step 3: Triangulate flat junction polygon using Mathematics::EarClip.
    TriangleMeshData& roadMesh = result.RoadMesh;
    const float yRoad = settings.ElevationY;
    const std::size_t polyCount = result.JunctionPolygon.size();
    roadMesh.Vertices.reserve(polyCount + n * 4u);
    roadMesh.Normals.reserve(polyCount + n * 4u);
    roadMesh.UVs.reserve(polyCount + n * 4u);

    for (const Mathematics::Vector2& pt : result.JunctionPolygon)
    {
        roadMesh.Vertices.emplace_back(pt.x, yRoad, pt.y);
        roadMesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
        roadMesh.UVs.emplace_back(pt.x * 0.25f, pt.y * 0.25f);
    }

    std::vector<std::uint32_t> polygonIndices(polyCount);
    std::iota(polygonIndices.begin(), polygonIndices.end(), 0u);

    std::vector<std::uint32_t> triIndices;
    Mathematics::EarClip(result.JunctionPolygon, std::move(polygonIndices), triIndices);

    // Swap (i1, i2) so 3D right-handed Y-up triangles have (+Y) upward normals.
    for (std::size_t k = 0; k + 2u < triIndices.size(); k += 3u)
    {
        roadMesh.Indices.push_back(triIndices[k]);
        roadMesh.Indices.push_back(triIndices[k + 2u]);
        roadMesh.Indices.push_back(triIndices[k + 1u]);
        roadMesh.MaterialIds.push_back(0u);
    }

    // Step 4: Append incident stub road ribbons extending outward from each cut-back edge.
    if (settings.StubLength > 1.0e-3f)
    {
        for (const SortedArm& arm : arms)
        {
            const Mathematics::Vector2 r0 = arm.Dir * arm.Setback - arm.Left * arm.HalfWidth;
            const Mathematics::Vector2 l0 = arm.Dir * arm.Setback + arm.Left * arm.HalfWidth;
            const Mathematics::Vector2 r1 = r0 + arm.Dir * settings.StubLength;
            const Mathematics::Vector2 l1 = l0 + arm.Dir * settings.StubLength;

            const std::uint32_t base = static_cast<std::uint32_t>(roadMesh.Vertices.size());
            roadMesh.Vertices.emplace_back(r0.x, yRoad, r0.y);
            roadMesh.Vertices.emplace_back(l0.x, yRoad, l0.y);
            roadMesh.Vertices.emplace_back(l1.x, yRoad, l1.y);
            roadMesh.Vertices.emplace_back(r1.x, yRoad, r1.y);
            for (int v = 0; v < 4; ++v)
                roadMesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
            roadMesh.UVs.emplace_back(0.0f, 0.0f);
            roadMesh.UVs.emplace_back(1.0f, 0.0f);
            roadMesh.UVs.emplace_back(1.0f, settings.StubLength * 0.25f);
            roadMesh.UVs.emplace_back(0.0f, settings.StubLength * 0.25f);

            // (r0 -> l0 -> l1 -> r1) gives (+Z x +X = +Y) upward normals in right-handed Y-up space.
            roadMesh.Indices.insert(roadMesh.Indices.end(), {base, base + 1u, base + 2u, base, base + 2u, base + 3u});
            roadMesh.MaterialIds.push_back(1u);
            roadMesh.MaterialIds.push_back(1u);
        }
    }

    // Step 5: Sweep raised sidewalk ribbons + vertical kerb lip along every Bezier kerb curve.
    TriangleMeshData& swMesh = result.SidewalkMesh;
    const float yTop = yRoad + settings.SidewalkHeight;

    for (std::size_t i = 0; i < result.KerbCurves.size(); ++i)
    {
        const auto& curve = result.KerbCurves[i];
        if (curve.size() < 2u)
            continue;

        const float swWidth = arms[i].SidewalkWidth;
        const std::size_t count = curve.size();
        std::vector<Mathematics::Vector2> outerCurve(count);
        for (std::size_t k = 0; k < count; ++k)
        {
            const Mathematics::Vector2 prev = curve[k > 0u ? (k - 1u) : 0u];
            const Mathematics::Vector2 next = curve[(k + 1u < count) ? (k + 1u) : (count - 1u)];
            const Mathematics::Vector2 tangent = SafeNormalize2D(next - prev, Mathematics::Vector2(1.0f, 0.0f));
            // Walking CCW around junction puts outward sidewalk direction on the right.
            const Mathematics::Vector2 nOut = RightPerp(tangent);
            outerCurve[k] = curve[k] + nOut * swWidth;
        }

        // Top sidewalk surface (+Y normal).
        const std::uint32_t topBase = static_cast<std::uint32_t>(swMesh.Vertices.size());
        float arcLen = 0.0f;
        for (std::size_t k = 0; k < count; ++k)
        {
            if (k > 0u)
                arcLen += (curve[k] - curve[k - 1u]).Length();
            swMesh.Vertices.emplace_back(curve[k].x, yTop, curve[k].y);
            swMesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
            swMesh.UVs.emplace_back(0.0f, arcLen * 0.5f);

            swMesh.Vertices.emplace_back(outerCurve[k].x, yTop, outerCurve[k].y);
            swMesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
            swMesh.UVs.emplace_back(swWidth * 0.5f, arcLen * 0.5f);
        }
        for (std::size_t k = 0; k + 1u < count; ++k)
        {
            const std::uint32_t i0 = topBase + static_cast<std::uint32_t>(k * 2u);
            const std::uint32_t o0 = i0 + 1u;
            const std::uint32_t i1 = i0 + 2u;
            const std::uint32_t o1 = i0 + 3u;
            swMesh.Indices.insert(swMesh.Indices.end(), {i0, i1, o1, i0, o1, o0});
            swMesh.MaterialIds.push_back(2u);
            swMesh.MaterialIds.push_back(2u);
        }

        // Vertical kerb lip facing into the road (-nOut).
        if (settings.SidewalkHeight > 1.0e-4f)
        {
            for (std::size_t k = 0; k + 1u < count; ++k)
            {
                const Mathematics::Vector2 p0 = curve[k];
                const Mathematics::Vector2 p1 = curve[k + 1u];
                const Mathematics::Vector2 tangent = SafeNormalize2D(p1 - p0, Mathematics::Vector2(1.0f, 0.0f));
                const Mathematics::Vector2 inward = LeftPerp(tangent);
                const std::uint32_t base = static_cast<std::uint32_t>(swMesh.Vertices.size());

                swMesh.Vertices.emplace_back(p0.x, yRoad, p0.y);
                swMesh.Vertices.emplace_back(p1.x, yRoad, p1.y);
                swMesh.Vertices.emplace_back(p1.x, yTop, p1.y);
                swMesh.Vertices.emplace_back(p0.x, yTop, p0.y);
                for (int v = 0; v < 4; ++v)
                    swMesh.Normals.emplace_back(inward.x, 0.0f, inward.y);
                swMesh.UVs.emplace_back(0.0f, 0.0f);
                swMesh.UVs.emplace_back(1.0f, 0.0f);
                swMesh.UVs.emplace_back(1.0f, settings.SidewalkHeight);
                swMesh.UVs.emplace_back(0.0f, settings.SidewalkHeight);

                swMesh.Indices.insert(swMesh.Indices.end(), {base, base + 1u, base + 2u, base, base + 2u, base + 3u});
                swMesh.MaterialIds.push_back(3u);
                swMesh.MaterialIds.push_back(3u);
            }
        }
    }

    return result;
}

RoadJunctionResult GenerateRoadJunction(const RoadJunctionSettings& settings)
{
    const std::vector<RoadArmInput> arms = BuildRoadArms(settings);
    return BuildRoadJunction(arms, settings);
}

} // namespace GameEngine::SdfAndProcgeo
