#pragma once

#include "Networking/NetTransport.h"

#include <chrono>
#include <utility>

namespace GameEngine::Networking::Detail
{

// Reliable chunks arrive here in sequence order. A sender finishes one message before starting another.
class UdpReassembly
{
  public:
    using Clock = std::chrono::steady_clock;
    static constexpr size_t kPayloadBytes = 1100;
    static constexpr uint32 kReceiveWindow = 256;
    static constexpr auto kTimeout = std::chrono::seconds(30);

    static bool InWindow(uint32 sequence, uint32 next)
    {
        return sequence - next < kReceiveWindow;
    }

    static bool ValidFragment(uint32 index, uint32 count, size_t bytes)
    {
        constexpr size_t kMaxFragments = (kNetMaxMessageBytes + kPayloadBytes - 1) / kPayloadBytes;
        if (index >= count || count > kMaxFragments || bytes > kPayloadBytes)
            return false;
        if (index + 1 < count)
            return bytes == kPayloadBytes;
        return (count == 1 || bytes != 0) && index * kPayloadBytes + bytes <= kNetMaxMessageBytes;
    }

    void TrackGap(Clock::time_point now)
    {
        if (m_Deadline == Clock::time_point{})
            m_Deadline = now + kTimeout;
    }

    bool Expired(Clock::time_point now) const
    {
        return m_Deadline != Clock::time_point{} && now >= m_Deadline;
    }

    bool Append(uint32 id, uint32 index, uint32 count, std::vector<uint8>&& bytes, Clock::time_point now)
    {
        if (!ValidFragment(index, count, bytes.size()) || index != m_Next ||
            (index != 0 && (id != m_Id || count != m_Count)))
            return false;
        if (index == 0)
        {
            m_Id = id;
            m_Count = count;
            m_Bytes = std::move(bytes);
        }
        else
            m_Bytes.insert(m_Bytes.end(), bytes.begin(), bytes.end());
        ++m_Next;
        m_Deadline = now + kTimeout;
        return true;
    }

    std::vector<uint8> Take()
    {
        m_Next = 0;
        m_Deadline = {};
        return std::move(m_Bytes);
    }

  private:
    uint32 m_Id = 0;
    uint32 m_Count = 0;
    uint32 m_Next = 0;
    Clock::time_point m_Deadline{};
    std::vector<uint8> m_Bytes;
};

} // namespace GameEngine::Networking::Detail
