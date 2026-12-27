#pragma once

#include "Rendering/Core/TemporalDenoisedUpscaler.h"
#include "Rendering/Core/TemporalUpscaler.h"
#include "../VulkanQueue/VulkanQueueRetireTracking.h"

#include <cstdint>
#include <memory>
#include <vector>
#include <vulkan/vulkan.h>

namespace GameEngine::Rendering
{

class VulkanDevice;
struct DlssFeature;

enum class DlssPerfQuality : uint32_t
{
    UltraPerformance,
    MaxPerf,
    Balanced,
    MaxQuality,
    Dlaa,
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

    static constexpr DlssPerfQuality SelectPerfQuality(uint32_t inWidth, uint32_t inHeight,
                                                       uint32_t outWidth, uint32_t outHeight)
    {
        if (outWidth == 0u || outHeight == 0u)
            return DlssPerfQuality::UltraPerformance;
        if (inWidth == outWidth && inHeight == outHeight)
            return DlssPerfQuality::Dlaa;
        const float scale = static_cast<float>(inWidth) / static_cast<float>(outWidth);
        if (scale >= 0.62f)
            return DlssPerfQuality::MaxQuality;
        if (scale >= 0.54f)
            return DlssPerfQuality::Balanced;
        if (scale >= 0.42f)
            return DlssPerfQuality::MaxPerf;
        return DlssPerfQuality::UltraPerformance;
    }

    static constexpr bool ValidateDenoisedDesc(const TemporalDenoisedUpscalerDesc& desc)
    {
        return desc.OutputWidth >= 32u && desc.OutputHeight >= 32u &&
               desc.InputWidth > 0u && desc.InputHeight > 0u &&
               desc.InputWidth <= desc.OutputWidth && desc.InputHeight <= desc.OutputHeight &&
               desc.ColorFormat == TextureFormat::R16G16B16A16_FLOAT &&
               desc.OutputFormat == desc.ColorFormat &&
               desc.DiffuseAlbedoFormat == TextureFormat::R16G16B16A16_FLOAT &&
               desc.SpecularAlbedoFormat == TextureFormat::R16G16B16A16_FLOAT &&
               desc.NormalFormat == TextureFormat::R16G16B16A16_FLOAT &&
               desc.MotionFormat == TextureFormat::R16G16_FLOAT &&
               desc.RoughnessFormat == TextureFormat::R16_FLOAT &&
               (desc.DepthFormat == TextureFormat::D32_FLOAT || desc.DepthFormat == TextureFormat::R32_FLOAT);
    }

    static bool AddRequiredExtensions(VkInstance instance, VkPhysicalDevice physicalDevice,
                                      std::vector<const char*>& enabled);
    explicit VulkanDlss(VulkanDevice& device);
    ~VulkanDlss();
    std::unique_ptr<ITemporalUpscaler> CreateView(const TemporalUpscalerDesc& desc);
    std::unique_ptr<ITemporalDenoisedUpscaler> CreateDenoisedView(const TemporalDenoisedUpscalerDesc& desc);
    void Retire(const QueueTimelineProgress& progress);

  private:
    VulkanDevice& m_Device;
    bool m_Initialized = false;
    bool m_Available = false;
    bool m_RayReconstructionAvailable = false;
    std::vector<std::shared_ptr<DlssFeature>> m_Features;
};

} // namespace GameEngine::Rendering
