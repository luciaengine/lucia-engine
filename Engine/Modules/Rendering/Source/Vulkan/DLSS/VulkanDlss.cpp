#include "VulkanDlss.h"

#include "../VulkanCommandList.h"
#include "../VulkanDevice/VulkanDevice.h"
#include "../VulkanPipelineCache/VulkanPipelineCache.h"
#include "Logger/Logger.h"

#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_vk.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string_view>

namespace GameEngine::Rendering
{
namespace
{
constexpr char kProjectId[] = "f724153c-ac71-4d82-8567-a34dc78199ea";

NVSDK_NGX_PerfQuality_Value Quality(const TemporalUpscalerDesc& desc)
{
    const float scale = static_cast<float>(desc.InputWidth) / static_cast<float>(desc.OutputWidth);
    if (scale >= 0.62f)
        return NVSDK_NGX_PerfQuality_Value_MaxQuality;
    if (scale >= 0.54f)
        return NVSDK_NGX_PerfQuality_Value_Balanced;
    if (scale >= 0.42f)
        return NVSDK_NGX_PerfQuality_Value_MaxPerf;
    return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
}

NVSDK_NGX_Resource_VK Resource(VulkanDevice& device, TextureHandle handle, bool depth = false, bool writable = false)
{
    const VkImageSubresourceRange range{depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkExtent3D extent = device.GetVkImageExtent(handle);
    return NVSDK_NGX_Create_ImageView_Resource_VK(device.GetVkImageView(handle), device.GetVkImage(handle), range,
                                                  device.GetVkImageFormat(handle), extent.width, extent.height, writable);
}
} // namespace

struct DlssFeature
{
    NVSDK_NGX_Parameter* Parameters = nullptr;
    NVSDK_NGX_Handle* Handle = nullptr;
    std::optional<QueueRetireTags> RetireAfter;

    ~DlssFeature()
    {
        if (Handle)
            NVSDK_NGX_VULKAN_ReleaseFeature(Handle);
        if (Parameters)
            NVSDK_NGX_VULKAN_DestroyParameters(Parameters);
    }
    std::atomic<bool> Attached{true};
};

class VulkanDlssView final : public ITemporalUpscaler
{
  public:
    VulkanDlssView(VulkanDevice& device, const TemporalUpscalerDesc& desc, const std::shared_ptr<DlssFeature>& feature)
        : m_Device(device), m_Desc(desc), m_Feature(feature) {}

    ~VulkanDlssView() override
    {
        if (auto feature = m_Feature.lock())
            feature->Attached = false;
    }
    const TemporalUpscalerDesc& GetDesc() const override { return m_Desc; }

