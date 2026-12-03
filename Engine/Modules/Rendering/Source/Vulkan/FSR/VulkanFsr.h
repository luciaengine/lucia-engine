#pragma once

#include "../VulkanQueue/VulkanQueueRetireTracking.h"
#include "Rendering/Core/TemporalUpscaler.h"

#include <memory>
#include <vector>

namespace GameEngine::Rendering
{
class VulkanDevice;
struct FsrContext;
struct FsrDevice;

class VulkanFsr
{
  public:
    explicit VulkanFsr(VulkanDevice& device) : m_Device(device) {}
    std::unique_ptr<ITemporalUpscaler> CreateView(const TemporalUpscalerDesc& desc);
    void Retire(const QueueTimelineProgress& progress);

  private:
    VulkanDevice& m_Device;
    std::shared_ptr<FsrDevice> m_Backend;
    std::vector<std::shared_ptr<FsrContext>> m_Contexts;
};
} // namespace GameEngine::Rendering
