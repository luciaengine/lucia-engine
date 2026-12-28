#include "SdfScene.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

constexpr float kInvSqrt2 = 0.70710678118654752440f;

bool IsPrimitiveOpcode(SdfOpcode opcode)
{
    return opcode == SdfOpcode::Sphere ||
           opcode == SdfOpcode::Box ||
           opcode == SdfOpcode::RoundedBox ||
           opcode == SdfOpcode::Capsule ||
           opcode == SdfOpcode::Cylinder ||
           opcode == SdfOpcode::Torus ||
           opcode == SdfOpcode::Extrude ||
           opcode == SdfOpcode::Revolve ||
           opcode == SdfOpcode::Sweep;
}

bool IsBinaryCsgOpcode(SdfOpcode opcode)
{
    return opcode == SdfOpcode::Union ||
           opcode == SdfOpcode::Subtract ||
           opcode == SdfOpcode::Intersect ||
           opcode == SdfOpcode::SmoothUnion ||
           opcode == SdfOpcode::SmoothSubtract ||
           opcode == SdfOpcode::SmoothIntersect ||
           opcode == SdfOpcode::ChamferUnion ||
           opcode == SdfOpcode::ChamferSubtract ||
           opcode == SdfOpcode::ChamferIntersect;
}

bool IsDomainModifierOpcode(SdfOpcode opcode)
{
    return opcode == SdfOpcode::Bend ||
           opcode == SdfOpcode::Twist ||
           opcode == SdfOpcode::GridRepeat ||
           opcode == SdfOpcode::PolarRepeat;
}

bool TryReadIndex(float rawValue, std::size_t limit, std::size_t& outIndex)
{
    if (!std::isfinite(rawValue) || rawValue < 0.0f)
        return false;
    const float rounded = std::floor(rawValue + 0.5f);
    if (rounded >= static_cast<float>(limit))
        return false;
    outIndex = static_cast<std::size_t>(rounded);
    return true;
}

float PointSegmentDistanceSquared2D(const Mathematics::Vector2& point,
                                    const Mathematics::Vector2& segStart,
                                    const Mathematics::Vector2& segEnd)
{
    const Mathematics::Vector2 segVec = segEnd - segStart;
    const float segLenSq = Mathematics::Vector2::Dot(segVec, segVec);
    const float proj = (segLenSq > 1.0e-10f)
        ? Math::Clamp01(Mathematics::Vector2::Dot(point - segStart, segVec) / segLenSq)
        : 0.0f;
    const Mathematics::Vector2 delta = point - (segStart + segVec * proj);
    return Mathematics::Vector2::Dot(delta, delta);
}

float PointSegmentDistanceSquared3D(const Mathematics::Vector3& point,
                                    const Mathematics::Vector3& segStart,
                                    const Mathematics::Vector3& segEnd)
{
    const Mathematics::Vector3 segVec = segEnd - segStart;
    const float segLenSq = segVec.LengthSquared();
    const float proj = (segLenSq > 1.0e-10f)
        ? Math::Clamp01(Mathematics::Vector3::Dot(point - segStart, segVec) / segLenSq)
        : 0.0f;
    const Mathematics::Vector3 delta = point - (segStart + segVec * proj);
    return delta.LengthSquared();
}

float EvaluatePolygon2DSdf(std::span<const Mathematics::Vector2> polygon,
                           const Mathematics::Vector2& point)
{
    const std::size_t count = polygon.size();
    if (count == 0u)
        return 1.0e6f;
    if (count == 1u)
        return (point - polygon[0]).Length();
    if (count == 2u)
        return std::sqrt(std::max(PointSegmentDistanceSquared2D(point, polygon[0], polygon[1]), 0.0f));

    bool inside = false;
    float minDistSq = std::numeric_limits<float>::max();
    for (std::size_t edgeIndex = 0, prevIndex = count - 1u; edgeIndex < count; prevIndex = edgeIndex++)
    {
        const Mathematics::Vector2& vertA = polygon[edgeIndex];
        const Mathematics::Vector2& vertB = polygon[prevIndex];
        const float distSq = PointSegmentDistanceSquared2D(point, vertA, vertB);
        if (distSq < minDistSq)
            minDistSq = distSq;

        const bool crossesY = (vertA.y > point.y) != (vertB.y > point.y);
        if (crossesY)
        {
            const float crossX =
                (vertB.x - vertA.x) * (point.y - vertA.y) / (vertB.y - vertA.y) + vertA.x;
            if (point.x < crossX)
                inside = !inside;
        }
    }

    const float dist = std::sqrt(std::max(minDistSq, 0.0f));
    return inside ? -dist : dist;
}

float EvaluateSweepSdf(const SdfProgram& program,
                       const SdfRecord& record,
                       const Mathematics::Vector3& point)
{
    std::size_t pathIndex = 0u;
    if (!TryReadIndex(record.Params[2], program.SweepPaths.size(), pathIndex))
        return 1.0e6f;

    const std::vector<Mathematics::Vector3>& pathPoints = program.SweepPaths[pathIndex];
    const std::size_t count = pathPoints.size();
    if (count < 2u)
        return 1.0e6f;

    const bool closed = (record.Params[1] > 0.5f) && (count >= 3u);
    const std::size_t segmentCount = closed ? count : (count - 1u);
    float minDistSq = std::numeric_limits<float>::max();
    for (std::size_t segIndex = 0; segIndex < segmentCount; ++segIndex)
    {
        const Mathematics::Vector3& segStart = pathPoints[segIndex];
        const Mathematics::Vector3& segEnd = pathPoints[(segIndex + 1u) % count];
        const float distSq = PointSegmentDistanceSquared3D(point, segStart, segEnd);
        if (distSq < minDistSq)
            minDistSq = distSq;
    }

    const float radius = std::max(record.Params[0], 0.0f);
    return std::sqrt(std::max(minDistSq, 0.0f)) - radius;
}

