#include "PhysicsCameraAndGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;

float Clamp01(float x)
{
    return std::clamp(x, 0.0f, 1.0f);
}

float Smoothstep01(float t)
{
    const float u = Clamp01(t);
    return u * u * (3.0f - 2.0f * u);
}

std::uint32_t NextRng(std::uint32_t& state)
{
    if (state == 0u)
        state = 0x9E3779B9u;
    std::uint32_t x = state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    state = x;
    return x;
}

float NextUnit01(std::uint32_t& state)
{
    return static_cast<float>(NextRng(state) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

Mathematics::Vector3 ClosestPointOnAabb(const Mathematics::Vector3& p, const Aabb3D& box)
{
    return Mathematics::Vector3(
        std::clamp(p.x, box.Min.x, box.Max.x),
        std::clamp(p.y, box.Min.y, box.Max.y),
        std::clamp(p.z, box.Min.z, box.Max.z));
}

Mathematics::Vector3 ClosestPointOnSegment(const Mathematics::Vector3& p,
                                           const Mathematics::Vector3& a,
                                           const Mathematics::Vector3& b)
{
    const Mathematics::Vector3 ab = b - a;
    const float lenSq = ab.LengthSquared();
    if (lenSq <= 1e-8f)
        return a;
    const float t = std::clamp(Mathematics::Vector3::Dot(p - a, ab) / lenSq, 0.0f, 1.0f);
    return a + ab * t;
}

void ClosestPointsBetweenSegments(const Mathematics::Vector3& p1,
                                  const Mathematics::Vector3& q1,
                                  const Mathematics::Vector3& p2,
                                  const Mathematics::Vector3& q2,
                                  Mathematics::Vector3& outC1,
                                  Mathematics::Vector3& outC2)
{
    const Mathematics::Vector3 d1 = q1 - p1;
    const Mathematics::Vector3 d2 = q2 - p2;
    const Mathematics::Vector3 r = p1 - p2;
    const float a = d1.LengthSquared();
    const float e = d2.LengthSquared();
    const float f = Mathematics::Vector3::Dot(d2, r);
    float s = 0.0f;
    float t = 0.0f;

    if (a <= 1e-8f && e <= 1e-8f)
    {
        outC1 = p1;
        outC2 = p2;
        return;
    }
    if (a <= 1e-8f)
    {
        t = Clamp01(f / e);
    }
    else
    {
        const float c = Mathematics::Vector3::Dot(d1, r);
        if (e <= 1e-8f)
        {
            s = Clamp01(-c / a);
        }
        else
        {
            const float b = Mathematics::Vector3::Dot(d1, d2);
            const float denom = a * e - b * b;
            if (denom > 1e-8f)
                s = Clamp01((b * f - c * e) / denom);
            t = (b * s + f) / e;
            if (t < 0.0f)
            {
                t = 0.0f;
                s = Clamp01(-c / a);
            }
            else if (t > 1.0f)
            {
                t = 1.0f;
                s = Clamp01((b - c) / a);
            }
        }
    }

    outC1 = p1 + d1 * s;
    outC2 = p2 + d2 * t;
}

void SubdivideSlabs(const Rect2D& rect,
                    const std::vector<float>& weights,
                    std::size_t start,
                    std::size_t end,
                    float gutter,
                    std::vector<Rect2D>& outCells)
{
    if (start >= end)
        return;
    if (end - start == 1)
    {
        outCells.push_back(rect);
        return;
    }

    float totalWeight = 0.0f;
    for (std::size_t i = start; i < end; ++i)
        totalWeight += std::max(0.01f, weights[i]);

    float halfTarget = totalWeight * 0.5f;
    float accum = 0.0f;
    std::size_t split = start + 1;
    for (std::size_t i = start; i < end - 1; ++i)
    {
        accum += std::max(0.01f, weights[i]);
        split = i + 1;
        if (accum >= halfTarget)
            break;
    }

    const float ratio = std::clamp(accum / std::max(0.01f, totalWeight), 0.1f, 0.9f);
    const bool splitHorizontal = rect.Width >= rect.Height;
    if (splitHorizontal)
    {
        const float usableW = std::max(0.0f, rect.Width - gutter);
        const float wA = usableW * ratio;
        const float wB = usableW - wA;
        SubdivideSlabs(Rect2D{rect.X, rect.Y, wA, rect.Height}, weights, start, split, gutter, outCells);
        SubdivideSlabs(Rect2D{rect.X + wA + gutter, rect.Y, wB, rect.Height}, weights, split, end, gutter, outCells);
    }
    else
    {
        const float usableH = std::max(0.0f, rect.Height - gutter);
        const float hA = usableH * ratio;
        const float hB = usableH - hA;
        SubdivideSlabs(Rect2D{rect.X, rect.Y, rect.Width, hA}, weights, start, split, gutter, outCells);
        SubdivideSlabs(Rect2D{rect.X, rect.Y + hA + gutter, rect.Width, hB}, weights, split, end, gutter, outCells);
    }
}

} // namespace

void StepFlightPhysics(FlightState& state,
                       const FlightControlInput& input,
                       const FlightBodyParams& params,
                       float fixedDt)
{
    const float dt = std::clamp(fixedDt, 0.0f, 0.1f);
    if (dt <= 0.0f)
        return;

    const float mass = std::max(1.0f, params.MassKg);
    const Mathematics::Quaternion q = state.Orientation.Normalized();
    const Mathematics::Vector3 forward = q.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f)).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const Mathematics::Vector3 up = q.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f)).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 right = q.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f)).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));

    const Mathematics::Vector3 airVel = state.Velocity - input.WindVelocity;
    const float speed = airVel.Length();
    const Mathematics::Vector3 airDir = speed > 1e-4f ? airVel / speed : forward;

    const float forwardSpeed = Mathematics::Vector3::Dot(airVel, forward);
    const float upSpeed = Mathematics::Vector3::Dot(airVel, up);
    const float aoa = -std::atan2(upSpeed, std::max(0.5f, std::fabs(forwardSpeed)));
    state.AngleOfAttackRad = aoa;

    // Lift curve with soft stall dropoff past StallAngleRad.
    const float stall = std::max(0.08f, params.StallAngleRad);
    float cl = 0.0f;
    if (std::fabs(aoa) <= stall)
        cl = 2.0f * kPi * aoa;
    else
        cl = std::sin(2.0f * aoa) * 1.15f;

    const float cd = params.BaseDragCoeff + 0.08f * cl * cl + 0.35f * std::sin(aoa) * std::sin(aoa);
    const float dynPressure = 0.5f * params.AirDensity * speed * speed * params.WingAreaM2;

    state.LiftMagnitude = dynPressure * cl;
    state.DragMagnitude = dynPressure * cd;

    Mathematics::Vector3 liftDir = Mathematics::Vector3::Cross(airDir, right).NormalizeOr(up);
    if (Mathematics::Vector3::Dot(liftDir, up) < 0.0f)
        liftDir = liftDir * -1.0f;

    const Mathematics::Vector3 thrustForce = forward * (Clamp01(input.Throttle) * params.MaxThrustN);
    const Mathematics::Vector3 liftForce = liftDir * state.LiftMagnitude;
    const Mathematics::Vector3 dragForce = airDir * (-state.DragMagnitude);
    const Mathematics::Vector3 gravityForce(0.0f, -mass * params.Gravity, 0.0f);

    const Mathematics::Vector3 accel = (thrustForce + liftForce + dragForce + gravityForce) / mass;
    state.Velocity = state.Velocity + accel * dt;
    state.Position = state.Position + state.Velocity * dt;

    // Rotational torques + aerodynamic damping.
    const float controlAuthority = std::clamp(speed / 25.0f, 0.15f, 1.5f);
    const Mathematics::Vector3 targetTorque(
        std::clamp(input.Pitch, -1.0f, 1.0f) * 1.8f * controlAuthority,
        std::clamp(input.Yaw, -1.0f, 1.0f) * 1.1f * controlAuthority,
        std::clamp(input.Roll, -1.0f, 1.0f) * 2.4f * controlAuthority);

    state.AngularVelocity = (state.AngularVelocity + targetTorque * dt) * std::exp(-2.8f * dt);
    const float angSpeed = state.AngularVelocity.Length();
    if (angSpeed > 1e-5f)
    {
        const Mathematics::Vector3 localAxis = state.AngularVelocity / angSpeed;
        const Mathematics::Quaternion deltaQ = Mathematics::Quaternion::FromAxisAngle(localAxis, angSpeed * dt);
        state.Orientation = (q * deltaQ).Normalized();
    }
}

