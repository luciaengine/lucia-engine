#pragma once

#include <chrono>
#include <cstdint>

namespace GameEngine::Editor
{

/// Holds the committed viewport target size during continuous drag resizes so GPU render
/// targets reallocate once the drag settles. Standalone single-step resizes commit immediately.
class ViewportResizeDebouncer final
{
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using Duration = std::chrono::milliseconds;

    static constexpr Duration kDefaultSettleDelay{100};

    explicit ViewportResizeDebouncer(Duration settleDelay = kDefaultSettleDelay)
        : m_SettleDelay(settleDelay)
    {
    }

    /// Resolves the size that target allocation should use for this frame.
    void Resolve(uint32_t requestedWidth, uint32_t requestedHeight, TimePoint now,
                 uint32_t& outWidth, uint32_t& outHeight)
    {
        const uint32_t reqW = requestedWidth > 0u ? requestedWidth : 1u;
        const uint32_t reqH = requestedHeight > 0u ? requestedHeight : 1u;

        if (m_CommittedWidth == 0u)
        {
            m_CommittedWidth = reqW;
            m_CommittedHeight = reqH;
            m_HasCommitTime = false;
            m_Pending = false;
            outWidth = m_CommittedWidth;
            outHeight = m_CommittedHeight;
            return;
        }

        if (reqW == m_CommittedWidth && reqH == m_CommittedHeight)
        {
            m_Pending = false;
            outWidth = m_CommittedWidth;
            outHeight = m_CommittedHeight;
            return;
        }

        if (m_SettleDelay <= Duration::zero())
        {
            CommitImmediate(reqW, reqH, now);
            outWidth = m_CommittedWidth;
            outHeight = m_CommittedHeight;
            return;
        }

        if (!m_Pending)
        {
            const bool recentCommit =
                m_HasCommitTime && now >= m_LastCommitTime && (now - m_LastCommitTime) < m_SettleDelay;
            if (!recentCommit)
            {
                CommitImmediate(reqW, reqH, now);
                outWidth = m_CommittedWidth;
                outHeight = m_CommittedHeight;
                return;
            }
            m_Pending = true;
            m_PendingWidth = reqW;
            m_PendingHeight = reqH;
            m_LastChangeTime = now;
            outWidth = m_CommittedWidth;
            outHeight = m_CommittedHeight;
            return;
        }

        if (reqW != m_PendingWidth || reqH != m_PendingHeight)
        {
            m_PendingWidth = reqW;
            m_PendingHeight = reqH;
            m_LastChangeTime = now;
            outWidth = m_CommittedWidth;
            outHeight = m_CommittedHeight;
            return;
        }

        if (now >= m_LastChangeTime && (now - m_LastChangeTime) >= m_SettleDelay)
            CommitImmediate(m_PendingWidth, m_PendingHeight, now);

        outWidth = m_CommittedWidth;
        outHeight = m_CommittedHeight;
    }

    /// Commits the given size immediately and clears any pending resize.
    void CommitImmediate(uint32_t width, uint32_t height, TimePoint now)
    {
        m_CommittedWidth = width > 0u ? width : 1u;
        m_CommittedHeight = height > 0u ? height : 1u;
        m_Pending = false;
        m_LastCommitTime = now;
        m_HasCommitTime = true;
    }

    /// Clears committed and pending resize state so the next frame commits immediately.
    void Reset()
    {
        m_CommittedWidth = 0u;
        m_CommittedHeight = 0u;
        m_Pending = false;
        m_HasCommitTime = false;
    }

    bool HasPendingResize() const { return m_Pending; }

private:
    Duration m_SettleDelay;
    uint32_t m_CommittedWidth = 0u;
    uint32_t m_CommittedHeight = 0u;
    uint32_t m_PendingWidth = 0u;
    uint32_t m_PendingHeight = 0u;
    TimePoint m_LastCommitTime{};
    TimePoint m_LastChangeTime{};
    bool m_HasCommitTime = false;
    bool m_Pending = false;
};

} // namespace GameEngine::Editor