float EvaluatePrimitive(const SdfProgram& program,
                        const SdfRecord& record,
                        const Mathematics::Vector3& point)
{
    switch (record.Opcode)
    {
    case SdfOpcode::Sphere:
    {
        const float radius = std::max(record.Params[0], 0.0f);
        return point.Length() - radius;
    }
    case SdfOpcode::Box:
    {
        const Mathematics::Vector3 halfExtents(
            std::max(record.Params[0], 0.0f),
            std::max(record.Params[1], 0.0f),
            std::max(record.Params[2], 0.0f));
        const Mathematics::Vector3 offset = AbsVec3(point) - halfExtents;
        const float outside = MaxVec3(offset, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Length();
        const float inside = std::min(std::max(offset.x, std::max(offset.y, offset.z)), 0.0f);
        return outside + inside;
    }
    case SdfOpcode::RoundedBox:
    {
        const float cornerRadius = std::max(record.Params[3], 0.0f);
        const Mathematics::Vector3 innerExtents(
            std::max(record.Params[0] - cornerRadius, 0.0f),
            std::max(record.Params[1] - cornerRadius, 0.0f),
            std::max(record.Params[2] - cornerRadius, 0.0f));
        const Mathematics::Vector3 offset = AbsVec3(point) - innerExtents;
        const float outside = MaxVec3(offset, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Length();
        const float inside = std::min(std::max(offset.x, std::max(offset.y, offset.z)), 0.0f);
        return outside + inside - cornerRadius;
    }
    case SdfOpcode::Capsule:
    {
        const float halfHeight = std::max(record.Params[0], 0.0f);
        const float radius = std::max(record.Params[1], 0.0f);
        const float clampedY = std::clamp(point.y, -halfHeight, halfHeight);
        return Mathematics::Vector3(point.x, point.y - clampedY, point.z).Length() - radius;
    }
    case SdfOpcode::Cylinder:
    {
        const float bevel = std::max(record.Params[2], 0.0f);
        const float innerHeight = std::max(record.Params[0] - bevel, 0.0f);
        const float innerRadius = std::max(record.Params[1] - bevel, 0.0f);
        const float radialDist = std::hypot(point.x, point.z) - innerRadius;
        const float axialDist = std::abs(point.y) - innerHeight;
        const float outside = std::hypot(std::max(radialDist, 0.0f), std::max(axialDist, 0.0f));
        const float inside = std::min(std::max(radialDist, axialDist), 0.0f);
        return outside + inside - bevel;
    }
    case SdfOpcode::Torus:
    {
        const float majorR = std::max(record.Params[0], 0.0f);
        const float minorR = std::max(record.Params[1], 0.0f);
        const float radialXZ = std::hypot(point.x, point.z) - majorR;
        return std::hypot(radialXZ, point.y) - minorR;
    }
    case SdfOpcode::Extrude:
    {
        std::size_t profileIndex = 0u;
        if (!TryReadIndex(record.Params[2], program.Profiles.size(), profileIndex))
            return 1.0e6f;
        const float halfDepth = std::max(record.Params[0], 0.0f);
        const float bevel = std::max(record.Params[1], 0.0f);
        const float profileDist = EvaluatePolygon2DSdf(
            program.Profiles[profileIndex], Mathematics::Vector2(point.x, point.y));
        const float depthDist = std::abs(point.z) - halfDepth;
        const float outside = std::hypot(std::max(profileDist, 0.0f), std::max(depthDist, 0.0f));
        const float inside = std::min(std::max(profileDist, depthDist), 0.0f);
        return outside + inside - bevel;
    }
    case SdfOpcode::Revolve:
    {
        std::size_t profileIndex = 0u;
        if (!TryReadIndex(record.Params[2], program.Profiles.size(), profileIndex))
            return 1.0e6f;
        const float radialOffset = SanitizeFloat(record.Params[0], 0.0f);
        const float bevel = std::max(record.Params[1], 0.0f);
        const Mathematics::Vector2 revolvedPoint(std::hypot(point.x, point.z) - radialOffset, point.y);
        return EvaluatePolygon2DSdf(program.Profiles[profileIndex], revolvedPoint) - bevel;
    }
    case SdfOpcode::Sweep:
        return EvaluateSweepSdf(program, record, point);
    default:
        return 1.0e6f;
    }
}

Mathematics::Vector3 ApplyDomainModifier(const SdfRecord& record, const Mathematics::Vector3& point)
{
    switch (record.Opcode)
    {
    case SdfOpcode::Bend:
    {
        const float curvature = record.Params[0];
        if (std::abs(curvature) <= 1.0e-4f)
            return point;
        const float sign = (curvature >= 0.0f) ? 1.0f : -1.0f;
        const float bendRadius = 1.0f / std::abs(curvature);
        const float offsetY = bendRadius - sign * point.y;
        const float angle = std::atan2(point.x, offsetY);
        const float radial = std::hypot(point.x, offsetY);
        return Mathematics::Vector3(angle * bendRadius, sign * (bendRadius - radial), point.z);
    }
    case SdfOpcode::Twist:
    {
        const float angle = record.Params[0] * point.y;
        const float cosAngle = std::cos(angle);
        const float sinAngle = std::sin(angle);
        return Mathematics::Vector3(
            cosAngle * point.x - sinAngle * point.z,
            point.y,
            sinAngle * point.x + cosAngle * point.z);
    }
    case SdfOpcode::GridRepeat:
    {
        Mathematics::Vector3 folded = point;
        for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
        {
            const float period = record.Params[axisIndex];
            if (period <= 1.0e-4f)
                continue;
            float cellCoord = std::round(folded[static_cast<std::size_t>(axisIndex)] / period);
            const float halfLimit = std::floor(std::max(record.InvQuat[axisIndex], 0.0f));
            if (halfLimit > 0.0f)
                cellCoord = std::clamp(cellCoord, -halfLimit, halfLimit);
            folded[static_cast<std::size_t>(axisIndex)] -= period * cellCoord;
        }
        return folded;
    }
    case SdfOpcode::PolarRepeat:
    {
        const float sectorCount = std::max(std::floor(record.Params[0] + 0.5f), 1.0f);
        if (sectorCount <= 1.0f)
            return point;
        const float sectorAngle = kTwoPi / sectorCount;
        const float angle = std::atan2(point.z, point.x);
        const float wrappedAngle = angle - sectorAngle * std::round(angle / sectorAngle);
        const float radial = std::hypot(point.x, point.z);
        return Mathematics::Vector3(
            radial * std::cos(wrappedAngle),
            point.y,
            radial * std::sin(wrappedAngle));
    }
    default:
        return point;
    }
}

SdfEvalResult CombineCsg(SdfOpcode opcode, float smoothParam, const SdfEvalResult& first, const SdfEvalResult& second)
{
    const float radius = std::max(smoothParam, 0.0f);
    switch (opcode)
    {
    case SdfOpcode::Union:
        return (first.Distance <= second.Distance) ? first : second;
    case SdfOpcode::Subtract:
    {
        const float negSecond = -second.Distance;
        return (negSecond > first.Distance) ? SdfEvalResult{negSecond, second.MaterialId} : first;
    }
    case SdfOpcode::Intersect:
        return (first.Distance >= second.Distance) ? first : second;
    case SdfOpcode::SmoothUnion:
    {
        float blend = 0.0f;
        const float dist = SmoothMinPolyBlend(first.Distance, second.Distance, radius, blend);
        return {dist, (blend >= 0.5f) ? first.MaterialId : second.MaterialId};
    }
    case SdfOpcode::SmoothSubtract:
    {
        const float negSecond = -second.Distance;
        const float dist = SmoothMaxPoly(first.Distance, negSecond, radius);
        return {dist, (negSecond >= first.Distance) ? second.MaterialId : first.MaterialId};
    }
    case SdfOpcode::SmoothIntersect:
    {
        const float dist = SmoothMaxPoly(first.Distance, second.Distance, radius);
        return {dist, (second.Distance > first.Distance) ? second.MaterialId : first.MaterialId};
    }
    case SdfOpcode::ChamferUnion:
    {
        const float baseDist = std::min(first.Distance, second.Distance);
        const std::uint16_t matId = (first.Distance <= second.Distance) ? first.MaterialId : second.MaterialId;
        if (radius <= 1.0e-6f)
            return {baseDist, matId};
        const float chamferDist = (first.Distance + second.Distance - radius) * kInvSqrt2;
        return {std::min(baseDist, chamferDist), matId};
    }
    case SdfOpcode::ChamferSubtract:
    {
        const float negSecond = -second.Distance;
        const float baseDist = std::max(first.Distance, negSecond);
        const std::uint16_t matId = (negSecond > first.Distance) ? second.MaterialId : first.MaterialId;
        if (radius <= 1.0e-6f)
            return {baseDist, matId};
        const float chamferDist = (first.Distance + negSecond + radius) * kInvSqrt2;
        return {std::max(baseDist, chamferDist), matId};
    }
    case SdfOpcode::ChamferIntersect:
    {
        const float baseDist = std::max(first.Distance, second.Distance);
        const std::uint16_t matId = (second.Distance > first.Distance) ? second.MaterialId : first.MaterialId;
        if (radius <= 1.0e-6f)
            return {baseDist, matId};
        const float chamferDist = (first.Distance + second.Distance + radius) * kInvSqrt2;
        return {std::max(baseDist, chamferDist), matId};
    }
    default:
        return first;
    }
}

struct EvalFrame
{
    SdfOpcode Opcode = SdfOpcode::Union;
    std::uint32_t EndIndex = 0;
    float SmoothK = 0.0f;
    std::uint16_t PrevMaterial = 0;
    std::uint16_t TagMaterial = 0;
    bool HasTagOverride = false;
    bool HasFirstValue = false;
    SdfEvalResult FirstValue{};
    Mathematics::Vector3 PrevPoint{};
    float PrevScale = 1.0f;
};

struct EvalState
{
    EvalFrame Stack[kMaxSdfEvalDepth];
    std::uint32_t StackSize = 0;
    Mathematics::Vector3 LocalPoint{};
    float CurrentScale = 1.0f;
    std::uint16_t ActiveMaterial = 0;
    bool HasMaterialOverride = false;
    SdfEvalResult LastResult{1.0e6f, 0};
    bool HasLastResult = false;
};

void FeedResultToTop(EvalState& state, SdfEvalResult value)
{
    if (state.StackSize == 0u)
    {
        state.LastResult = value;
        state.HasLastResult = true;
        return;
    }

    EvalFrame& top = state.Stack[state.StackSize - 1u];
    if (IsBinaryCsgOpcode(top.Opcode))
    {
        if (!top.HasFirstValue)
        {
            top.FirstValue = value;
            top.HasFirstValue = true;
        }
        else
        {
            top.FirstValue = CombineCsg(top.Opcode, top.SmoothK, top.FirstValue, value);
        }
    }
    else if (top.Opcode == SdfOpcode::MaterialTag)
    {
        value.MaterialId = top.TagMaterial;
        top.FirstValue = value;
        top.HasFirstValue = true;
    }
    else
    {
        top.FirstValue = value;
        top.HasFirstValue = true;
    }
}

void PopFinishedFrames(EvalState& state, std::uint32_t nextIndex)
{
    while (state.StackSize > 0u && nextIndex >= state.Stack[state.StackSize - 1u].EndIndex)
    {
        const EvalFrame completed = state.Stack[state.StackSize - 1u];
        --state.StackSize;

        if (completed.Opcode == SdfOpcode::Transform || IsDomainModifierOpcode(completed.Opcode))
        {
            state.LocalPoint = completed.PrevPoint;
            state.CurrentScale = completed.PrevScale;
        }
        else if (completed.Opcode == SdfOpcode::MaterialTag)
        {
            state.ActiveMaterial = completed.PrevMaterial;
            state.HasMaterialOverride = completed.HasTagOverride;
        }

        if (completed.HasFirstValue)
        {
            SdfEvalResult folded = completed.FirstValue;
            if (completed.Opcode == SdfOpcode::MaterialTag)
                folded.MaterialId = completed.TagMaterial;
            FeedResultToTop(state, folded);
        }
    }
}

Mathematics::Vector3 RotateByRawQuat(const float quatWxyz[4], const Mathematics::Vector3& vec)
{
    // Quaternion stored as (w, x, y, z).
    const Mathematics::Vector3 axisVec(quatWxyz[1], quatWxyz[2], quatWxyz[3]);
    const float scalarW = quatWxyz[0];
    const Mathematics::Vector3 crossUV = Mathematics::Vector3::Cross(axisVec, vec);
    const Mathematics::Vector3 crossUUV = Mathematics::Vector3::Cross(axisVec, crossUV);
    return vec + (crossUV * scalarW + crossUUV) * 2.0f;
}

SdfRecord MakeTransformRecord(const Mathematics::Vector3& translation,
                              const Mathematics::Quaternion& rotation,
                              float uniformScale)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Transform;
    const float safeScale = std::max(SanitizeFloat(uniformScale, 1.0f), 1.0e-4f);
    rec.Params[0] = SanitizeFloat(translation.x, 0.0f);
    rec.Params[1] = SanitizeFloat(translation.y, 0.0f);
    rec.Params[2] = SanitizeFloat(translation.z, 0.0f);
    rec.Params[3] = safeScale;
    const Mathematics::Quaternion invQuat = rotation.Normalized().Conjugated();
    const glm::quat& glmQuat = invQuat.GetGLM();
    rec.InvQuat[0] = glmQuat.w;
    rec.InvQuat[1] = glmQuat.x;
    rec.InvQuat[2] = glmQuat.y;
    rec.InvQuat[3] = glmQuat.z;
    return rec;
}

} // namespace