    bool Encode(CommandList& cmd, const TemporalUpscalerFrame& frame) override
    {
        auto feature = m_Feature.lock();
        if (!feature || !frame.Color.IsValid() || !frame.Depth.IsValid() || !frame.Motion.IsValid() ||
            !frame.Output.IsValid())
            return false;
        auto& commands = static_cast<VulkanCommandList&>(cmd);
        VkCommandBuffer buffer = commands.GetVkCommandBuffer();
        if (!buffer)
            return false;
        commands.InvalidateExternalComputeBindings();
        if (!feature->Handle)
        {
            NVSDK_NGX_DLSS_Create_Params create{};
            create.Feature.InWidth = m_Desc.InputWidth;
            create.Feature.InHeight = m_Desc.InputHeight;
            create.Feature.InTargetWidth = m_Desc.OutputWidth;
            create.Feature.InTargetHeight = m_Desc.OutputHeight;
            create.Feature.InPerfQualityValue = Quality(m_Desc);
            create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR |
                NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted;
            const auto result = NGX_VULKAN_CREATE_DLSS_EXT1(m_Device.GetVkDevice(), buffer, 1, 1, &feature->Handle,
                                                            feature->Parameters, &create);
            if (NVSDK_NGX_FAILED(result) || !feature->Handle)
            {
                Logger::Log::Warning("DLSS Super Resolution creation failed ({:#x})", static_cast<uint32_t>(result));
                return false;
            }
        }

        auto color = Resource(m_Device, frame.Color);
        auto depth = Resource(m_Device, frame.Depth, m_Desc.DepthFormat == TextureFormat::D32_FLOAT);
        auto motion = Resource(m_Device, frame.Motion);
        auto output = Resource(m_Device, frame.Output, false, true);
        NVSDK_NGX_Resource_VK exposure{};
        NVSDK_NGX_VK_DLSS_Eval_Params eval{};
        if (frame.Exposure.IsValid())
        {
            exposure = Resource(m_Device, frame.Exposure);
            eval.pInExposureTexture = &exposure;
        }
        if (!color.Resource.ImageViewInfo.ImageView || !depth.Resource.ImageViewInfo.ImageView ||
            !motion.Resource.ImageViewInfo.ImageView || !output.Resource.ImageViewInfo.ImageView ||
            (frame.Exposure.IsValid() && !exposure.Resource.ImageViewInfo.ImageView))
            return false;
        eval.Feature.pInColor = &color;
        eval.Feature.pInOutput = &output;
        eval.pInDepth = &depth;
        eval.pInMotionVectors = &motion;
        eval.InJitterOffsetX = frame.JitterX;
        eval.InJitterOffsetY = frame.JitterY;
        eval.InMVScaleX = frame.MotionScaleX;
        eval.InMVScaleY = frame.MotionScaleY;
        eval.InRenderSubrectDimensions = {m_Desc.InputWidth, m_Desc.InputHeight};
        eval.InReset = frame.Reset;
        eval.InPreExposure = frame.PreExposure;
        eval.InExposureScale = 1.0f;
        const auto result = NGX_VULKAN_EVALUATE_DLSS_EXT(buffer, feature->Handle, feature->Parameters, &eval);
        if (NVSDK_NGX_FAILED(result))
            Logger::Log::Warning("DLSS Super Resolution evaluation failed ({:#x})", static_cast<uint32_t>(result));
        return NVSDK_NGX_SUCCEED(result);
    }

  private:
    VulkanDevice& m_Device;
    TemporalUpscalerDesc m_Desc;
    std::weak_ptr<DlssFeature> m_Feature;
};

bool VulkanDlss::AddRequiredExtensions(VkInstance instance, VkPhysicalDevice physicalDevice,
                                       std::vector<const char*>& enabled)
{
    NVSDK_NGX_FeatureDiscoveryInfo discovery{};
    discovery.SDKVersion = NVSDK_NGX_Version_API;
    discovery.FeatureID = NVSDK_NGX_Feature_SuperSampling;
    discovery.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
    discovery.Identifier.v.ProjectDesc = {kProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, GE_DLSS_ENGINE_VERSION};
    uint32_t count = 0;
    VkExtensionProperties* required = nullptr;
    const auto result = physicalDevice ?
        NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements(instance, physicalDevice, &discovery, &count, &required) :
        NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements(&discovery, &count, &required);
    if (NVSDK_NGX_FAILED(result))
        return false;
    auto enumerate = [physicalDevice](uint32_t* size, VkExtensionProperties* properties)
    {
        return physicalDevice ? vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, size, properties) :
                                vkEnumerateInstanceExtensionProperties(nullptr, size, properties);
    };
    uint32_t size = 0;
    if (enumerate(&size, nullptr) != VK_SUCCESS)
        return false;
    std::vector<VkExtensionProperties> available(size);
    if (enumerate(&size, available.data()) != VK_SUCCESS)
        return false;
    for (uint32_t i = 0; i < count; ++i)
    {
        const std::string_view name = required[i].extensionName;
        if (std::none_of(available.begin(), available.end(), [name](const auto& ext){ return name == ext.extensionName; }))
            return false;
    }
    for (uint32_t i = 0; i < count; ++i)
        if (std::find(enabled.begin(), enabled.end(), std::string_view(required[i].extensionName)) == enabled.end())
            enabled.push_back(required[i].extensionName);
    return true;
}

VulkanDlss::VulkanDlss(VulkanDevice& device) : m_Device(device)
{
    const auto cache = std::filesystem::path(VulkanPipelineCache::GetPlatformCacheDirectory()) / "NGX";
    std::error_code error;
    std::filesystem::create_directories(cache, error);
    if (error)
        return;
    const auto result = NVSDK_NGX_VULKAN_Init_with_ProjectID(kProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM,
        GE_DLSS_ENGINE_VERSION, cache.wstring().c_str(), device.GetVkInstance(), device.GetVkPhysicalDevice(),
        device.GetVkDevice(), vkGetInstanceProcAddr, vkGetDeviceProcAddr);
    if (NVSDK_NGX_FAILED(result))
        return;
    m_Initialized = true;
    NVSDK_NGX_Parameter* capabilities = nullptr;
    if (NVSDK_NGX_FAILED(NVSDK_NGX_VULKAN_GetCapabilityParameters(&capabilities)) || !capabilities)
        return;
    int available = 0;
    m_Available = NVSDK_NGX_SUCCEED(capabilities->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &available)) && available;
    NVSDK_NGX_VULKAN_DestroyParameters(capabilities);
}

