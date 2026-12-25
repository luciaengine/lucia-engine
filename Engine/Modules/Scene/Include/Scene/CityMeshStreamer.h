#pragma once

// Clean-room C++20 implementation of frame-time-budgeted dirty chunk mesh streaming.
// Design reference (concept only, no third-party code copied):
//   https://blueprintbin.com/city-mesh-streaming

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"
#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

namespace GameEngine::Scene
{

/// Integer 2D chunk coordinate on the horizontal (X, Z) streaming grid.
struct CityChunkCoord
{
    int32 X = 0;
    int32 Z = 0;

    bool operator==(const CityChunkCoord& other) const = default;
};

struct CityChunkCoordHash
{
    size_t operator()(const CityChunkCoord& coord) const noexcept
    {
        uint64 h = Hashing::kFnv1a64OffsetBasis;
        h = Hashing::Fnv1a64Value(h, coord.X);
        h = Hashing::Fnv1a64Value(h, coord.Z);
        return static_cast<size_t>(h);
    }
};

/// Bitmask describing which content layers of a city chunk changed since its last rebuild.
enum class CityChunkDirtyFlags : uint32
{
    None      = 0u,
    Terrain   = 1u << 0,
    Buildings = 1u << 1,
    Roads     = 1u << 2,
    Props     = 1u << 3,
    Foliage   = 1u << 4,
    Lighting  = 1u << 5,
    Collision = 1u << 6,
    All       = 0x7Fu,
};

constexpr CityChunkDirtyFlags operator|(CityChunkDirtyFlags lhs, CityChunkDirtyFlags rhs)
{
    return static_cast<CityChunkDirtyFlags>(static_cast<uint32>(lhs) | static_cast<uint32>(rhs));
}

constexpr CityChunkDirtyFlags operator&(CityChunkDirtyFlags lhs, CityChunkDirtyFlags rhs)
{
    return static_cast<CityChunkDirtyFlags>(static_cast<uint32>(lhs) & static_cast<uint32>(rhs));
}

constexpr CityChunkDirtyFlags& operator|=(CityChunkDirtyFlags& lhs, CityChunkDirtyFlags rhs)
{
    lhs = lhs | rhs;
    return lhs;
}

constexpr bool HasCityChunkDirtyFlag(CityChunkDirtyFlags value, CityChunkDirtyFlags flag)
{
    return (static_cast<uint32>(value) & static_cast<uint32>(flag)) != 0u;
}

/// Camera and optional view-frustum inputs used for chunk priority scoring.
struct CityMeshViewState
{
    Mathematics::Vector3 CameraPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 CameraForward{0.0f, 0.0f, 1.0f};
    // Optional inward-facing planes (dot(normal, p) + d >= 0 is inside).
    std::span<const Mathematics::Plane> FrustumPlanes{};
    bool HasFrustum = false;
};

/// Tuning parameters for chunk bounds, priority scoring, aging, and adaptive cost budgeting.
struct CityMeshStreamerConfig
{
    float ChunkSizeMeters = 64.0f;
    float ChunkMinY = -32.0f;
    float ChunkMaxY = 128.0f;
    float DistanceWeight = 1.0f;
    float DistanceFalloffMeters = 256.0f;
    float FrustumBoost = 2.0f;
    float AgeWeightPerFrame = 0.08f;
    float MaxAgeBoost = 6.0f;
    uint64 StarvationAgeFrames = 60u;
    float UrgentBoost = 100.0f;
    double InitialEstimatedChunkMs = 1.0;
    double CostEmaAlpha = 0.25;
    double CostSafetyFactor = 1.0;
    double MaxSingleChunkMsHint = 64.0;
    bool GuaranteeForwardProgress = true;
};

/// Payload passed to the pluggable chunk mesh rebuild callback.
struct CityChunkRebuildRequest
{
    CityChunkCoord Coord{};
    uint64 Revision = 0u;
    CityChunkDirtyFlags DirtyFlags = CityChunkDirtyFlags::None;
    bool Urgent = false;
    bool InFrustum = false;
    uint64 AgeFrames = 0u;
    double RemainingBudgetMs = 0.0;
};

/// Result returned from a single chunk rebuild invocation.
struct CityChunkRebuildResult
{
    bool Success = true;
    // If >= 0.0, charges this exact deterministic duration (ms). If < 0.0, measures steady_clock elapsed time.
    double MeasuredMs = -1.0;
};

using CityChunkRebuildCallback = std::function<CityChunkRebuildResult(const CityChunkRebuildRequest& request)>;

/// Deterministic per-frame telemetry returned by Step().
struct CityMeshStreamTelemetry
{
    size_t PendingChunks = 0u;
    uint32 RebuiltThisFrame = 0u;
    uint64 SkippedStale = 0u;
    double SpentMs = 0.0;
    uint64 MaxAgeFrames = 0u;
    size_t DroppedOrDeferred = 0u;
    uint32 FailedThisFrame = 0u;
    double EstimatedChunkMs = 0.0;
    uint64 FrameIndex = 0u;
};

/// Read-only inspection snapshot for a single tracked chunk.
struct CityChunkStateSnapshot
{
    CityChunkCoord Coord{};
    uint64 LatestRevision = 0u;
    uint64 RebuiltRevision = 0u;
    CityChunkDirtyFlags PendingDirtyFlags = CityChunkDirtyFlags::None;
    uint64 FirstDirtyFrame = 0u;
    uint64 LastDirtyFrame = 0u;
    bool Pending = false;
    bool Urgent = false;
    double LastRebuildMs = 0.0;
};

/// Frame-time-budgeted dirty chunk mesh rebuild queue with revision coalescing,
/// distance/frustum/age/urgency prioritization, and adaptive rebuild cost estimation.
class CityMeshStreamer
{
  public:
    explicit CityMeshStreamer(CityMeshStreamerConfig config = {});