bool EvaluateTrafficCollisionHandoff(TrafficBodyState& body,
                                     const Mathematics::Vector3& impactPoint,
                                     const Mathematics::Vector3& otherVelocity,
                                     float otherMassKg,
                                     float impulseThresholdNs,
                                     float restitution)
{
    body.HandedOffThisStep = false;
    const Mathematics::Vector3 relVel = otherVelocity - body.Velocity;
    const float m1 = std::max(1.0f, body.MassKg);
    const float m2 = std::max(1.0f, otherMassKg);
    const float reducedMass = (m1 * m2) / (m1 + m2);
    const float impulseMag = (1.0f + Clamp01(restitution)) * reducedMass * relVel.Length();
    body.LastImpactImpulse = impulseMag;

    if (body.Mode == TrafficBodyMode::Kinematic && impulseMag >= impulseThresholdNs)
    {
        body.Mode = TrafficBodyMode::Dynamic;
        body.HandedOffThisStep = true;
    }

    if (body.Mode == TrafficBodyMode::Dynamic && relVel.LengthSquared() > 1e-6f)
    {
        const Mathematics::Vector3 normal = relVel.NormalizeOrZero();
        const Mathematics::Vector3 impulseVec = normal * impulseMag;
        body.Velocity = body.Velocity + impulseVec / m1;
        const Mathematics::Vector3 arm = impactPoint - body.Position;
        const float approxInertia = std::max(1.0f, m1 * 2.5f);
        body.AngularVelocity = body.AngularVelocity + Mathematics::Vector3::Cross(arm, impulseVec) / approxInertia;
        return body.HandedOffThisStep;
    }
    return false;
}