const char* SdfOpcodeLabel(SdfOpcode opcode)
{
    switch (opcode)
    {
    case SdfOpcode::Sphere: return "Sphere";
    case SdfOpcode::Box: return "Box";
    case SdfOpcode::RoundedBox: return "RoundedBox";
    case SdfOpcode::Capsule: return "Capsule";
    case SdfOpcode::Cylinder: return "Cylinder";
    case SdfOpcode::Torus: return "Torus";
    case SdfOpcode::Union: return "Union";
    case SdfOpcode::Subtract: return "Subtract";
    case SdfOpcode::Intersect: return "Intersect";
    case SdfOpcode::SmoothUnion: return "SmoothUnion";
    case SdfOpcode::SmoothSubtract: return "SmoothSubtract";
    case SdfOpcode::SmoothIntersect: return "SmoothIntersect";
    case SdfOpcode::ChamferUnion: return "ChamferUnion";
    case SdfOpcode::ChamferSubtract: return "ChamferSubtract";
    case SdfOpcode::ChamferIntersect: return "ChamferIntersect";
    case SdfOpcode::Transform: return "Transform";
    case SdfOpcode::MaterialTag: return "MaterialTag";
    case SdfOpcode::Bend: return "Bend";
    case SdfOpcode::Twist: return "Twist";
    case SdfOpcode::GridRepeat: return "GridRepeat";
    case SdfOpcode::PolarRepeat: return "PolarRepeat";
    case SdfOpcode::Extrude: return "Extrude";
    case SdfOpcode::Revolve: return "Revolve";
    case SdfOpcode::Sweep: return "Sweep";
    }
    return "Unknown";
}

