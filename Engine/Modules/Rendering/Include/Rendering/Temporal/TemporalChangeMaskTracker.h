// SPDX-License-Identifier: MIT

#pragma once

#include "Mathematics/Matrix3x3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <span>
#include <unordered_map>
#include <vector>

namespace GameEngine::Rendering
{

// Snapshot of an entity's world-space pose tracked across frames without requiring an ECS link.
// Matches Components::WorldTransform (Position + Basis).
struct TemporalTransformSnapshot
{
    Mathematics::WorldPosition Position{};
    Mathematics::Matrix3x3 Basis = Mathematics::Matrix3x3::Identity();
};

// Bitmask describing why an entity's temporal history must be invalidated or marked disoccluded.
enum class TemporalInvalidationFlags : uint8
{
    None             = 0u,
    NewEntity        = 1u << 0u,
    TransformChanged = 1u << 1u,
    Disoccluded      = 1u << 2u,
    RemovedEntity    = 1u << 3u,
};

constexpr TemporalInvalidationFlags operator|(TemporalInvalidationFlags lhs, TemporalInvalidationFlags rhs) noexcept
{
    return static_cast<TemporalInvalidationFlags>(static_cast<uint8>(lhs) | static_cast<uint8>(rhs));
}

constexpr TemporalInvalidationFlags operator&(TemporalInvalidationFlags lhs, TemporalInvalidationFlags rhs) noexcept
{
    return static_cast<TemporalInvalidationFlags>(static_cast<uint8>(lhs) & static_cast<uint8>(rhs));
}

constexpr TemporalInvalidationFlags& operator|=(TemporalInvalidationFlags& lhs, TemporalInvalidationFlags rhs) noexcept
{
    lhs = lhs | rhs;
    return lhs;
}

constexpr bool HasFlag(TemporalInvalidationFlags flags, TemporalInvalidationFlags flag) noexcept
{
    return (static_cast<uint8>(flags) & static_cast<uint8>(flag)) != 0u;
}

// Configuration controlling transform-delta thresholds and stale entity eviction.
struct TemporalChangeMaskTrackerConfig
{
    // Minimum world-space translation delta (meters) that marks TransformChanged.
    float32 PositionEpsilon = 1.0e-4f;
    // Minimum maximum-element basis delta that marks TransformChanged.
    float32 BasisEpsilon = 1.0e-4f;
    // Translation jump (meters) above which the entity also sets Disoccluded.
    float32 DisocclusionDistance = 0.25f;
    // Number of missed frames before a vanished entity is evicted from tracking history.
    uint32 StaleEntityFrameLimit = 2u;
};

// Per-entity delta record emitted for the current frame.
struct TemporalEntityChange
{
    uint64 EntityId = 0u;
    float32 PositionDelta = 0.0f;
    float32 BasisDelta = 0.0f;
    TemporalInvalidationFlags Flags = TemporalInvalidationFlags::None;
};

// Aggregate invalidation/disocclusion summary fed into temporal mask passes and diagnostics.
struct TemporalMaskSummary
{
    uint64 FrameIndex = 0u;
    uint32 TrackedEntityCount = 0u;
    uint32 ChangedEntityCount = 0u;
    uint32 NewEntityCount = 0u;
    uint32 DisoccludedEntityCount = 0u;
    uint32 RemovedEntityCount = 0u;
    float32 MaxPositionDelta = 0.0f;
    bool RequiresHistoryReset = false;
};

// Tracks frame-to-frame entity world-transform deltas and translates them into
// temporal invalidation / disocclusion flags compatible with TemporalChangeMasks.
//
// Call BeginFrame() once per frame, then UpdateEntity() for every active entity.
// Entities seen in the previous frame but omitted before the next BeginFrame() are
// surfaced in GetChangedEntities() with TemporalInvalidationFlags::RemovedEntity.
class TemporalChangeMaskTracker
{
public:
    explicit TemporalChangeMaskTracker(const TemporalChangeMaskTrackerConfig& config = {});

    void SetConfig(const TemporalChangeMaskTrackerConfig& config);
    const TemporalChangeMaskTrackerConfig& GetConfig() const { return m_Config; }

    // Starts a new frame, clears the previous frame's active change list, and emits
    // RemovedEntity records for any entities missed in the frame that just ended.
    void BeginFrame();

    // Records an entity's world pose for the current frame and returns its invalidation flags.
    TemporalInvalidationFlags UpdateEntity(uint64 entityId,
                                           const Mathematics::WorldPosition& position,
                                           const Mathematics::Matrix3x3& basis);

    // Convenience overload accepting a TemporalTransformSnapshot.
    TemporalInvalidationFlags UpdateEntity(uint64 entityId, const TemporalTransformSnapshot& transform);

    // Clears all tracked entity history and resets the frame counter.
    void Reset();

    // All entities flagged as new, moved, disoccluded, or removed in the current frame.
    std::span<const TemporalEntityChange> GetChangedEntities() const { return m_ChangedEntities; }

    // Computes an aggregate invalidation summary matching TemporalChangeMasks conventions.
    TemporalMaskSummary ComputeMaskSummary() const;

    uint32 GetTrackedEntityCount() const { return static_cast<uint32>(m_Entries.size()); }
    uint64 GetFrameIndex() const { return m_FrameIndex; }

    // Maps invalidation flags to a [0, 1] disocclusion/change confidence hint
    // matching TemporalChangeMasks (0 = valid history, 1 = full invalidation).
    static float32 EvaluateMaskHint(TemporalInvalidationFlags flags) noexcept;

private:
    struct TrackedEntry
    {
        TemporalTransformSnapshot LastTransform{};
        uint64 LastSeenFrame = 0u;
    };

    TemporalChangeMaskTrackerConfig m_Config{};
    std::unordered_map<uint64, TrackedEntry> m_Entries;
    std::vector<TemporalEntityChange> m_ChangedEntities;
    uint64 m_FrameIndex = 0u;
};

} // namespace GameEngine::Rendering