bool IntersectSegmentTriangle(const Mathematics::Vector3& p0,
                              const Mathematics::Vector3& p1,
                              const Mathematics::Vector3& v0,
                              const Mathematics::Vector3& v1,
                              const Mathematics::Vector3& v2,
                              float& outT)
{
    const Mathematics::Vector3 dir = p1 - p0;
    const Mathematics::Vector3 e1 = v1 - v0;
    const Mathematics::Vector3 e2 = v2 - v0;
    const Mathematics::Vector3 h = Mathematics::Vector3::Cross(dir, e2);
    const float a = Mathematics::Vector3::Dot(e1, h);
    if (std::fabs(a) < 1e-7f)
        return false;

    const float f = 1.0f / a;
    const Mathematics::Vector3 s = p0 - v0;
    const float u = f * Mathematics::Vector3::Dot(s, h);
    if (u < 0.0f || u > 1.0f)
        return false;

    const Mathematics::Vector3 q = Mathematics::Vector3::Cross(s, e1);
    const float v = f * Mathematics::Vector3::Dot(dir, q);
    if (v < 0.0f || u + v > 1.0f)
        return false;

    const float t = f * Mathematics::Vector3::Dot(e2, q);
    if (t >= 0.0f && t <= 1.0f)
    {
        outT = t;
        return true;
    }
    return false;
}

bool IntersectSegmentAabb(const Mathematics::Vector3& p0,
                          const Mathematics::Vector3& p1,
                          const Aabb3D& box,
                          float& outTMin,
                          float& outTMax)
{
    const Mathematics::Vector3 d = p1 - p0;
    float tMin = 0.0f;
    float tMax = 1.0f;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float origin = p0[static_cast<std::size_t>(axis)];
        const float delta = d[static_cast<std::size_t>(axis)];
        const float bMin = box.Min[static_cast<std::size_t>(axis)];
        const float bMax = box.Max[static_cast<std::size_t>(axis)];
        if (std::fabs(delta) < 1e-8f)
        {
            if (origin < bMin || origin > bMax)
                return false;
        }
        else
        {
            const float invD = 1.0f / delta;
            float t1 = (bMin - origin) * invD;
            float t2 = (bMax - origin) * invD;
            if (t1 > t2)
                std::swap(t1, t2);
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            if (tMin > tMax)
                return false;
        }
    }
    outTMin = tMin;
    outTMax = tMax;
    return true;
}

