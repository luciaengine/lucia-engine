// Clean-room rollback netcode session with fixed prediction window, automatic
// misprediction rollback-resimulate, frame-advantage pacing, and XOR-folded
// per-component desync checksum tracking.
// Architecture inspired by GGPO, Backroll, and GGRS (MIT License).

#pragma once

#include "Types/Types.h"

#include <array>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr uint32 kDefaultMaxPredictionFrames = 8u;
inline constexpr uint32 kMaxRollbackPeers = 16u;
inline constexpr uint32 kMaxRollbackInputBytes = 64u;
inline constexpr uint32 kMaxRecommendedWaitFrames = 4u;

/// Fixed-capacity inline input payload to keep rollback ring buffers free of heap churn.
struct RollbackInputData
{
    uint8 Size = 0u;
    std::array<uint8, kMaxRollbackInputBytes> Bytes{};

    bool SetBytes(std::span<const uint8> data);
    std::span<const uint8> View() const { return std::span<const uint8>(Bytes.data(), Size); }
    void Clear();

    static RollbackInputData FromUint64(uint64 value);
    uint64 ToUint64() const;

    bool operator==(const RollbackInputData& other) const;
    bool operator!=(const RollbackInputData& other) const { return !(*this == other); }
};

/// Input sample passed to simulation AdvanceFrame for one peer.
struct RollbackPeerInput
{
    uint32 PeerId = 0u;
    bool IsConfirmed = false;
    RollbackInputData Data{};
};

/// Per-component checksum entry used for order-independent XOR-folded desync detection.
struct ComponentChecksum
{
    uint32 ComponentId = 0u;
    uint64 Checksum = 0u;
};

/// Outcome of comparing a local tick checksum against a remote peer's checksum.
enum class DesyncStatus : uint8
{
    Match = 0u,
    Pending = 1u,
    Mismatch = 2u,
    OutOfWindow = 3u,
};

struct DesyncCheckResult
{
    DesyncStatus Status = DesyncStatus::Pending;
    uint32 Tick = 0u;
    uint32 PeerId = 0u;
    uint64 LocalChecksum = 0u;
    uint64 RemoteChecksum = 0u;
    uint64 XorDiff = 0u;
    bool HasFirstDivergentTick = false;
    uint32 FirstDivergentTick = 0u;
};

enum class RollbackStepStatus : uint8
{
    Advanced = 0u,
    NotInitialized = 1u,
    PredictionLimitReached = 2u,
    RollbackWindowExceeded = 3u,
    StateSaveFailed = 4u,
    StateLoadFailed = 5u,
};

struct RollbackConfig
{
    std::vector<uint32> PeerIds{0u, 1u};
    uint32 LocalPeerId = 0u;
    uint32 MaxPredictionFrames = kDefaultMaxPredictionFrames;
    uint32 InputDelayFrames = 0u;
    /// 0 automatically sizes to MaxPredictionFrames + 2.
    uint32 StateBufferCapacity = 0u;
    /// 0 automatically sizes to max(64, MaxPredictionFrames * 4).
    uint32 InputRingCapacity = 0u;
    uint32 ChecksumHistoryFrames = 128u;
    uint32 FrameAdvantageWindow = 16u;
    /// Initial byte capacity reserved per pre-allocated state snapshot slot.
    uint32 ReserveStateBytes = 256u;
};

struct RollbackStats
{
    uint32 CurrentTick = 0u;
    uint32 ConfirmedFrontier = 0u;
    uint32 PredictedFramesInFlight = 0u;
    uint32 RollbackCount = 0u;
    uint32 LastRollbackDepth = 0u;
    uint32 MaxRollbackDepth = 0u;
    uint64 TotalResimulatedFrames = 0u;
    int32 FrameAdvantage = 0;
    int32 RecommendedWaitFrames = 0;
    bool HasDesync = false;
    uint32 FirstDivergentTick = 0u;
};

/// Game-implemented state persistence, deterministic stepping, and checksum hooks.
class IRollbackCallbacks
{
  public:
    virtual ~IRollbackCallbacks() = default;

    /// Serializes the world state at `tick` (prior to advancing tick `tick`) into `outBlob`.
    /// `outBlob` is pre-cleared and reused across ticks to avoid steady-state allocations.
    virtual bool SaveState(uint32 tick, std::vector<uint8>& outBlob) = 0;

    /// Restores the world state at `tick` from a previously saved `blob`.
    virtual bool LoadState(uint32 tick, std::span<const uint8> blob) = 0;

    /// Advances the simulation deterministically by one tick using one input per peer.
    virtual void AdvanceFrame(uint32 tick, std::span<const RollbackPeerInput> inputs) = 0;

    /// Computes a deterministic state checksum for the current world state at `tick`.
    virtual uint64 ComputeChecksum(uint32 tick) const = 0;
};

/// Manages fixed-window rollback execution, input prediction, frame-advantage pacing,
/// and per-component XOR-folded desync verification across peers.
class RollbackSession
{
  public:
    RollbackSession() = default;

    bool Initialize(const RollbackConfig& config, IRollbackCallbacks* callbacks);
    void Reset();

    /// Records the local peer's confirmed input. Applies `InputDelayFrames` offset.
    bool SetLocalInput(uint32 tick, const RollbackInputData& input);

    /// Records a remote peer's confirmed input for exact simulation tick `tick`.
    /// Marks a pending rollback if `tick` was already simulated with a differing prediction.
    bool SubmitRemoteInput(uint32 peerId, uint32 tick, const RollbackInputData& input);

