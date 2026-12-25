// Clean-room deterministic lockstep tick barrier with configurable input delay,
// stall detection, and per-peer timeout monitoring.

#pragma once

#include "Types/Types.h"

#include <array>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr uint32 kMaxLockstepInputBytes = 64u;
inline constexpr uint32 kDefaultLockstepBufferCapacity = 64u;

/// Fixed-capacity input payload for deterministic lockstep turns.
struct LockstepInputData
{
    uint8 Size = 0u;
    std::array<uint8, kMaxLockstepInputBytes> Bytes{};

    bool SetBytes(std::span<const uint8> data);
    std::span<const uint8> View() const { return std::span<const uint8>(Bytes.data(), Size); }
    void Clear();

    static LockstepInputData FromUint64(uint64 value);
    uint64 ToUint64() const;

    bool operator==(const LockstepInputData& other) const;
    bool operator!=(const LockstepInputData& other) const { return !(*this == other); }
};

struct LockstepPeerInput
{
    uint32 PeerId = 0u;
    LockstepInputData Data{};
};

enum class LockstepPeerState : uint8
{
    Active = 0u,
    Stalled = 1u,
    TimedOut = 2u,
    Disconnected = 3u,
};

struct LockstepPeerStatus
{
    uint32 PeerId = 0u;
    LockstepPeerState State = LockstepPeerState::Active;
    bool HasCurrentTickInput = false;
    bool HasSubmittedAny = false;
    uint32 LastSubmittedTick = 0u;
    float64 SecondsSinceLastActivity = 0.0;
};

struct LockstepConfig
{
    std::vector<uint32> PeerIds{0u, 1u};
    uint32 InputDelayTicks = 2u;
    uint32 BufferCapacity = kDefaultLockstepBufferCapacity;
    float64 StallThresholdSec = 0.25;
    float64 PeerTimeoutSec = 5.0;
    /// When true, pre-populates ticks [0, InputDelayTicks) with empty inputs for all peers.
    bool SeedInitialDelayTicks = true;
};

/// Collects deterministic inputs from every active peer before releasing each tick.
class LockstepDriver
{
  public:
    LockstepDriver() = default;

    bool Initialize(const LockstepConfig& config, float64 startTimeSec = 0.0);
    void Reset(float64 startTimeSec = 0.0);

    /// Submits a local peer's input sampled at `localTick`; schedules it at `localTick + InputDelayTicks`.
    bool SubmitLocalInput(uint32 peerId,
                          uint32 localTick,
                          const LockstepInputData& input,
                          float64 nowSec);

    /// Submits a peer's input for an exact target simulation tick.
    bool SubmitInputForTick(uint32 peerId,
                            uint32 targetTick,
                            const LockstepInputData& input,
                            float64 nowSec);

    /// Records peer liveness without delivering an input payload.
    bool RecordHeartbeat(uint32 peerId, float64 nowSec);

    /// Marks a peer disconnected so it no longer blocks the barrier (or re-activates it).
    bool SetPeerDisconnected(uint32 peerId, bool disconnected, float64 nowSec);

    /// Returns true when every active peer has provided input for the current tick.
    bool CanAdvanceTick() const;

    /// Releases the current tick's inputs in deterministic peer order and advances the barrier.
    bool TryConsumeTick(std::vector<LockstepPeerInput>& outInputs, uint32& outTick, float64 nowSec);

    /// Updates stall and per-peer timeout state based on current monotonic time.
    void UpdateTimers(float64 nowSec);

    bool IsInitialized() const { return m_Initialized; }
    bool IsStalled() const { return m_IsStalled; }
    uint32 GetCurrentTick() const { return m_CurrentTick; }
    uint32 GetInputDelayTicks() const { return m_Config.InputDelayTicks; }
    uint32 GetPeerCount() const { return m_PeerCount; }
    uint32 GetActivePeerCount() const;
    uint32 GetTotalStallCount() const { return m_TotalStallCount; }
    float64 GetCurrentWaitDurationSec(float64 nowSec) const;

    std::vector<uint32> GetMissingPeersForCurrentTick() const;
    std::vector<uint32> GetTimedOutPeers() const;
    LockstepPeerStatus GetPeerStatus(uint32 peerId, float64 nowSec) const;

  private:
    struct InputSlot
    {
        uint32 Tick = 0u;
        bool Valid = false;
        LockstepInputData Input{};
    };

    struct PeerMeta
    {
        uint32 PeerId = 0u;
        bool Disconnected = false;
        bool TimedOut = false;
        bool HasSubmittedAny = false;
        uint32 LastSubmittedTick = 0u;
        float64 LastActivitySec = 0.0;
    };

    int32 FindPeerIndex(uint32 peerId) const;
    InputSlot& GetInputSlot(uint32 peerIndex, uint32 tick);
    const InputSlot& GetInputSlot(uint32 peerIndex, uint32 tick) const;
    void SeedDelayTicks();

    LockstepConfig m_Config{};
    bool m_Initialized = false;
    uint32 m_PeerCount = 0u;
    uint32 m_BufferCapacity = 0u;
    uint32 m_CurrentTick = 0u;

    float64 m_BarrierStartSec = 0.0;
    bool m_IsStalled = false;
    bool m_CountedCurrentStall = false;
    uint32 m_TotalStallCount = 0u;

    std::vector<PeerMeta> m_Peers;
    std::vector<InputSlot> m_InputSlots;
};

} // namespace GameEngine::Networking