bool IntersectSegmentSphere(const Mathematics::Vector3& p0,
                            const Mathematics::Vector3& p1,
                            const Mathematics::Vector3& center,
                            float radius,
                            float& outT)
{
    const Mathematics::Vector3 d = p1 - p0;
    const Mathematics::Vector3 m = p0 - center;
    const float a = d.LengthSquared();
    const float r = std::max(0.0f, radius);
    if (a <= 1e-8f)
    {
        if (m.LengthSquared() <= r * r)
        {
            outT = 0.0f;
            return true;
        }
        return false;
    }
    const float b = Mathematics::Vector3::Dot(m, d);
    const float c = m.LengthSquared() - r * r;
    const float disc = b * b - a * c;
    if (disc < 0.0f)
        return false;
    const float sqrtD = std::sqrt(disc);
    float t = (-b - sqrtD) / a;
    if (t < 0.0f)
        t = (-b + sqrtD) / a;
    if (t >= 0.0f && t <= 1.0f)
    {
        outT = t;
        return true;
    }
    return false;
}

bool IntersectAabbAabb(const Aabb3D& a, const Aabb3D& b)
{
    return (a.Min.x <= b.Max.x && a.Max.x >= b.Min.x) &&
           (a.Min.y <= b.Max.y && a.Max.y >= b.Min.y) &&
           (a.Min.z <= b.Max.z && a.Max.z >= b.Min.z);
}

bool IntersectSphereAabb(const Mathematics::Vector3& center, float radius, const Aabb3D& box)
{
    const Mathematics::Vector3 closest = ClosestPointOnAabb(center, box);
    const float r = std::max(0.0f, radius);
    return (center - closest).LengthSquared() <= r * r;
}

bool IntersectObbObb(const Obb3D& a, const Obb3D& b)
{
    const Mathematics::Quaternion qa = a.Orientation.Normalized();
    const Mathematics::Quaternion qb = b.Orientation.Normalized();
    const std::array<Mathematics::Vector3, 3> axA = {
        qa.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f)),
        qa.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f)),
        qa.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f))
    };
    const std::array<Mathematics::Vector3, 3> axB = {
        qb.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f)),
        qb.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f)),
        qb.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f))
    };
    const Mathematics::Vector3 d = b.Center - a.Center;

    auto projectRadius = [](const std::array<Mathematics::Vector3, 3>& axes,
                            const Mathematics::Vector3& halfExt,
                            const Mathematics::Vector3& testAxis) {
        return halfExt.x * std::fabs(Mathematics::Vector3::Dot(axes[0], testAxis)) +
               halfExt.y * std::fabs(Mathematics::Vector3::Dot(axes[1], testAxis)) +
               halfExt.z * std::fabs(Mathematics::Vector3::Dot(axes[2], testAxis));
    };

    auto separatedOn = [&](const Mathematics::Vector3& axis) {
        const float lenSq = axis.LengthSquared();
        if (lenSq < 1e-8f)
            return false;
        const Mathematics::Vector3 n = axis / std::sqrt(lenSq);
        const float dist = std::fabs(Mathematics::Vector3::Dot(d, n));
        return dist > projectRadius(axA, a.HalfExtents, n) + projectRadius(axB, b.HalfExtents, n);
    };

    for (int i = 0; i < 3; ++i)
    {
        if (separatedOn(axA[static_cast<std::size_t>(i)]))
            return false;
        if (separatedOn(axB[static_cast<std::size_t>(i)]))
            return false;
    }
    for (int i = 0; i < 3; ++i)
    {
        for (int j = 0; j < 3; ++j)
        {
            if (separatedOn(Mathematics::Vector3::Cross(axA[static_cast<std::size_t>(i)], axB[static_cast<std::size_t>(j)])))
                return false;
        }
    }
    return true;
}

ContactManifold GenerateSphereSphereContact(const Mathematics::Vector3& centerA, float radiusA,
                                            const Mathematics::Vector3& centerB, float radiusB)
{
    ContactManifold m;
    const Mathematics::Vector3 delta = centerB - centerA;
    const float dist = delta.Length();
    const float sumR = std::max(0.0f, radiusA) + std::max(0.0f, radiusB);
    if (dist >= sumR)
        return m;
    m.HasContact = true;
    m.Normal = dist > 1e-6f ? (delta / dist) : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    m.PenetrationDepth = sumR - dist;
    m.Point = centerA + m.Normal * (std::max(0.0f, radiusA) - 0.5f * m.PenetrationDepth);
    return m;
}

ContactManifold GenerateSphereCapsuleContact(const Mathematics::Vector3& sphereCenter, float sphereRadius,
                                             const Capsule3D& capsule)
{
    const Mathematics::Vector3 closest = ClosestPointOnSegment(sphereCenter, capsule.Start, capsule.End);
    return GenerateSphereSphereContact(sphereCenter, sphereRadius, closest, capsule.Radius);
}

