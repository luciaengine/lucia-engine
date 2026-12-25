#include "Networking/LockstepDriver.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Networking
{

// ── LockstepInputData ────────────────────────────────────────────────────────

bool LockstepInputData::SetBytes(std::span<const uint8> data)
{
    if (data.size() > kMaxLockstepInputBytes)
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

void LockstepInputData::Clear()
{
    Size = 0u;
    Bytes.fill(0u);
}

LockstepInputData LockstepInputData::FromUint64(uint64 value)
{
    LockstepInputData input{};
    input.Size = 8u;
    for (uint32 i = 0u; i < 8u; ++i)
    {
        input.Bytes[i] = static_cast<uint8>((value >> (i * 8u)) & 0xffu);
    }
    return input;
}

uint64 LockstepInputData::ToUint64() const
{
    uint64 value = 0u;
    const uint32 count = std::min<uint32>(Size, 8u);
    for (uint32 i = 0u; i < count; ++i)
    {
        value |= static_cast<uint64>(Bytes[i]) << (i * 8u);
    }
    return value;
}

bool LockstepInputData::operator==(const LockstepInputData& other) const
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

// ── LockstepDriver ───────────────────────────────────────────────────────────

bool LockstepDriver::Initialize(const LockstepConfig& config, float64 startTimeSec)
{
    if (config.PeerIds.empty() || config.BufferCapacity == 0u)
    {
        return false;
    }

    for (size_t i = 0u; i < config.PeerIds.size(); ++i)
    {
        for (size_t j = i + 1u; j < config.PeerIds.size(); ++j)
        {
            if (config.PeerIds[i] == config.PeerIds[j])
            {
                return false;
            }
        }
    }

    m_Config = config;
    m_PeerCount = static_cast<uint32>(config.PeerIds.size());
    m_BufferCapacity = std::max(config.BufferCapacity, config.InputDelayTicks + 2u);

    m_Peers.clear();
    m_Peers.reserve(m_PeerCount);
    for (uint32 peerId : config.PeerIds)
    {
        PeerMeta meta{};
        meta.PeerId = peerId;
        meta.LastActivitySec = startTimeSec;
        m_Peers.push_back(meta);
    }

    m_InputSlots.clear();
    m_InputSlots.resize(static_cast<size_t>(m_BufferCapacity) * m_PeerCount);

    m_Initialized = true;
    Reset(startTimeSec);
    return true;
}

void LockstepDriver::Reset(float64 startTimeSec)
{
    m_CurrentTick = 0u;
    m_BarrierStartSec = startTimeSec;
    m_IsStalled = false;
    m_CountedCurrentStall = false;
    m_TotalStallCount = 0u;

    for (PeerMeta& peer : m_Peers)
    {
        peer.Disconnected = false;
        peer.TimedOut = false;
        peer.HasSubmittedAny = false;
        peer.LastSubmittedTick = 0u;
        peer.LastActivitySec = startTimeSec;
    }

    for (InputSlot& slot : m_InputSlots)
    {
        slot = InputSlot{};
    }

    if (m_Config.SeedInitialDelayTicks)
    {
        SeedDelayTicks();
    }
}

void LockstepDriver::SeedDelayTicks()
{
    const uint32 seedCount = std::min(m_Config.InputDelayTicks, m_BufferCapacity);
    for (uint32 tick = 0u; tick < seedCount; ++tick)
    {
        for (uint32 peerIndex = 0u; peerIndex < m_PeerCount; ++peerIndex)
        {
            InputSlot& slot = GetInputSlot(peerIndex, tick);
            slot.Tick = tick;
            slot.Valid = true;
            slot.Input.Clear();
        }
    }
}

int32 LockstepDriver::FindPeerIndex(uint32 peerId) const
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

LockstepDriver::InputSlot& LockstepDriver::GetInputSlot(uint32 peerIndex, uint32 tick)
{
    const size_t ringIndex = static_cast<size_t>(tick % m_BufferCapacity);
    return m_InputSlots[ringIndex * m_PeerCount + peerIndex];
}

const LockstepDriver::InputSlot& LockstepDriver::GetInputSlot(uint32 peerIndex, uint32 tick) const
{
    const size_t ringIndex = static_cast<size_t>(tick % m_BufferCapacity);
    return m_InputSlots[ringIndex * m_PeerCount + peerIndex];
}

bool LockstepDriver::SubmitLocalInput(uint32 peerId,
                                      uint32 localTick,
                                      const LockstepInputData& input,
                                      float64 nowSec)
{
    return SubmitInputForTick(peerId, localTick + m_Config.InputDelayTicks, input, nowSec);
}

bool LockstepDriver::SubmitInputForTick(uint32 peerId,
                                        uint32 targetTick,
                                        const LockstepInputData& input,
                                        float64 nowSec)
{
    if (!m_Initialized)
    {
        return false;
    }

    const int32 peerIndexSigned = FindPeerIndex(peerId);
    if (peerIndexSigned < 0)
    {
        return false;
    }

    const uint32 peerIndex = static_cast<uint32>(peerIndexSigned);
    PeerMeta& peer = m_Peers[peerIndex];
    if (peer.Disconnected)
    {
        return false;
    }

    if (targetTick < m_CurrentTick || targetTick >= m_CurrentTick + m_BufferCapacity)
    {
        return false;
    }

    InputSlot& slot = GetInputSlot(peerIndex, targetTick);
    slot.Tick = targetTick;
    slot.Valid = true;
    slot.Input = input;

    peer.LastActivitySec = nowSec;
    peer.TimedOut = false;
    if (!peer.HasSubmittedAny || targetTick >= peer.LastSubmittedTick)
    {
        peer.HasSubmittedAny = true;
        peer.LastSubmittedTick = targetTick;
    }

    if (CanAdvanceTick())
    {
        m_IsStalled = false;
        m_CountedCurrentStall = false;
    }
    return true;
}

bool LockstepDriver::RecordHeartbeat(uint32 peerId, float64 nowSec)
{
    if (!m_Initialized)
    {
        return false;
    }

    const int32 peerIndexSigned = FindPeerIndex(peerId);
    if (peerIndexSigned < 0)
    {
        return false;
    }

    PeerMeta& peer = m_Peers[static_cast<uint32>(peerIndexSigned)];
    if (peer.Disconnected)
    {
        return false;
    }

    peer.LastActivitySec = nowSec;
    peer.TimedOut = false;
    return true;
}

bool LockstepDriver::SetPeerDisconnected(uint32 peerId, bool disconnected, float64 nowSec)
{
    if (!m_Initialized)
    {
        return false;
    }

    const int32 peerIndexSigned = FindPeerIndex(peerId);
    if (peerIndexSigned < 0)
    {
        return false;
    }

    PeerMeta& peer = m_Peers[static_cast<uint32>(peerIndexSigned)];
    peer.Disconnected = disconnected;
    if (!disconnected)
    {
        peer.LastActivitySec = nowSec;
        peer.TimedOut = false;
    }

    if (CanAdvanceTick())
    {
        m_IsStalled = false;
        m_CountedCurrentStall = false;
    }
    return true;
}

bool LockstepDriver::CanAdvanceTick() const
{
    if (!m_Initialized)
    {
        return false;
    }

    uint32 activeCount = 0u;
    for (uint32 i = 0u; i < m_PeerCount; ++i)
    {
        if (m_Peers[i].Disconnected)
        {
            continue;
        }
        ++activeCount;

        const InputSlot& slot = GetInputSlot(i, m_CurrentTick);
        if (!slot.Valid || slot.Tick != m_CurrentTick)
        {
            return false;
        }
    }

    return activeCount > 0u;
}

bool LockstepDriver::TryConsumeTick(std::vector<LockstepPeerInput>& outInputs,
                                    uint32& outTick,
                                    float64 nowSec)
{
    if (!CanAdvanceTick())
    {
        return false;
    }

    outInputs.clear();
    outTick = m_CurrentTick;

    for (uint32 i = 0u; i < m_PeerCount; ++i)
    {
        if (m_Peers[i].Disconnected)
        {
            continue;
        }

        InputSlot& slot = GetInputSlot(i, m_CurrentTick);
        LockstepPeerInput entry{};
        entry.PeerId = m_Peers[i].PeerId;
        entry.Data = slot.Input;
        outInputs.push_back(entry);

        slot.Valid = false;
    }

    ++m_CurrentTick;
    m_BarrierStartSec = nowSec;
    m_IsStalled = false;
    m_CountedCurrentStall = false;
    return true;
}

void LockstepDriver::UpdateTimers(float64 nowSec)
{
    if (!m_Initialized)
    {
        return;
    }

    for (PeerMeta& peer : m_Peers)
    {
        if (peer.Disconnected)
        {
            peer.TimedOut = false;
            continue;
        }
        const float64 elapsed = std::max(0.0, nowSec - peer.LastActivitySec);
        peer.TimedOut = (elapsed >= m_Config.PeerTimeoutSec);
    }

    if (CanAdvanceTick())
    {
        m_IsStalled = false;
        m_CountedCurrentStall = false;
        return;
    }

    const float64 waitSec = std::max(0.0, nowSec - m_BarrierStartSec);
    if (waitSec >= m_Config.StallThresholdSec)
    {
        m_IsStalled = true;
        if (!m_CountedCurrentStall)
        {
            ++m_TotalStallCount;
            m_CountedCurrentStall = true;
        }
    }
    else
    {
        m_IsStalled = false;
    }
}

uint32 LockstepDriver::GetActivePeerCount() const
{
    uint32 count = 0u;
    for (const PeerMeta& peer : m_Peers)
    {
        if (!peer.Disconnected)
        {
            ++count;
        }
    }
    return count;
}

float64 LockstepDriver::GetCurrentWaitDurationSec(float64 nowSec) const
{
    if (!m_Initialized || CanAdvanceTick())
    {
        return 0.0;
    }
    return std::max(0.0, nowSec - m_BarrierStartSec);
}

std::vector<uint32> LockstepDriver::GetMissingPeersForCurrentTick() const
{
    std::vector<uint32> missing;
    if (!m_Initialized)
    {
        return missing;
    }

    for (uint32 i = 0u; i < m_PeerCount; ++i)
    {
        if (m_Peers[i].Disconnected)
        {
            continue;
        }
        const InputSlot& slot = GetInputSlot(i, m_CurrentTick);
        if (!slot.Valid || slot.Tick != m_CurrentTick)
        {
            missing.push_back(m_Peers[i].PeerId);
        }
    }
    return missing;
}

std::vector<uint32> LockstepDriver::GetTimedOutPeers() const
{
    std::vector<uint32> timedOut;
    for (const PeerMeta& peer : m_Peers)
    {
        if (!peer.Disconnected && peer.TimedOut)
        {
            timedOut.push_back(peer.PeerId);
        }
    }
    return timedOut;
}

LockstepPeerStatus LockstepDriver::GetPeerStatus(uint32 peerId, float64 nowSec) const
{
    LockstepPeerStatus status{};
    status.PeerId = peerId;

    const int32 peerIndexSigned = FindPeerIndex(peerId);
    if (peerIndexSigned < 0)
    {
        status.State = LockstepPeerState::Disconnected;
        return status;
    }

    const uint32 peerIndex = static_cast<uint32>(peerIndexSigned);
    const PeerMeta& peer = m_Peers[peerIndex];
    const InputSlot& slot = GetInputSlot(peerIndex, m_CurrentTick);

    status.HasCurrentTickInput = slot.Valid && (slot.Tick == m_CurrentTick);
    status.HasSubmittedAny = peer.HasSubmittedAny;
    status.LastSubmittedTick = peer.LastSubmittedTick;
    status.SecondsSinceLastActivity = std::max(0.0, nowSec - peer.LastActivitySec);

    if (peer.Disconnected)
    {
        status.State = LockstepPeerState::Disconnected;
    }
    else if (peer.TimedOut)
    {
        status.State = LockstepPeerState::TimedOut;
    }
    else if (m_IsStalled && !status.HasCurrentTickInput)
    {
        status.State = LockstepPeerState::Stalled;
    }
    else
    {
        status.State = LockstepPeerState::Active;
    }
    return status;
}

} // namespace GameEngine::Networking
