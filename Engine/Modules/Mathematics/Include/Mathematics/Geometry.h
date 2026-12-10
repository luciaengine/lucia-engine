#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

#include "Mathematics/Types.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Ray.h"
#include "Mathematics/WorldPosition.h"

namespace GameEngine {
namespace Mathematics {

// Simple plane representation: normal (unit-length preferred) and offset d,
// using the convention n . x + d = 0.
struct Plane
{
	Vector3 normal{0.0f, 1.0f, 0.0f};
	float   d = 0.0f;
};

// Axis-aligned bounding box in 3D (min/max representation).
struct AABB
{
	Vector3 min{0.0f, 0.0f, 0.0f};
	Vector3 max{0.0f, 0.0f, 0.0f};

	// Exact compare of every corner component. Vector3 has no operator==, so this one cannot be defaulted.
	bool operator==(const AABB& other) const
	{
		return min.x == other.min.x && min.y == other.min.y && min.z == other.min.z && max.x == other.max.x &&
		       max.y == other.max.y && max.z == other.max.z;
	}

	// Inverted box (min = max float, max = lowest float) that the first
	// Expand overwrites. Finite sentinels: an empty box never carries inf.
	static AABB Empty()
	{
		constexpr float kMax = std::numeric_limits<float>::max();
		constexpr float kLowest = std::numeric_limits<float>::lowest();
		return {{kMax, kMax, kMax}, {kLowest, kLowest, kLowest}};
	}

	void Expand(const Vector3& point)
	{
		if (IsEmpty())
		{
			min = max = point;
			return;
		}
		min.x = std::min(min.x, point.x);
		min.y = std::min(min.y, point.y);
		min.z = std::min(min.z, point.z);
		max.x = std::max(max.x, point.x);
		max.y = std::max(max.y, point.y);
		max.z = std::max(max.z, point.z);
	}

	// Component-wise union; expanding by an Empty() box leaves this box unchanged.
	void Expand(const AABB& other)
	{
		if (other.IsEmpty())
			return;
		if (IsEmpty())
		{
			*this = other;
			return;
		}
		min.x = std::min(min.x, other.min.x);
		min.y = std::min(min.y, other.min.y);
		min.z = std::min(min.z, other.min.z);
		max.x = std::max(max.x, other.max.x);
		max.y = std::max(max.y, other.max.y);
		max.z = std::max(max.z, other.max.z);
	}

	// True when the box holds no point: Empty(), or min above max on any axis.
	bool IsEmpty() const
	{
		return min.x > max.x || min.y > max.y || min.z > max.z;
	}

	// Moves every face outward by `amount` on its axis. An empty box stays empty.
	void Inflate(const Vector3& amount)
	{
		if (IsEmpty())
			return;
		min = min - amount;
		max = max + amount;
	}

	// The overlap of two boxes; Empty() when they share no point.
	static AABB Intersection(const AABB& a, const AABB& b)
	{
		const AABB overlap{{std::max(a.min.x, b.min.x), std::max(a.min.y, b.min.y), std::max(a.min.z, b.min.z)},
		                   {std::min(a.max.x, b.max.x), std::min(a.max.y, b.max.y), std::min(a.max.z, b.max.z)}};
		return overlap.IsEmpty() ? Empty() : overlap;
	}

	// The 8 corners. Corner i takes max.x when bit 0 of i is set, max.y for
	// bit 1 and max.z for bit 2, so corner 0 is min and corner 7 is max.
	std::array<Vector3, 8> Corners() const
	{
		return {{{min.x, min.y, min.z}, {max.x, min.y, min.z}, {min.x, max.y, min.z}, {max.x, max.y, min.z},
		         {min.x, min.y, max.z}, {max.x, min.y, max.z}, {min.x, max.y, max.z}, {max.x, max.y, max.z}}};
	}

	// Full surface area, 2 * (xy + yz + zx). An inverted (empty) box has area 0.
	float SurfaceArea() const
	{
		const double dx = static_cast<double>(max.x) - min.x;
		const double dy = static_cast<double>(max.y) - min.y;
		const double dz = static_cast<double>(max.z) - min.z;
		if (dx < 0.0f || dy < 0.0f || dz < 0.0f)
			return 0.0f;
		return static_cast<float>(2.0 * (dx * dy + dy * dz + dz * dx));
	}
};

// Bounding box stored as center + per-axis half-extents.
// Reused across mesh GPU entries, runtime models, and ECS components.
struct BoundingBox
{
	Vector3 center{0.0f, 0.0f, 0.0f};
	Vector3 halfExtents{0.5f, 0.5f, 0.5f};