ContactManifold GenerateCapsuleCapsuleContact(const Capsule3D& a, const Capsule3D& b)
{
    Mathematics::Vector3 c1;
    Mathematics::Vector3 c2;
    ClosestPointsBetweenSegments(a.Start, a.End, b.Start, b.End, c1, c2);
    return GenerateSphereSphereContact(c1, a.Radius, c2, b.Radius);
}

ContactManifold GenerateSphereCylinderContact(const Mathematics::Vector3& sphereCenter, float sphereRadius,
                                              const CylinderY3D& cylinder)
{
    const Mathematics::Vector3 local = sphereCenter - cylinder.Center;
    const float radialSq = local.x * local.x + local.z * local.z;
    const float rCyl = std::max(0.0f, cylinder.Radius);
    float cx = local.x;
    float cz = local.z;
    if (radialSq > rCyl * rCyl && radialSq > 1e-8f)
    {
        const float scale = rCyl / std::sqrt(radialSq);
        cx *= scale;
        cz *= scale;
    }
    const float cy = std::clamp(local.y, -std::max(0.0f, cylinder.HalfHeight), std::max(0.0f, cylinder.HalfHeight));
    const Mathematics::Vector3 closestWorld = cylinder.Center + Mathematics::Vector3(cx, cy, cz);
    return GenerateSphereSphereContact(sphereCenter, sphereRadius, closestWorld, 0.0f);
}

void UpdateTerrainAwareSkiCamera(SkiCameraState& state,
                                 const Mathematics::Vector3& targetPos,
                                 const Mathematics::Vector3& targetForward,
                                 float terrainHeightAtCamera,
                                 float terrainSlopeRad,
                                 const SkiCameraParams& params,
                                 float dt)
{
    const float stepDt = std::clamp(dt, 0.0f, 0.25f);
    Mathematics::Vector3 flatFwd(targetForward.x, 0.0f, targetForward.z);
    flatFwd = flatFwd.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));

    const float desiredPitch = std::clamp(terrainSlopeRad * params.SlopePitchInfluence - 0.18f, -1.1f, 0.45f);
    const float pitchAlpha = 1.0f - std::exp(-std::max(0.1f, params.PitchDamping) * stepDt);
    state.SmoothedPitchRad += (desiredPitch - state.SmoothedPitchRad) * pitchAlpha;

    Mathematics::Vector3 desiredPos = targetPos - flatFwd * params.FollowDistance;
    desiredPos.y += params.BaseHeightOffset + std::sin(-state.SmoothedPitchRad) * params.FollowDistance * 0.35f;
    const float minY = terrainHeightAtCamera + std::max(0.1f, params.MinGroundClearance);
    if (desiredPos.y < minY)
        desiredPos.y = minY;

    const float posAlpha = 1.0f - std::exp(-std::max(0.1f, params.PositionDamping) * stepDt);
    state.Position = state.Position + (desiredPos - state.Position) * posAlpha;
    if (state.Position.y < minY)
        state.Position.y = minY;

    state.SmoothedClearance = state.Position.y - terrainHeightAtCamera;
}

void NamedCameraViewRegistry::SetView(const std::string& name, const NamedCameraPose& pose)
{
    const std::string keyCopy = name;
    m_Views.InsertOrAssign(keyCopy, pose);
}

bool NamedCameraViewRegistry::HasView(const std::string& name) const
{
    return m_Views.Contains(name);
}

bool NamedCameraViewRegistry::Interpolate(const std::string& fromName,
                                          const std::string& toName,
                                          float t,
                                          NamedCameraPose& outPose) const
{
    const NamedCameraPose* from = m_Views.Find(fromName);
    const NamedCameraPose* to = m_Views.Find(toName);
    if (!from || !to)
        return false;
    const float s = Smoothstep01(t);
    outPose.Position = from->Position + (to->Position - from->Position) * s;
    outPose.Orientation = Mathematics::Quaternion::Slerp(from->Orientation, to->Orientation, s);
    outPose.FovDegrees = from->FovDegrees + (to->FovDegrees - from->FovDegrees) * s;
    return true;
}

