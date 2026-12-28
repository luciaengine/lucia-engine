#include "VulkanRayTracingPipeline.h"

#include "Logger/Logger.h"
#include "VulkanDevice/VulkanDevice.h"

#include <cstring>
#include <limits>
#include <string>

namespace GameEngine
{
namespace Rendering
{

#ifdef VK_KHR_ray_tracing_pipeline
static_assert(kShaderStageRayGen == static_cast<uint32_t>(VK_SHADER_STAGE_RAYGEN_BIT_KHR));
static_assert(kShaderStageAnyHit == static_cast<uint32_t>(VK_SHADER_STAGE_ANY_HIT_BIT_KHR));
static_assert(kShaderStageClosestHit == static_cast<uint32_t>(VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR));
static_assert(kShaderStageMiss == static_cast<uint32_t>(VK_SHADER_STAGE_MISS_BIT_KHR));
static_assert(kShaderStageIntersection == static_cast<uint32_t>(VK_SHADER_STAGE_INTERSECTION_BIT_KHR));
static_assert(kShaderStageCallable == static_cast<uint32_t>(VK_SHADER_STAGE_CALLABLE_BIT_KHR));

namespace
{

VkShaderStageFlagBits ToVkRtShaderStage(RayTracingShaderStage stage)
{
    switch (stage)
    {
    case RayTracingShaderStage::RayGen:       return VK_SHADER_STAGE_RAYGEN_BIT_KHR;
    case RayTracingShaderStage::Miss:         return VK_SHADER_STAGE_MISS_BIT_KHR;
    case RayTracingShaderStage::ClosestHit:   return VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
    case RayTracingShaderStage::AnyHit:       return VK_SHADER_STAGE_ANY_HIT_BIT_KHR;
    case RayTracingShaderStage::Intersection: return VK_SHADER_STAGE_INTERSECTION_BIT_KHR;
    case RayTracingShaderStage::Callable:     return VK_SHADER_STAGE_CALLABLE_BIT_KHR;
    }
    return VK_SHADER_STAGE_RAYGEN_BIT_KHR;
}

VkRayTracingShaderGroupTypeKHR ToVkRtGroupType(RayTracingShaderGroupType type)
{
    switch (type)
    {
    case RayTracingShaderGroupType::General:            return VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
    case RayTracingShaderGroupType::TrianglesHitGroup:  return VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
    case RayTracingShaderGroupType::ProceduralHitGroup: return VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR;
    }
    return VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
}

uint32_t ToVkShaderIndex(uint32_t index)
{
    return index == kInvalidRayTracingShaderIndex ? VK_SHADER_UNUSED_KHR : index;
}

ShaderBindingTableCounts CountSbtEntries(const RayTracingPipelineDesc& desc)
{
    ShaderBindingTableCounts counts{};
    for (const RayTracingShaderGroupDesc& group : desc.Groups)
    {
        if (group.Type == RayTracingShaderGroupType::General)
        {
            const RayTracingShaderStage stage = desc.Stages[group.GeneralShader].Stage;
            if (stage == RayTracingShaderStage::RayGen)
            {
                ++counts.RayGenCount;
            }
            else if (stage == RayTracingShaderStage::Miss)
            {
                ++counts.MissCount;
            }
            else if (stage == RayTracingShaderStage::Callable)
            {
                ++counts.CallableCount;
            }
        }
        else
        {
            ++counts.HitGroupCount;
        }
    }
    return counts;
}

} // namespace
#endif // VK_KHR_ray_tracing_pipeline

VulkanRayTracingPipeline::VulkanRayTracingPipeline(VulkanDevice& device, const RayTracingPipelineDesc& desc)
    : m_Device(device)
{
#ifndef VK_KHR_ray_tracing_pipeline
    (void)desc;
    return;
#else
    if (!m_Device.SupportsRayTracingPipeline())
    {
        return;
    }

    auto fpCreatePipelines = m_Device.GetCmdCreateRayTracingPipelinesKHR();
    auto fpGetGroupHandles = m_Device.GetRayTracingShaderGroupHandlesKHR();
    if (!fpCreatePipelines || !fpGetGroupHandles)
    {
        return;
    }

    const RayTracingPipelineCapabilities caps = m_Device.GetRayTracingPipelineCapabilities();
    std::string error;
    if (!ValidateRayTracingPipelineDesc(desc, caps, &error))
    {
        Logger::Log::Error("VulkanRayTracingPipeline: invalid descriptor ({}): {}",
                           desc.DebugName.empty() ? "<unnamed>" : desc.DebugName, error);
        return;
    }

    VkDevice vkDevice = m_Device.GetVkDevice();
    if (vkDevice == VK_NULL_HANDLE)
    {
        return;
    }

    std::vector<VkShaderModule> modules;
    modules.reserve(desc.Stages.size());
    std::vector<VkPipelineShaderStageCreateInfo> vkStages;
    vkStages.reserve(desc.Stages.size());
    uint32_t combinedStageMask = 0u;

    const char* debugLabel = desc.DebugName.empty() ? nullptr : desc.DebugName.c_str();
    for (const RayTracingShaderStageDesc& stage : desc.Stages)
    {
        const VkShaderStageFlagBits vkStage = ToVkRtShaderStage(stage.Stage);
        VkShaderModule module = m_Device.CreateShaderModuleFromBytes(stage.SpirvBytecode, debugLabel, vkStage);
        if (module == VK_NULL_HANDLE)
        {
            for (VkShaderModule existing : modules)
            {
                vkDestroyShaderModule(vkDevice, existing, nullptr);
            }
            return;
        }
        modules.push_back(module);
        combinedStageMask |= static_cast<uint32_t>(vkStage);

        VkPipelineShaderStageCreateInfo stageInfo{};
        stageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stageInfo.stage = vkStage;
        stageInfo.module = module;
        stageInfo.pName = stage.EntryPoint.c_str();
        vkStages.push_back(stageInfo);
    }

    auto destroyModules = [vkDevice, &modules]()
    {
        for (VkShaderModule module : modules)
        {
            vkDestroyShaderModule(vkDevice, module, nullptr);
        }
        modules.clear();
    };

    m_SetLayouts.reserve(desc.DescriptorSetLayouts.size());
    for (const DescriptorSetLayoutDesc& setDesc : desc.DescriptorSetLayouts)
    {
        uint64_t key = 0u;
        VkDescriptorSetLayout layout = m_Device.GetOrCreateDescriptorSetLayoutCached(setDesc, key);
        if (layout == VK_NULL_HANDLE)
        {
            destroyModules();
            ReleaseResources();
            return;
        }
        m_SetLayouts.push_back(layout);
    }

    const uint32_t pushStages = desc.PushConstantStagesMask != 0u ? desc.PushConstantStagesMask : combinedStageMask;
    uint64_t pipelineLayoutKey = 0u;
    m_PipelineLayout = m_Device.GetOrCreatePipelineLayoutCached(
        m_SetLayouts, desc.PushConstantSize, pushStages, pipelineLayoutKey);
    if (m_PipelineLayout == VK_NULL_HANDLE)
    {
        destroyModules();
        ReleaseResources();
        return;
    }

    std::vector<VkRayTracingShaderGroupCreateInfoKHR> vkGroups;
    vkGroups.reserve(desc.Groups.size());
    for (const RayTracingShaderGroupDesc& group : desc.Groups)
    {
        VkRayTracingShaderGroupCreateInfoKHR groupInfo{};
        groupInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        groupInfo.type = ToVkRtGroupType(group.Type);
        groupInfo.generalShader = ToVkShaderIndex(group.GeneralShader);
        groupInfo.closestHitShader = ToVkShaderIndex(group.ClosestHitShader);
        groupInfo.anyHitShader = ToVkShaderIndex(group.AnyHitShader);
        groupInfo.intersectionShader = ToVkShaderIndex(group.IntersectionShader);
        vkGroups.push_back(groupInfo);
    }

    VkRayTracingPipelineCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
    createInfo.stageCount = static_cast<uint32_t>(vkStages.size());
    createInfo.pStages = vkStages.data();
    createInfo.groupCount = static_cast<uint32_t>(vkGroups.size());
    createInfo.pGroups = vkGroups.data();
    createInfo.maxPipelineRayRecursionDepth = desc.MaxRayRecursionDepth;
    createInfo.layout = m_PipelineLayout;
#ifdef VK_EXT_descriptor_buffer
    if (m_Device.AnySetLayoutIsDescriptorBufferEligible(m_SetLayouts))
    {
        createInfo.flags |= VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;
    }
#endif

    const VkResult result = fpCreatePipelines(
        vkDevice, VK_NULL_HANDLE, VK_NULL_HANDLE, 1u, &createInfo, nullptr, &m_Pipeline);
    destroyModules();

    if (result != VK_SUCCESS || m_Pipeline == VK_NULL_HANDLE)
    {
        Logger::Log::Error("VulkanRayTracingPipeline: vkCreateRayTracingPipelinesKHR failed ({}) for '{}'",
                           static_cast<int>(result), desc.DebugName.empty() ? "<unnamed>" : desc.DebugName);
        ReleaseResources();
        return;
    }

    if (debugLabel != nullptr)
    {
        m_Device.SetVkObjectName(VK_OBJECT_TYPE_PIPELINE,
                                 reinterpret_cast<uint64_t>(m_Pipeline),
                                 debugLabel);
    }

    const uint32_t groupCount = static_cast<uint32_t>(vkGroups.size());
    const uint32_t handleSize = caps.ShaderGroupHandleSize;
    if (handleSize == 0u ||
        static_cast<uint64_t>(groupCount) > std::numeric_limits<size_t>::max() / handleSize)
    {
        Logger::Log::Error("VulkanRayTracingPipeline: invalid shader group handle byte size");
        ReleaseResources();
        return;
    }

    const size_t totalHandleBytes = static_cast<size_t>(groupCount) * handleSize;
    m_ShaderGroupHandles.resize(totalHandleBytes);
    const VkResult handleResult = fpGetGroupHandles(
        vkDevice, m_Pipeline, 0u, groupCount, totalHandleBytes, m_ShaderGroupHandles.data());
    if (handleResult != VK_SUCCESS)
    {
        Logger::Log::Error("VulkanRayTracingPipeline: vkGetRayTracingShaderGroupHandlesKHR failed ({})",
                           static_cast<int>(handleResult));
        ReleaseResources();
        return;
    }

    const ShaderBindingTableCounts counts = CountSbtEntries(desc);
    if (!ComputeShaderBindingTableLayout(caps, counts, m_DefaultSbtLayout, &error))
    {
        Logger::Log::Error("VulkanRayTracingPipeline: failed to compute default SBT layout: {}", error);
        ReleaseResources();
        return;
    }

    m_PushConstantStageFlags = desc.PushConstantSize > 0u ? static_cast<VkShaderStageFlags>(pushStages) : 0u;
    m_GroupCount = groupCount;
    m_HandleSize = handleSize;
    m_Valid = true;
#endif // VK_KHR_ray_tracing_pipeline
}

VulkanRayTracingPipeline::~VulkanRayTracingPipeline()
{
    ReleaseResources();
}

void VulkanRayTracingPipeline::ReleaseResources()
{
    VkDevice vkDevice = m_Device.GetVkDevice();
    if (vkDevice != VK_NULL_HANDLE)
    {
        if (m_Pipeline != VK_NULL_HANDLE)
        {
            vkDestroyPipeline(vkDevice, m_Pipeline, nullptr);
        }
        if (m_PipelineLayout != VK_NULL_HANDLE)
        {
            m_Device.ReleasePipelineLayoutCached(m_PipelineLayout);
        }
        for (VkDescriptorSetLayout layout : m_SetLayouts)
        {
            if (layout != VK_NULL_HANDLE)
            {
                m_Device.ReleaseDescriptorSetLayoutCached(layout);
            }
        }
    }
    m_Pipeline = VK_NULL_HANDLE;
    m_PipelineLayout = VK_NULL_HANDLE;
    m_SetLayouts.clear();
    m_ShaderGroupHandles.clear();
    m_DefaultSbtLayout = {};
    m_PushConstantStageFlags = 0;
    m_GroupCount = 0u;
    m_HandleSize = 0u;
    m_Valid = false;
}

bool VulkanRayTracingPipeline::GetShaderGroupHandles(uint32_t firstGroup,
                                                     uint32_t groupCount,
                                                     std::span<uint8_t> outHandles) const
{
    if (!m_Valid || m_HandleSize == 0u)
    {
        return false;
    }
    if (static_cast<uint64_t>(firstGroup) + groupCount > m_GroupCount)
    {
        return false;
    }
    const uint64_t requiredBytes = static_cast<uint64_t>(groupCount) * m_HandleSize;
    if (requiredBytes > outHandles.size())
    {
        return false;
    }
    if (groupCount == 0u)
    {
        return true;
    }
    const size_t srcOffset = static_cast<size_t>(firstGroup) * m_HandleSize;
    std::memcpy(outHandles.data(), m_ShaderGroupHandles.data() + srcOffset, static_cast<size_t>(requiredBytes));
    return true;
}

void VulkanRayTracingPipeline::Bind(VkCommandBuffer commandBuffer) const
{
#ifdef VK_KHR_ray_tracing_pipeline
    if (!m_Valid || m_Pipeline == VK_NULL_HANDLE || commandBuffer == VK_NULL_HANDLE)
    {
        return;
    }
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, m_Pipeline);
#else
    (void)commandBuffer;
#endif
}

#ifdef VK_KHR_ray_tracing_pipeline
bool VulkanRayTracingPipeline::BuildSbtRegion(VulkanDevice& device,
                                              const ShaderBindingTableBufferRegion& region,
                                              bool isRayGen,
                                              VkStridedDeviceAddressRegionKHR& outVkRegion)
{
    outVkRegion = {};
    if (!region.Buffer.IsValid() || region.Size == 0u)
    {
        return !isRayGen;
    }

    const uint64_t baseAddress = device.GetBufferDeviceAddress(region.Buffer);
    if (baseAddress == 0u)
    {
        return false;
    }
    if (baseAddress > std::numeric_limits<uint64_t>::max() - region.Offset)
    {
        return false;
    }

    const uint64_t address = baseAddress + region.Offset;
    const RayTracingPipelineCapabilities caps = device.GetRayTracingPipelineCapabilities();
    if (caps.ShaderGroupBaseAlignment > 0u && (address % caps.ShaderGroupBaseAlignment) != 0u)
    {
        return false;
    }
    if (caps.ShaderGroupHandleAlignment > 0u && (region.Stride % caps.ShaderGroupHandleAlignment) != 0u)
    {
        return false;
    }
    if (isRayGen && region.Stride != region.Size)
    {
        return false;
    }

    outVkRegion.deviceAddress = address;
    outVkRegion.stride = region.Stride;
    outVkRegion.size = region.Size;
    return true;
}

bool VulkanRayTracingPipeline::BuildSbtRegions(VulkanDevice& device,
                                               const DispatchRaysDesc& desc,
                                               VkStridedDeviceAddressRegionKHR& outRayGen,
                                               VkStridedDeviceAddressRegionKHR& outMiss,
                                               VkStridedDeviceAddressRegionKHR& outHitGroup,
                                               VkStridedDeviceAddressRegionKHR& outCallable)
{
    return BuildSbtRegion(device, desc.RayGen, true, outRayGen) &&
           BuildSbtRegion(device, desc.Miss, false, outMiss) &&
           BuildSbtRegion(device, desc.HitGroup, false, outHitGroup) &&
           BuildSbtRegion(device, desc.Callable, false, outCallable);
}
#endif // VK_KHR_ray_tracing_pipeline

void VulkanRayTracingPipeline::RecordTraceRays(VulkanDevice& device,
                                               VkCommandBuffer commandBuffer,
                                               const DispatchRaysDesc& desc)
{
#ifndef VK_KHR_ray_tracing_pipeline
    (void)device;
    (void)commandBuffer;
    (void)desc;
#else
    if (!device.SupportsRayTracingPipeline() || commandBuffer == VK_NULL_HANDLE)
    {
        return;
    }
    if (desc.Width == 0u || desc.Height == 0u || desc.Depth == 0u)
    {
        return;
    }
    auto fpTraceRays = device.GetCmdTraceRaysKHR();
    if (!fpTraceRays)
    {
        return;
    }

    const RayTracingPipelineCapabilities caps = device.GetRayTracingPipelineCapabilities();
    if (caps.MaxDispatchRaysDimension > 0u)
    {
        const uint64_t wh = static_cast<uint64_t>(desc.Width) * static_cast<uint64_t>(desc.Height);
        if (wh > caps.MaxDispatchRaysDimension ||
            static_cast<uint64_t>(desc.Depth) > caps.MaxDispatchRaysDimension / wh)
        {
            Logger::Log::Warning("VulkanRayTracingPipeline: TraceRays dimensions {}x{}x{} exceed device limit {}",
                                 desc.Width, desc.Height, desc.Depth, caps.MaxDispatchRaysDimension);
            return;
        }
    }

    VkStridedDeviceAddressRegionKHR rayGen{};
    VkStridedDeviceAddressRegionKHR miss{};
    VkStridedDeviceAddressRegionKHR hitGroup{};
    VkStridedDeviceAddressRegionKHR callable{};
    if (!BuildSbtRegions(device, desc, rayGen, miss, hitGroup, callable))
    {
        Logger::Log::Warning("VulkanRayTracingPipeline: TraceRays skipped due to invalid SBT region");
        return;
    }

    // Render graph passes currently track compute-stage barriers. Ensure prior
    // compute/transfer/AS writes are visible to ray-tracing stages before dispatch
    // and ray-tracing writes are visible to downstream compute passes afterward.
    VkMemoryBarrier preBarrier{};
    preBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    preBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                               VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    preBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                               VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR,
        0u, 1u, &preBarrier, 0u, nullptr, 0u, nullptr);

    fpTraceRays(commandBuffer, &rayGen, &miss, &hitGroup, &callable, desc.Width, desc.Height, desc.Depth);

    VkMemoryBarrier postBarrier{};
    postBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    postBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    postBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0u, 1u, &postBarrier, 0u, nullptr, 0u, nullptr);
#endif // VK_KHR_ray_tracing_pipeline
}

} // namespace Rendering
} // namespace GameEngine