	float RadiusSquared() const
	{
		return Vector3::Dot(halfExtents, halfExtents);
	}

	float Radius() const
	{
		const double x = halfExtents.x;
		const double y = halfExtents.y;
		const double z = halfExtents.z;
		return static_cast<float>(std::sqrt(x * x + y * y + z * z));
	}

	AABB ToAABB() const
	{
		return {center - halfExtents, center + halfExtents};
	}

	static BoundingBox FromMinMax(const Vector3& min, const Vector3& max)
	{
		return {{std::midpoint(min.x, max.x), std::midpoint(min.y, max.y), std::midpoint(min.z, max.z)},
		        {std::midpoint(max.x, -min.x), std::midpoint(max.y, -min.y), std::midpoint(max.z, -min.z)}};
	}

	// Compute a world-space AABB by transforming through a 4x4 column-major
	// matrix (Arvo's method).
	AABB TransformToAABB(const float worldMatrix[16]) const
	{
		const float* m = worldMatrix;

		const float wcx = Math::MulAdd(m[8], center.z, Math::MulAdd(m[0], center.x, m[4] * center.y)) + m[12];
		const float wcy = Math::MulAdd(m[9], center.z, Math::MulAdd(m[1], center.x, m[5] * center.y)) + m[13];
		const float wcz = Math::MulAdd(m[10], center.z, Math::MulAdd(m[2], center.x, m[6] * center.y)) + m[14];

		const float whx = Math::MulAdd(std::abs(m[8]), halfExtents.z,
		                               Math::MulAdd(std::abs(m[0]), halfExtents.x, std::abs(m[4]) * halfExtents.y));
		const float why = Math::MulAdd(std::abs(m[9]), halfExtents.z,
		                               Math::MulAdd(std::abs(m[1]), halfExtents.x, std::abs(m[5]) * halfExtents.y));
		const float whz = Math::MulAdd(std::abs(m[10]), halfExtents.z,
		                               Math::MulAdd(std::abs(m[2]), halfExtents.x, std::abs(m[6]) * halfExtents.y));

		return {{wcx - whx, wcy - why, wcz - whz},
		        {wcx + whx, wcy + why, wcz + whz}};
	}
};

// Signed distance from a point to a plane: > 0 in the direction of the normal.
inline float DistanceToPlane(const Plane& plane, const Vector3& point)
{
	return plane.normal.x * point.x +
	       plane.normal.y * point.y +
	       plane.normal.z * point.z +
	       plane.d;
}

// Ray-plane intersection. Returns false if the ray is parallel to the plane or
// if the intersection lies behind the ray origin (t < 0).
inline bool IntersectRayPlane(const Ray3D& ray,
		                      const Plane& plane,
		                      float& outT,
		                      Vector3& outPoint)
{
    const Vector3F64 normal(plane.normal);
    const Vector3F64 direction(ray.direction);
    const double denominator = Vector3F64::Dot(normal, direction);
    constexpr double kParallelCosineSquared = 1e-10;
    if (denominator * denominator <= kParallelCosineSquared * normal.LengthSquared() * direction.LengthSquared())
        return false;
    const float t = static_cast<float>(-(Vector3F64::Dot(normal, Vector3F64(ray.origin)) + plane.d) / denominator);

	if (t < 0.0f)
	{
	    return false; // Intersection behind origin
	}

	outT = t;
	outPoint = ray.origin + ray.direction * t;
	return true;
}

// Ray/sphere intersection for a unit-length ray direction. On a hit, outT is the
// nearest intersection at or in front of the origin: the entry point, or the exit
// point when the origin is inside the sphere. Returns false when the ray misses
// the sphere or the sphere lies entirely behind the origin.
inline bool IntersectRaySphere(const Ray3D& ray,
                               const Vector3& center,
                               float radius,
                               float& outT)
{
    const Vector3F64 offset = Vector3F64(center) - Vector3F64(ray.origin);
    const Vector3F64 direction(ray.direction);
    const double lengthSquared = direction.LengthSquared();
    if (lengthSquared == 0.0)
        return false;
    // The cross product measures perpendicular separation without subtracting two long distances.
    const double discriminant = static_cast<double>(radius) * radius * lengthSquared -
                                Vector3F64::Cross(offset, direction).LengthSquared();
    if (discriminant < 0.0)
        return false;
    const double projection = Vector3F64::Dot(offset, direction);
    const double root = std::sqrt(discriminant);
    const double nearNumerator = projection - root;
    const float t = static_cast<float>((nearNumerator >= 0.0 ? nearNumerator : projection + root) / lengthSquared);

	if (!(t >= 0.0f))
	    return false; // Behind the origin, or NaN input.

	outT = t;
	return true;
}

// Standard slab-based ray/AABB intersection. Returns false if there is no
// intersection. On success, outTMin/outTMax give the parametric entry/exit
// distances along the ray (t >= 0).
inline bool IntersectRayAABB(const Ray3D& ray,
	                         const AABB& box,
	                         float& outTMin,
	                         float& outTMax)
{
	if (box.IsEmpty())
		return false;

	double tMin = 0.0;
	double tMax = std::numeric_limits<double>::infinity();

	for (int axis = 0; axis < 3; ++axis)
	{
	    const float origin = ray.origin[axis];
	    const float dir    = ray.direction[axis];
	    const float bmin   = box.min[axis];
	    const float bmax   = box.max[axis];

	    if (dir == 0.0f)
	    {
	        // A parallel ray stays on the same side of both faces.
	        if (origin < bmin || origin > bmax)
	        {
	            return false;
	        }
	        continue;
	    }

	    const double inverseDirection = 1.0 / dir;
	    double t0 = (static_cast<double>(bmin) - origin) * inverseDirection;
	    double t1 = (static_cast<double>(bmax) - origin) * inverseDirection;
	    if (t0 > t1)
	    {
	        std::swap(t0, t1);
	    }

	    tMin = std::max(tMin, t0);
	    tMax = std::min(tMax, t1);
	    if (tMax < tMin)
	    {
	        return false;
	    }
	}

	outTMin = static_cast<float>(tMin);
	outTMax = static_cast<float>(tMax);
	return true;
}

namespace GeometryDetail
{
// Cross product of the two directed edges. Widen before subtracting their float coordinates.
inline double EdgeCross(const Vector2& a, const Vector2& b, const Vector2& c, const Vector2& d)
{
    const double abX = static_cast<double>(b.x) - a.x;
    const double abY = static_cast<double>(b.y) - a.y;
    const double cdX = static_cast<double>(d.x) - c.x;
    const double cdY = static_cast<double>(d.y) - c.y;
    return abX * cdY - abY * cdX;
}

inline double SegmentParameter(const Vector2& a, const Vector2& b, const Vector2& point)
{
    const double dx = static_cast<double>(b.x) - a.x;
    const double dy = static_cast<double>(b.y) - a.y;
    const double lengthSquared = dx * dx + dy * dy;
    if (lengthSquared == 0.0)
        return 0.0;
    const double px = static_cast<double>(point.x) - a.x;
    const double py = static_cast<double>(point.y) - a.y;
    return std::clamp((px * dx + py * dy) / lengthSquared, 0.0, 1.0);
}
} // namespace GeometryDetail

// Even-odd point-in-polygon test in 2D. The polygon closes implicitly (the last
// vertex connects back to the first); fewer than three vertices contain nothing.
// The boundary is half-open under either winding: points on the left and bottom edges
// are inside, points on the right and top edges outside, so outlines sharing an edge
// never both contain a point on it.
inline bool PointInPolygon(const Vector2& point, std::span<const Vector2> polygon)
{
	if (polygon.size() < 3)
	    return false;

	bool inside = false;
	for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++)
	{
	    const Vector2& a = polygon[i];
	    const Vector2& b = polygon[j];
	    if ((a.y > point.y) != (b.y > point.y))
	    {
	        const double side = GeometryDetail::EdgeCross(a, b, a, point);
	        if (b.y > a.y ? side > 0.0 : side < 0.0)
	            inside = !inside;
	    }
	}
	return inside;
}

// Twice the signed area of a 2D polygon (the shoelace sum), closing implicitly:
// positive when the vertices run counter-clockwise with +y up; 0 for fewer than three
// vertices. Summed relative to the first vertex, so a small polygon far from the origin keeps
// its precision (absolute products at 30 km cancel to float noise).
inline float PolygonDoubledSignedArea(std::span<const Vector2> polygon)
{
	if (polygon.size() < 3)
	    return 0.0f;
	const Vector2 origin = polygon.front();
	double sum = 0.0;
	for (std::size_t i = 2; i < polygon.size(); ++i)
	    sum += GeometryDetail::EdgeCross(origin, polygon[i - 1], origin, polygon[i]);
	return static_cast<float>(sum);
}

/// Blends two points linearly: `a + (b - a) * t`. `t` is not clamped: 0 gives `a`,
/// 1 gives `b`, and values outside [0, 1] continue along the line through `a` and `b`.
inline Vector3 Lerp(const Vector3& a, const Vector3& b, float t)
{
	return {Math::Lerp(a.x, b.x, t), Math::Lerp(a.y, b.y, t), Math::Lerp(a.z, b.z, t)};
}

/// Blends two points on the plane linearly: `a + (b - a) * t`, with `t` not clamped.
inline Vector2 Lerp(const Vector2& a, const Vector2& b, float t)
{
	return {Math::Lerp(a.x, b.x, t), Math::Lerp(a.y, b.y, t)};
}

/// Blends two four-component vectors linearly: `a + (b - a) * t`, with `t` not clamped.
inline Vector4 Lerp(const Vector4& a, const Vector4& b, float t)
{
	return {Math::Lerp(a.x, b.x, t), Math::Lerp(a.y, b.y, t), Math::Lerp(a.z, b.z, t), Math::Lerp(a.w, b.w, t)};
}

// The point of segment ab nearest to `point`; `a` when the segment has no length.
inline Vector3 ClosestPointOnSegment(const Vector3& point, const Vector3& a, const Vector3& b)
{
    const Vector3F64 segment = Vector3F64(b) - Vector3F64(a);
    const double lengthSquared = segment.LengthSquared();
    if (lengthSquared == 0.0)
        return a;
    const double projection = Vector3F64::Dot(Vector3F64(point) - Vector3F64(a), segment);
    const double t = std::clamp(projection / lengthSquared, 0.0, 1.0);
    return {static_cast<float>(std::lerp(static_cast<double>(a.x), static_cast<double>(b.x), t)),
            static_cast<float>(std::lerp(static_cast<double>(a.y), static_cast<double>(b.y), t)),
            static_cast<float>(std::lerp(static_cast<double>(a.z), static_cast<double>(b.z), t))};
}

// The point of segment ab nearest to `point` on the plane; `a` when the segment has no length.
inline Vector2 ClosestPointOnSegment(const Vector2& point, const Vector2& a, const Vector2& b)
{
	// Generated meshes share these projected vertices. Keep the float rounding of ordinary segments.
	const Vector2 segment = b - a;
	const float lengthSquared = Vector2::Dot(segment, segment);
	const float projection = Vector2::Dot(point - a, segment);
	if (lengthSquared >= std::numeric_limits<float>::min() && std::isfinite(lengthSquared) && std::isfinite(projection))
	{
        if (projection >= lengthSquared)
            return b;
        return a + segment * std::max(projection / lengthSquared, 0.0f);
    }

	const double t = GeometryDetail::SegmentParameter(a, b, point);
	return {static_cast<float>(std::lerp(static_cast<double>(a.x), static_cast<double>(b.x), t)),
	        static_cast<float>(std::lerp(static_cast<double>(a.y), static_cast<double>(b.y), t))};
}

// How far `point` is from segment ab on the plane.
inline float DistanceToSegment(const Vector2& point, const Vector2& a, const Vector2& b)
{
	const Vector2 closest = ClosestPointOnSegment(point, a, b);
	const double dx = static_cast<double>(closest.x) - point.x;
	const double dy = static_cast<double>(closest.y) - point.y;
	return static_cast<float>(std::sqrt(dx * dx + dy * dy));
}

// The point of triangle abc nearest to `point` (on its face, an edge or a corner). A degenerate
// triangle (coincident or collinear corners, or a corner angle at `a` under about 0.001 radians)
// resolves to the nearest point of its three edges.
inline Vector3 ClosestPointOnTriangle(const Vector3& point, const Vector3& a, const Vector3& b,
                                      const Vector3& c)
{
	// Squared sine of the corner angle at `a` below which the triangle is a segment.
	constexpr float kDegenerateSineSquared = 1e-6f;
	const Vector3 ab = b - a;
	const Vector3 ac = c - a;
	if (Vector3::Cross(ab, ac).LengthSquared() <=
	    kDegenerateSineSquared * ab.LengthSquared() * ac.LengthSquared())
	{
	    const Vector3 onAb = ClosestPointOnSegment(point, a, b);
	    const Vector3 onBc = ClosestPointOnSegment(point, b, c);
	    const Vector3 onCa = ClosestPointOnSegment(point, c, a);
	    const float dAb = (point - onAb).LengthSquared();
	    const float dBc = (point - onBc).LengthSquared();
	    const float dCa = (point - onCa).LengthSquared();
	    return dAb <= dBc && dAb <= dCa ? onAb : (dBc <= dCa ? onBc : onCa);
	}
	const Vector3 ap = point - a;
	const float d1 = Vector3::Dot(ab, ap);
	const float d2 = Vector3::Dot(ac, ap);
	if (d1 <= 0.0f && d2 <= 0.0f)
	    return a;
	const Vector3 bp = point - b;
	const float d3 = Vector3::Dot(ab, bp);
	const float d4 = Vector3::Dot(ac, bp);
	if (d3 >= 0.0f && d4 <= d3)
	    return b;
	const float vc = d1 * d4 - d3 * d2;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
	    return a + ab * (d1 / (d1 - d3));
	const Vector3 cp = point - c;
	const float d5 = Vector3::Dot(ab, cp);
	const float d6 = Vector3::Dot(ac, cp);
	if (d6 >= 0.0f && d5 <= d6)
	    return c;
	const float vb = d5 * d2 - d1 * d6;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
	    return a + ac * (d2 / (d2 - d6));
	const float va = d3 * d6 - d5 * d4;
	if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
	    return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
	// va + vb + vc is |ab x ac|^2 up to round-off, which the degenerate test keeps above zero.
	const float denominator = va + vb + vc;
	const float v = vb / denominator;
	const float w = vc / denominator;
	return a + ab * v + ac * w;
}

// Segment intersection fractions along ab and cd.
inline std::optional<Vector2> SegmentIntersectionFractions(const Vector2& a, const Vector2& b, const Vector2& c,
                                                           const Vector2& d)
{
	const double denominator = GeometryDetail::EdgeCross(a, b, c, d);
	if (denominator == 0.0)
	    return std::nullopt;
	const double s = GeometryDetail::EdgeCross(a, c, c, d) / denominator;
	const double t = GeometryDetail::EdgeCross(a, c, a, b) / denominator;
	if (!(s >= 0.0 && s <= 1.0 && t >= 0.0 && t <= 1.0))
	    return std::nullopt;
	return Vector2(static_cast<float>(s), static_cast<float>(t));
}

// A point on the ground plane, seen from above (+Y up): (x, z).
inline bool SegmentsIntersect(const Vector2& a, const Vector2& b, const Vector2& c, const Vector2& d)
{
	const auto disjoint = [](float p, float q, float r, float s) {
	    return std::max(p, q) < std::min(r, s) || std::max(r, s) < std::min(p, q);
	};
	if (disjoint(a.x, b.x, c.x, d.x) || disjoint(a.y, b.y, c.y, d.y))
	    return false;

	const auto straddles = [](double x, double y) {
	    return (x <= 0.0 && y >= 0.0) || (x >= 0.0 && y <= 0.0);
	};
	return straddles(GeometryDetail::EdgeCross(a, b, a, c), GeometryDetail::EdgeCross(a, b, a, d)) &&
	       straddles(GeometryDetail::EdgeCross(c, d, c, a), GeometryDetail::EdgeCross(c, d, c, b));
}

// Where on segment ab the point nearest `point` lies: 0 at a, 1 at b, clamped between; 0 for a
// segment of zero length.
inline float ClosestSegmentParameter(const Vector2& a, const Vector2& b, const Vector2& point)
{
	return static_cast<float>(GeometryDetail::SegmentParameter(a, b, point));
}

// The ground-plane distance between two exact world positions: the offset subtracts in double and
// rounds once, so for two 32-bit values it has the bits of the Vector3 form.
inline float GroundDistance(const WorldPosition& a, const WorldPosition& b)
{
	return GroundPoint(a - b).Length();
}

// The convex hull of `points` (Andrew's monotone chain), counter-clockwise with +y up, without
// collinear points; fewer than three distinct points come back as they are, deduplicated.
inline std::vector<Vector2> ConvexHull(std::span<const Vector2> points)
{
	std::vector<Vector2> sorted(points.begin(), points.end());
	std::sort(sorted.begin(), sorted.end(), [](const Vector2& p, const Vector2& q) {
	    return p.x < q.x || (p.x == q.x && p.y < q.y);
	});
	sorted.erase(std::unique(sorted.begin(), sorted.end(),
	                         [](const Vector2& p, const Vector2& q) { return p.x == q.x && p.y == q.y; }),
	             sorted.end());
	if (sorted.size() < 3)
	    return sorted;
	const auto turnsLeft = [](const Vector2& o, const Vector2& p, const Vector2& q) {
	    return GeometryDetail::EdgeCross(o, p, o, q) > 0.0;
	};
	std::vector<Vector2> hull(2 * sorted.size());
	std::size_t count = 0;
	for (const Vector2& p : sorted)
	{
	    while (count >= 2 && !turnsLeft(hull[count - 2], hull[count - 1], p))
	        --count;
	    hull[count++] = p;
	}
	for (std::size_t i = sorted.size() - 1, lower = count + 1; i-- > 0;)
	{
	    while (count >= lower && !turnsLeft(hull[count - 2], hull[count - 1], sorted[i]))
	        --count;
	    hull[count++] = sorted[i];
	}
	hull.resize(count - 1); // the last point repeats the first
	return hull;
}

// Projects a world point onto the ground plane.
inline Vector2 GroundPoint(const Vector3& point)
{
	return Vector2(point.x, point.z);
}

// The distance between two points measured on the ground plane, ignoring their heights.
inline float GroundDistance(const Vector3& a, const Vector3& b)
{
	const double dx = static_cast<double>(a.x) - b.x;
    const double dz = static_cast<double>(a.z) - b.z;
    return static_cast<float>(std::sqrt(dx * dx + dz * dz));
}

// The point of the octahedral map's [0, 1]^2 square for a unit direction, by the same steps as the
// shaders' GE_OctEncode (Shaders/Includes/octahedral_normal.glsl).
inline Vector2 OctahedralEncode(const Vector3& direction)
{
	const float l1 = std::fabs(direction.x) + std::fabs(direction.y) + std::fabs(direction.z);
	float x = direction.x / l1;
	float y = direction.y / l1;
	if (direction.z < 0.0f)
	{
		const float foldedX = (1.0f - std::fabs(y)) * (x >= 0.0f ? 1.0f : -1.0f);
		const float foldedY = (1.0f - std::fabs(x)) * (y >= 0.0f ? 1.0f : -1.0f);
		x = foldedX;
		y = foldedY;
	}
	return Vector2(x * 0.5f + 0.5f, y * 0.5f + 0.5f);
}

// The unit direction of a point of the octahedral map's [0, 1]^2 square, by the same steps as the
// shaders' GE_OctDecode (Shaders/Includes/octahedral_normal.glsl). The square's center is +Z and its
// four corners are -Z.
inline Vector3 OctahedralDecode(const Vector2& encoded)
{
	float x = encoded.x * 2.0f - 1.0f;
	float y = encoded.y * 2.0f - 1.0f;
	const float z = 1.0f - std::fabs(x) - std::fabs(y);
	const float fold = std::max(-z, 0.0f);
	x += x >= 0.0f ? -fold : fold;
	y += y >= 0.0f ? -fold : fold;
	return Vector3(x, y, z).Normalize();
}

} // namespace Mathematics
} // namespace GameEngine