bool NamedCameraViewRegistry::BlendWeighted(const std::vector<std::pair<std::string, float>>& weights,
                                            NamedCameraPose& outPose) const
{
    float weightSum = 0.0f;
    Mathematics::Vector3 pos(0.0f, 0.0f, 0.0f);
    float fov = 0.0f;
    Mathematics::Quaternion accumQuat = Mathematics::Quaternion::Identity();
    bool first = true;

    for (const auto& [name, rawWeight] : weights)
    {
        if (rawWeight <= 0.0f)
            continue;
        const NamedCameraPose* pose = m_Views.Find(name);
        if (!pose)
            continue;
        const float nextSum = weightSum + rawWeight;
        const float blendT = first ? 1.0f : (rawWeight / nextSum);
        accumQuat = first ? pose->Orientation.Normalized()
                          : Mathematics::Quaternion::Slerp(accumQuat, pose->Orientation.Normalized(), blendT);
        pos = pos + pose->Position * rawWeight;
        fov += pose->FovDegrees * rawWeight;
        weightSum = nextSum;
        first = false;
    }

    if (first || weightSum <= 1e-6f)
        return false;

    outPose.Position = pos / weightSum;
    outPose.Orientation = accumQuat;
    outPose.FovDegrees = fov / weightSum;
    return true;
}

void FreeCameraOverrideStack::PushOverride(const NamedCameraPose& gameplayPose)
{
    m_SavedPoses.push_back(gameplayPose);
    m_ActivePose = gameplayPose;
    const Mathematics::Vector3 fwd = gameplayPose.Orientation.Normalized().Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    m_YawRad = std::atan2(fwd.x, fwd.z);
    m_PitchRad = std::asin(std::clamp(fwd.y, -1.0f, 1.0f));
}

void FreeCameraOverrideStack::UpdateActive(const FreeCameraInput& input, float dt)
{
    if (!IsOverrideActive())
        return;
    const float stepDt = std::max(0.0f, dt);
    m_YawRad += input.YawDeltaRad;
    m_PitchRad = std::clamp(m_PitchRad + input.PitchDeltaRad, -1.48f, 1.48f);

    const Mathematics::Quaternion qYaw = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), m_YawRad);
    const Mathematics::Quaternion qPitch = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), -m_PitchRad);
    m_ActivePose.Orientation = (qYaw * qPitch).Normalized();

    const Mathematics::Vector3 forward = m_ActivePose.Orientation.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const Mathematics::Vector3 right = m_ActivePose.Orientation.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const Mathematics::Vector3 move = (forward * input.Forward + right * input.Right + Mathematics::Vector3(0.0f, input.Up, 0.0f)) *
                                      (input.MoveSpeed * stepDt);
    m_ActivePose.Position = m_ActivePose.Position + move;
}

bool FreeCameraOverrideStack::PopOverride(NamedCameraPose& outRestoredPose)
{
    if (m_SavedPoses.empty())
        return false;
    outRestoredPose = m_SavedPoses.back();
    m_SavedPoses.pop_back();
    m_ActivePose = m_SavedPoses.empty() ? outRestoredPose : m_SavedPoses.back();
    return true;
}

TimberJoineryResult GenerateTimberJoineryCut(const TimberJoineryParams& params)
{
    TimberJoineryResult result;
    const float w = std::max(0.02f, params.BeamWidth);
    const float h = std::max(0.02f, params.BeamHeight);
    const float l = std::max(0.05f, params.BeamLength);
    const float d = std::clamp(params.JointDepth, 0.005f, l * 0.45f);
    const float ratio = std::clamp(params.JointWidthRatio, 0.15f, 0.80f);

    result.OriginalVolume = w * h * l;
    const float bodyLen = l - d;
    result.RemainingSubBoxes.push_back(Aabb3D{
        Mathematics::Vector3(-0.5f * w, -0.5f * h, 0.0f),
        Mathematics::Vector3(0.5f * w, 0.5f * h, bodyLen)
    });

    if (params.Kind == JoineryKind::MortiseAndTenon)
    {
        const float tenonW = w * ratio;
        result.TenonBaseWidth = tenonW;
        result.TenonTipWidth = tenonW;
        const float tenonH = h * ratio;
        result.RemainingSubBoxes.push_back(Aabb3D{
            Mathematics::Vector3(-0.5f * tenonW, -0.5f * tenonH, bodyLen),
            Mathematics::Vector3(0.5f * tenonW, 0.5f * tenonH, l)
        });
        result.RemainingVolume = w * h * bodyLen + tenonW * tenonH * d;
    }
    else
    {
        const float baseW = w * ratio;
        const float tipW = std::min(w * 0.92f, baseW * (1.0f + std::clamp(params.DovetailTaperRatio, 0.05f, 0.8f)));
        result.TenonBaseWidth = baseW;
        result.TenonTipWidth = tipW;
        const float midW = 0.5f * (baseW + tipW);
        result.RemainingSubBoxes.push_back(Aabb3D{
            Mathematics::Vector3(-0.5f * midW, -0.5f * h, bodyLen),
            Mathematics::Vector3(0.5f * midW, 0.5f * h, l)
        });
        result.RemainingVolume = w * h * bodyLen + midW * h * d;
    }

    result.RemovedVolume = std::max(0.0f, result.OriginalVolume - result.RemainingVolume);
    return result;
}

