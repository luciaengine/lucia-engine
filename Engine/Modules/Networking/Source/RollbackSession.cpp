#include "Networking/RollbackSession.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Networking
{
namespace
{

uint64 SplitMix64(uint64 value)
{
    uint64 z = value + 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

} // namespace

// ── RollbackInputData ────────────────────────────────────────────────────────

bool RollbackInputData::SetBytes(std::span<const uint8> data)
{
    if (data.size() > kMaxRollbackInputBytes)
    {
        return false;
    }

    Bytes.fill(0u);
    Size = static_cast<uint8>(data.size());
    if (!data.empty())
    {
        std::memcpy(Bytes.data(), data.data(), data.size());
    }
    return true;
}

void RollbackInputData::Clear()
{
    Size = 0u;
    Bytes.fill(0u);
}

RollbackInputData RollbackInputData::FromUint64(uint64 value)
{
    RollbackInputData input{};
    input.Size = 8u;
    for (uint32 i = 0u; i < 8u; ++i)
    {
        input.Bytes[i] = static_cast<uint8>((value >> (i * 8u)) & 0xffu);
    }
    return input;
}

uint64 RollbackInputData::ToUint64() const
{
    uint64 value = 0u;
    const uint32 count = std::min<uint32>(Size, 8u);
    for (uint32 i = 0u; i < count; ++i)
    {
        value |= static_cast<uint64>(Bytes[i]) << (i * 8u);
    }
    return value;
}

bool RollbackInputData::operator==(const RollbackInputData& other) const
{
    if (Size != other.Size)
    {
        return false;
    }
    if (Size == 0u)
    {
        return true;
    }
    return std::memcmp(Bytes.data(), other.Bytes.data(), Size) == 0;
}

// ── RollbackSession ──────────────────────────────────────────────────────────

bool RollbackSession::Initialize(const RollbackConfig& config, IRollbackCallbacks* callbacks)
{
    if (callbacks == nullptr)
    {
        return false;
    }
    if (config.PeerIds.empty() || config.PeerIds.size() > kMaxRollbackPeers)
    {
        return false;
    }
    if (config.MaxPredictionFrames == 0u)
    {
        return false;
    }

    // Reject duplicate peer IDs and verify local peer is registered.
    bool foundLocal = false;
    uint32 localIndex = 0u;
    for (size_t i = 0u; i < config.PeerIds.size(); ++i)
    {
        for (size_t j = i + 1u; j < config.PeerIds.size(); ++j)
        {
            if (config.PeerIds[i] == config.PeerIds[j])
            {
                return false;
            }
        }
        if (config.PeerIds[i] == config.LocalPeerId)
        {
            foundLocal = true;
            localIndex = static_cast<uint32>(i);
        }
    }
    if (!foundLocal)
    {
        return false;
    }

    m_Config = config;
    m_Callbacks = callbacks;
    m_PeerCount = static_cast<uint32>(config.PeerIds.size());
    m_LocalPeerIndex = localIndex;

    const uint32 minStateCapacity = config.MaxPredictionFrames + 2u;
    m_StateCapacity = std::max(config.StateBufferCapacity, minStateCapacity);

    const uint32 minInputCapacity = std::max(64u, config.MaxPredictionFrames * 4u + config.InputDelayFrames + 4u);
    m_InputCapacity = std::max(config.InputRingCapacity, minInputCapacity);

    m_ChecksumCapacity = std::max(16u, config.ChecksumHistoryFrames);

    m_Peers.clear();
    m_Peers.reserve(m_PeerCount);
    for (uint32 peerId : config.PeerIds)
    {
        PeerMeta meta{};
        meta.PeerId = peerId;
        m_Peers.push_back(meta);
    }

    m_StateSlots.clear();
    m_StateSlots.resize(m_StateCapacity);
    for (StateSlot& slot : m_StateSlots)
    {
        slot.Tick = 0u;
        slot.Valid = false;
        slot.Blob.reserve(config.ReserveStateBytes);
    }

    m_InputSlots.clear();
    m_InputSlots.resize(static_cast<size_t>(m_InputCapacity) * m_PeerCount);

    m_ChecksumSlots.clear();
    m_ChecksumSlots.resize(m_ChecksumCapacity);

    m_ScratchInputs.clear();
    m_ScratchInputs.resize(m_PeerCount);

    const uint32 advantageWindow = std::max(1u, config.FrameAdvantageWindow);
    m_AdvantageHistory.assign(advantageWindow, 0);

    Reset();
    m_Initialized = true;

    // Capture the baseline state at tick 0 prior to advancing tick 0.
    StateSlot& initialSlot = GetStateSlot(0u);
    initialSlot.Blob.clear();
    if (!m_Callbacks->SaveState(0u, initialSlot.Blob))
    {
        m_Initialized = false;
        return false;
    }
    initialSlot.Tick = 0u;
    initialSlot.Valid = true;
    RecordLocalChecksum(0u, m_Callbacks->ComputeChecksum(0u));
    return true;
}

void RollbackSession::Reset()
{
    m_CurrentTick = 0u;
    m_ConfirmedFrontier = 0u;
    m_HasPendingRollback = false;
    m_PendingRollbackTick = 0u;

    m_RollbackCount = 0u;
    m_LastRollbackDepth = 0u;
    m_MaxRollbackDepth = 0u;
    m_TotalResimulatedFrames = 0u;

    m_HasFirstDivergentTick = false;
    m_FirstDivergentTick = 0u;

    m_SmoothedFrameAdvantage = 0;
    m_AdvantageWriteIndex = 0u;
    m_AdvantageCount = 0u;
    std::fill(m_AdvantageHistory.begin(), m_AdvantageHistory.end(), 0);

    for (PeerMeta& peer : m_Peers)
    {
        const uint32 peerId = peer.PeerId;
        peer = PeerMeta{};
        peer.PeerId = peerId;
    }

    for (StateSlot& slot : m_StateSlots)
    {
        slot.Tick = 0u;
        slot.Valid = false;
        slot.Blob.clear();
    }

    for (InputSlot& slot : m_InputSlots)
    {
        slot = InputSlot{};
    }

    for (ChecksumSlot& slot : m_ChecksumSlots)
    {
        slot = ChecksumSlot{};
    }

    // Seed empty local inputs across the initial input-delay window so tick 0 can advance.
    if (m_PeerCount > 0u && m_InputCapacity > 0u)
    {
        const uint32 seedCount = std::min(m_Config.InputDelayFrames, m_InputCapacity);
        for (uint32 tick = 0u; tick < seedCount; ++tick)
        {
            InputSlot& slot = GetInputSlot(m_LocalPeerIndex, tick);
            slot.Tick = tick;
            slot.HasConfirmed = true;
            slot.WasSimulated = false;
            slot.ConfirmedInput.Clear();
            slot.SimulatedInput.Clear();
        }
    }
}

int32 RollbackSession::FindPeerIndex(uint32 peerId) const
{
    for (uint32 i = 0u; i < m_PeerCount; ++i)
    {
        if (m_Peers[i].PeerId == peerId)
        {
            return static_cast<int32>(i);
        }
    }
    return -1;
}

RollbackSession::InputSlot& RollbackSession::GetInputSlot(uint32 peerIndex, uint32 tick)
{
    const size_t ringIndex = static_cast<size_t>(tick % m_InputCapacity);
    return m_InputSlots[ringIndex * m_PeerCount + peerIndex];
}

const RollbackSession::InputSlot& RollbackSession::GetInputSlot(uint32 peerIndex, uint32 tick) const
{
    const size_t ringIndex = static_cast<size_t>(tick % m_InputCapacity);
    return m_InputSlots[ringIndex * m_PeerCount + peerIndex];
}

RollbackSession::StateSlot& RollbackSession::GetStateSlot(uint32 tick)
{
    return m_StateSlots[tick % m_StateCapacity];
}

const RollbackSession::StateSlot& RollbackSession::GetStateSlot(uint32 tick) const
{
    return m_StateSlots[tick % m_StateCapacity];
}

RollbackSession::ChecksumSlot& RollbackSession::GetChecksumSlot(uint32 tick)
{
    return m_ChecksumSlots[tick % m_ChecksumCapacity];
}

const RollbackSession::ChecksumSlot& RollbackSession::GetChecksumSlot(uint32 tick) const
{
    return m_ChecksumSlots[tick % m_ChecksumCapacity];
}

void RollbackSession::ClearInputSlotForTick(uint32 tick)
{
    for (uint32 i = 0u; i < m_PeerCount; ++i)
    {
        InputSlot& slot = GetInputSlot(i, tick);
        if (slot.Tick != tick)
        {
            slot = InputSlot{};
            slot.Tick = tick;
        }
    }
}

bool RollbackSession::SetLocalInput(uint32 tick, const RollbackInputData& input)
{
    if (!m_Initialized)
    {
        return false;
    }

    const uint32 targetTick = tick + m_Config.InputDelayFrames;
    if (targetTick >= m_CurrentTick + m_InputCapacity)
    {
        return false;
    }
    if (targetTick + m_InputCapacity <= m_CurrentTick)
    {
        return false;
    }

    ClearInputSlotForTick(targetTick);
    InputSlot& slot = GetInputSlot(m_LocalPeerIndex, targetTick);
    if (slot.Tick == targetTick && slot.HasConfirmed)
    {
        return slot.ConfirmedInput == input;
    }

    slot.Tick = targetTick;
    slot.HasConfirmed = true;
    slot.ConfirmedInput = input;

    PeerMeta& peer = m_Peers[m_LocalPeerIndex];
    if (!peer.HasAnyConfirmed || targetTick >= peer.LatestConfirmedTick)
    {
        peer.HasAnyConfirmed = true;
        peer.LatestConfirmedTick = targetTick;
        peer.LatestConfirmedInput = input;
    }

    if (targetTick < m_CurrentTick && slot.WasSimulated && slot.SimulatedInput != input)
    {
        if (!m_HasPendingRollback || targetTick < m_PendingRollbackTick)
        {
            m_HasPendingRollback = true;
            m_PendingRollbackTick = targetTick;
        }
    }

    AdvanceConfirmedFrontier();
    return true;
}

bool RollbackSession::SubmitRemoteInput(uint32 peerId, uint32 tick, const RollbackInputData& input)
{
    if (!m_Initialized)
    {
        return false;
    }

    const int32 peerIndexSigned = FindPeerIndex(peerId);
    if (peerIndexSigned < 0 || static_cast<uint32>(peerIndexSigned) == m_LocalPeerIndex)
    {
        return false;
    }

    if (tick >= m_CurrentTick + m_InputCapacity)
    {
        return false;
    }
    if (tick + m_InputCapacity <= m_CurrentTick)
    {
        return false;
    }

    const uint32 peerIndex = static_cast<uint32>(peerIndexSigned);
    ClearInputSlotForTick(tick);
    InputSlot& slot = GetInputSlot(peerIndex, tick);
    if (slot.Tick == tick && slot.HasConfirmed)
    {
        return slot.ConfirmedInput == input;
    }

    slot.Tick = tick;
    slot.HasConfirmed = true;
    slot.ConfirmedInput = input;

    PeerMeta& peer = m_Peers[peerIndex];
    if (!peer.HasAnyConfirmed || tick >= peer.LatestConfirmedTick)
    {
        peer.HasAnyConfirmed = true;
        peer.LatestConfirmedTick = tick;
        peer.LatestConfirmedInput = input;
    }

    if (tick < m_CurrentTick && slot.WasSimulated && slot.SimulatedInput != input)
    {
        if (!m_HasPendingRollback || tick < m_PendingRollbackTick)
        {
            m_HasPendingRollback = true;
            m_PendingRollbackTick = tick;
        }
    }

    AdvanceConfirmedFrontier();
    return true;
}

bool RollbackSession::RecordRemoteFrame(uint32 peerId, uint32 remoteTick)
{
    if (!m_Initialized)
    {
        return false;
    }

    const int32 peerIndexSigned = FindPeerIndex(peerId);
    if (peerIndexSigned < 0 || static_cast<uint32>(peerIndexSigned) == m_LocalPeerIndex)
    {
        return false;
    }

    PeerMeta& peer = m_Peers[static_cast<uint32>(peerIndexSigned)];
    if (!peer.HasReportedFrame || remoteTick >= peer.LatestReportedFrame)
    {
        peer.HasReportedFrame = true;
        peer.LatestReportedFrame = remoteTick;
    }
    UpdateFrameAdvantage();
    return true;
}

bool RollbackSession::GatherInputsForTick(uint32 tick)
{
    ClearInputSlotForTick(tick);

    for (uint32 peerIndex = 0u; peerIndex < m_PeerCount; ++peerIndex)
    {
        InputSlot& slot = GetInputSlot(peerIndex, tick);
        RollbackPeerInput& outInput = m_ScratchInputs[peerIndex];
        outInput.PeerId = m_Peers[peerIndex].PeerId;

        if (slot.Tick == tick && slot.HasConfirmed)
        {
            outInput.IsConfirmed = true;
            outInput.Data = slot.ConfirmedInput;
        }
        else
        {
            // Causal repeat-last-confirmed predictor: scan strictly earlier ticks in the ring.
            outInput.IsConfirmed = false;
            outInput.Data.Clear();

            const uint32 maxBack = std::min(tick, m_InputCapacity - 1u);
            for (uint32 offset = 1u; offset <= maxBack; ++offset)
            {
                const uint32 prevTick = tick - offset;
                const InputSlot& prevSlot = GetInputSlot(peerIndex, prevTick);
                if (prevSlot.Tick == prevTick && prevSlot.HasConfirmed)
                {
                    outInput.Data = prevSlot.ConfirmedInput;
                    break;
                }
            }
        }

        slot.Tick = tick;
        slot.WasSimulated = true;
        slot.SimulatedInput = outInput.Data;
    }

    return true;
}

RollbackStepStatus RollbackSession::ExecuteRollbackTo(uint32 rollbackTick)
{
    if (rollbackTick >= m_CurrentTick)
    {
        m_HasPendingRollback = false;
        return RollbackStepStatus::Advanced;
    }

    const uint32 depth = m_CurrentTick - rollbackTick;
    if (depth > m_Config.MaxPredictionFrames)
    {
        return RollbackStepStatus::RollbackWindowExceeded;
    }

    const StateSlot& restoreSlot = GetStateSlot(rollbackTick);
    if (!restoreSlot.Valid || restoreSlot.Tick != rollbackTick)
    {
        return RollbackStepStatus::RollbackWindowExceeded;
    }

    if (!m_Callbacks->LoadState(rollbackTick, restoreSlot.Blob))
    {
        return RollbackStepStatus::StateLoadFailed;
    }

    for (uint32 tick = rollbackTick; tick < m_CurrentTick; ++tick)
    {
        GatherInputsForTick(tick);
        m_Callbacks->AdvanceFrame(tick, m_ScratchInputs);

        const uint32 nextTick = tick + 1u;
        StateSlot& saveSlot = GetStateSlot(nextTick);
        saveSlot.Blob.clear();
        if (!m_Callbacks->SaveState(nextTick, saveSlot.Blob))
        {
            return RollbackStepStatus::StateSaveFailed;
        }
        saveSlot.Tick = nextTick;
        saveSlot.Valid = true;
        RecordLocalChecksum(nextTick, m_Callbacks->ComputeChecksum(nextTick));
    }

    m_HasPendingRollback = false;
    m_PendingRollbackTick = 0u;
    ++m_RollbackCount;
    m_LastRollbackDepth = depth;
    m_MaxRollbackDepth = std::max(m_MaxRollbackDepth, depth);
    m_TotalResimulatedFrames += depth;
    return RollbackStepStatus::Advanced;
}

RollbackStepStatus RollbackSession::ResolvePendingRollback()
{
    if (!m_Initialized)
    {
        return RollbackStepStatus::NotInitialized;
    }
    if (!m_HasPendingRollback)
    {
        return RollbackStepStatus::Advanced;
    }
    return ExecuteRollbackTo(m_PendingRollbackTick);
}

RollbackStepStatus RollbackSession::AdvanceLocalFrame()
{
    if (!m_Initialized)
    {
        return RollbackStepStatus::NotInitialized;
    }

    if (m_HasPendingRollback)
    {
        const RollbackStepStatus rollbackStatus = ExecuteRollbackTo(m_PendingRollbackTick);
        if (rollbackStatus != RollbackStepStatus::Advanced)
        {
            return rollbackStatus;
        }
    }

    if (m_CurrentTick - m_ConfirmedFrontier >= m_Config.MaxPredictionFrames)
    {
        return RollbackStepStatus::PredictionLimitReached;
    }

    const uint32 simTick = m_CurrentTick;
    GatherInputsForTick(simTick);
    m_Callbacks->AdvanceFrame(simTick, m_ScratchInputs);

    m_CurrentTick = simTick + 1u;
    StateSlot& saveSlot = GetStateSlot(m_CurrentTick);
    saveSlot.Blob.clear();
    if (!m_Callbacks->SaveState(m_CurrentTick, saveSlot.Blob))
    {
        return RollbackStepStatus::StateSaveFailed;
    }
    saveSlot.Tick = m_CurrentTick;
    saveSlot.Valid = true;

    RecordLocalChecksum(m_CurrentTick, m_Callbacks->ComputeChecksum(m_CurrentTick));
    AdvanceConfirmedFrontier();
    UpdateFrameAdvantage();
    return RollbackStepStatus::Advanced;
}

void RollbackSession::AdvanceConfirmedFrontier()
{
    while (m_ConfirmedFrontier < m_CurrentTick)
    {
        bool allConfirmed = true;
        for (uint32 peerIndex = 0u; peerIndex < m_PeerCount; ++peerIndex)
        {
            const InputSlot& slot = GetInputSlot(peerIndex, m_ConfirmedFrontier);
            if (slot.Tick != m_ConfirmedFrontier || !slot.HasConfirmed)
            {
                allConfirmed = false;
                break;
            }
        }
        if (!allConfirmed)
        {
            break;
        }
        ++m_ConfirmedFrontier;
    }
}

void RollbackSession::UpdateFrameAdvantage()
{
    bool hasRemoteFrame = false;
    int32 maxAdvantage = 0;

    for (uint32 i = 0u; i < m_PeerCount; ++i)
    {
        if (i == m_LocalPeerIndex || !m_Peers[i].HasReportedFrame)
        {
            continue;
        }

        const int32 advantage =
            static_cast<int32>(m_CurrentTick) - static_cast<int32>(m_Peers[i].LatestReportedFrame);
        if (!hasRemoteFrame || advantage > maxAdvantage)
        {
            hasRemoteFrame = true;
            maxAdvantage = advantage;
        }
    }

    if (!hasRemoteFrame)
    {
        m_SmoothedFrameAdvantage = 0;
        return;
    }

    m_AdvantageHistory[m_AdvantageWriteIndex] = maxAdvantage;
    m_AdvantageWriteIndex = (m_AdvantageWriteIndex + 1u) % static_cast<uint32>(m_AdvantageHistory.size());
    if (m_AdvantageCount < static_cast<uint32>(m_AdvantageHistory.size()))
    {
        ++m_AdvantageCount;
    }

    int64 sum = 0;
    for (uint32 i = 0u; i < m_AdvantageCount; ++i)
    {
        sum += m_AdvantageHistory[i];
    }
    m_SmoothedFrameAdvantage = static_cast<int32>(sum / static_cast<int64>(m_AdvantageCount));
}

int32 RollbackSession::GetRecommendedWaitFrames() const
{
    if (m_SmoothedFrameAdvantage <= 1)
    {
        return 0;
    }
    const int32 waitFrames = m_SmoothedFrameAdvantage / 2;
    return std::min(waitFrames, static_cast<int32>(kMaxRecommendedWaitFrames));
}

void RollbackSession::RecordLocalChecksum(uint32 tick, uint64 checksum)
{
    ChecksumSlot& slot = GetChecksumSlot(tick);
    if (slot.Tick != tick)
    {
        slot.Tick = tick;
        slot.RemoteValidMask = 0u;
    }
    slot.LocalValid = true;
    slot.LocalChecksum = checksum;
}

DesyncCheckResult RollbackSession::CheckPeerChecksum(uint32 peerId,
                                                     uint32 tick,
                                                     uint64 remoteChecksum)
{
    DesyncCheckResult result{};
    result.Tick = tick;
    result.PeerId = peerId;
    result.RemoteChecksum = remoteChecksum;
    result.HasFirstDivergentTick = m_HasFirstDivergentTick;
    result.FirstDivergentTick = m_FirstDivergentTick;

    if (!m_Initialized)
    {
        result.Status = DesyncStatus::OutOfWindow;
        return result;
    }

    const int32 peerIndexSigned = FindPeerIndex(peerId);
    if (peerIndexSigned < 0)
    {
        result.Status = DesyncStatus::OutOfWindow;
        return result;
    }

    const uint32 peerIndex = static_cast<uint32>(peerIndexSigned);
    ChecksumSlot& slot = GetChecksumSlot(tick);
    if (slot.Tick != tick)
    {
        if (slot.LocalValid || slot.RemoteValidMask != 0u)
        {
            if (tick < slot.Tick)
            {
                result.Status = DesyncStatus::OutOfWindow;
                return result;
            }
        }
        slot.Tick = tick;
        slot.LocalValid = false;
        slot.LocalChecksum = 0u;
        slot.RemoteValidMask = 0u;
    }

    slot.RemoteChecksums[peerIndex] = remoteChecksum;
    slot.RemoteValidMask |= (1u << peerIndex);

    if (!slot.LocalValid)
    {
        result.Status = DesyncStatus::Pending;
        return result;
    }

    result.LocalChecksum = slot.LocalChecksum;
    if (slot.LocalChecksum == remoteChecksum)
    {
        result.Status = DesyncStatus::Match;
        return result;
    }

    result.Status = DesyncStatus::Mismatch;
    result.XorDiff = slot.LocalChecksum ^ remoteChecksum;
    if (!m_HasFirstDivergentTick || tick < m_FirstDivergentTick)
    {
        m_HasFirstDivergentTick = true;
        m_FirstDivergentTick = tick;
    }
    result.HasFirstDivergentTick = true;
    result.FirstDivergentTick = m_FirstDivergentTick;
    return result;
}

bool RollbackSession::TryGetLocalChecksum(uint32 tick, uint64& outChecksum) const
{
    if (!m_Initialized || m_ChecksumCapacity == 0u)
    {
        return false;
    }

    const ChecksumSlot& slot = GetChecksumSlot(tick);
    if (slot.Tick != tick || !slot.LocalValid)
    {
        return false;
    }
    outChecksum = slot.LocalChecksum;
    return true;
}

uint64 RollbackSession::FoldComponentChecksum(uint64 accumulator, uint32 componentId, uint64 value)
{
    const uint64 idSalt = SplitMix64(static_cast<uint64>(componentId) + 0x9e3779b97f4a7c15ULL);
    return accumulator ^ SplitMix64(value ^ idSalt);
}

uint64 RollbackSession::FoldComponentChecksums(std::span<const ComponentChecksum> components)
{
    uint64 accumulator = 0u;
    for (const ComponentChecksum& entry : components)
    {
        accumulator = FoldComponentChecksum(accumulator, entry.ComponentId, entry.Checksum);
    }
    return accumulator;
}

RollbackStats RollbackSession::GetStats() const
{
    RollbackStats stats{};
    stats.CurrentTick = m_CurrentTick;
    stats.ConfirmedFrontier = m_ConfirmedFrontier;
    stats.PredictedFramesInFlight =
        (m_CurrentTick >= m_ConfirmedFrontier) ? (m_CurrentTick - m_ConfirmedFrontier) : 0u;
    stats.RollbackCount = m_RollbackCount;
    stats.LastRollbackDepth = m_LastRollbackDepth;
    stats.MaxRollbackDepth = m_MaxRollbackDepth;
    stats.TotalResimulatedFrames = m_TotalResimulatedFrames;
    stats.FrameAdvantage = m_SmoothedFrameAdvantage;
    stats.RecommendedWaitFrames = GetRecommendedWaitFrames();
    stats.HasDesync = m_HasFirstDivergentTick;
    stats.FirstDivergentTick = m_FirstDivergentTick;
    return stats;
}

} // namespace GameEngine::Networking