    /// Records the latest simulation tick reported by a remote peer for pacing calculations.
    bool RecordRemoteFrame(uint32 peerId, uint32 remoteTick);

    /// Executes any pending misprediction rollback/resimulation, then advances one tick.
    RollbackStepStatus AdvanceLocalFrame();

    /// Executes only any pending rollback/resimulation without advancing past `CurrentTick`.
    RollbackStepStatus ResolvePendingRollback();

    /// Returns smoothed frame advantage (positive means local peer is ahead).
    int32 GetFrameAdvantage() const { return m_SmoothedFrameAdvantage; }

    /// Returns recommended stall frames (0 when balanced or behind) to keep prediction bounded.
    int32 GetRecommendedWaitFrames() const;

    /// Stores a remote peer checksum for `tick` and checks against the local checksum.
    DesyncCheckResult CheckPeerChecksum(uint32 peerId, uint32 tick, uint64 remoteChecksum);

    /// Retrieves a stored local checksum for `tick` if still inside the checksum ring.
    bool TryGetLocalChecksum(uint32 tick, uint64& outChecksum) const;

    /// Order-independent XOR-fold combining a component identifier and its checksum.
    static uint64 FoldComponentChecksum(uint64 accumulator, uint32 componentId, uint64 value);

    /// Folds a span of component checksums into one order-independent 64-bit checksum.
    static uint64 FoldComponentChecksums(std::span<const ComponentChecksum> components);

    bool IsInitialized() const { return m_Initialized; }
    uint32 GetCurrentTick() const { return m_CurrentTick; }
    uint32 GetConfirmedFrontier() const { return m_ConfirmedFrontier; }
    uint32 GetMaxPredictionFrames() const { return m_Config.MaxPredictionFrames; }
    uint32 GetPeerCount() const { return m_PeerCount; }
    bool HasPendingRollback() const { return m_HasPendingRollback; }
    uint32 GetPendingRollbackTick() const { return m_PendingRollbackTick; }
    bool HasDesync() const { return m_HasFirstDivergentTick; }
    uint32 GetFirstDivergentTick() const { return m_FirstDivergentTick; }
    RollbackStats GetStats() const;

  private:
    struct StateSlot
    {
        uint32 Tick = 0u;
        bool Valid = false;
        std::vector<uint8> Blob;
    };

    struct InputSlot
    {
        uint32 Tick = 0u;
        bool HasConfirmed = false;
        bool WasSimulated = false;
        RollbackInputData ConfirmedInput{};
        RollbackInputData SimulatedInput{};
    };

    struct ChecksumSlot
    {
        uint32 Tick = 0u;
        bool LocalValid = false;
        uint64 LocalChecksum = 0u;
        uint32 RemoteValidMask = 0u;
        std::array<uint64, kMaxRollbackPeers> RemoteChecksums{};
    };

    struct PeerMeta
    {
        uint32 PeerId = 0u;
        uint32 LatestConfirmedTick = 0u;
        bool HasAnyConfirmed = false;
        RollbackInputData LatestConfirmedInput{};
        uint32 LatestReportedFrame = 0u;
        bool HasReportedFrame = false;
    };

    int32 FindPeerIndex(uint32 peerId) const;
    InputSlot& GetInputSlot(uint32 peerIndex, uint32 tick);
    const InputSlot& GetInputSlot(uint32 peerIndex, uint32 tick) const;
    StateSlot& GetStateSlot(uint32 tick);
    const StateSlot& GetStateSlot(uint32 tick) const;
    ChecksumSlot& GetChecksumSlot(uint32 tick);
    const ChecksumSlot& GetChecksumSlot(uint32 tick) const;

    void ClearInputSlotForTick(uint32 tick);
    void RecordLocalChecksum(uint32 tick, uint64 checksum);
    bool GatherInputsForTick(uint32 tick);
    void AdvanceConfirmedFrontier();
    void UpdateFrameAdvantage();
    RollbackStepStatus ExecuteRollbackTo(uint32 rollbackTick);

    RollbackConfig m_Config{};
    IRollbackCallbacks* m_Callbacks = nullptr;
    bool m_Initialized = false;

    uint32 m_PeerCount = 0u;
    uint32 m_LocalPeerIndex = 0u;
    uint32 m_StateCapacity = 0u;
    uint32 m_InputCapacity = 0u;
    uint32 m_ChecksumCapacity = 0u;

    uint32 m_CurrentTick = 0u;
    uint32 m_ConfirmedFrontier = 0u;

    bool m_HasPendingRollback = false;
    uint32 m_PendingRollbackTick = 0u;

    uint32 m_RollbackCount = 0u;
    uint32 m_LastRollbackDepth = 0u;
    uint32 m_MaxRollbackDepth = 0u;
    uint64 m_TotalResimulatedFrames = 0u;

    bool m_HasFirstDivergentTick = false;
    uint32 m_FirstDivergentTick = 0u;

    int32 m_SmoothedFrameAdvantage = 0;
    uint32 m_AdvantageWriteIndex = 0u;
    uint32 m_AdvantageCount = 0u;
    std::vector<int32> m_AdvantageHistory;

    std::vector<PeerMeta> m_Peers;
    std::vector<StateSlot> m_StateSlots;
    std::vector<InputSlot> m_InputSlots;
    std::vector<ChecksumSlot> m_ChecksumSlots;
    std::vector<RollbackPeerInput> m_ScratchInputs;
};

} // namespace GameEngine::Networking