SilhouetteVoxelResult CarveVoxelsFromSilhouettes(int resolution,
                                                 const std::vector<std::uint8_t>& frontMaskXY,
                                                 const std::vector<std::uint8_t>& sideMaskZY,
                                                 const std::vector<std::uint8_t>& topMaskXZ)
{
    SilhouetteVoxelResult result;
    const int res = std::clamp(resolution, 2, 64);
    const std::size_t maskSize = static_cast<std::size_t>(res * res);
    if (frontMaskXY.size() < maskSize || sideMaskZY.size() < maskSize || topMaskXZ.size() < maskSize)
        return result;

    result.Resolution = res;
    result.Occupancy.assign(static_cast<std::size_t>(res * res * res), 0u);
    int minX = res;
    int minY = res;
    int minZ = res;
    int maxX = -1;
    int maxY = -1;
    int maxZ = -1;

    for (int z = 0; z < res; ++z)
    {
        for (int y = 0; y < res; ++y)
        {
            for (int x = 0; x < res; ++x)
            {
                const bool inFront = frontMaskXY[static_cast<std::size_t>(y * res + x)] != 0u;
                const bool inSide = sideMaskZY[static_cast<std::size_t>(y * res + z)] != 0u;
                const bool inTop = topMaskXZ[static_cast<std::size_t>(z * res + x)] != 0u;
                if (inFront && inSide && inTop)
                {
                    result.Occupancy[static_cast<std::size_t>((z * res + y) * res + x)] = 1u;
                    ++result.SurvivingVoxels;
                    minX = std::min(minX, x);
                    minY = std::min(minY, y);
                    minZ = std::min(minZ, z);
                    maxX = std::max(maxX, x);
                    maxY = std::max(maxY, y);
                    maxZ = std::max(maxZ, z);
                }
            }
        }
    }

    result.FillRatio = static_cast<float>(result.SurvivingVoxels) / static_cast<float>(res * res * res);
    if (result.SurvivingVoxels > 0)
    {
        result.TightBounds = Aabb3D{
            Mathematics::Vector3(static_cast<float>(minX), static_cast<float>(minY), static_cast<float>(minZ)),
            Mathematics::Vector3(static_cast<float>(maxX + 1), static_cast<float>(maxY + 1), static_cast<float>(maxZ + 1))
        };
    }
    return result;
}

SlabGridResult SolveSlabSplitGrid(const Rect2D& bounds,
                                  const std::vector<float>& weights,
                                  float gutter)
{
    SlabGridResult result;
    if (weights.empty() || bounds.Width <= 0.0f || bounds.Height <= 0.0f)
        return result;

    const float clampedGutter = std::max(0.0f, gutter);
    result.Cells.reserve(weights.size());
    SubdivideSlabs(bounds, weights, 0, weights.size(), clampedGutter, result.Cells);

    for (const Rect2D& cell : result.Cells)
        result.TotalCellArea += std::max(0.0f, cell.Width) * std::max(0.0f, cell.Height);

    for (std::size_t i = 0; i < result.Cells.size(); ++i)
    {
        const Rect2D& a = result.Cells[i];
        for (std::size_t j = i + 1; j < result.Cells.size(); ++j)
        {
            const Rect2D& b = result.Cells[j];
            const bool overlapX = (a.X < b.X + b.Width - 1e-3f) && (a.X + a.Width > b.X + 1e-3f);
            const bool overlapY = (a.Y < b.Y + b.Height - 1e-3f) && (a.Y + a.Height > b.Y + 1e-3f);
            if (overlapX && overlapY)
            {
                result.HasOverlap = true;
                break;
            }
        }
    }
    return result;
}

