#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldBounds.h"
#include "Mathematics/WorldPosition.h"
#include "Mathematics/WorldRay.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

enum class HitboxShapeType : uint8
{
    Aabb = 0u,
    Capsule = 1u,
    Sphere = 2u,
};

struct HitboxVolume
{
    uint32 HitboxId = 0u;
    HitboxShapeType Shape = HitboxShapeType::Capsule;
    Mathematics::Vector3 LocalOffset{};
    Mathematics::Quaternion LocalRotation = Mathematics::Quaternion::Identity();
    /// Half-extents along local X/Y/Z axes for HitboxShapeType::Aabb.
    Mathematics::Vector3 HalfExtents{0.5f, 0.5f, 0.5f};
    /// Radius for HitboxShapeType::Sphere and HitboxShapeType::Capsule.
    float32 Radius = 0.35f;
    /// Half-length of the central segment along local +Y for HitboxShapeType::Capsule.
    float32 HalfHeight = 0.5f;
    float32 DamageMultiplier = 1.0f;
};

struct EntityLagSnapshot
{
    uint64 NetId = 0ull;
    Mathematics::WorldPosition Position{};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    std::vector<HitboxVolume> Hitboxes;
};

struct LagCompConfig
{
    /// Maximum server-side rewind window (seconds). Queries further back are clamped.
    float64 MaxRewindSeconds = 0.5;
    /// Ring buffer capacity in recorded snapshot frames.
    uint32 MaxFrames = 128u;
};

struct LagCompHitResult
{
    bool Hit = false;
    uint64 NetId = 0ull;
    uint32 HitboxId = 0u;
    float32 Distance = 0.0f;
    float32 DamageMultiplier = 1.0f;
    Mathematics::WorldPosition HitPoint{};
    Mathematics::Vector3 HitNormal{};
    float64 RewoundTimestampSeconds = 0.0;
    bool WasClamped = false;
};

/// Timestamped ring buffer of entity poses and hitbox volumes supporting interpolated
/// rewind bounds queries and exact double-origin lag-compensated raycasts.
class LagCompensationHistory
{
  public:
    explicit LagCompensationHistory(const LagCompConfig& config = {});

    void Configure(const LagCompConfig& config);
    void Clear();

    /// Records a snapshot frame in chronological order. Non-monotonic timestamps discard newer entries.
    void RecordFrame(float64 timestampSeconds,
                     uint32 tick,
                     std::span<const EntityLagSnapshot> entities);

    /// Interpolates `netId`'s pose and hitboxes at `targetTimestampSeconds`, clamped to
    /// `[LatestTimestamp - MaxRewindSeconds, LatestTimestamp]`.
    bool RewindEntityPose(uint64 netId,
                          float64 targetTimestampSeconds,
                          EntityLagSnapshot& outSnapshot,
                          float64* outRewoundTimestamp = nullptr,
                          bool* outWasClamped = nullptr) const;

    /// Computes a tight world-space bounding box enclosing all hitboxes of `netId` at `targetTimestampSeconds`.
    bool RewindEntityBounds(uint64 netId,
                            float64 targetTimestampSeconds,
                            Mathematics::WorldBounds& outBounds) const;

    /// Rewinds recorded entities to `targetTimestampSeconds` (clamped by MaxRewindSeconds) and
    /// casts `ray` in entity-local precision against every hitbox volume.
    LagCompHitResult RewindAndRaycast(const Mathematics::WorldRay& ray,
                                      float32 maxDistance,
                                      float64 targetTimestampSeconds,
                                      uint64 ignoreNetId = 0ull,
                                      uint64 onlyNetId = 0ull) const;

    size_t FrameCount() const { return m_Count; }
    float64 OldestTimestamp() const;
    float64 LatestTimestamp() const;
    const LagCompConfig& Config() const { return m_Config; }

  private:
    struct Frame
    {
        float64 TimestampSeconds = 0.0;
        uint32 Tick = 0u;
        FastHashMap<uint64, EntityLagSnapshot> Entities;
    };

    const Frame& FrameAtLogicalIndex(size_t logicalIndex) const;
    float64 ClampTimestamp(float64 targetTimestampSeconds, bool& outWasClamped) const;
    void FindBracketingFrames(float64 clampedTimestamp,
                              size_t& outPrevIdx,
                              size_t& outNextIdx,
                              float32& outAlpha) const;
    static EntityLagSnapshot InterpolateEntity(const EntityLagSnapshot& a,
                                               const EntityLagSnapshot& b,
                                               float32 alpha);

    LagCompConfig m_Config{};
    std::vector<Frame> m_Frames;
    size_t m_Head = 0u;  // Index of oldest frame when m_Count > 0.
    size_t m_Count = 0u;
};

} // namespace GameEngine::Networking
