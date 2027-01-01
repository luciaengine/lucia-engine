// SPDX-License-Identifier: MIT

#pragma once

#include "TerrainECS/GpuTerrainReadbackQueue.h"
#include "TerrainECS/GroundDeformationBuffer.h"
#include "TerrainECS/TrampledVegetationTrails.h"

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/WorldPosition.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <array>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace GameEngine::TerrainECS
{

// ---------------------------------------------------------------------------
// 1. GroundDeformationSystem
// ---------------------------------------------------------------------------

struct GroundDeformationSystemConfig
{
    GroundDeformationBufferConfig BufferConfig{};
    float32 StampRadius = 0.35f;
    float32 StampDepth = 0.12f;
    float32 MinMoveDistance = 0.05f;
    float32 MaxMoveDistance = 10.0f;
    bool EnableRecovery = true;
    uint32 StaleEntityFrames = 2u;
};

struct GroundDeformationDirtySnapshot
{
    uint64 Generation = 0u;
    GroundDeformationDirtyRect DirtyRect{};
    uint32 UploadRectCount = 0u;
    std::array<GroundDeformationUploadRect, 4> UploadRects{};
    int64 OriginTexelX = 0;
    int64 OriginTexelZ = 0;
};

// ECS system stamping moving WorldTransform entities into GroundDeformationBuffer
// and exposing a compact dirty-region snapshot for partial GPU uploads.
class GroundDeformationSystem : public ECS::ISystem
{
public:
    explicit GroundDeformationSystem(const GroundDeformationSystemConfig& config = {});

    const char* GetName() const override { return "GroundDeformationSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    void SetFocus(const Mathematics::Vector2& focusWorldXZ);
    void Reset();

    // Returns and clears the pending GPU upload dirty-region snapshot.
    GroundDeformationDirtySnapshot ConsumeDirtySnapshot();
    const GroundDeformationDirtySnapshot& GetLastDirtySnapshot() const noexcept { return m_LastDirtySnapshot; }
    uint32 GetLastStampCount() const noexcept { return m_LastStampCount; }

    const GroundDeformationBuffer& GetBuffer() const noexcept { return m_Buffer; }
    GroundDeformationBuffer& GetBufferMutable() noexcept { return m_Buffer; }

private:
    bool HasScheduledWork(ECS::World& world) override;

    struct TrackedEntity
    {
        Mathematics::WorldPosition LastPosition{};
        uint64 LastSeenFrame = 0u;
    };

    void RefreshDirtySnapshot();

    GroundDeformationSystemConfig m_Config{};
    GroundDeformationBuffer m_Buffer;
    FlatMap<ECS::EntityHandle, TrackedEntity> m_TrackedEntities;
    GroundDeformationDirtySnapshot m_LastDirtySnapshot{};
    uint64 m_FrameIndex = 0u;
    uint64 m_DirtyGeneration = 0u;
    uint32 m_LastStampCount = 0u;
    bool m_HasExplicitFocus = false;
};

// ---------------------------------------------------------------------------
// 2. VegetationTrailSystem
// ---------------------------------------------------------------------------

struct VegetationTrailSystemConfig
{
    TrampledVegetationTrailsConfig TrailsConfig{};
    float32 StampRadius = 0.5f;
    float32 StampStrength = 0.85f;
    float32 StampLeanAmount = 0.9f;
    float32 StampPaleAmount = 0.35f;
    float32 MinMoveDistance = 0.05f;
    float32 MaxMoveDistance = 10.0f;
    bool EnableRecovery = true;
    uint32 StaleEntityFrames = 2u;
};

struct VegetationTrailDirtySnapshot
{
    uint64 Generation = 0u;
    VegetationTrailDirtyRect DirtyRect{};
    uint32 UploadRectCount = 0u;
    std::array<VegetationTrailUploadRect, 4> UploadRects{};
    int64 OriginTexelX = 0;
    int64 OriginTexelZ = 0;
};

// ECS system stamping moving WorldTransform entities into TrampledVegetationTrails
// and exposing a compact dirty-region snapshot for partial GPU uploads.
class VegetationTrailSystem : public ECS::ISystem
{
public:
    explicit VegetationTrailSystem(const VegetationTrailSystemConfig& config = {});

    const char* GetName() const override { return "VegetationTrailSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    void SetFocus(const Mathematics::Vector2& focusWorldXZ);
    void Reset();

    // Returns and clears the pending GPU upload dirty-region snapshot.
    VegetationTrailDirtySnapshot ConsumeDirtySnapshot();
    const VegetationTrailDirtySnapshot& GetLastDirtySnapshot() const noexcept { return m_LastDirtySnapshot; }
    uint32 GetLastStampCount() const noexcept { return m_LastStampCount; }

    const TrampledVegetationTrails& GetTrails() const noexcept { return m_Trails; }
    TrampledVegetationTrails& GetTrailsMutable() noexcept { return m_Trails; }

private:
    bool HasScheduledWork(ECS::World& world) override;

    struct TrackedEntity
    {
        Mathematics::WorldPosition LastPosition{};
        uint64 LastSeenFrame = 0u;
    };

    void RefreshDirtySnapshot();

    VegetationTrailSystemConfig m_Config{};
    TrampledVegetationTrails m_Trails;
    FlatMap<ECS::EntityHandle, TrackedEntity> m_TrackedEntities;
    VegetationTrailDirtySnapshot m_LastDirtySnapshot{};
    uint64 m_FrameIndex = 0u;
    uint64 m_DirtyGeneration = 0u;
    uint32 m_LastStampCount = 0u;
    bool m_HasExplicitFocus = false;
};

// ---------------------------------------------------------------------------
// 3. GpuTerrainReadbackPump
// ---------------------------------------------------------------------------

// Frame-loop helper that polls in-flight GPU terrain readbacks into GpuTerrainReadbackQueue
// and invokes a registered callback whenever a newer immutable snapshot is published.
class GpuTerrainReadbackPump
{
public:
    using SnapshotCallback = std::function<void(const std::shared_ptr<const TerrainReadbackSnapshot>&)>;
    using CompletionProvider = std::function<bool(uint64 requestId, std::vector<float32>& outHeights)>;

    explicit GpuTerrainReadbackPump(GpuTerrainReadbackQueue& queue);

    // Schedules a readback directly on the underlying queue and tracks its ID as in-flight.
    uint64 Schedule(const TerrainReadbackSnapshotDesc& desc, std::span<const TerrainTileIndexEntry> tiles);

    // Tracks an externally scheduled request ID.
    void TrackRequest(uint64 requestId);

    // Sets the callback invoked once per newly published snapshot generation during Pump().
    void SetSnapshotCallback(SnapshotCallback callback);

    // Completes any ready requests returned by `provider`, then fires the snapshot callback
    // if the queue's published generation has advanced. Returns the count completed this call.
    uint32 Pump(const CompletionProvider& provider = {});

    uint32 GetInFlightCount() const noexcept { return static_cast<uint32>(m_InFlightRequestIds.size()); }
    uint64 GetLastNotifiedGeneration() const noexcept { return m_LastNotifiedGeneration; }
    void Clear();

private:
    GpuTerrainReadbackQueue& m_Queue;
    std::vector<uint64> m_InFlightRequestIds;
    SnapshotCallback m_Callback;
    uint64 m_LastNotifiedGeneration = 0u;
};

} // namespace GameEngine::TerrainECS
