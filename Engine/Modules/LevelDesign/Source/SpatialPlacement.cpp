#include "LevelDesign/SpatialPlacement.h"

#include "LevelDesign/AssemblyRecipe.h"
#include "LevelDesign/PlacementView.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3F64.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <queue>

namespace GameEngine::LevelDesign
{
namespace
{
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr Vector3 kUp(0, 1, 0);
constexpr Vector3 kForward(0, 0, 1);
constexpr Vector3 kRight(1, 0, 0);
constexpr std::size_t kNoObject = static_cast<std::size_t>(-1);

struct ResolvedConstraint
{
    const PlacementConstraint* Constraint;
    std::size_t Object;
    std::size_t Target;
    std::size_t EndTarget;
};

struct ConstraintEvaluation
{
    PlacementObject Desired;
    float Error = 0.0f;
    const char* InvalidReason = nullptr;
};

bool IsFinite(const Vector3& value)
{
    return std::isfinite(value.LengthSquared());
}

bool IsValid(const PlacementObject& object)
{
    const auto& rotation = object.Rotation.GetGLM();
    const float rotationLength = glm::dot(rotation, rotation);
    return !object.Id.empty() && IsFinite(object.Position) && IsFinite(object.HalfExtents) &&
        object.HalfExtents.x >= 0 && object.HalfExtents.y >= 0 && object.HalfExtents.z >= 0 &&
        std::isfinite(rotationLength) && rotationLength > 0;
}

float SupportRadius(const PlacementObject& object, const Vector3& axis)
{
    const auto localAxis = object.Rotation.Normalized().Conjugated().Rotate(axis);
    return std::abs(localAxis.x) * object.HalfExtents.x +
        std::abs(localAxis.y) * object.HalfExtents.y + std::abs(localAxis.z) * object.HalfExtents.z;
}

Vector3 WorldHalfExtents(const PlacementObject& object)
{
    return { SupportRadius(object, kRight), SupportRadius(object, kUp), SupportRadius(object, kForward) };
}

Quaternion FaceDirection(const Vector3& direction)
{
    const Vector3 up = std::abs(Vector3::Dot(direction, kUp)) > 0.999f ? kForward : kUp;
    return Quaternion(glm::quatLookAtLH(static_cast<glm::vec3>(direction), static_cast<glm::vec3>(up)));
}

float FacingError(const PlacementObject& object, const Vector3& direction)
{
    const auto forward = object.Rotation.Normalized().Rotate(kForward);
    return std::atan2(Vector3::Cross(forward, direction).Length(), Vector3::Dot(forward, direction));
}

std::optional<float> PrincipalTwist(const Quaternion& rotation, const Vector3& axis)
{
    const auto unit = rotation.Normalized().GetGLM();
    float scalar = unit.w;
    float axial = Vector3::Dot({unit.x, unit.y, unit.z}, axis);
    // A perpendicular half-turn has no unique twist about this axis.
    constexpr float minimumProjection = 1e-6f;
    if (std::hypot(scalar, axial) <= minimumProjection)
        return std::nullopt;
    // Canonicalize the quaternion sign before projecting its twist.
    if (scalar < 0.0f)
    {
        scalar = -scalar;
        axial = -axial;
    }
    return Mathematics::WrapAngle(2.0f * std::atan2(axial, scalar));
}

ConstraintEvaluation Evaluate(const ResolvedConstraint& resolved, std::span<const PlacementObject> objects)
{
    const PlacementConstraint& constraint = *resolved.Constraint;
    const auto& object = objects[resolved.Object];
    const PlacementObject* target = resolved.Target == kNoObject ? nullptr : &objects[resolved.Target];
    ConstraintEvaluation result{ object };
    switch (constraint.Relation)
    {
    case PlacementRelation::Ground:
    case PlacementRelation::On:
    case PlacementRelation::Against:
    {
        const auto fallback = constraint.Relation == PlacementRelation::Against ? kForward : kUp;
        const auto normal = constraint.Normal.NormalizeOr(fallback);
        const float spacing = SupportRadius(object, normal) + constraint.Gap;
        const auto planePoint = target
            ? target->Position + constraint.Point + normal * SupportRadius(*target, normal)
            : constraint.Point;
        if (constraint.Relation == PlacementRelation::On)
            result.Desired.Position = planePoint + normal * spacing;
        else
            result.Desired.Position = object.Position + normal *
                (spacing - Vector3::Dot(object.Position - planePoint, normal));
        result.Error = (result.Desired.Position - object.Position).Length();
        break;
    }
    case PlacementRelation::Facing:
    {
        const auto direction = ((target ? target->Position : constraint.Point) -
            object.Position).NormalizeOrZero();
        if (direction.LengthSquared() == 0.0f)
        {
            result.InvalidReason = "Move the facing target away from the object.";
            break;
        }
        result.Desired.Rotation = FaceDirection(direction);
        result.Error = FacingError(object, direction);
        break;
    }
    case PlacementRelation::GearRatio:
    {
        const auto axis = static_cast<Vector3>(Mathematics::Vector3F64(constraint.GearAxis).Normalize());
        const auto source = PrincipalTwist(target->Rotation, axis);
        const auto current = PrincipalTwist(object.Rotation, axis);
        if (!source || !current)
        {
            result.InvalidReason = "Gear twist is undefined for a perpendicular half-turn. Change the pose or axis.";
            break;
        }
        constexpr double fullTurn = 2.0 * std::numbers::pi_v<double>;
        const double drive = std::remainder(static_cast<double>(constraint.GearRatio) * *source, fullTurn);
        const double offset = std::remainder(static_cast<double>(constraint.GearPhase), fullTurn);
        const float phase = static_cast<float>(std::remainder(drive + offset, fullTurn));
        const float delta = Mathematics::SignedAngleDifference(*current, phase);
        result.Error = std::abs(delta);
        if (delta != 0.0f)
            result.Desired.Rotation = Quaternion::FromAxisAngle(axis, delta) * object.Rotation.Normalized();
        break;
    }
    case PlacementRelation::Span:
    {
        const auto delta = objects[resolved.EndTarget].Position - target->Position;
        const float halfLength = delta.Length() * 0.5f - constraint.Gap;
        if (halfLength <= 0.0f)
        {
            result.InvalidReason = "Separate the span endpoints or reduce the end gap.";
            break;
        }
        const auto direction = delta.Normalize();
        result.Desired.Position = target->Position + delta * 0.5f;
        result.Desired.Rotation = FaceDirection(direction);
        result.Desired.HalfExtents.z = halfLength;
        const auto tip = object.Rotation.Normalized().Rotate(kForward) * object.HalfExtents.z;
        const auto centerError = result.Desired.Position - object.Position;
        const auto tipError = direction * halfLength - tip;
        result.Error = std::max((centerError - tipError).Length(), (centerError + tipError).Length());
        break;
    }
    case PlacementRelation::Clearance:
    {
        const auto delta = object.Position - target->Position;
        const auto extents = WorldHalfExtents(object) + WorldHalfExtents(*target);
        const Vector3 separation(std::abs(delta.x) - extents.x,
            std::abs(delta.y) - extents.y, std::abs(delta.z) - extents.z);
        const Vector3 outside(std::max(0.0f, separation.x),
            std::max(0.0f, separation.y), std::max(0.0f, separation.z));
        const auto signedOutside = Vector3(std::copysign(outside.x, delta.x),
            std::copysign(outside.y, delta.y), std::copysign(outside.z, delta.z));
        const float distance = outside.Length();
        if (distance > 0.0f)
        {
            result.Error = std::max(0.0f, constraint.Gap - distance);
            result.Desired.Position = object.Position + signedOutside * (result.Error / distance);
            break;
        }
        const auto* closest = std::max_element(separation.v, separation.v + 3);
        const auto axis = static_cast<std::size_t>(closest - separation.v);
        result.Error = constraint.Gap - *closest;
        result.Desired.Position[axis] += std::copysign(result.Error, delta[axis]);
        break;
    }
    }
    if (!IsValid(result.Desired) || !std::isfinite(result.Error))
        result.InvalidReason = "Use smaller finite coordinates and extents.";
    return result;
}

bool RequiresTarget(PlacementRelation relation)
{
    return relation == PlacementRelation::On || relation == PlacementRelation::Against ||
        relation == PlacementRelation::Span || relation == PlacementRelation::Clearance ||
        relation == PlacementRelation::GearRatio;
}

bool IsRotational(PlacementRelation relation)
{
    return relation == PlacementRelation::Facing || relation == PlacementRelation::GearRatio;
}
void SolveObject(std::span<const ResolvedConstraint> constraints, std::span<PlacementObject> objects,
                 float tolerance)
{
    // Orientation can change a support radius, and translation can change a facing direction.
    constexpr int kMaxPasses = 16;
    const int passes = constraints.size() > 1 ? kMaxPasses : 1;
    for (int pass = 0; pass < passes; ++pass)
    {
        for (const bool rotational : {false, true})
        {
            for (const auto& constraint : constraints)
            {
                if (IsRotational(constraint.Constraint->Relation) != rotational)
                    continue;
                auto evaluation = Evaluate(constraint, objects);
                if (!evaluation.InvalidReason)
                    objects[constraint.Object] = std::move(evaluation.Desired);
            }
        }
        if (passes == 1 || std::ranges::all_of(constraints, [&](const ResolvedConstraint& constraint) {
                const auto evaluation = Evaluate(constraint, objects);
                return !evaluation.InvalidReason && evaluation.Error <= tolerance;
            }))
            return;
    }
}

} // namespace

PlacementResult SolvePlacement(
    std::span<const PlacementObject> objects,
    std::span<const PlacementConstraint> constraints,
    std::span<const PlacementExclusion> exclusions,
    float tolerance)
{
    PlacementResult result;
    result.Objects.assign(objects.begin(), objects.end());
    if (!std::isfinite(tolerance) || tolerance < 0.0f)
    {
        result.Issues.push_back({ PlacementIssueKind::InvalidInput, {}, {}, "Use a finite nonnegative tolerance." });
        return result;
    }

    FlatMap<std::string, std::size_t> indices;
    indices.Reserve(objects.size());
    for (std::size_t index = 0; index < result.Objects.size(); ++index)
    {
        const auto& object = result.Objects[index];
        if (!IsValid(object) || indices.Contains(object.Id))
            result.Issues.push_back({ PlacementIssueKind::InvalidInput, object.Id, {},
                "Use a unique object ID, finite pose and nonnegative extents." });
        else
            indices.InsertOrAssign(object.Id, index);
    }
    if (!result.Issues.empty())
        return result;

    std::vector<std::vector<ResolvedConstraint>> byObject(objects.size());
    std::vector<std::vector<std::size_t>> dependents(objects.size());
    std::vector<std::size_t> incoming(objects.size());
    const auto lookup = [&indices](const std::string& id)
    {
        const auto found = indices.Find(id);
        return found ? *found : kNoObject;
    };
    for (const auto& constraint : constraints)
    {
        const auto object = lookup(constraint.Object);
        const auto target = lookup(constraint.Target);
        const auto endTarget = lookup(constraint.EndTarget);
        const bool span = constraint.Relation == PlacementRelation::Span;
        const bool needsTarget = RequiresTarget(constraint.Relation) ||
            (constraint.Relation == PlacementRelation::Facing && !constraint.Target.empty());
        const bool allowsTarget = constraint.Relation != PlacementRelation::Ground;
        if (object == kNoObject || (needsTarget && target == kNoObject) ||
            (!allowsTarget && !constraint.Target.empty()) ||
            (span ? endTarget == kNoObject || endTarget == target : !constraint.EndTarget.empty()) ||
            object == target || object == endTarget || !IsFinite(constraint.Point) ||
            !IsFinite(constraint.Normal) || !std::isfinite(constraint.Normal.LengthSquared()) ||
            !std::isfinite(constraint.Gap) || constraint.Gap < 0.0f ||
            constraint.Relation < PlacementRelation::On || constraint.Relation > PlacementRelation::GearRatio)
        {
            result.Issues.push_back({ PlacementIssueKind::InvalidInput, constraint.Object, constraint.Target,
                "Check the relation, object references, plane and nonnegative gap." });
            continue;
        }
        if (constraint.Relation == PlacementRelation::GearRatio)
        {
            const double axisLengthSquared = Mathematics::Vector3F64(constraint.GearAxis).LengthSquared();
            if (!std::isfinite(constraint.GearRatio) || constraint.GearRatio == 0.0f ||
                !std::isfinite(constraint.GearPhase) || constraint.Gap != 0.0f ||
                !std::isfinite(axisLengthSquared) || axisLengthSquared == 0.0)
            {
                result.Issues.push_back({PlacementIssueKind::InvalidInput, constraint.Object, constraint.Target,
                    "Use a finite nonzero gear ratio, finite phase in radians, and a finite nonzero world axis."});
                continue;
            }
        }
        byObject[object].push_back({ &constraint, object, target, endTarget });
        if (objects[object].Pinned)
            continue;
        for (const auto dependency : { target, endTarget })
        {
            if (dependency == kNoObject)
                continue;
            dependents[dependency].push_back(object);
            ++incoming[object];
        }
    }

    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
    for (std::size_t index = 0; index < incoming.size(); ++index)
    {
        if (incoming[index] == 0)
            ready.push(index);
    }
    while (!ready.empty())
    {
        const auto index = ready.top();
        ready.pop();
        if (!objects[index].Pinned)
            SolveObject(byObject[index], result.Objects, tolerance);
        for (const auto dependent : dependents[index])
        {
            if (--incoming[dependent] == 0)
                ready.push(dependent);
        }
    }

    for (std::size_t index = 0; index < objects.size(); ++index)
    {
        if (incoming[index] > 0)
        {
            result.Issues.push_back({ PlacementIssueKind::DependencyCycle, objects[index].Id, {},
                "Break the placement dependency cycle or pin an object in the cycle." });
            continue;
        }
        for (const auto& constraint : byObject[index])
        {
            const auto evaluation = Evaluate(constraint, result.Objects);
            if (evaluation.InvalidReason)
                result.Issues.push_back({ PlacementIssueKind::InvalidInput, objects[index].Id,
                    constraint.Constraint->Target, evaluation.InvalidReason });
            else if (evaluation.Error > tolerance)
                result.Issues.push_back({ PlacementIssueKind::Unsatisfied, objects[index].Id,
                    constraint.Constraint->Target, "Adjust conflicting constraints or unpin the object.",
                    evaluation.Error });
        }
    }

    for (const auto& exclusion : exclusions)
    {
        if (exclusion.Id.empty() || !IsFinite(exclusion.Min) || !IsFinite(exclusion.Max) ||
            exclusion.Min.x >= exclusion.Max.x || exclusion.Min.y >= exclusion.Max.y ||
            exclusion.Min.z >= exclusion.Max.z)
        {
            result.Issues.push_back({ PlacementIssueKind::InvalidInput, {}, exclusion.Id,
                "Use an exclusion ID and finite bounds with positive size." });
            continue;
        }
        for (const auto& object : result.Objects)
        {
            const auto extents = WorldHalfExtents(object);
            const auto min = object.Position - extents;
            const auto max = object.Position + extents;
            const float depth = std::min({ max.x - exclusion.Min.x, exclusion.Max.x - min.x,
                max.y - exclusion.Min.y, exclusion.Max.y - min.y,
                max.z - exclusion.Min.z, exclusion.Max.z - min.z });
            if (depth > tolerance)
                result.Issues.push_back({ PlacementIssueKind::ExclusionOverlap, object.Id, exclusion.Id,
                    "Move the object or resize the exclusion zone.", depth });
        }
    }
    return result;
}
AssemblyResult ExpandAssemblyRecipe(const AssemblyRecipe& recipe)
{
    AssemblyResult result;
    constexpr std::size_t kMaxExpandedParts = 65536;
    const auto cellCount = static_cast<std::uint64_t>(recipe.Rows) * recipe.Columns;
    const auto& rotation = recipe.Rotation.GetGLM();
    const float rotationLength = glm::dot(rotation, rotation);
    if (recipe.Id.empty() || recipe.Parts.empty() || cellCount == 0 ||
        recipe.Parts.size() > kMaxExpandedParts / cellCount ||
        !std::isfinite(rotationLength) || rotationLength <= 0.0f)
    {
        result.Issues.push_back({ PlacementIssueKind::InvalidInput, recipe.Id, {},
            "Use a recipe ID and rotation, and between 1 and 65536 expanded parts." });
        return result;
    }

    result.Parts.reserve(static_cast<std::size_t>(cellCount) * recipe.Parts.size());
    const auto frame = recipe.Rotation.Normalized();
    std::vector<PlacementObject> objects;
    objects.reserve(result.Parts.capacity());
    for (std::uint32_t row = 0; row < recipe.Rows; ++row)
    {
        for (std::uint32_t column = 0; column < recipe.Columns; ++column)
        {
            const auto offset = recipe.RowStep * static_cast<float>(row) +
                recipe.ColumnStep * static_cast<float>(column);
            const auto prefix = std::format("{}/{}/{}/", recipe.Id, row, column);
            for (const auto& prototype : recipe.Parts)
            {
                if (prototype.Object.Id.empty() || prototype.Prefab.empty())
                {
                    result.Parts.clear();
                    result.Issues.push_back({ PlacementIssueKind::InvalidInput, recipe.Id,
                        prototype.Object.Id, "Give each assembly part an ID and prefab." });
                    return result;
                }
                auto& part = result.Parts.emplace_back(prototype);
                part.Object.Id = prefix + prototype.Object.Id;
                part.Object.Position = recipe.Origin + frame.Rotate(offset + prototype.Object.Position);
                part.Object.Rotation = frame * prototype.Object.Rotation;
                objects.push_back(part.Object);
            }
        }
    }

    result.Issues = SolvePlacement(objects, {}).Issues;
    if (!result.Issues.empty())
        result.Parts.clear();
    return result;
}

std::optional<PlacementView> InspectPlacement(std::span<const PlacementObject> objects,
                                              const PlacementCamera& camera)
{
    using Mathematics::Vector3;
    const auto forward = (camera.Target - camera.Eye).NormalizeOrZero();
    if (!(forward.LengthSquared() > 0) || !(camera.VerticalFovDegrees > 0 && camera.VerticalFovDegrees < 179) ||
        !(camera.Near > 0 && camera.Far > camera.Near && std::isfinite(camera.Far)))
        return std::nullopt;
    const auto reference = std::abs(forward.y) > 0.999f ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
    const auto right = Vector3::Cross(reference, forward).Normalize();
    const auto up = Vector3::Cross(forward, right);
    const float extent = std::tan(glm::radians(camera.VerticalFovDegrees) * 0.5f);
    constexpr int width = PlacementView::Width;
    constexpr int height = PlacementView::Height;
    PlacementView view;
    view.Samples.resize(width * height, -1);
    view.Visible.resize(objects.size());
    view.Projected.resize(objects.size());
    std::vector<float> depths(width * height, camera.Far);
    for (size_t i = 0; i < objects.size(); ++i)
    {
        const auto& object = objects[i];
        const auto inverse = object.Rotation.Normalized().Conjugated();
        const auto origin = inverse.Rotate(camera.Eye - object.Position);
        const auto center = inverse.Rotate(forward);
        const auto dx = inverse.Rotate(right) * (extent / height);
        const auto dy = inverse.Rotate(up) * (extent / height);
        const Mathematics::AABB box{object.HalfExtents * -1.0f, object.HalfExtents};
        for (int y = 0; y < height; ++y)
        {
            const auto row = center + dy * static_cast<float>(height - 1 - 2 * y);
            for (int x = 0; x < width; ++x)
            {
                // Keep forward depth at one so the slab parameters use the camera clip distances.
                const Mathematics::Ray3D ray{origin, row + dx * static_cast<float>(2 * x + 1 - width)};
                float entry, exit;
                if (!Mathematics::IntersectRayAABB(ray, box, entry, exit) || exit < camera.Near || entry > camera.Far)
                    continue;
                ++view.Projected[i];
                const int pixel = y * width + x;
                const float depth = std::max(camera.Near, entry);
                if (depth < depths[pixel] || view.Samples[pixel] < 0)
                {
                    depths[pixel] = depth;
                    view.Samples[pixel] = static_cast<int>(i);
                }
            }
        }
    }
    for (int sample : view.Samples)
        if (sample >= 0)
            ++view.Visible[sample];
    return view;
}
} // namespace GameEngine::LevelDesign
