#pragma once

#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Networking
{

/// Distance-tiered update cadence for entities inside a peer's interest radius.
struct ReplicationFrequencyTier
{
    /// Upper bound in meters for this tier (inclusive).
    float32 MaxDistance = 50.0f;
    /// Minimum tick interval between sends (1 = every tick, 2 = every other tick, ...).
    uint32 TickInterval = 1u;
    /// Multiplier applied to an entity's base priority accumulation per tick.
    float32 PriorityMultiplier = 1.0f;
};

struct ReplicationGraphConfig
{
    float32 CellSizeMeters = 50.0f;
    float32 DefaultInterestRadius = 150.0f;
    bool EnableDistanceTiers = true;
    /// Distance tiers sorted ascending by MaxDistance. Empty installs default 25m/75m/radius tiers when EnableDistanceTiers is true.
    std::vector<ReplicationFrequencyTier> Tiers;
};

struct ReplicationEntityNode
{
    uint64 NetId = 0ull;
    Mathematics::WorldPosition Position{};
    bool AlwaysRelevant = false;
    /// Base priority weight (0..255). Higher values accumulate bandwidth priority faster.
    uint8 Priority = 128u;
};

struct ReplicationCandidate
{
    uint64 NetId = 0ull;
    float32 Distance = 0.0f;
    float32 AccumulatedPriority = 0.0f;
    uint32 TickInterval = 1u;
    bool AlwaysRelevant = false;
    bool DueForUpdate = true;
};

struct ReplicationQueryResult
{
    /// Candidates inside the peer's interest radius (plus AlwaysRelevant), ordered descending by
    /// accumulated priority (tie-broken by ascending NetId).
    std::vector<ReplicationCandidate> Candidates;
    /// Number of entities examined during the spatial cell query (for diagnostics/tests).
    uint32 SpatialCellsVisited = 0u;
    uint32 EntitiesScanned = 0u;
};

/// Cell-based 3D spatial hash grid replication graph with distance-tiered update frequency
/// and per-peer starvation-free priority bandwidth accumulation.
class ReplicationGraph
{
  public:
    explicit ReplicationGraph(const ReplicationGraphConfig& config = {});

    void Configure(const ReplicationGraphConfig& config);
    void Clear();

    void UpsertEntity(const ReplicationEntityNode& node);
    bool RemoveEntity(uint64 netId);
    size_t EntityCount() const { return m_Entities.size(); }

    void RemovePeer(uint32 peerId);
    void RemovePeerEntity(uint32 peerId, uint64 netId);

    /// Updates the peer's spatial interest origin (64-bit world precision).
    void SetPeerOrigin(uint32 peerId, const Mathematics::WorldPosition& origin);
    void ClearPeerOrigin(uint32 peerId);
    bool GetPeerOrigin(uint32 peerId, Mathematics::WorldPosition& outOrigin) const;

    /// Gathers relevant entities for `peerId` at `currentTick`, updating starvation accumulators
    /// for all due entities. Entities actually serialized should be marked via MarkEntitySent().
    void QueryRelevantForPeer(uint32 peerId,
                              uint32 currentTick,
                              float32 interestRadiusOverride,
                              ReplicationQueryResult& outResult);

    /// Resets the peer's accumulated priority for `netId` and records `sentTick` after transmission.
    void MarkEntitySent(uint32 peerId, uint64 netId, uint32 sentTick);

    /// Returns the currently accumulated priority for `(peerId, netId)` (0 if unknown).
    float32 GetAccumulatedPriority(uint32 peerId, uint64 netId) const;

    /// Checks whether a single entity is within `interestRadius` of `peerId`'s origin (or AlwaysRelevant).
    bool IsEntityInRangeForPeer(uint32 peerId, uint64 netId, float32 interestRadiusOverride) const;

    /// Selects a prefix of due candidates from `candidates` fitting inside `byteBudget` bytes.
    /// When `byteBudget == 0`, all due candidates are accepted. Always admits at least the highest-priority
    /// due candidate so oversized entities never permanently deadlock.
    static std::vector<uint64> SelectWithinBudget(
        const std::vector<ReplicationCandidate>& candidates,
        const std::vector<uint32>& estimatedBytes,
        uint32 byteBudget);

    const ReplicationGraphConfig& Config() const { return m_Config; }

  private:
    struct CellKey
    {
        int64 X = 0;
        int64 Y = 0;
        int64 Z = 0;
        bool operator==(const CellKey&) const = default;
    };

    struct CellKeyHash
    {
        size_t operator()(const CellKey& key) const noexcept;
    };

    struct StoredEntity
    {
        ReplicationEntityNode Node{};
        CellKey Cell{};
        bool InSpatialGrid = false;
    };

    struct PeerEntityState
    {
        float32 AccumulatedPriority = 0.0f;
        uint32 LastSentTick = 0u;
        uint32 LastTouchedTick = 0u;
        bool HasBeenSent = false;
        bool HasBeenTouched = false;
    };

    struct PeerData
    {
        Mathematics::WorldPosition Origin{};
        bool HasOrigin = false;
        FastHashMap<uint64, PeerEntityState> EntityStates;
    };

    CellKey ComputeCell(const Mathematics::WorldPosition& position) const;
    void InsertIntoCell(const CellKey& cell, uint64 netId);
    void EraseFromCell(const CellKey& cell, uint64 netId);
    const ReplicationFrequencyTier& ResolveTier(float32 distance,
                                                float32 activeRadius,
                                                bool alwaysRelevant) const;
    void NormalizeTiers();

    ReplicationGraphConfig m_Config{};
    float64 m_InvCellSize = 1.0 / 50.0;
    FastHashMap<uint64, StoredEntity> m_Entities;
    FastHashMap<CellKey, std::vector<uint64>, CellKeyHash> m_Cells;
    std::vector<uint64> m_AlwaysRelevantIds;
    FastHashMap<uint32, PeerData> m_Peers;
};

} // namespace GameEngine::Networking
