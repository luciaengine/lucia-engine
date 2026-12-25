// SPDX-License-Identifier: MIT
// Clean-room C++20 implementation inspired by the design concept of snapshot-frozen
// asynchronous GPU terrain height readback queues (design reference: /gpu-terrain-readback-queries).
// No external code, shaders, or assets were copied.

#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::TerrainECS
{

// Descriptor mapping an integer world terrain tile coordinate (TileX, TileZ) to its
// contiguous slice inside a readback height buffer.
struct TerrainTileIndexEntry
{
    int32 TileX = 0;
    int32 TileZ = 0;
    // Start offset (in floats) within the completed height buffer.
    uint32 HeightBufferOffset = 0u;
    // Optional world-space base height added after scaling the raw buffer value.
    float32 BaseHeight = 0.0f;
    // Scale factor multiplied onto the raw height sample.
    float32 HeightScale = 1.0f;
};

// Layout metadata describing a frozen tile-index snapshot paired with a GPU height readback.
struct TerrainReadbackSnapshotDesc
{
    // World-space width and depth of each square terrain tile (must be > 0).
    float32 TileSize = 64.0f;
    // Number of height samples along each edge of a tile (>= 2).
    uint32 SamplesPerSide = 65u;
    // Value returned when querying outside resident tiles or before any snapshot is published.
    float32 FallbackHeight = 0.0f;
};

// Immutable, thread-safe snapshot published atomically when a GPU height readback completes.
// Readers holding a shared_ptr can query SampleHeight and SampleNormal lock-free while newer
// readbacks are scheduled and completed concurrently.
class TerrainReadbackSnapshot
{
public:
    struct HeightQueryResult
    {
        float32 Height = 0.0f;
        int32 TileX = 0;
        int32 TileZ = 0;
        bool Hit = false;
        bool NonFiniteSample = false;
    };

    TerrainReadbackSnapshot() = default;
    TerrainReadbackSnapshot(uint64 generation,
                            const TerrainReadbackSnapshotDesc& desc,
                            std::vector<TerrainTileIndexEntry> sortedTiles,
                            std::vector<float32> heights);

    // Bilinear height lookup via tile binary search. Lock-free and safe from any thread.
    HeightQueryResult QueryHeight(float32 worldX, float32 worldZ) const;

    // Convenience helper returning the sampled height or FallbackHeight.
    float32 SampleHeight(float32 worldX, float32 worldZ) const { return QueryHeight(worldX, worldZ).Height; }

    // Surface normal via central differences (or one-sided differences at boundaries).
    Mathematics::Vector3 SampleNormal(float32 worldX, float32 worldZ, float32 sampleSpacing = 0.0f) const;

    uint64 GetGeneration() const { return m_Generation; }
    uint32 GetTileCount() const { return static_cast<uint32>(m_SortedTiles.size()); }
    const TerrainReadbackSnapshotDesc& GetDesc() const { return m_Desc; }
    std::span<const TerrainTileIndexEntry> GetTiles() const { return m_SortedTiles; }
    std::span<const float32> GetHeights() const { return m_Heights; }

private:
    const TerrainTileIndexEntry* FindTile(int32 tileX, int32 tileZ) const;
    bool SampleTileBilinear(const TerrainTileIndexEntry& tile,
                            float32 localU,
                            float32 localV,
                            float32& outHeight,
                            bool& outNonFinite) const;

    uint64 m_Generation = 0u;
    TerrainReadbackSnapshotDesc m_Desc{};
    std::vector<TerrainTileIndexEntry> m_SortedTiles;
    std::vector<float32> m_Heights;
};

// Configuration for the bounded GPU terrain height readback queue.
struct GpuTerrainReadbackQueueConfig
{
    // Maximum number of simultaneous in-flight readback requests before evicting the oldest.
    uint32 MaxPendingRequests = 8u;
    // Fallback height returned before any snapshot has been published.
    float32 InitialFallbackHeight = 0.0f;
};

// Diagnostic counters capturing queue behavior and CPU query hit/miss health.
struct TerrainReadbackDiagnostics
{
    uint64 PublishedGeneration = 0u;
    uint32 PublishedTileCount = 0u;
    uint32 PendingRequestCount = 0u;
    uint64 EvictedRequestCount = 0u;
    uint64 CompletedRequestCount = 0u;
    uint64 RejectedRequestCount = 0u;
    uint64 StaleDroppedCount = 0u;
    uint64 TotalQueries = 0u;
    uint64 HitQueries = 0u;
    uint64 MissQueries = 0u;
    uint64 NonFiniteQueries = 0u;
};

// Coordinates asynchronous GPU terrain height readbacks with lock-free-friendly CPU sampling:
// 1. ScheduleReadback freezes a copy of the tile-index layout under a unique request ID.
// 2. While pending, readers continue sampling the previously published immutable snapshot.
// 3. CompleteReadback validates the returning height buffer and atomically publishes the
//    paired frozen tile-index + height buffer together as a new immutable snapshot.
class GpuTerrainReadbackQueue
{
public:
    static constexpr uint64 kInvalidRequestId = 0u;

    explicit GpuTerrainReadbackQueue(const GpuTerrainReadbackQueueConfig& config = {});

    // Freezes `tiles` and `desc` into a pending readback request and returns its unique ID.
    // Returns kInvalidRequestId if `desc` is invalid or any tile entry is malformed.
    // Evicts the oldest pending request when MaxPendingRequests is exceeded.
    uint64 ScheduleReadback(const TerrainReadbackSnapshotDesc& desc,
                            std::span<const TerrainTileIndexEntry> tiles);

    // Completes a previously scheduled request by pairing its frozen tile-index snapshot with
    // the returning GPU height buffer and atomically publishing both together.
    // Returns false if the ID is unknown/evicted/stale or if the buffer is too small.
    bool CompleteReadback(uint64 requestId, std::span<const float32> heightBuffer);

    // Overload accepting an rvalue height vector to avoid an extra copy on completion.
    bool CompleteReadback(uint64 requestId, std::vector<float32>&& heightBuffer);

    // Acquires an immutable handle to the currently published snapshot (may be null before first publish).
    std::shared_ptr<const TerrainReadbackSnapshot> AcquireSnapshot() const;

    // Lock-free generation check indicating whether a newer snapshot has been published.
    uint64 GetPublishedGeneration() const { return m_PublishedGeneration.load(std::memory_order_acquire); }

    // CPU terrain height query against the currently published immutable snapshot.
    float32 SampleHeight(float32 worldX, float32 worldZ, bool* outHit = nullptr) const;

    // CPU terrain normal query via central differences against the currently published snapshot.
    Mathematics::Vector3 SampleNormal(float32 worldX, float32 worldZ, float32 sampleSpacing = 0.0f) const;

    // Cancels all pending readback requests without disturbing the published snapshot.
    void ClearPending();

    // Resets both pending requests and the published snapshot.
    void Reset();

    // Returns current queue health and query diagnostic counters.
    TerrainReadbackDiagnostics GetDiagnostics() const;

private:
    struct PendingRequest
    {
        uint64 RequestId = kInvalidRequestId;
        TerrainReadbackSnapshotDesc Desc{};
        std::vector<TerrainTileIndexEntry> FrozenSortedTiles;
        uint32 RequiredHeightCount = 0u;
    };

    bool CompleteReadbackImpl(uint64 requestId, std::vector<float32>&& heights, bool isCopyCheck, std::span<const float32> copySource);

    GpuTerrainReadbackQueueConfig m_Config{};

    mutable std::mutex m_QueueMutex;
    std::deque<PendingRequest> m_PendingRequests;
    uint64 m_NextRequestId = 1u;
    uint64 m_LastCompletedRequestId = 0u;

    mutable std::mutex m_PublishMutex;
    std::shared_ptr<const TerrainReadbackSnapshot> m_PublishedSnapshot;
    std::atomic<uint64> m_PublishedGeneration{ 0u };

    mutable std::atomic<uint64> m_EvictedRequestCount{ 0u };
    mutable std::atomic<uint64> m_CompletedRequestCount{ 0u };
    mutable std::atomic<uint64> m_RejectedRequestCount{ 0u };
    mutable std::atomic<uint64> m_StaleDroppedCount{ 0u };
    mutable std::atomic<uint64> m_TotalQueries{ 0u };
    mutable std::atomic<uint64> m_HitQueries{ 0u };
    mutable std::atomic<uint64> m_MissQueries{ 0u };
    mutable std::atomic<uint64> m_NonFiniteQueries{ 0u };
};

} // namespace GameEngine::TerrainECS
