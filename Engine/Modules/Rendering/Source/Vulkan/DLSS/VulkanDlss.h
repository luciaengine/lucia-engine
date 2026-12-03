#pragma once

#include "Rendering/Core/TemporalUpscaler.h"
#include "../VulkanQueue/VulkanQueueRetireTracking.h"

#include <atomic>
#include <optional>
#include <vector>
#include <vulkan/vulkan.h>

namespace GameEngine::Rendering
{

class VulkanDevice;
struct DlssFeature;

class DlssFeatureLifetime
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

// One NGX session per logical device. Views hold weak references to features so that a
// device rebuild can release all NGX objects while the old VkDevice is still alive.
class VulkanDlss
{
  public:
    // Check GPU identity before calling into NGX for device requirements on a mixed-vendor system.
    template<class QueryRequirements>
    static bool EnableDeviceExtensions(GpuVendor vendor, bool instanceReady, QueryRequirements&& query)
    {
        return vendor == GpuVendor::Nvidia && instanceReady && query();
    }

    static bool AddRequiredExtensions(VkInstance instance, VkPhysicalDevice physicalDevice,
                                      std::vector<const char*>& enabled);
    explicit VulkanDlss(VulkanDevice& device);
    ~VulkanDlss();
    std::unique_ptr<ITemporalUpscaler> CreateView(const TemporalUpscalerDesc& desc);
    void Retire(const QueueTimelineProgress& progress);

  private:
    VulkanDevice& m_Device;
    bool m_Initialized = false;
    bool m_Available = false;
    std::vector<std::shared_ptr<DlssFeature>> m_Features;
};

} // namespace GameEngine::Rendering
