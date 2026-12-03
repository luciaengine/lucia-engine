#pragma once

#include "Mathematics/Types.h"
#include "Mathematics/Vector3F64.h"

namespace GameEngine {
namespace Mathematics {

// Generic 3D ray type shared across editor, physics, picking, etc.
// Uses the canonical Mathematics::Vector3 type for origin/direction.
struct Ray3D
{
	Vector3 origin{0.0f, 0.0f, 0.0f};
	Vector3 direction{0.0f, 0.0f, 1.0f};
};

// -----------------------------------------------------------------------------
// Ray helpers
// -----------------------------------------------------------------------------

// Evaluate a point along the ray at parameter t: P(t) = origin + t * direction.
// This is a small, header-only helper so it can be used freely in hot paths
// (e.g., picking, gizmos) without pulling in additional dependencies.
inline Vector3 RayPointAt(const Ray3D& ray, float t)
{
	return Vector3(
		Math::MulAdd(ray.direction.x, t, ray.origin.x),
		Math::MulAdd(ray.direction.y, t, ray.origin.y),
		Math::MulAdd(ray.direction.z, t, ray.origin.z));
}

// Intersect a ray with an infinite plane defined by a point on the plane and a
// (not necessarily normalised) plane normal. Returns false when the ray is
// nearly parallel to the plane; otherwise writes out the parametric distance
// along the ray and the corresponding world-space point.
//
// The caller remains responsible for clamping t (e.g., discarding t <= 0 when
// used for camera picking) or for enforcing any finite bounds on the plane.
inline bool IntersectRayPlane(const Ray3D& ray,
	                          const Vector3& planePoint,
	                          const Vector3& planeNormal,
	                          float& outT,
	                          Vector3& outPoint)
{
    const Vector3F64 normal(planeNormal);
    const Vector3F64 direction(ray.direction);
    const double denominator = Vector3F64::Dot(normal, direction);
    constexpr double kParallelCosineSquared = 1e-8;
    if (denominator * denominator <= kParallelCosineSquared * normal.LengthSquared() * direction.LengthSquared())
        return false;
    const Vector3F64 offset = Vector3F64(planePoint) - Vector3F64(ray.origin);
    const float t = static_cast<float>(Vector3F64::Dot(normal, offset) / denominator);

	outT     = t;
	outPoint = RayPointAt(ray, t);
	return true;
}

} // namespace Mathematics
} // namespace GameEngine