const char* SdfBrushModeLabel(SdfBrushMode mode)
{
    switch (mode)
    {
    case SdfBrushMode::Add: return "Add";
    case SdfBrushMode::Subtract: return "Subtract";
    case SdfBrushMode::SmoothAdd: return "SmoothAdd";
    case SdfBrushMode::SmoothSubtract: return "SmoothSubtract";
    }
    return "Unknown";
}

bool SdfProgram::IsValid() const
{
    if (Records.empty())
        return false;
    const std::uint32_t total = static_cast<std::uint32_t>(Records.size());
    for (std::uint32_t recordIndex = 0; recordIndex < total; ++recordIndex)
    {
        const SdfRecord& rec = Records[recordIndex];
        if (rec.EndIndex <= recordIndex || rec.EndIndex > total)
            return false;
        if (IsPrimitiveOpcode(rec.Opcode) && rec.EndIndex != recordIndex + 1u)
            return false;
        if (rec.Opcode == SdfOpcode::Extrude || rec.Opcode == SdfOpcode::Revolve)
        {
            std::size_t profileIndex = 0u;
            if (!TryReadIndex(rec.Params[2], Profiles.size(), profileIndex) ||
                Profiles[profileIndex].empty())
            {
                return false;
            }
        }
        else if (rec.Opcode == SdfOpcode::Sweep)
        {
            std::size_t pathIndex = 0u;
            if (!TryReadIndex(rec.Params[2], SweepPaths.size(), pathIndex) ||
                SweepPaths[pathIndex].size() < 2u)
            {
                return false;
            }
        }
    }
    return true;
}

