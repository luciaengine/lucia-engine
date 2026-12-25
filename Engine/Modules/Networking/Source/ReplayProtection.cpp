// Clean-room sliding-window anti-replay protection for 64-bit packet sequences.

#include "Networking/ReplayProtection.h"

namespace GameEngine::Networking
{

bool ReplayProtection::IsDuplicateOrTooOld(uint64 sequence) const
{
    if (!m_HasAccepted)
    {
        return false;
    }

    if (sequence > m_HighestSequence)
    {
        return false;
    }

    const uint64 distance = m_HighestSequence - sequence;
    if (distance >= kWindowSize)
    {
        ++m_RejectedCount;
        return true;
    }

    const uint32 slot = static_cast<uint32>(sequence % kWindowSize);
    if (m_Occupied[slot] && m_Sequences[slot] == sequence)
    {
        ++m_RejectedCount;
        return true;
    }

    return false;
}

void ReplayProtection::RecordAuthenticated(uint64 sequence)
{
    if (!m_HasAccepted)
    {
        m_HasAccepted = true;
        m_HighestSequence = sequence;
        const uint32 slot = static_cast<uint32>(sequence % kWindowSize);
        m_Sequences[slot] = sequence;
        m_Occupied[slot] = true;
        return;
    }

    if (sequence > m_HighestSequence)
    {
        const uint64 delta = sequence - m_HighestSequence;
        if (delta >= kWindowSize)
        {
            m_Occupied.fill(false);
        }
        else
        {
            for (uint64 i = 1u; i < delta; ++i)
            {
                const uint32 clearSlot = static_cast<uint32>((m_HighestSequence + i) % kWindowSize);
                m_Occupied[clearSlot] = false;
            }
        }
        m_HighestSequence = sequence;
        const uint32 slot = static_cast<uint32>(sequence % kWindowSize);
        m_Sequences[slot] = sequence;
        m_Occupied[slot] = true;
        return;
    }

    const uint64 distance = m_HighestSequence - sequence;
    if (distance >= kWindowSize)
    {
        return;
    }

    const uint32 slot = static_cast<uint32>(sequence % kWindowSize);
    m_Sequences[slot] = sequence;
    m_Occupied[slot] = true;
}

void ReplayProtection::Reset()
{
    m_Sequences.fill(0u);
    m_Occupied.fill(false);
    m_HighestSequence = 0u;
    m_RejectedCount = 0u;
    m_HasAccepted = false;
}

} // namespace GameEngine::Networking