VulkanDlss::~VulkanDlss()
{
    m_Features.clear();
    if (m_Initialized)
        NVSDK_NGX_VULKAN_Shutdown1(m_Device.GetVkDevice());
}

std::unique_ptr<ITemporalUpscaler> VulkanDlss::CreateView(const TemporalUpscalerDesc& desc)
{
    if (!m_Available || desc.OutputWidth < 32 || desc.OutputHeight < 32 || !desc.InputWidth || !desc.InputHeight || desc.InputWidth > desc.OutputWidth ||
        desc.InputHeight > desc.OutputHeight || desc.ColorFormat != TextureFormat::R16G16B16A16_FLOAT ||
        desc.OutputFormat != desc.ColorFormat || desc.MotionFormat != TextureFormat::R16G16_FLOAT ||
        (desc.DepthFormat != TextureFormat::D32_FLOAT && desc.DepthFormat != TextureFormat::R32_FLOAT))
        return nullptr;
    auto feature = std::make_shared<DlssFeature>();
    constexpr auto sampled = static_cast<uint32_t>(TextureUsage::ShaderResource);
    constexpr auto storage = sampled | static_cast<uint32_t>(TextureUsage::UnorderedAccess);
    if (!m_Device.IsTextureFormatSupported(desc.ColorFormat, storage | static_cast<uint32_t>(TextureUsage::RenderTarget)) ||
        !m_Device.IsTextureFormatSupported(desc.MotionFormat, storage) ||
        !m_Device.IsTextureFormatSupported(TextureFormat::R16_FLOAT, storage) ||
        !m_Device.IsTextureFormatSupported(desc.DepthFormat, sampled))
        return nullptr;
    if (NVSDK_NGX_FAILED(NVSDK_NGX_VULKAN_GetCapabilityParameters(&feature->Parameters)) || !feature->Parameters)
        return nullptr;
    unsigned optimalWidth{}, optimalHeight{}, maxWidth{}, maxHeight{}, minWidth{}, minHeight{};
    float sharpness{};
    const auto settings = NGX_DLSS_GET_OPTIMAL_SETTINGS(feature->Parameters, desc.OutputWidth, desc.OutputHeight,
        Quality(desc), &optimalWidth, &optimalHeight, &maxWidth, &maxHeight, &minWidth, &minHeight, &sharpness);
    if (NVSDK_NGX_FAILED(settings) || desc.InputWidth < minWidth || desc.InputWidth > maxWidth ||
        desc.InputHeight < minHeight || desc.InputHeight > maxHeight)
        return nullptr;
    m_Features.push_back(feature);
    return std::make_unique<VulkanDlssView>(m_Device, desc, feature);
}

void VulkanDlss::Retire(const QueueTimelineProgress& progress)
{
    // BeginFrame has submitted every previously recorded command list. Snapshot the last
    // submissions once the view is gone, then keep the feature until they all complete.
    std::erase_if(m_Features, [&progress](const auto& feature)
    {
        if (feature->Attached)
            return false;
        if (!feature->RetireAfter)
            feature->RetireAfter = QueueRetireTags{progress.graphicsSubmitted, progress.computeSubmitted, progress.transferSubmitted};
        return progress.Retires(*feature->RetireAfter);
    });
}
} // namespace GameEngine::Rendering
