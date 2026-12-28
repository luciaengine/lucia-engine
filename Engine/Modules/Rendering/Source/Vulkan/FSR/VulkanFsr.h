#pragma once

#include "../VulkanQueue/VulkanQueueRetireTracking.h"
#include "Rendering/Core/TemporalUpscaler.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::Rendering
{
class VulkanDevice;
struct FsrContext;
struct FsrDevice;

/// Capability and frame-generation readiness snapshot for the Vulkan FSR provider.
struct VulkanFsrCapabilities
{
    bool UpscalingAvailable = false;
    bool FrameGenerationAvailable = false;
    bool SupportsHdr = true;
    bool SupportsPreparedDepth = true;
    bool OwnsSwapchain = false;
    uint32_t ApiVersionMajor = 0;
    uint32_t ApiVersionMinor = 0;
    uint32_t ApiVersionPatch = 0;
    const char* FrameGenerationUnavailableReason = nullptr;
};

class VulkanFsr
{
  public:
    explicit VulkanFsr(VulkanDevice& device) : m_Device(device) {}
    VulkanFsrCapabilities QueryCapabilities() const;
    bool IsFrameGenerationReady() const { return QueryCapabilities().FrameGenerationAvailable; }
    std::unique_ptr<ITemporalUpscaler> CreateView(const TemporalUpscalerDesc& desc);
    void Retire(const QueueTimelineProgress& progress);

  private:
    VulkanDevice& m_Device;
    std::shared_ptr<FsrDevice> m_Backend;
    std::vector<std::shared_ptr<FsrContext>> m_Contexts;
};
} // namespace GameEngine::Rendering