    void SetRebuildCallback(CityChunkRebuildCallback callback);
    void SetConfig(const CityMeshStreamerConfig& config);
    const CityMeshStreamerConfig& GetConfig() const { return m_Config; }

    /// Marks a chunk dirty, OR-coalescing its dirty flags and advancing its revision.
    /// Returns the newly assigned revision number (0 if flags == None).
    uint64 MarkDirty(CityChunkCoord coord,
                     CityChunkDirtyFlags dirtyFlags,
                     bool urgent = false);

    /// Submits an explicit revision update. Revisions older than or equal to the chunk's latest
    /// or rebuilt revision are ignored and counted as SkippedStale on the next Step().
    bool SubmitRevision(CityChunkCoord coord,
                        uint64 revision,
                        CityChunkDirtyFlags dirtyFlags,
                        bool urgent = false);

    /// Cancels any pending rebuild for coord without discarding its revision/cost history.
    bool CancelChunk(CityChunkCoord coord);

    /// Completely removes a chunk record (pending state, revision history, and cost history).
    bool RemoveChunk(CityChunkCoord coord);

    /// Clears all tracked chunks, telemetry counters, and resets frame index to zero.
    void Clear();

    /// Executes dirty chunk rebuilds up to frameBudgetMs using current view prioritization.
    CityMeshStreamTelemetry Step(double frameBudgetMs, const CityMeshViewState& view = {});

    /// Returns the world-space bounding box of the given chunk coordinate.
    Mathematics::AABB ComputeChunkBounds(CityChunkCoord coord) const;

    /// Computes priority score for a chunk given the current view state.
    float ScoreChunk(CityChunkCoord coord,
                     const CityMeshViewState& view,
                     uint64 ageFrames,
                     bool urgent,
                     bool* outInFrustum = nullptr,
                     float* outDistance = nullptr) const;

    bool GetChunkState(CityChunkCoord coord, CityChunkStateSnapshot& outSnapshot) const;
    size_t GetPendingCount() const;
    size_t GetTrackedChunkCount() const { return m_Chunks.size(); }
    uint64 GetCurrentFrame() const { return m_CurrentFrame; }
    uint64 GetTotalRebuilt() const { return m_TotalRebuilt; }
    uint64 GetTotalSkippedStale() const { return m_TotalSkippedStale; }
    uint64 GetTotalCancelled() const { return m_TotalCancelled; }
    double GetEstimatedChunkCostMs() const { return m_GlobalEstimatedMs; }
    double GetEstimatedChunkCostMs(CityChunkCoord coord) const;
    const CityMeshStreamTelemetry& GetLastTelemetry() const { return m_LastTelemetry; }

  private:
    struct ChunkRecord
    {
        CityChunkCoord Coord{};
        uint64 LatestRevision = 0u;
        uint64 RebuiltRevision = 0u;
        CityChunkDirtyFlags PendingDirtyFlags = CityChunkDirtyFlags::None;
        uint64 FirstDirtyFrame = 0u;
        uint64 LastDirtyFrame = 0u;
        uint64 StaleRevisionsSuperseded = 0u;
        bool Pending = false;
        bool Urgent = false;
        double LastRebuildMs = 0.0;
    };

    struct ScoredCandidate
    {
        CityChunkCoord Coord{};
        float Priority = 0.0f;
        float Distance = 0.0f;
        uint64 AgeFrames = 0u;
        bool Urgent = false;
        bool Starving = false;
        bool InFrustum = false;
    };

    bool IsAabbInFrustum(const Mathematics::AABB& bounds, std::span<const Mathematics::Plane> planes) const;
    void UpdateCostEstimate(ChunkRecord& chunk, double measuredMs);

    CityMeshStreamerConfig m_Config{};
    CityChunkRebuildCallback m_RebuildCallback;
    FastHashMap<CityChunkCoord, ChunkRecord, CityChunkCoordHash> m_Chunks;

    uint64 m_CurrentFrame = 0u;
    uint64 m_PendingSkippedStale = 0u;
    uint64 m_TotalRebuilt = 0u;
    uint64 m_TotalSkippedStale = 0u;
    uint64 m_TotalCancelled = 0u;
    double m_GlobalEstimatedMs = 1.0;
    CityMeshStreamTelemetry m_LastTelemetry{};
};

} // namespace GameEngine::Scene
