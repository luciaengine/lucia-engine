// Clean-room rewindable replay recorder and scrubber combining sparse
// optionally compressed state checkpoints, full per-tick input history, and a
// bounded LRU cache of intermediate checkpoints for fast reverse scrubbing.

#pragma once

#include "Types/Types.h"

#include <deque>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

/// Deterministic simulation interface used by RewindableReplay during seeking and capture.
class IReplaySimulation
{
  public:
    virtual ~IReplaySimulation() = default;

    /// Captures state at `tick` (prior to advancing tick `tick`) into `outBlob`.
    virtual bool SaveState(uint32 tick, std::vector<uint8>& outBlob) = 0;

    /// Restores state at `tick` from `blob`.
    virtual bool LoadState(uint32 tick, std::span<const uint8> blob) = 0;

    /// Advances the simulation deterministically by one tick using `inputPayload`.
    virtual void AdvanceFrame(uint32 tick, std::span<const uint8> inputPayload) = 0;

    /// Computes a deterministic checksum for the current world state at `tick`.
    virtual uint64 ComputeChecksum(uint32 tick) const = 0;
};

struct RewindableReplayConfig
{
    uint32 CheckpointIntervalTicks = 30u;
    /// 0 retains all recorded ticks; > 0 rolls oldest ticks/checkpoints off.
    uint32 MaxRetainedTicks = 3600u;
    /// Upper bound on cached intermediate checkpoints kept for fast reverse scrubbing.
    uint32 MaxCachedCheckpoints = 16u;
    /// Enables lightweight deterministic byte-RLE compression on stored checkpoints.
    bool CompressCheckpoints = true;
};

struct ReplaySeekResult
{
    bool Succeeded = false;
    uint32 TargetTick = 0u;
    uint32 RestoredCheckpointTick = 0u;
    uint32 ResimulatedTicks = 0u;
    bool UsedCachedCheckpoint = false;
    uint64 StateChecksum = 0u;
};

struct ReplayStats
{
    uint32 EarliestTick = 0u;
    uint32 LatestTick = 0u;
    uint32 CurrentTick = 0u;
    uint32 RecordedInputCount = 0u;
    uint32 BaseCheckpointCount = 0u;
    uint32 CachedCheckpointCount = 0u;
    uint64 TotalStoredCheckpointBytes = 0u;
    uint64 TotalRawCheckpointBytes = 0u;
};

/// Records sparse state checkpoints plus every per-tick input frame, supporting
/// deterministic seeking forward and backward to any retained tick.
class RewindableReplay
{
  public:
    explicit RewindableReplay(const RewindableReplayConfig& config = {});

    void Reset();

    /// Initializes the replay stream with the starting state snapshot at `startTick`.
    bool RecordInitialState(uint32 startTick, std::span<const uint8> stateBlob);

    /// Records the input payload for `tick` (must equal the current tail tick).
    /// Advances `LatestTick` to `tick + 1`.
    bool RecordTickInput(uint32 tick, std::span<const uint8> inputPayload);

    /// Explicitly stores a base checkpoint at `tick`.
    bool RecordCheckpoint(uint32 tick, std::span<const uint8> stateBlob);

    /// Convenience helper: records input for `tick`, advances `sim`, and saves a
    /// sparse checkpoint automatically when `(tick + 1)` lands on the interval boundary.
    bool CaptureStep(uint32 tick, std::span<const uint8> inputPayload, IReplaySimulation& sim);

    /// Seeks `sim` to any retained tick in `[EarliestTick, LatestTick]`.
    bool SeekToTick(uint32 targetTick,
                    IReplaySimulation& sim,
                    ReplaySeekResult* outResult = nullptr);

    /// Deterministic PackBits-style byte-RLE encoder (falls back to raw if not smaller).
    static void CompressCheckpoint(std::span<const uint8> raw, std::vector<uint8>& outEncoded);

    /// Decodes a checkpoint previously encoded by `CompressCheckpoint`.
    static bool DecompressCheckpoint(std::span<const uint8> encoded,
                                     std::vector<uint8>& outRaw);

    bool HasRecording() const { return m_HasInitialState; }
    uint32 GetEarliestTick() const { return m_EarliestTick; }
    uint32 GetLatestTick() const { return m_LatestTick; }
    uint32 GetCurrentTick() const { return m_CurrentTick; }
    ReplayStats GetStats() const;

  private:
    struct StoredCheckpoint
    {
        uint32 Tick = 0u;
        uint32 RawSize = 0u;
        std::vector<uint8> EncodedData;
        uint64 LastUsedStamp = 0u;
    };

    struct RecordedInput
    {
        uint32 Tick = 0u;
        std::vector<uint8> Payload;
    };

    StoredCheckpoint MakeCheckpoint(uint32 tick, std::span<const uint8> rawBlob);
    void UpsertBaseCheckpoint(uint32 tick, std::span<const uint8> rawBlob);
    void UpsertCachedCheckpoint(uint32 tick, std::span<const uint8> rawBlob);
    const StoredCheckpoint* FindBestCheckpoint(uint32 targetTick, bool& outIsCached);
    const RecordedInput* FindInput(uint32 tick) const;
    void EnforceRetentionWindow();
    void TouchCacheEntry(StoredCheckpoint& entry);
    void EvictCacheIfNeeded();

    RewindableReplayConfig m_Config{};
    bool m_HasInitialState = false;
    uint32 m_EarliestTick = 0u;
    uint32 m_LatestTick = 0u;
    uint32 m_CurrentTick = 0u;
    uint64 m_UseCounter = 0u;

    std::deque<RecordedInput> m_Inputs;
    std::vector<StoredCheckpoint> m_BaseCheckpoints;
    std::vector<StoredCheckpoint> m_CachedCheckpoints;
};

} // namespace GameEngine::Networking
