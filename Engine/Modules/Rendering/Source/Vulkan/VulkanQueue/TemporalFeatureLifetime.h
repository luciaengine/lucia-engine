#pragma once

#include "VulkanQueueRetireTracking.h"

#include <atomic>
#include <optional>

namespace GameEngine::Rendering
{
class TemporalFeatureLifetime
{
  public:
    void Detach() { m_Attached = false; }

    bool CanRetire(const QueueTimelineProgress& progress)
    {
        if (m_Attached)
            return false;
        // The first BeginFrame after detach has submitted the view's recorded work.
        if (!m_RetireAfter)
            m_RetireAfter = QueueRetireTags{progress.graphicsSubmitted, progress.computeSubmitted,
                                            progress.transferSubmitted};
        return progress.Retires(*m_RetireAfter);
    }

  private:
    std::atomic<bool> m_Attached{true};
    std::optional<QueueRetireTags> m_RetireAfter;
};

} // namespace GameEngine::Rendering
