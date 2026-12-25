#include "Networking/SpectatorStream.h"

#include <algorithm>

namespace GameEngine::Networking
{

// ── SpectatorStreamSender ────────────────────────────────────────────────────

SpectatorStreamSender::SpectatorStreamSender(const SpectatorStreamConfig& config)
    : m_Config(config)
{
}

void SpectatorStreamSender::Reset()
{
    m_State = SpectatorState::Idle;
    m_Baseline = SpectatorBaselinePacket{};
    m_BaselineTick = 0u;
    m_BaselineSendCount = 0u;
    m_BaselineSentOnce = false;
    m_LastBaselineSendSec = 0.0;
    m_NeedsResync = false;
    m_PendingInputs.clear();
}

bool SpectatorStreamSender::BeginLateJoin(uint32 baselineTick,
                                          uint64 stateChecksum,
                                          std::span<const uint8> snapshotBlob,
                                          float64 nowSec)
{
    m_Baseline.BaselineTick = baselineTick;
    m_Baseline.StateChecksum = stateChecksum;
    m_Baseline.SnapshotBlob.assign(snapshotBlob.begin(), snapshotBlob.end());

    m_BaselineTick = baselineTick;
    m_BaselineSendCount = 0u;
    m_BaselineSentOnce = false;
    m_LastBaselineSendSec = nowSec;
    m_NeedsResync = false;
    m_PendingInputs.clear();
    m_State = SpectatorState::AwaitingBaselineAck;
    return true;
}

bool SpectatorStreamSender::PollBaselinePacket(SpectatorBaselinePacket& outPacket, float64 nowSec)
{
    if (m_State != SpectatorState::AwaitingBaselineAck)
    {
        return false;
    }

    const bool shouldResend =
        !m_BaselineSentOnce || (nowSec - m_LastBaselineSendSec >= m_Config.BaselineResendIntervalSec);
    if (!shouldResend)
    {
        return false;
    }

    outPacket = m_Baseline;
    m_BaselineSentOnce = true;
    m_LastBaselineSendSec = nowSec;
    ++m_BaselineSendCount;
    return true;
}

bool SpectatorStreamSender::AcknowledgeBaseline(uint32 ackTick)
{
    if (m_State != SpectatorState::AwaitingBaselineAck)
    {
        return false;
    }
    if (ackTick != m_BaselineTick)
    {
        return false;
    }

    m_State = SpectatorState::Streaming;
    return true;
}

bool SpectatorStreamSender::PushConfirmedInput(uint32 tick, std::span<const uint8> payload)
{
    if (m_State != SpectatorState::AwaitingBaselineAck && m_State != SpectatorState::Streaming)
    {
        return false;
    }

    // Inputs before the baseline tick are already reflected in the baseline snapshot.
    if (tick < m_BaselineTick)
    {
        return true;
    }

    if (!m_PendingInputs.empty() && tick <= m_PendingInputs.back().Tick)
    {
        return tick == m_PendingInputs.back().Tick;
    }

    if (m_PendingInputs.size() >= m_Config.MaxBufferedInputTicks)
    {
        m_NeedsResync = true;
        return false;
    }

    SpectatorInputPacket packet{};
    packet.Tick = tick;
    packet.Payload.assign(payload.begin(), payload.end());
    m_PendingInputs.push_back(std::move(packet));
    return true;
}

bool SpectatorStreamSender::PollInputPacket(SpectatorInputPacket& outPacket)
{
    // Strictly withhold all streamed inputs until the baseline snapshot has been ACKed.
    if (m_State != SpectatorState::Streaming || m_PendingInputs.empty())
    {
        return false;
    }

    outPacket = std::move(m_PendingInputs.front());
    m_PendingInputs.pop_front();
    return true;
}

void SpectatorStreamSender::Disconnect()
{
    m_State = SpectatorState::Disconnected;
    m_PendingInputs.clear();
}

// ── SpectatorStreamReceiver ──────────────────────────────────────────────────

SpectatorStreamReceiver::SpectatorStreamReceiver(const SpectatorStreamConfig& config)
    : m_Config(config)
{
}

void SpectatorStreamReceiver::Reset()
{
    m_State = SpectatorState::Idle;
    m_LastBaselineTick = 0u;
    m_LastBaselineChecksum = 0u;
    m_LastBaselineBlob.clear();
    m_NextExpectedTick = 0u;
    m_CurrentRecommendation = SpectatorCatchUpRecommendation::Hold;
    m_InputQueue.clear();
}

bool SpectatorStreamReceiver::ReceiveBaseline(const SpectatorBaselinePacket& packet, uint32& outAckTick)
{
    m_LastBaselineTick = packet.BaselineTick;
    m_LastBaselineChecksum = packet.StateChecksum;
    m_LastBaselineBlob = packet.SnapshotBlob;
    m_NextExpectedTick = packet.BaselineTick;
    m_InputQueue.clear();
    m_CurrentRecommendation = SpectatorCatchUpRecommendation::Hold;
    m_State = SpectatorState::Streaming;

    outAckTick = packet.BaselineTick;
    return true;
}

bool SpectatorStreamReceiver::PushInput(const SpectatorInputPacket& packet)
{
    if (m_State != SpectatorState::Streaming)
    {
        return false;
    }

    if (packet.Tick < m_NextExpectedTick)
    {
        return true;
    }

    if (!m_InputQueue.empty() && packet.Tick <= m_InputQueue.back().Tick)
    {
        return packet.Tick == m_InputQueue.back().Tick;
    }

    if (m_InputQueue.size() >= m_Config.MaxBufferedInputTicks)
    {
        return false;
    }

    m_InputQueue.push_back(packet);
    return true;
}

SpectatorCatchUpRecommendation SpectatorStreamReceiver::ComputeRecommendation(
    uint32 backlog,
    SpectatorCatchUpRecommendation previous,
    bool& outInHysteresisBand) const
{
    outInHysteresisBand = false;

    const uint32 low = m_Config.LowWatermarkTicks;
    const uint32 target = std::max(m_Config.TargetDelayTicks, low);
    const uint32 high = std::max(m_Config.HighWatermarkTicks, target);
    const uint32 resync = std::max(m_Config.ResyncBacklogTicks, high + 1u);

    if (backlog >= resync)
    {
        return SpectatorCatchUpRecommendation::ResyncBaseline;
    }

    if (previous == SpectatorCatchUpRecommendation::Hold)
    {
        if (backlog < target)
        {
            outInHysteresisBand = (backlog > low);
            return SpectatorCatchUpRecommendation::Hold;
        }
        if (backlog >= high)
        {
            return SpectatorCatchUpRecommendation::SpeedUp;
        }
        return SpectatorCatchUpRecommendation::Normal;
    }

    if (previous == SpectatorCatchUpRecommendation::SpeedUp)
    {
        if (backlog > target)
        {
            outInHysteresisBand = (backlog < high);
            return SpectatorCatchUpRecommendation::SpeedUp;
        }
        if (backlog <= low)
        {
            return SpectatorCatchUpRecommendation::Hold;
        }
        return SpectatorCatchUpRecommendation::Normal;
    }

    if (backlog <= low)
    {
        return SpectatorCatchUpRecommendation::Hold;
    }
    if (backlog >= high)
    {
        return SpectatorCatchUpRecommendation::SpeedUp;
    }
    return SpectatorCatchUpRecommendation::Normal;
}

float32 SpectatorStreamReceiver::PlaybackScaleFor(SpectatorCatchUpRecommendation recommendation) const
{
    switch (recommendation)
    {
    case SpectatorCatchUpRecommendation::Hold:
    case SpectatorCatchUpRecommendation::ResyncBaseline:
        return 0.0f;
    case SpectatorCatchUpRecommendation::SpeedUp:
        return m_Config.SpeedUpPlaybackScale;
    case SpectatorCatchUpRecommendation::Normal:
    default:
        return 1.0f;
    }
}

SpectatorBufferReport SpectatorStreamReceiver::UpdateBufferReport()
{
    SpectatorBufferReport report{};
    report.BacklogTicks = GetBacklogDepth();
    report.Recommendation =
        ComputeRecommendation(report.BacklogTicks, m_CurrentRecommendation, report.IsInHysteresisBand);
    report.RecommendedPlaybackScale = PlaybackScaleFor(report.Recommendation);
    m_CurrentRecommendation = report.Recommendation;
    return report;
}

SpectatorBufferReport SpectatorStreamReceiver::EvaluateBufferReport() const
{
    SpectatorBufferReport report{};
    report.BacklogTicks = GetBacklogDepth();
    report.Recommendation =
        ComputeRecommendation(report.BacklogTicks, m_CurrentRecommendation, report.IsInHysteresisBand);
    report.RecommendedPlaybackScale = PlaybackScaleFor(report.Recommendation);
    return report;
}

bool SpectatorStreamReceiver::PopNextInput(SpectatorInputPacket& outPacket)
{
    if (m_State != SpectatorState::Streaming || m_InputQueue.empty())
    {
        return false;
    }

    if (m_InputQueue.front().Tick != m_NextExpectedTick)
    {
        return false;
    }

    outPacket = std::move(m_InputQueue.front());
    m_InputQueue.pop_front();
    m_NextExpectedTick = outPacket.Tick + 1u;
    return true;
}

} // namespace GameEngine::Networking
