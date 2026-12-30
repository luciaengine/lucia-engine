#include "Physics/PhysicsPlacementSolver.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Physics
{
namespace
{

Vector3 AbsVec(const Vector3& v)
{
    return Vector3(std::fabs(v.x), std::fabs(v.y), std::fabs(v.z));
}

bool ApproximatelyDifferent(const Vector3& a, const Vector3& b, float32 eps = 1e-5f)
{
    return std::fabs(a.x - b.x) > eps || std::fabs(a.y - b.y) > eps || std::fabs(a.z - b.z) > eps;
}

bool QuatDifferent(const Quaternion& a, const Quaternion& b, float32 dotMin = 0.999999f)
{
    const auto& qa = a.GetGLM();
    const auto& qb = b.GetGLM();
    return std::fabs(qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z) < dotMin;
}

} // namespace

Vector3 PhysicsPlacementSolver::ComputeWorldAabbHalfExtents(const PlacementBody& body)
{
    const Vector3 rx = AbsVec(body.Rotation.Rotate(Vector3(1.0f, 0.0f, 0.0f)));
    const Vector3 ry = AbsVec(body.Rotation.Rotate(Vector3(0.0f, 1.0f, 0.0f)));
    const Vector3 rz = AbsVec(body.Rotation.Rotate(Vector3(0.0f, 0.0f, 1.0f)));
    return Vector3(
        rx.x * body.HalfExtents.x + ry.x * body.HalfExtents.y + rz.x * body.HalfExtents.z,
        rx.y * body.HalfExtents.x + ry.y * body.HalfExtents.y + rz.y * body.HalfExtents.z,
        rx.z * body.HalfExtents.x + ry.z * body.HalfExtents.y + rz.z * body.HalfExtents.z);
}

bool PhysicsPlacementSolver::OverlapAabb(const Vector3& posA,
                                         const Vector3& halfA,
                                         const Vector3& posB,
                                         const Vector3& halfB,
                                         Vector3& outMtv,
                                         Vector3& outNormal)
{
    const float32 dx = posA.x - posB.x;
    const float32 ox = (halfA.x + halfB.x) - std::fabs(dx);
    if (ox <= 0.0f)
        return false;

    const float32 dy = posA.y - posB.y;
    const float32 oy = (halfA.y + halfB.y) - std::fabs(dy);
    if (oy <= 0.0f)
        return false;

    const float32 dz = posA.z - posB.z;
    const float32 oz = (halfA.z + halfB.z) - std::fabs(dz);
    if (oz <= 0.0f)
        return false;

    outMtv = Vector3{};
    outNormal = Vector3{};
    if (ox <= oy && ox <= oz)
    {
        const float32 sign = (dx >= 0.0f) ? 1.0f : -1.0f;
        outMtv.x = sign * ox;
        outNormal.x = sign;
    }
    else if (oy <= ox && oy <= oz)
    {
        const float32 sign = (dy >= 0.0f) ? 1.0f : -1.0f;
        outMtv.y = sign * oy;
        outNormal.y = sign;
    }
    else
    {
        const float32 sign = (dz >= 0.0f) ? 1.0f : -1.0f;
        outMtv.z = sign * oz;
        outNormal.z = sign;
    }
    return true;
}

bool PhysicsPlacementSolver::SweepAabbAlongRay(const Vector3& origin,
                                               const Vector3& halfExtents,
                                               const Vector3& direction,
                                               float32 maxDistance,
                                               const std::vector<PlacementBody>& obstacles,
                                               size_t selfIndex,
                                               float32& outDistance,
                                               Vector3& outNormal)
{
    const float32 dirLen = direction.Length();
    if (dirLen <= 1e-6f || maxDistance <= 0.0f)
        return false;

    const Vector3 dir = direction * (1.0f / dirLen);
    float32 bestT = maxDistance;
    Vector3 bestNormal{0.0f, 1.0f, 0.0f};
    bool hit = false;

    for (size_t i = 0; i < obstacles.size(); ++i)
    {
        if (i == selfIndex)
            continue;
        const PlacementBody& obs = obstacles[i];
        if (!obs.IsStatic && obstacles[selfIndex].IsSelected && obs.IsSelected)
            continue;

        const Vector3 obsHalf = ComputeWorldAabbHalfExtents(obs);
        const Vector3 minB(
            obs.Position.x - obsHalf.x - halfExtents.x,
            obs.Position.y - obsHalf.y - halfExtents.y,
            obs.Position.z - obsHalf.z - halfExtents.z);
        const Vector3 maxB(
            obs.Position.x + obsHalf.x + halfExtents.x,
            obs.Position.y + obsHalf.y + halfExtents.y,
            obs.Position.z + obsHalf.z + halfExtents.z);

        float32 tMin = 0.0f;
        float32 tMax = bestT;
        Vector3 enterNormal{0.0f, 1.0f, 0.0f};
        bool miss = false;

        for (int axis = 0; axis < 3; ++axis)
        {
            const float32 o = origin[axis];
            const float32 d = dir[axis];
            if (std::fabs(d) <= 1e-8f)
            {
                if (o < minB[axis] || o > maxB[axis])
                {
                    miss = true;
                    break;
                }
                continue;
            }

            float32 t1 = (minB[axis] - o) / d;
            float32 t2 = (maxB[axis] - o) / d;
            float32 sign = -1.0f;
            if (t1 > t2)
            {
                std::swap(t1, t2);
                sign = 1.0f;
            }
            if (t1 > tMin)
            {
                tMin = t1;
                enterNormal = Vector3{};
                enterNormal[axis] = sign;
            }
            tMax = std::min(tMax, t2);
            if (tMin > tMax)
            {
                miss = true;
                break;
            }
        }

        if (!miss && tMin >= 0.0f && tMin < bestT)
        {
            bestT = tMin;
            bestNormal = enterNormal;
            hit = true;
        }
    }

    if (hit)
    {
        outDistance = bestT;
        outNormal = bestNormal;
    }
    return hit;
}

Quaternion PhysicsPlacementSolver::AlignUpToNormal(const Quaternion& baseRotation,
                                                   const Vector3& normal)
{
    const Vector3 up = baseRotation.Rotate(Vector3(0.0f, 1.0f, 0.0f)).NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 n = normal.NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
    const float32 dot = std::clamp(Vector3::Dot(up, n), -1.0f, 1.0f);
    if (dot > 0.9999f)
        return baseRotation;

    if (dot < -0.9999f)
    {
        Vector3 ortho = Vector3::Cross(up, Vector3(1.0f, 0.0f, 0.0f));
        if (ortho.LengthSquared() < 1e-4f)
            ortho = Vector3::Cross(up, Vector3(0.0f, 0.0f, 1.0f));
        return (Quaternion::FromAxisAngle(ortho.Normalize(), 3.14159265f) * baseRotation).Normalized();
    }

    const Vector3 axis = Vector3::Cross(up, n).Normalize();
    const float32 angle = std::acos(dot);
    return (Quaternion::FromAxisAngle(axis, angle) * baseRotation).Normalized();
}

PlacementResult PhysicsPlacementSolver::Solve(const std::vector<PlacementBody>& inputBodies,
                                              const PlacementOptions& options)
{
    PlacementResult result{};
    std::vector<PlacementBody> bodies = inputBodies;
    const int32 maxIter = std::max(1, options.MaxIterations);

    result.Deltas.reserve(bodies.size());
    for (const auto& b : bodies)
    {
        if (!b.IsSelected || b.IsStatic)
            continue;
        PlacementDelta d{};
        d.EntityId = b.EntityId;
        d.InitialPosition = b.Position;
        d.InitialRotation = b.Rotation;
        d.FinalPosition = b.Position;
        d.FinalRotation = b.Rotation;
        result.Deltas.push_back(d);
    }

    auto findDelta = [&](uint64 id) -> PlacementDelta* {
        for (auto& d : result.Deltas)
        {
            if (d.EntityId == id)
                return &d;
        }
        return nullptr;
    };

    switch (options.Mode)
    {
        case PlacementMode::DropToRest:
        {
            const Vector3 gravDir = options.Gravity.NormalizeOr(Vector3(0.0f, -1.0f, 0.0f));
            const float32 gravMag = options.Gravity.Length();
            std::vector<float32> speeds(bodies.size(), 0.0f);
            result.Converged = false;

            for (int32 iter = 0; iter < maxIter; ++iter)
            {
                result.IterationsUsed = iter + 1;
                bool anyMoving = false;
                for (size_t i = 0; i < bodies.size(); ++i)
                {
                    if (!bodies[i].IsSelected || bodies[i].IsStatic)
                        continue;
                    speeds[i] += gravMag * options.TimeStep;
                    const float32 stepDist = speeds[i] * options.TimeStep;
                    const Vector3 half = ComputeWorldAabbHalfExtents(bodies[i]);
                    float32 hitDist = 0.0f;
                    Vector3 hitNormal{0.0f, 1.0f, 0.0f};
                    if (SweepAabbAlongRay(bodies[i].Position, half, gravDir, stepDist + options.SkinWidth,
                                          bodies, i, hitDist, hitNormal))
                    {
                        const float32 travel = std::max(0.0f, hitDist - options.SkinWidth);
                        bodies[i].Position = bodies[i].Position + gravDir * travel;
                        speeds[i] = 0.0f;
                        if (PlacementDelta* d = findDelta(bodies[i].EntityId))
                        {
                            d->HitSurface = true;
                            d->ContactNormal = hitNormal;
                        }
                    }
                    else
                    {
                        bodies[i].Position = bodies[i].Position + gravDir * stepDist;
                        anyMoving = true;
                    }
                }
                if (!anyMoving)
                {
                    result.Converged = true;
                    break;
                }
            }
            break;
        }
        case PlacementMode::SlideAgainstObstacles:
        {
            result.IterationsUsed = 1;
            const float32 dist = options.DesiredDelta.Length();
            if (dist > 1e-6f)
            {
                const Vector3 dir = options.DesiredDelta * (1.0f / dist);
                for (size_t i = 0; i < bodies.size(); ++i)
                {
                    if (!bodies[i].IsSelected || bodies[i].IsStatic)
                        continue;
                    const Vector3 half = ComputeWorldAabbHalfExtents(bodies[i]);
                    float32 hitDist = 0.0f;
                    Vector3 hitNormal{0.0f, 1.0f, 0.0f};
                    if (SweepAabbAlongRay(bodies[i].Position, half, dir, dist + options.SkinWidth,
                                          bodies, i, hitDist, hitNormal))
                    {
                        const float32 travel = std::max(0.0f, hitDist - options.SkinWidth);
                        bodies[i].Position = bodies[i].Position + dir * travel;
                        if (PlacementDelta* d = findDelta(bodies[i].EntityId))
                        {
                            d->HitSurface = true;
                            d->ContactNormal = hitNormal;
                        }
                    }
                    else
                    {
                        bodies[i].Position = bodies[i].Position + options.DesiredDelta;
                    }
                }
            }
            break;
        }
        case PlacementMode::SeparateOverlaps:
        {
            result.Converged = false;
            for (int32 iter = 0; iter < maxIter; ++iter)
            {
                result.IterationsUsed = iter + 1;
                bool anyOverlap = false;
                for (size_t i = 0; i < bodies.size(); ++i)
                {
                    for (size_t j = i + 1; j < bodies.size(); ++j)
                    {
                        const bool moveA = bodies[i].IsSelected && !bodies[i].IsStatic;
                        const bool moveB = bodies[j].IsSelected && !bodies[j].IsStatic;
                        if (!moveA && !moveB)
                            continue;

                        const Vector3 halfA = ComputeWorldAabbHalfExtents(bodies[i]) +
                                              Vector3(options.SeparationPadding, options.SeparationPadding, options.SeparationPadding);
                        const Vector3 halfB = ComputeWorldAabbHalfExtents(bodies[j]) +
                                              Vector3(options.SeparationPadding, options.SeparationPadding, options.SeparationPadding);
                        Vector3 mtv{};
                        Vector3 normal{};
                        if (!OverlapAabb(bodies[i].Position, halfA, bodies[j].Position, halfB, mtv, normal))
                            continue;

                        anyOverlap = true;
                        if (moveA && moveB)
                        {
                            bodies[i].Position = bodies[i].Position + mtv * 0.5f;
                            bodies[j].Position = bodies[j].Position - mtv * 0.5f;
                        }
                        else if (moveA)
                        {
                            bodies[i].Position = bodies[i].Position + mtv;
                        }
                        else
                        {
                            bodies[j].Position = bodies[j].Position - mtv;
                        }
                        if (PlacementDelta* da = findDelta(bodies[i].EntityId))
                        {
                            da->HitSurface = true;
                            da->ContactNormal = normal;
                        }
                        if (PlacementDelta* db = findDelta(bodies[j].EntityId))
                        {
                            db->HitSurface = true;
                            db->ContactNormal = normal * -1.0f;
                        }
                    }
                }
                if (!anyOverlap)
                {
                    result.Converged = true;
                    break;
                }
            }
            break;
        }
        case PlacementMode::SnapToSurface:
        {
            result.IterationsUsed = 1;
            const Vector3 dir = options.SnapDirection.NormalizeOr(Vector3(0.0f, -1.0f, 0.0f));
            for (size_t i = 0; i < bodies.size(); ++i)
            {
                if (!bodies[i].IsSelected || bodies[i].IsStatic)
                    continue;
                const Vector3 half = ComputeWorldAabbHalfExtents(bodies[i]);
                float32 hitDist = 0.0f;
                Vector3 hitNormal{0.0f, 1.0f, 0.0f};
                if (SweepAabbAlongRay(bodies[i].Position, half, dir, options.MaxDistance,
                                      bodies, i, hitDist, hitNormal))
                {
                    const float32 travel = std::max(0.0f, hitDist - options.SurfaceOffset);
                    bodies[i].Position = bodies[i].Position + dir * travel;
                    if (options.AlignToSurfaceNormal)
                        bodies[i].Rotation = AlignUpToNormal(bodies[i].Rotation, hitNormal);
                    if (PlacementDelta* d = findDelta(bodies[i].EntityId))
                    {
                        d->HitSurface = true;
                        d->ContactNormal = hitNormal;
                    }
                }
            }
            break;
        }
    }

    for (const auto& b : bodies)
    {
        if (PlacementDelta* d = findDelta(b.EntityId))
        {
            d->FinalPosition = b.Position;
            d->FinalRotation = b.Rotation;
            d->Moved = ApproximatelyDifferent(d->InitialPosition, d->FinalPosition) ||
                       QuatDifferent(d->InitialRotation, d->FinalRotation);
        }
    }
    return result;
}

} // namespace GameEngine::Physics