void SdfProgram::Finalize()
{
    const std::uint32_t total = static_cast<std::uint32_t>(Records.size());
    for (std::uint32_t recordIndex = 0; recordIndex < total; ++recordIndex)
    {
        if (IsPrimitiveOpcode(Records[recordIndex].Opcode))
            Records[recordIndex].EndIndex = recordIndex + 1u;
        else if (Records[recordIndex].EndIndex <= recordIndex || Records[recordIndex].EndIndex > total)
            Records[recordIndex].EndIndex = total;
    }
}

SdfSceneBuilder& SdfSceneBuilder::Sphere(float radius, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Sphere;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(radius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Box(const Mathematics::Vector3& halfExtents, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Box;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(halfExtents.x, 0.0f);
    rec.Params[1] = std::max(halfExtents.y, 0.0f);
    rec.Params[2] = std::max(halfExtents.z, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::RoundedBox(const Mathematics::Vector3& halfExtents,
                                             float cornerRadius,
                                             std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::RoundedBox;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(halfExtents.x, 0.0f);
    rec.Params[1] = std::max(halfExtents.y, 0.0f);
    rec.Params[2] = std::max(halfExtents.z, 0.0f);
    rec.Params[3] = std::max(cornerRadius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Capsule(float halfHeight, float radius, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Capsule;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(halfHeight, 0.0f);
    rec.Params[1] = std::max(radius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Cylinder(float halfHeight,
                                           float radius,
                                           float bevelRadius,
                                           std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Cylinder;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(halfHeight, 0.0f);
    rec.Params[1] = std::max(radius, 0.0f);
    rec.Params[2] = std::max(bevelRadius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Torus(float majorRadius, float minorRadius, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Torus;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(majorRadius, 0.0f);
    rec.Params[1] = std::max(minorRadius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Extrude(const std::vector<Mathematics::Vector2>& profile,
                                          float halfDepth,
                                          float bevelRadius,
                                          std::uint16_t materialId)
{
    const std::uint32_t profileIndex = static_cast<std::uint32_t>(m_Program.Profiles.size());
    m_Program.Profiles.push_back(profile);
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Extrude;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(halfDepth, 0.0f);
    rec.Params[1] = std::max(bevelRadius, 0.0f);
    rec.Params[2] = static_cast<float>(profileIndex);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Revolve(const std::vector<Mathematics::Vector2>& profile,
                                          float radialOffset,
                                          float bevelRadius,
                                          std::uint16_t materialId)
{
    const std::uint32_t profileIndex = static_cast<std::uint32_t>(m_Program.Profiles.size());
    m_Program.Profiles.push_back(profile);
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Revolve;
    rec.MaterialId = materialId;
    rec.Params[0] = SanitizeFloat(radialOffset, 0.0f);
    rec.Params[1] = std::max(bevelRadius, 0.0f);
    rec.Params[2] = static_cast<float>(profileIndex);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Sweep(const std::vector<Mathematics::Vector3>& pathPoints,
                                        float radius,
                                        bool closed,
                                        std::uint16_t materialId)
{
    const std::uint32_t pathIndex = static_cast<std::uint32_t>(m_Program.SweepPaths.size());
    m_Program.SweepPaths.push_back(pathPoints);
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Sweep;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(radius, 0.0f);
    rec.Params[1] = closed ? 1.0f : 0.0f;
    rec.Params[2] = static_cast<float>(pathIndex);
    rec.Params[3] = -1.0f;
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::BeginScope(SdfRecord record)
{
    const std::uint32_t recordIndex = static_cast<std::uint32_t>(m_Program.Records.size());
    record.EndIndex = recordIndex + 1u;
    m_Program.Records.push_back(record);
    m_OpenScopes.push_back(recordIndex);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::BeginUnion()
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Union;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginSubtract()
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Subtract;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginIntersect()
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Intersect;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginSmoothUnion(float blendRadiusK)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::SmoothUnion;
    rec.Params[0] = std::max(blendRadiusK, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginSmoothSubtract(float blendRadiusK)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::SmoothSubtract;
    rec.Params[0] = std::max(blendRadiusK, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginSmoothIntersect(float blendRadiusK)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::SmoothIntersect;
    rec.Params[0] = std::max(blendRadiusK, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginChamferUnion(float chamferSize)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::ChamferUnion;
    rec.Params[0] = std::max(chamferSize, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginChamferSubtract(float chamferSize)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::ChamferSubtract;
    rec.Params[0] = std::max(chamferSize, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginChamferIntersect(float chamferSize)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::ChamferIntersect;
    rec.Params[0] = std::max(chamferSize, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginTransform(const Mathematics::Vector3& translation,
                                                 const Mathematics::Quaternion& rotation,
                                                 float uniformScale)
{
    return BeginScope(MakeTransformRecord(translation, rotation, uniformScale));
}

SdfSceneBuilder& SdfSceneBuilder::BeginMaterialTag(std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::MaterialTag;
    rec.MaterialId = materialId;
    rec.Params[0] = static_cast<float>(materialId);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginBend(float curvaturePerMeter)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Bend;
    rec.Params[0] = SanitizeFloat(curvaturePerMeter, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginTwist(float radiansPerMeter)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Twist;
    rec.Params[0] = SanitizeFloat(radiansPerMeter, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginGridRepeat(const Mathematics::Vector3& period,
                                                  const Mathematics::Vector3& halfRepeatCount)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::GridRepeat;
    rec.Params[0] = std::max(SanitizeFloat(period.x, 0.0f), 0.0f);
    rec.Params[1] = std::max(SanitizeFloat(period.y, 0.0f), 0.0f);
    rec.Params[2] = std::max(SanitizeFloat(period.z, 0.0f), 0.0f);
    rec.Params[3] = 0.0f;
    rec.InvQuat[0] = std::max(std::floor(SanitizeFloat(halfRepeatCount.x, 0.0f)), 0.0f);
    rec.InvQuat[1] = std::max(std::floor(SanitizeFloat(halfRepeatCount.y, 0.0f)), 0.0f);
    rec.InvQuat[2] = std::max(std::floor(SanitizeFloat(halfRepeatCount.z, 0.0f)), 0.0f);
    rec.InvQuat[3] = 0.0f;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginPolarRepeat(std::uint32_t sectorCount)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::PolarRepeat;
    rec.Params[0] = static_cast<float>(std::max(sectorCount, 1u));
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::End()
{
    if (!m_OpenScopes.empty())
    {
        const std::uint32_t openIndex = m_OpenScopes.back();
        m_OpenScopes.pop_back();
        m_Program.Records[openIndex].EndIndex = static_cast<std::uint32_t>(m_Program.Records.size());
    }
    return *this;
}

SdfProgram SdfSceneBuilder::Build()
{
    while (!m_OpenScopes.empty())
        End();
    m_Program.Finalize();
    return m_Program;
}

void SdfTraceSettings::Sanitize()
{
    MaxSteps = std::clamp(MaxSteps, 8u, 512u);
    MaxDistance = ClampFloat(MaxDistance, 1.0f, 512.0f);
    HitEpsilon = ClampFloat(HitEpsilon, 1.0e-5f, 0.1f);
    NormalEpsilon = ClampFloat(NormalEpsilon, 1.0e-5f, 0.1f);
    SmoothBlendK = ClampFloat(SmoothBlendK, 0.0f, 2.0f);
    Scale = ClampFloat(Scale, 0.25f, 4.0f);
}

SdfEvalResult EvaluateSdfProgram(const SdfProgram& program, const Mathematics::Vector3& point)
{
    if (program.Records.empty())
        return {1.0e6f, 0};

    EvalState state;
    state.LocalPoint = point;

    const std::uint32_t total = static_cast<std::uint32_t>(program.Records.size());
    std::uint32_t recordIndex = 0;

    while (recordIndex < total)
    {
        const SdfRecord& rec = program.Records[recordIndex];
        if (IsPrimitiveOpcode(rec.Opcode))
        {
            const float localDist = EvaluatePrimitive(program, rec, state.LocalPoint);
            const std::uint16_t matId = state.HasMaterialOverride ? state.ActiveMaterial : rec.MaterialId;
            FeedResultToTop(state, {localDist * state.CurrentScale, matId});
            ++recordIndex;
            PopFinishedFrames(state, recordIndex);
        }
        else if (rec.Opcode == SdfOpcode::Transform)
        {
            const std::uint32_t safeEnd = (rec.EndIndex > recordIndex && rec.EndIndex <= total)
                ? rec.EndIndex
                : (recordIndex + 1u);
            if (state.StackSize < kMaxSdfEvalDepth)
            {
                EvalFrame frame;
                frame.Opcode = SdfOpcode::Transform;
                frame.EndIndex = safeEnd;
                frame.PrevPoint = state.LocalPoint;
                frame.PrevScale = state.CurrentScale;
                state.Stack[state.StackSize++] = frame;

                const Mathematics::Vector3 translation(rec.Params[0], rec.Params[1], rec.Params[2]);
                const float safeScale = std::max(rec.Params[3], 1.0e-4f);
                state.LocalPoint = RotateByRawQuat(rec.InvQuat, state.LocalPoint - translation) * (1.0f / safeScale);
                state.CurrentScale *= safeScale;
                ++recordIndex;
                PopFinishedFrames(state, recordIndex);
            }
            else
            {
                recordIndex = safeEnd;
                PopFinishedFrames(state, recordIndex);
            }
        }
        else if (IsDomainModifierOpcode(rec.Opcode))
        {
            const std::uint32_t safeEnd = (rec.EndIndex > recordIndex && rec.EndIndex <= total)
                ? rec.EndIndex
                : (recordIndex + 1u);
            if (state.StackSize < kMaxSdfEvalDepth)
            {
                EvalFrame frame;
                frame.Opcode = rec.Opcode;
                frame.EndIndex = safeEnd;
                frame.PrevPoint = state.LocalPoint;
                frame.PrevScale = state.CurrentScale;
                state.Stack[state.StackSize++] = frame;

                state.LocalPoint = ApplyDomainModifier(rec, state.LocalPoint);
                ++recordIndex;
                PopFinishedFrames(state, recordIndex);
            }
            else
            {
                recordIndex = safeEnd;
                PopFinishedFrames(state, recordIndex);
            }
        }
        else if (rec.Opcode == SdfOpcode::MaterialTag)
        {
            const std::uint32_t safeEnd = (rec.EndIndex > recordIndex && rec.EndIndex <= total)
                ? rec.EndIndex
                : (recordIndex + 1u);
            if (state.StackSize < kMaxSdfEvalDepth)
            {
                EvalFrame frame;
                frame.Opcode = SdfOpcode::MaterialTag;
                frame.EndIndex = safeEnd;
                frame.PrevMaterial = state.ActiveMaterial;
                frame.TagMaterial = rec.MaterialId;
                frame.HasTagOverride = state.HasMaterialOverride;
                state.Stack[state.StackSize++] = frame;

                state.ActiveMaterial = rec.MaterialId;
                state.HasMaterialOverride = true;
                ++recordIndex;
                PopFinishedFrames(state, recordIndex);
            }
            else
            {
                recordIndex = safeEnd;
                PopFinishedFrames(state, recordIndex);
            }
        }
        else if (IsBinaryCsgOpcode(rec.Opcode))
        {
            const std::uint32_t safeEnd = (rec.EndIndex > recordIndex && rec.EndIndex <= total)
                ? rec.EndIndex
                : (recordIndex + 1u);
            if (state.StackSize < kMaxSdfEvalDepth)
            {
                EvalFrame frame;
                frame.Opcode = rec.Opcode;
                frame.EndIndex = safeEnd;
                frame.SmoothK = rec.Params[0];
                state.Stack[state.StackSize++] = frame;
                ++recordIndex;
                PopFinishedFrames(state, recordIndex);
            }
            else
            {
                recordIndex = safeEnd;
                PopFinishedFrames(state, recordIndex);
            }
        }
        else
        {
            ++recordIndex;
            PopFinishedFrames(state, recordIndex);
        }
    }

    PopFinishedFrames(state, total);
    return state.HasLastResult ? state.LastResult : SdfEvalResult{1.0e6f, 0};
}

Mathematics::Vector3 EstimateSdfNormal(const SdfProgram& program,
                                       const Mathematics::Vector3& point,
                                       float epsilon)
{
    const float step = std::max(SanitizeFloat(epsilon, 1.0e-3f), 1.0e-5f);
    const float dx = EvaluateSdfProgram(program, Mathematics::Vector3(point.x + step, point.y, point.z)).Distance -
                     EvaluateSdfProgram(program, Mathematics::Vector3(point.x - step, point.y, point.z)).Distance;
    const float dy = EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y + step, point.z)).Distance -
                     EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y - step, point.z)).Distance;
    const float dz = EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y, point.z + step)).Distance -
                     EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y, point.z - step)).Distance;
    return SafeNormalize(Mathematics::Vector3(dx, dy, dz), Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

SdfRayHit SphereTraceSdf(const SdfProgram& program,
                         const Mathematics::Vector3& rayOrigin,
                         const Mathematics::Vector3& rayDirection,
                         const SdfTraceSettings& rawSettings)
{
    SdfTraceSettings settings = rawSettings;
    settings.Sanitize();

    SdfRayHit hit;
    if (program.IsEmpty())
        return hit;

    const Mathematics::Vector3 dir = SafeNormalize(rayDirection, Mathematics::Vector3(0.0f, 0.0f, -1.0f));
    float travel = 0.0f;
    for (std::uint32_t stepIndex = 0; stepIndex < settings.MaxSteps; ++stepIndex)
    {
        const Mathematics::Vector3 samplePos = rayOrigin + dir * travel;
        const SdfEvalResult evalResult = EvaluateSdfProgram(program, samplePos);
        hit.Steps = stepIndex + 1u;
        if (!std::isfinite(evalResult.Distance))
            return hit;
        if (evalResult.Distance <= settings.HitEpsilon)
        {
            hit.Hit = true;
            hit.Distance = travel;
            hit.Position = samplePos;
            hit.MaterialId = evalResult.MaterialId;
            hit.Normal = EstimateSdfNormal(program, samplePos, settings.NormalEpsilon);
            return hit;
        }
        travel += std::max(evalResult.Distance, settings.HitEpsilon * 0.5f);
        if (travel > settings.MaxDistance)
            break;
    }
    return hit;
}

SdfProgram ApplySdfSculptBrush(const SdfProgram& baseProgram, const SdfSculptBrush& brush)
{
    const float safeStrength = std::max(SanitizeFloat(brush.Strength, 1.0f), 0.0f);
    const float rawRadius = std::max(SanitizeFloat(brush.Radius, 0.25f), 0.0f);
    const float effectiveRadius = rawRadius * safeStrength;
    if (effectiveRadius <= 1.0e-5f)
        return baseProgram;

    SdfOpcode targetOp = SdfOpcode::SmoothUnion;
    float blendRadius = std::max(SanitizeFloat(brush.BlendRadius, 0.1f), 0.0f);
    bool isSubtractive = false;
    switch (brush.Mode)
    {
    case SdfBrushMode::Add:
        targetOp = SdfOpcode::Union;
        blendRadius = 0.0f;
        break;
    case SdfBrushMode::Subtract:
        targetOp = SdfOpcode::Subtract;
        blendRadius = 0.0f;
        isSubtractive = true;
        break;
    case SdfBrushMode::SmoothAdd:
        targetOp = SdfOpcode::SmoothUnion;
        break;
    case SdfBrushMode::SmoothSubtract:
        targetOp = SdfOpcode::SmoothSubtract;
        isSubtractive = true;
        break;
    }

    if (baseProgram.IsEmpty())
    {
        if (isSubtractive)
            return baseProgram;
        SdfSceneBuilder builder;
        builder.BeginTransform(brush.Center)
            .Sphere(effectiveRadius, brush.MaterialId)
        .End();
        return builder.Build();
    }

    SdfProgram result;
    result.Profiles = baseProgram.Profiles;
    result.SweepPaths = baseProgram.SweepPaths;

    const std::uint32_t baseCount = static_cast<std::uint32_t>(baseProgram.Records.size());
    const SdfRecord& root = baseProgram.Records[0];
    const bool canAppendFlat = (root.Opcode == targetOp) &&
                               (root.EndIndex == baseCount) &&
                               (std::abs(root.Params[0] - blendRadius) <= 1.0e-5f);

    if (canAppendFlat)
    {
        result.Records = baseProgram.Records;
        const std::uint32_t newEnd = static_cast<std::uint32_t>(result.Records.size()) + 2u;
        result.Records[0].EndIndex = newEnd;

        SdfRecord transformRec = MakeTransformRecord(brush.Center, Mathematics::Quaternion::Identity(), 1.0f);
        transformRec.EndIndex = newEnd;
        result.Records.push_back(transformRec);

        SdfRecord sphereRec;
        sphereRec.Opcode = SdfOpcode::Sphere;
        sphereRec.MaterialId = brush.MaterialId;
        sphereRec.Params[0] = effectiveRadius;
        sphereRec.EndIndex = newEnd;
        result.Records.push_back(sphereRec);
    }
    else
    {
        const std::uint32_t newEnd = baseCount + 3u;
        result.Records.reserve(newEnd);

        SdfRecord rootRec;
        rootRec.Opcode = targetOp;
        rootRec.Params[0] = blendRadius;
        rootRec.EndIndex = newEnd;
        result.Records.push_back(rootRec);

        for (SdfRecord copied : baseProgram.Records)
        {
            copied.EndIndex += 1u;
            result.Records.push_back(copied);
        }

        SdfRecord transformRec = MakeTransformRecord(brush.Center, Mathematics::Quaternion::Identity(), 1.0f);
        transformRec.EndIndex = newEnd;
        result.Records.push_back(transformRec);

        SdfRecord sphereRec;
        sphereRec.Opcode = SdfOpcode::Sphere;
        sphereRec.MaterialId = brush.MaterialId;
        sphereRec.Params[0] = effectiveRadius;
        sphereRec.EndIndex = newEnd;
        result.Records.push_back(sphereRec);
    }

    result.Finalize();
    return result;
}

SdfProgram BuildShowcaseSdfScene(float smoothBlendK, float uniformScale)
{
    const float safeScale = std::max(SanitizeFloat(uniformScale, 1.0f), 0.25f);
    const float safeK = std::max(SanitizeFloat(smoothBlendK, 0.25f), 0.0f);

    SdfSceneBuilder builder;
    builder.BeginTransform(Mathematics::Vector3(0.0f, 0.0f, 0.0f), Mathematics::Quaternion::Identity(), safeScale)
        .BeginUnion()
            .BeginSubtract()
                .BeginSmoothUnion(safeK)
                    .BeginMaterialTag(1)
                        .Box(Mathematics::Vector3(0.9f, 0.9f, 0.9f), 1)
                    .End()
                    .BeginTransform(Mathematics::Vector3(0.0f, 0.85f, 0.0f))
                        .BeginMaterialTag(2)
                            .Torus(0.85f, 0.22f, 2)
                        .End()
                    .End()
                .End()
                .BeginTransform(Mathematics::Vector3(0.0f, 0.0f, 0.7f))
                    .Sphere(0.65f, 3)
                .End()
            .End()
            .BeginTransform(Mathematics::Vector3(1.6f, 0.0f, 0.0f))
                .BeginIntersect()
                    .Capsule(0.6f, 0.45f, 4)
                    .Sphere(0.75f, 4)
                .End()
            .End()
        .End()
    .End();
    return builder.Build();
}

} // namespace GameEngine::SdfAndProcgeo
