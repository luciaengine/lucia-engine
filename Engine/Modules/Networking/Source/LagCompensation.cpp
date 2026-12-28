#include "Networking/LagCompensation.h"

#include "Mathematics/Interpolation.h"
#include "Mathematics/Ray.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace GameEngine::Networking
{
namespace
{

constexpr uint32 kMinLagFrames = 2u;
constexpr float32 kRayEps = 1.0e-6f;

struct LocalHit
{
    bool Hit = false;
    float32 Distance = 0.0f;
    Mathematics::Vector3 Normal{};
};

LocalHit IntersectLocalRayAabb(const Mathematics::Vector3& origin,
                               const Mathematics::Vector3& dir,
                               const Mathematics::Vector3& halfExtents,
                               float32 maxDistance)
{
    float32 tMin = 0.0f;
    float32 tMax = maxDistance;
    int32 hitAxis = -1;
    float32 hitSign = 0.0f;
    bool startedInside = true;

    for (int32 axis = 0; axis < 3; ++axis)
    {
        const float32 o = origin[static_cast<size_t>(axis)];
        const float32 d = dir[static_cast<size_t>(axis)];
        const float32 ext = std::max(0.0f, halfExtents[static_cast<size_t>(axis)]);
        if (o < -ext || o > ext)
            startedInside = false;

        if (std::fabs(d) < kRayEps)
        {
            if (o < -ext || o > ext)
                return {};
            continue;
        }

        const float32 invD = 1.0f / d;
        float32 t1 = (-ext - o) * invD;
        float32 t2 = (ext - o) * invD;
        float32 axisSign = -1.0f;
        if (t1 > t2)
        {
            std::swap(t1, t2);
            axisSign = 1.0f;
        }
        if (t1 > tMin)
        {
            tMin = t1;
            hitAxis = axis;
            hitSign = axisSign;
        }
        tMax = std::min(tMax, t2);
        if (tMin > tMax)
            return {};
    }

    LocalHit hit{};
    hit.Hit = true;
    if (startedInside)
    {
        hit.Distance = 0.0f;
        hit.Normal = Mathematics::Vector3(-dir.x, -dir.y, -dir.z).NormalizeOr(
            Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    }
    else
    {
        hit.Distance = tMin;
        if (hitAxis >= 0)
            hit.Normal[static_cast<size_t>(hitAxis)] = hitSign;
    }
    return hit;
}

LocalHit IntersectLocalRaySphere(const Mathematics::Vector3& origin,
                                 const Mathematics::Vector3& dir,
                                 const Mathematics::Vector3& center,
                                 float32 radius,
                                 float32 maxDistance)
{
    const Mathematics::Vector3 oc = origin - center;
    const float32 r = std::max(0.0f, radius);
    const float32 b = Mathematics::Vector3::Dot(oc, dir);
    const float32 c = oc.LengthSquared() - r * r;
    if (c <= 0.0f)
    {
        LocalHit hit{};
        hit.Hit = true;
        hit.Distance = 0.0f;
        hit.Normal = oc.NormalizeOr(Mathematics::Vector3(-dir.x, -dir.y, -dir.z));
        return hit;
    }

    const float32 disc = b * b - c;
    if (disc < 0.0f)
        return {};
    const float32 t = -b - std::sqrt(disc);
    if (t < 0.0f || t > maxDistance)
        return {};

    const Mathematics::Vector3 point = origin + dir * t;
    LocalHit hit{};
    hit.Hit = true;
    hit.Distance = t;
    hit.Normal = (point - center).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    return hit;
}

LocalHit IntersectLocalRayCapsule(const Mathematics::Vector3& origin,
                                  const Mathematics::Vector3& dir,
                                  float32 radius,
                                  float32 halfHeight,
                                  float32 maxDistance)
{
    const float32 r = std::max(0.0f, radius);
    const float32 hh = std::max(0.0f, halfHeight);
    if (hh <= kRayEps)
        return IntersectLocalRaySphere(origin, dir, Mathematics::Vector3{}, r, maxDistance);

    LocalHit best{};
    best.Distance = maxDistance;
    auto considerHit = [&](const LocalHit& candidate) {
        if (!candidate.Hit || candidate.Distance < 0.0f || candidate.Distance > maxDistance)
            return;
        if (!best.Hit || candidate.Distance < best.Distance)
            best = candidate;
    };

    // Check both hemisphere end-caps as full spheres (union with finite cylinder is exact).
    considerHit(IntersectLocalRaySphere(origin, dir, Mathematics::Vector3(0.0f, hh, 0.0f), r, maxDistance));
    considerHit(IntersectLocalRaySphere(origin, dir, Mathematics::Vector3(0.0f, -hh, 0.0f), r, maxDistance));

    // Check finite cylinder body around local +Y axis in [-hh, +hh].
    const float32 a = dir.x * dir.x + dir.z * dir.z;
    const float32 b = origin.x * dir.x + origin.z * dir.z;
    const float32 c = origin.x * origin.x + origin.z * origin.z - r * r;
    if (c <= 0.0f && std::fabs(origin.y) <= hh)
    {
        LocalHit inside{};
        inside.Hit = true;
        inside.Distance = 0.0f;
        inside.Normal = Mathematics::Vector3(origin.x, 0.0f, origin.z).NormalizeOr(
            Mathematics::Vector3(-dir.x, -dir.y, -dir.z));
        considerHit(inside);
    }
    else if (a > kRayEps)
    {
        const float32 disc = b * b - a * c;
        if (disc >= 0.0f)
        {
            const float32 sqrtDisc = std::sqrt(disc);
            const float32 t0 = (-b - sqrtDisc) / a;
            const float32 t1 = (-b + sqrtDisc) / a;
            auto tryCylinderRoot = [&](float32 t)
            {
                if (t < 0.0f || t > maxDistance)
                    return;
                const Mathematics::Vector3 p = origin + dir * t;
                if (p.y >= -hh && p.y <= hh)
                {
                    LocalHit cylHit{};
                    cylHit.Hit = true;
                    cylHit.Distance = t;
                    cylHit.Normal = Mathematics::Vector3(p.x, 0.0f, p.z).NormalizeOr(
                        Mathematics::Vector3(1.0f, 0.0f, 0.0f));
                    considerHit(cylHit);
                }
            };
            tryCylinderRoot(t0);
            tryCylinderRoot(t1);
        }
    }

    return best;
}

void ExpandBoundsWithHitbox(const EntityLagSnapshot& entity,
                            const HitboxVolume& hitbox,
                            Mathematics::WorldBounds& inOutBounds,
                            bool& inOutInitialized)
{
    const Mathematics::Quaternion worldRot = (entity.Rotation * hitbox.LocalRotation).Normalized();
    const Mathematics::Vector3 worldOffset = entity.Rotation.Rotate(hitbox.LocalOffset);
    const Mathematics::WorldPosition center = entity.Position + worldOffset;

    auto expandPoint = [&](const Mathematics::WorldPosition& p) {
        if (!inOutInitialized)
        {
            inOutBounds = Mathematics::WorldBounds{p, p};
            inOutInitialized = true;
        }
        else
        {
            inOutBounds.Expand(p);
        }
    };

    switch (hitbox.Shape)
    {
    case HitboxShapeType::Sphere:
    {
        const float32 r = std::max(0.0f, hitbox.Radius);
        expandPoint(center + Mathematics::Vector3(-r, -r, -r));
        expandPoint(center + Mathematics::Vector3(r, r, r));
        break;
    }
    case HitboxShapeType::Capsule:
    {
        const float32 r = std::max(0.0f, hitbox.Radius);
        const float32 hh = std::max(0.0f, hitbox.HalfHeight);
        const Mathematics::Vector3 axisOffset = worldRot.Rotate(Mathematics::Vector3(0.0f, hh, 0.0f));
        const Mathematics::WorldPosition p0 = center + axisOffset;
        const Mathematics::WorldPosition p1 = center + (axisOffset * -1.0f);
        const Mathematics::Vector3 pad(r, r, r);
        expandPoint(p0 + (pad * -1.0f));
        expandPoint(p0 + pad);
        expandPoint(p1 + (pad * -1.0f));
        expandPoint(p1 + pad);
        break;
    }
    case HitboxShapeType::Aabb:
    {
        const Mathematics::Vector3 he(std::max(0.0f, hitbox.HalfExtents.x),
                                      std::max(0.0f, hitbox.HalfExtents.y),
                                      std::max(0.0f, hitbox.HalfExtents.z));
        const std::array<int32, 2> signs{-1, 1};
        for (int32 sx : signs)
        {
            for (int32 sy : signs)
            {
                for (int32 sz : signs)
                {
                    const Mathematics::Vector3 corner(he.x * static_cast<float32>(sx),
                                                      he.y * static_cast<float32>(sy),
                                                      he.z * static_cast<float32>(sz));
                    expandPoint(center + worldRot.Rotate(corner));
                }
            }
        }
        break;
    }
    }
}

} // namespace

LagCompensationHistory::LagCompensationHistory(const LagCompConfig& config)
{
    Configure(config);
}

void LagCompensationHistory::Configure(const LagCompConfig& config)
{
    m_Config = config;
    m_Config.MaxRewindSeconds = std::max(0.0, m_Config.MaxRewindSeconds);
    m_Config.MaxFrames = std::max(kMinLagFrames, m_Config.MaxFrames);
    m_Frames.assign(m_Config.MaxFrames, Frame{});
    m_Head = 0u;
    m_Count = 0u;
}

void LagCompensationHistory::Clear()
{
    for (Frame& f : m_Frames)
        f.Entities.clear();
    m_Head = 0u;
    m_Count = 0u;
}

const LagCompensationHistory::Frame& LagCompensationHistory::FrameAtLogicalIndex(
    size_t logicalIndex) const
{
    return m_Frames[(m_Head + logicalIndex) % m_Frames.size()];
}

float64 LagCompensationHistory::OldestTimestamp() const
{
    return (m_Count > 0u) ? FrameAtLogicalIndex(0u).TimestampSeconds : 0.0;
}

float64 LagCompensationHistory::LatestTimestamp() const
{
    return (m_Count > 0u) ? FrameAtLogicalIndex(m_Count - 1u).TimestampSeconds : 0.0;
}

void LagCompensationHistory::RecordFrame(float64 timestampSeconds,
                                         uint32 tick,
                                         std::span<const EntityLagSnapshot> entities)
{
    if (m_Frames.empty())
        return;

    // Preserve monotonic chronological order for binary search.
    while (m_Count > 0u && FrameAtLogicalIndex(m_Count - 1u).TimestampSeconds >= timestampSeconds)
        --m_Count;

    size_t writeIndex = 0u;
    if (m_Count < m_Frames.size())
    {
        writeIndex = (m_Head + m_Count) % m_Frames.size();
        ++m_Count;
    }
    else
    {
        writeIndex = m_Head;
        m_Head = (m_Head + 1u) % m_Frames.size();
    }

    Frame& frame = m_Frames[writeIndex];
    frame.TimestampSeconds = timestampSeconds;
    frame.Tick = tick;
    frame.Entities.clear();
    frame.Entities.reserve(entities.size());
    for (const EntityLagSnapshot& entity : entities)
    {
        if (entity.NetId != 0ull)
            frame.Entities.emplace(entity.NetId, entity);
    }
}

float64 LagCompensationHistory::ClampTimestamp(float64 targetTimestampSeconds,
                                               bool& outWasClamped) const
{
    outWasClamped = false;
    if (m_Count == 0u)
        return targetTimestampSeconds;

    const float64 latest = LatestTimestamp();
    const float64 minAllowed = std::max(OldestTimestamp(), latest - m_Config.MaxRewindSeconds);
    const float64 clamped = std::clamp(targetTimestampSeconds, minAllowed, latest);
    outWasClamped = (clamped != targetTimestampSeconds);
    return clamped;
}

void LagCompensationHistory::FindBracketingFrames(float64 clampedTimestamp,
                                                  size_t& outPrevIdx,
                                                  size_t& outNextIdx,
                                                  float32& outAlpha) const
{
    if (m_Count <= 1u)
    {
        outPrevIdx = 0u;
        outNextIdx = 0u;
        outAlpha = 0.0f;
        return;
    }

    size_t lo = 0u;
    size_t hi = m_Count - 1u;
    while (lo + 1u < hi)
    {
        const size_t mid = lo + (hi - lo) / 2u;
        if (FrameAtLogicalIndex(mid).TimestampSeconds <= clampedTimestamp)
            lo = mid;
        else
            hi = mid;
    }

    const float64 t0 = FrameAtLogicalIndex(lo).TimestampSeconds;
    const float64 t1 = FrameAtLogicalIndex(hi).TimestampSeconds;
    outPrevIdx = lo;
    outNextIdx = hi;
    if (t1 <= t0)
        outAlpha = 0.0f;
    else
        outAlpha = Math::Clamp01(static_cast<float32>((clampedTimestamp - t0) / (t1 - t0)));
}

EntityLagSnapshot LagCompensationHistory::InterpolateEntity(const EntityLagSnapshot& a,
                                                            const EntityLagSnapshot& b,
                                                            float32 alpha)
{
    EntityLagSnapshot out{};
    out.NetId = a.NetId;
    out.Position = Mathematics::WorldPosition::Lerp(a.Position, b.Position, alpha);
    out.Rotation = Mathematics::Quaternion::Slerp(a.Rotation, b.Rotation, alpha);
    out.Hitboxes = (alpha >= 1.0f && !b.Hitboxes.empty()) ? b.Hitboxes : a.Hitboxes;
    return out;
}

bool LagCompensationHistory::RewindEntityPose(uint64 netId,
                                              float64 targetTimestampSeconds,
                                              EntityLagSnapshot& outSnapshot,
                                              float64* outRewoundTimestamp,
                                              bool* outWasClamped) const
{
    if (m_Count == 0u || netId == 0ull)
        return false;

    bool clampedFlag = false;
    const float64 clampedTs = ClampTimestamp(targetTimestampSeconds, clampedFlag);
    if (outRewoundTimestamp != nullptr)
        *outRewoundTimestamp = clampedTs;
    if (outWasClamped != nullptr)
        *outWasClamped = clampedFlag;

    size_t prevIdx = 0u;
    size_t nextIdx = 0u;
    float32 alpha = 0.0f;
    FindBracketingFrames(clampedTs, prevIdx, nextIdx, alpha);

    const Frame& prevFrame = FrameAtLogicalIndex(prevIdx);
    const Frame& nextFrame = FrameAtLogicalIndex(nextIdx);
    const auto prevIt = prevFrame.Entities.find(netId);
    const auto nextIt = nextFrame.Entities.find(netId);

    if (prevIt != prevFrame.Entities.end() && nextIt != nextFrame.Entities.end())
    {
        outSnapshot = InterpolateEntity(prevIt->second, nextIt->second, alpha);
        return true;
    }
    if (prevIt != prevFrame.Entities.end())
    {
        outSnapshot = prevIt->second;
        return true;
    }
    if (nextIt != nextFrame.Entities.end())
    {
        outSnapshot = nextIt->second;
        return true;
    }
    return false;
}

bool LagCompensationHistory::RewindEntityBounds(uint64 netId,
                                                float64 targetTimestampSeconds,
                                                Mathematics::WorldBounds& outBounds) const
{
    EntityLagSnapshot pose{};
    if (!RewindEntityPose(netId, targetTimestampSeconds, pose))
        return false;

    if (pose.Hitboxes.empty())
    {
        outBounds = Mathematics::WorldBounds{pose.Position, pose.Position};
        return true;
    }

    bool initialized = false;
    for (const HitboxVolume& hitbox : pose.Hitboxes)
        ExpandBoundsWithHitbox(pose, hitbox, outBounds, initialized);
    return initialized;
}

LagCompHitResult LagCompensationHistory::RewindAndRaycast(const Mathematics::WorldRay& ray,
                                                          float32 maxDistance,
                                                          float64 targetTimestampSeconds,
                                                          uint64 ignoreNetId,
                                                          uint64 onlyNetId) const
{
    LagCompHitResult best{};
    if (m_Count == 0u)
        return best;

    Mathematics::Vector3 unitDir{};
    if (!Mathematics::TryNormalizeRayCast(ray.Origin, ray.Direction, maxDistance, unitDir))
        return best;

    bool clampedFlag = false;
    const float64 clampedTs = ClampTimestamp(targetTimestampSeconds, clampedFlag);
    best.RewoundTimestampSeconds = clampedTs;
    best.WasClamped = clampedFlag;

    size_t prevIdx = 0u;
    size_t nextIdx = 0u;
    float32 alpha = 0.0f;
    FindBracketingFrames(clampedTs, prevIdx, nextIdx, alpha);

    const Frame& prevFrame = FrameAtLogicalIndex(prevIdx);
    const Frame& nextFrame = FrameAtLogicalIndex(nextIdx);
    float32 bestDist = maxDistance;

    auto testEntity = [&](const EntityLagSnapshot& pose)
    {
        if (pose.NetId == 0ull || pose.NetId == ignoreNetId)
            return;
        if (onlyNetId != 0ull && pose.NetId != onlyNetId)
            return;

        for (const HitboxVolume& hitbox : pose.Hitboxes)
        {
            const Mathematics::Quaternion worldRot =
                (pose.Rotation * hitbox.LocalRotation).Normalized();
            const Mathematics::Quaternion invRot = worldRot.Conjugated();
            const Mathematics::WorldPosition hitboxCenter =
                pose.Position + pose.Rotation.Rotate(hitbox.LocalOffset);

            // Subtract world positions in double precision before transforming into float32 local space.
            const Mathematics::Vector3F64 relOrigin64 =
                ray.Origin.ExactOffsetFrom(hitboxCenter);
            const Mathematics::Vector3 relOrigin(static_cast<float32>(relOrigin64.X),
                                                 static_cast<float32>(relOrigin64.Y),
                                                 static_cast<float32>(relOrigin64.Z));
            const Mathematics::Vector3 localOrigin = invRot.Rotate(relOrigin);
            const Mathematics::Vector3 localDir = invRot.Rotate(unitDir);

            LocalHit hit{};
            switch (hitbox.Shape)
            {
            case HitboxShapeType::Aabb:
                hit = IntersectLocalRayAabb(localOrigin, localDir, hitbox.HalfExtents, bestDist);
                break;
            case HitboxShapeType::Sphere:
                hit = IntersectLocalRaySphere(localOrigin, localDir, Mathematics::Vector3{},
                                              hitbox.Radius, bestDist);
                break;
            case HitboxShapeType::Capsule:
                hit = IntersectLocalRayCapsule(localOrigin, localDir, hitbox.Radius,
                                               hitbox.HalfHeight, bestDist);
                break;
            }

            if (hit.Hit && (!best.Hit || hit.Distance < bestDist))
            {
                bestDist = hit.Distance;
                best.Hit = true;
                best.NetId = pose.NetId;
                best.HitboxId = hitbox.HitboxId;
                best.Distance = hit.Distance;
                best.DamageMultiplier = hitbox.DamageMultiplier;
                best.HitPoint = ray.Origin + (unitDir * hit.Distance);
                best.HitNormal = worldRot.Rotate(hit.Normal).NormalizeOr(
                    Mathematics::Vector3(0.0f, 1.0f, 0.0f));
            }
        }
    };

    if (onlyNetId != 0ull)
    {
        EntityLagSnapshot pose{};
        if (RewindEntityPose(onlyNetId, clampedTs, pose))
            testEntity(pose);
        return best;
    }

    for (const auto& [netId, prevEntity] : prevFrame.Entities)
    {
        if (netId == ignoreNetId)
            continue;
        if (const auto nextIt = nextFrame.Entities.find(netId); nextIt != nextFrame.Entities.end())
            testEntity(InterpolateEntity(prevEntity, nextIt->second, alpha));
        else
            testEntity(prevEntity);
    }

    for (const auto& [netId, nextEntity] : nextFrame.Entities)
    {
        if (netId == ignoreNetId || prevFrame.Entities.contains(netId))
            continue;
        testEntity(nextEntity);
    }

    return best;
}

} // namespace GameEngine::Networking
