#include "LevelDesign/SdfModel.h"

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3F64.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace GameEngine::LevelDesign
{
namespace
{
using Mathematics::AABB;
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::Vector3F64;

constexpr uint32 kMaximumEvaluationCost = 128;

bool IsFinite(const Vector3& point)
{
    return std::isfinite(Vector3F64(point).LengthSquared());
}

bool HasVolume(const AABB& bounds)
{
    return bounds.min.x < bounds.max.x && bounds.min.y < bounds.max.y && bounds.min.z < bounds.max.z;
}

bool HasPositiveSize(float32 value)
{
    return std::isfinite(value) && value > 0.0f;
}

} // namespace

SdfField::SdfField(AABB bounds, Sampler sample, uint32 evaluationCost)
    : m_Bounds(bounds), m_Sample(std::make_shared<const Sampler>(std::move(sample))), m_EvaluationCost(evaluationCost)
{
}

SdfField SdfField::Custom(AABB bounds, Sampler sample)
{
    if (!sample || !IsFinite(bounds.min) || !IsFinite(bounds.max) || !HasVolume(bounds))
        return {};
    return {bounds, std::move(sample), 1u};
}

SdfField SdfField::Sphere(const Vector3& center, float32 radius)
{
    if (!HasPositiveSize(radius))
        return {};
    const Vector3 extent{radius, radius, radius};
    return Custom({center - extent, center + extent}, [center, radius](const Vector3& point) {
        return static_cast<float32>((Vector3F64(point) - Vector3F64(center)).Length() - radius);
    });
}

SdfField SdfField::Box(const Vector3& center, const Vector3& halfExtents)
{
    if (!HasPositiveSize(halfExtents.x) || !HasPositiveSize(halfExtents.y) || !HasPositiveSize(halfExtents.z))
        return {};
    return Custom({center - halfExtents, center + halfExtents}, [center, halfExtents](const Vector3& point) {
        const auto relative = Vector3F64(point) - Vector3F64(center);
        const Vector3F64 q{std::abs(relative.X) - halfExtents.x, std::abs(relative.Y) - halfExtents.y,
                          std::abs(relative.Z) - halfExtents.z};
        const Vector3F64 outside{std::max(q.X, 0.0), std::max(q.Y, 0.0), std::max(q.Z, 0.0)};
        const double greatest = std::max({q.X, q.Y, q.Z});
        return static_cast<float32>(outside.Length() + std::min(greatest, 0.0));
    });
}

SdfField SdfField::Capsule(const Vector3& start, const Vector3& end, float32 radius)
{
    if (!HasPositiveSize(radius) || !IsFinite(start) || !IsFinite(end))
        return {};
    AABB bounds{start, start};
    bounds.Expand(end);
    bounds.Inflate({radius, radius, radius});
    return Custom(bounds, [start, end, radius](const Vector3& point) {
        const auto closest = Mathematics::ClosestPointOnSegment(point, start, end);
        return static_cast<float32>((Vector3F64(point) - Vector3F64(closest)).Length() - radius);
    });
}

SdfField SdfField::Torus(const Vector3& center, float32 majorRadius, float32 tubeRadius)
{
    if (!HasPositiveSize(majorRadius) || !HasPositiveSize(tubeRadius) || majorRadius <= tubeRadius)
        return {};
    const float32 outer = majorRadius + tubeRadius;
    const Vector3 extent{outer, tubeRadius, outer};
    return Custom({center - extent, center + extent}, [center, majorRadius, tubeRadius](const Vector3& point) {
        const auto relative = Vector3F64(point) - Vector3F64(center);
        return static_cast<float32>(std::hypot(std::hypot(relative.X, relative.Z) - majorRadius, relative.Y) - tubeRadius);
    });
}

float32 SdfField::Sample(const Vector3& position) const
{
    if (!IsValid() || !IsFinite(position))
        return std::numeric_limits<float32>::quiet_NaN();
    return (*m_Sample)(position);
}

SdfField SdfField::Union(const SdfField& other) const { return Combine(other, Operation::Union); }
SdfField SdfField::Intersection(const SdfField& other) const { return Combine(other, Operation::Intersection); }
SdfField SdfField::Difference(const SdfField& other) const { return Combine(other, Operation::Difference); }

SdfField SdfField::Combine(const SdfField& other, Operation operation) const
{
    const uint32 cost = m_EvaluationCost + other.m_EvaluationCost + 1u;
    if (!IsValid() || !other.IsValid() || cost > kMaximumEvaluationCost)
        return {};
    AABB bounds = Bounds();
    if (operation == Operation::Union)
        bounds.Expand(other.Bounds());
    else if (operation == Operation::Intersection)
    {
        bounds = AABB::Intersection(bounds, other.Bounds());
        if (!HasVolume(bounds))
            bounds = AABB::Empty();
    }
    return {bounds, [left = *this, right = other, operation](const Vector3& point) {
        const float32 a = left.Sample(point);
        const float32 b = right.Sample(point);
        if (!std::isfinite(a) || !std::isfinite(b))
            return std::numeric_limits<float32>::quiet_NaN();
        switch (operation)
        {
        case Operation::Union: return std::min(a, b);
        case Operation::Intersection: return std::max(a, b);
        case Operation::Difference: return std::max(a, -b);
        }
        return std::numeric_limits<float32>::quiet_NaN();
    }, cost};
}

SdfField SdfField::Transform(const AABB& bounds, Sampler sample) const
{
    if (!IsValid() || m_EvaluationCost >= kMaximumEvaluationCost ||
        !IsFinite(bounds.min) || !IsFinite(bounds.max) || (!Bounds().IsEmpty() && !HasVolume(bounds)))
        return {};
    return {bounds, std::move(sample), m_EvaluationCost + 1u};
}

SdfField SdfField::Translated(const Vector3& offset) const
{
    if (!IsFinite(offset))
        return {};
    const AABB bounds = HasVolume(Bounds()) ? AABB{Bounds().min + offset, Bounds().max + offset} : AABB::Empty();
    return Transform(bounds, [source = *this, offset](const Vector3& point) { return source.Sample(point - offset); });
}

SdfField SdfField::Rotated(const Quaternion& rotation) const
{
    const float32 lengthSquared = glm::dot(rotation.GetGLM(), rotation.GetGLM());
    if (!std::isfinite(lengthSquared) || lengthSquared < std::numeric_limits<float32>::min())
        return {};
    const auto unit = rotation.Normalized();
    AABB bounds = AABB::Empty();
    if (HasVolume(Bounds()))
        for (const Vector3& corner : Bounds().Corners())
        {
            const Vector3 rotated = unit.Rotate(corner);
            if (!IsFinite(rotated))
                return {};
            bounds.Expand(rotated);
        }
    return Transform(bounds, [source = *this, inverse = unit.Conjugated()](const Vector3& point) {
        return source.Sample(inverse.Rotate(point));
    });
}

SdfField SdfField::Scaled(float32 scale) const
{
    if (!HasPositiveSize(scale))
        return {};
    const AABB bounds = HasVolume(Bounds()) ? AABB{Bounds().min * scale, Bounds().max * scale} : AABB::Empty();
    return Transform(bounds, [source = *this, scale](const Vector3& point) { return source.Sample(point / scale) * scale; });
}

} // namespace GameEngine::LevelDesign
