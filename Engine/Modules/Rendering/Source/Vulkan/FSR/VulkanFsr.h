#pragma once

#include "../VulkanQueue/VulkanQueueRetireTracking.h"
#include "Rendering/Core/TemporalUpscaler.h"

#include <memory>
#include <vector>

namespace GameEngine::Rendering
{
class VulkanDevice;
struct FsrContext;

class VulkanFsr
{
  public:
    explicit VulkanFsr(VulkanDevice& device) : m_Device(device) {}
    std::unique_ptr<ITemporalUpscaler> CreateView(const TemporalUpscalerDesc& desc);
    void Retire(const QueueTimelineProgress& progress);

  private:
    VulkanDevice& m_Device;
    std::vector<std::shared_ptr<FsrContext>> m_Contexts;
};
} // namespace GameEngine::Rendering
