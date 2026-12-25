// Clean-room late-join spectator streaming protocol with reliable baseline
// snapshot handshake, input withholding until baseline ACK, and a hysteretic
// delay buffer for smooth playback pacing.

#pragma once

#include "Types/Types.h"

#include <deque>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

enum class SpectatorState : uint8
{
    Idle = 0u,
    AwaitingBaselineAck = 1u,
    Streaming = 2u,
    Disconnected = 3u,
};

enum class SpectatorCatchUpRecommendation : uint8
{
    Hold = 0u,
    Normal = 1u,
    SpeedUp = 2u,
    ResyncBaseline = 3u,
};

struct SpectatorStreamConfig
{
    uint32 TargetDelayTicks = 6u;
    uint32 LowWatermarkTicks = 3u;
    uint32 HighWatermarkTicks = 12u;
    uint32 ResyncBacklogTicks = 60u;
    uint32 MaxBufferedInputTicks = 256u;
    float64 BaselineResendIntervalSec = 0.5;
    float32 SpeedUpPlaybackScale = 1.25f;
};

struct SpectatorBaselinePacket
{
    uint32 BaselineTick = 0u;
    uint64 StateChecksum = 0u;
    std::vector<uint8> SnapshotBlob;
};

struct SpectatorInputPacket
{
    uint32 Tick = 0u;
    std::vector<uint8> Payload;
};

struct SpectatorBufferReport
{
    uint32 BacklogTicks = 0u;
    SpectatorCatchUpRecommendation Recommendation = SpectatorCatchUpRecommendation::Hold;
    float32 RecommendedPlaybackScale = 0.0f;
    bool IsInHysteresisBand = false;
};

/// Host/relay side state machine delivering one confirmed baseline snapshot before
/// releasing any queued confirmed inputs to a late-joining spectator.
class SpectatorStreamSender
{
  public:
    explicit SpectatorStreamSender(const SpectatorStreamConfig& config = {});

    void Reset();

    /// Begins a late-join session at `baselineTick`. Inputs are withheld until ACKed.
    bool BeginLateJoin(uint32 baselineTick,
                       uint64 stateChecksum,
                       std::span<const uint8> snapshotBlob,
                       float64 nowSec);

    /// Returns true and fills `outPacket` when the baseline snapshot should be sent or resent.
    bool PollBaselinePacket(SpectatorBaselinePacket& outPacket, float64 nowSec);

    /// Confirms receipt of the baseline snapshot; unlocks input streaming from `baselineTick`.
    bool AcknowledgeBaseline(uint32 ackTick);

    /// Enqueues a confirmed tick input. Inputs prior to `baselineTick` are ignored.
    /// Inputs submitted while awaiting baseline ACK are staged (not released until ACK).
    bool PushConfirmedInput(uint32 tick, std::span<const uint8> payload);

    /// Releases the next queued input packet ONLY after baseline ACK has been received.
    bool PollInputPacket(SpectatorInputPacket& outPacket);

    void Disconnect();

    SpectatorState GetState() const { return m_State; }
    uint32 GetBaselineTick() const { return m_BaselineTick; }
    uint32 GetBaselineSendCount() const { return m_BaselineSendCount; }
    uint32 GetPendingInputCount() const { return static_cast<uint32>(m_PendingInputs.size()); }
    bool NeedsResync() const { return m_NeedsResync; }
    bool HasPendingBaseline() const { return m_State == SpectatorState::AwaitingBaselineAck; }

  private:
    SpectatorStreamConfig m_Config{};
    SpectatorState m_State = SpectatorState::Idle;
    SpectatorBaselinePacket m_Baseline{};
    uint32 m_BaselineTick = 0u;
    uint32 m_BaselineSendCount = 0u;
    bool m_BaselineSentOnce = false;
    float64 m_LastBaselineSendSec = 0.0;
    bool m_NeedsResync = false;
    std::deque<SpectatorInputPacket> m_PendingInputs;
};

/// Spectator-side receiver storing the baseline snapshot and managing a hysteretic
/// input delay buffer with backlog depth and catch-up recommendations.
class SpectatorStreamReceiver
{
  public:
    explicit SpectatorStreamReceiver(const SpectatorStreamConfig& config = {});

    void Reset();

    /// Accepts a baseline snapshot packet and outputs the ACK tick to send back to the host.
    bool ReceiveBaseline(const SpectatorBaselinePacket& packet, uint32& outAckTick);

    /// Buffers an incoming confirmed input packet if synced and within the buffer limit.
    bool PushInput(const SpectatorInputPacket& packet);

    /// Updates and returns the hysteretic delay-buffer report.
    SpectatorBufferReport UpdateBufferReport();

    /// Returns the last evaluated buffer report without mutating hysteresis state.
    SpectatorBufferReport EvaluateBufferReport() const;

    /// Pops the next sequential input packet when available.
    bool PopNextInput(SpectatorInputPacket& outPacket);

    SpectatorState GetState() const { return m_State; }
    uint32 GetBacklogDepth() const { return static_cast<uint32>(m_InputQueue.size()); }
    uint32 GetNextExpectedTick() const { return m_NextExpectedTick; }
    uint32 GetLastBaselineTick() const { return m_LastBaselineTick; }
    uint64 GetLastBaselineChecksum() const { return m_LastBaselineChecksum; }
    std::span<const uint8> GetLastBaselineBlob() const { return m_LastBaselineBlob; }
    SpectatorCatchUpRecommendation GetCurrentRecommendation() const { return m_CurrentRecommendation; }

  private:
    SpectatorCatchUpRecommendation ComputeRecommendation(uint32 backlog,
                                                         SpectatorCatchUpRecommendation previous,
                                                         bool& outInHysteresisBand) const;
    float32 PlaybackScaleFor(SpectatorCatchUpRecommendation recommendation) const;

    SpectatorStreamConfig m_Config{};
    SpectatorState m_State = SpectatorState::Idle;
    uint32 m_LastBaselineTick = 0u;
    uint64 m_LastBaselineChecksum = 0u;
    std::vector<uint8> m_LastBaselineBlob;
    uint32 m_NextExpectedTick = 0u;
    SpectatorCatchUpRecommendation m_CurrentRecommendation = SpectatorCatchUpRecommendation::Hold;
    std::deque<SpectatorInputPacket> m_InputQueue;
};

} // namespace GameEngine::Networking