PhysarumResult SimulatePhysarumSlimeMold(const PhysarumParams& params)
{
    PhysarumResult result;
    const int n = std::clamp(params.GridSize, 8, 128);
    const int agentCount = std::clamp(params.AgentCount, 1, 2048);
    const int steps = std::clamp(params.Steps, 1, 256);

    result.GridSize = n;
    result.TrailMap.assign(static_cast<std::size_t>(n * n), 0.0f);
    std::vector<float> nextTrail(result.TrailMap.size(), 0.0f);

    struct Agent
    {
        float X;
        float Y;
        float Heading;
    };

    std::uint32_t rng = params.Seed;
    std::vector<Agent> agents;
    agents.reserve(static_cast<std::size_t>(agentCount));
    const float center = 0.5f * static_cast<float>(n);
    for (int i = 0; i < agentCount; ++i)
    {
        const float angle = NextUnit01(rng) * kTwoPi;
        const float r = NextUnit01(rng) * (center * 0.45f);
        agents.push_back(Agent{center + std::cos(angle) * r, center + std::sin(angle) * r, angle + kPi});
    }

    auto wrapCoord = [n](float v) {
        const float nf = static_cast<float>(n);
        float w = std::fmod(v, nf);
        return w < 0.0f ? (w + nf) : w;
    };

    auto sampleTrail = [&](float x, float y) {
        const int ix = static_cast<int>(std::floor(wrapCoord(x))) % n;
        const int iy = static_cast<int>(std::floor(wrapCoord(y))) % n;
        return result.TrailMap[static_cast<std::size_t>(iy * n + ix)];
    };

    const float decay = std::clamp(params.DecayFactor, 0.0f, 0.999f);
    for (int step = 0; step < steps; ++step)
    {
        // Sense, turn, move, deposit.
        for (Agent& a : agents)
        {
            const float f = sampleTrail(a.X + std::cos(a.Heading) * params.SensorDistance,
                                        a.Y + std::sin(a.Heading) * params.SensorDistance);
            const float l = sampleTrail(a.X + std::cos(a.Heading + params.SensorAngleRad) * params.SensorDistance,
                                        a.Y + std::sin(a.Heading + params.SensorAngleRad) * params.SensorDistance);
            const float r = sampleTrail(a.X + std::cos(a.Heading - params.SensorAngleRad) * params.SensorDistance,
                                        a.Y + std::sin(a.Heading - params.SensorAngleRad) * params.SensorDistance);

            if (f > l && f > r)
            {
                // keep heading
            }
            else if (f < l && f < r)
            {
                a.Heading += (NextUnit01(rng) < 0.5f ? -1.0f : 1.0f) * params.TurnSpeedRad;
            }
            else if (l > r)
            {
                a.Heading += params.TurnSpeedRad;
            }
            else if (r > l)
            {
                a.Heading -= params.TurnSpeedRad;
            }

            a.X = wrapCoord(a.X + std::cos(a.Heading) * params.StepSize);
            a.Y = wrapCoord(a.Y + std::sin(a.Heading) * params.StepSize);
            const int ix = static_cast<int>(std::floor(a.X)) % n;
            const int iy = static_cast<int>(std::floor(a.Y)) % n;
            result.TrailMap[static_cast<std::size_t>(iy * n + ix)] += params.DepositAmount;
        }

        // 3x3 box diffuse + exponential decay.
        for (int y = 0; y < n; ++y)
        {
            for (int x = 0; x < n; ++x)
            {
                float sum = 0.0f;
                for (int dy = -1; dy <= 1; ++dy)
                {
                    const int wy = (y + dy + n) % n;
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const int wx = (x + dx + n) % n;
                        sum += result.TrailMap[static_cast<std::size_t>(wy * n + wx)];
                    }
                }
                nextTrail[static_cast<std::size_t>(y * n + x)] = (sum / 9.0f) * decay;
            }
        }
        result.TrailMap.swap(nextTrail);
    }

    int nonZero = 0;
    for (float v : result.TrailMap)
    {
        result.TotalTrail += v;
        result.MaxTrail = std::max(result.MaxTrail, v);
        if (v > 1e-4f)
            ++nonZero;
    }
    result.NonZeroFraction = static_cast<float>(nonZero) / static_cast<float>(result.TrailMap.size());
    return result;
}

} // namespace GameEngine::SpecialtyShowcase
