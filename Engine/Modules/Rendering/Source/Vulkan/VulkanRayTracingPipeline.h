#pragma once

#include "Rendering/RayTracing/RayTracingPipeline.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

class VulkanDevice;

/// Vulkan implementation of IRayTracingPipeline backed by VK_KHR_ray_tracing_pipeline.
/// When VK_KHR_ray_tracing_pipeline is absent at compile time or disabled at runtime,
/// construction leaves IsValid() == false and VulkanDevice::CreateRayTracingPipeline returns nullptr.
/// Lifetime: callers must destroy pipeline instances before the owning VulkanDevice shuts down or rebuilds.
class VulkanRayTracingPipeline final : public IRayTracingPipeline
{
  public:
    VulkanRayTracingPipeline(VulkanDevice& device, const RayTracingPipelineDesc& desc);
    ~VulkanRayTracingPipeline() override;

    VulkanRayTracingPipeline(const VulkanRayTracingPipeline&) = delete;
    VulkanRayTracingPipeline& operator=(const VulkanRayTracingPipeline&) = delete;

    bool IsValid() const override { return m_Valid; }
    uint32_t GetShaderGroupCount() const override { return m_GroupCount; }
    uint32_t GetShaderGroupHandleSize() const override { return m_HandleSize; }
    bool GetShaderGroupHandles(uint32_t firstGroup,
                               uint32_t groupCount,
                               std::span<uint8_t> outHandles) const override;
    const ShaderBindingTableLayout& GetDefaultSbtLayout() const override { return m_DefaultSbtLayout; }

    VkPipeline GetVkPipeline() const { return m_Pipeline; }
    VkPipelineLayout GetVkPipelineLayout() const { return m_PipelineLayout; }
    VkShaderStageFlags GetPushConstantStageFlags() const { return m_PushConstantStageFlags; }

    void Bind(VkCommandBuffer commandBuffer) const;

#ifdef VK_KHR_ray_tracing_pipeline
    /// Builds one validated VkStridedDeviceAddressRegionKHR from a buffer handle and byte slice.
    static bool BuildSbtRegion(VulkanDevice& device,
                               const ShaderBindingTableBufferRegion& region,
                               bool isRayGen,
                               VkStridedDeviceAddressRegionKHR& outVkRegion);

    /// Builds all four SBT address regions for a TraceRays dispatch.
    static bool BuildSbtRegions(VulkanDevice& device,
                                const DispatchRaysDesc& desc,
                                VkStridedDeviceAddressRegionKHR& outRayGen,
                                VkStridedDeviceAddressRegionKHR& outMiss,
                                VkStridedDeviceAddressRegionKHR& outHitGroup,
                                VkStridedDeviceAddressRegionKHR& outCallable);
#endif

    /// Records vkCmdTraceRaysKHR when supported and all SBT/dimension checks succeed.
    static void RecordTraceRays(VulkanDevice& device,
                                VkCommandBuffer commandBuffer,
                                const DispatchRaysDesc& desc);

  private:
    void ReleaseResources();

    VulkanDevice& m_Device;
    VkPipeline m_Pipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_PipelineLayout = VK_NULL_HANDLE;
    std::vector<VkDescriptorSetLayout> m_SetLayouts;
    std::vector<uint8_t> m_ShaderGroupHandles;
    ShaderBindingTableLayout m_DefaultSbtLayout{};
    VkShaderStageFlags m_PushConstantStageFlags = 0;
    uint32_t m_GroupCount = 0;
    uint32_t m_HandleSize = 0;
    bool m_Valid = false;
};

} // namespace Rendering
} // namespace GameEngine
