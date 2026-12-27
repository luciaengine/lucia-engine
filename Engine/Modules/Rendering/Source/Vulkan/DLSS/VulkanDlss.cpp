#include "VulkanDlss.h"
#include "../VulkanQueue/TemporalFeatureLifetime.h"

#include "../VulkanCommandList.h"
#include "../VulkanDevice/VulkanDevice.h"
#include "../VulkanPipelineCache/VulkanPipelineCache.h"
#include "Logger/Logger.h"

#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_vk.h>
#ifdef GE_HAS_NGX_DLSSD
#include <nvsdk_ngx_helpers_dlssd_vk.h>
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <string_view>

namespace GameEngine::Rendering
{
namespace
{
constexpr char kProjectId[] = "f724153c-ac71-4d82-8567-a34dc78199ea";

NVSDK_NGX_PerfQuality_Value Quality(uint32_t inWidth, uint32_t inHeight, uint32_t outWidth, uint32_t outHeight)
{
    switch (VulkanDlss::SelectPerfQuality(inWidth, inHeight, outWidth, outHeight))
    {
    case DlssPerfQuality::Dlaa:
#ifdef NVSDK_NGX_PerfQuality_Value_DLAA
        return NVSDK_NGX_PerfQuality_Value_DLAA;
#else
        return NVSDK_NGX_PerfQuality_Value_MaxQuality;
#endif
    case DlssPerfQuality::MaxQuality:
        return NVSDK_NGX_PerfQuality_Value_MaxQuality;
    case DlssPerfQuality::Balanced:
        return NVSDK_NGX_PerfQuality_Value_Balanced;
    case DlssPerfQuality::MaxPerf:
        return NVSDK_NGX_PerfQuality_Value_MaxPerf;
    case DlssPerfQuality::UltraPerformance:
        return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
    }
    return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
}

NVSDK_NGX_PerfQuality_Value Quality(const TemporalUpscalerDesc& desc)
{
    return Quality(desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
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
    TemporalFeatureLifetime Lifetime;

    ~DlssFeature()
    {
        if (Handle)
            NVSDK_NGX_VULKAN_ReleaseFeature(Handle);
        if (Parameters)
            NVSDK_NGX_VULKAN_DestroyParameters(Parameters);
    }
};

class VulkanDlssView final : public ITemporalUpscaler
{
  public:
    VulkanDlssView(VulkanDevice& device, const TemporalUpscalerDesc& desc, const std::shared_ptr<DlssFeature>& feature)
        : m_Device(device), m_Desc(desc), m_Feature(feature) {}

    ~VulkanDlssView() override
    {
        if (auto feature = m_Feature.lock())
            feature->Lifetime.Detach();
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

#ifdef GE_HAS_NGX_DLSSD
class VulkanDlssRRView final : public ITemporalDenoisedUpscaler
{
  public:
    VulkanDlssRRView(VulkanDevice& device, const TemporalDenoisedUpscalerDesc& desc,
                     const std::shared_ptr<DlssFeature>& feature)
        : m_Device(device), m_Desc(desc), m_Feature(feature)
    {
    }

    ~VulkanDlssRRView() override
    {
        if (auto feature = m_Feature.lock())
            feature->Lifetime.Detach();
    }

    const TemporalDenoisedUpscalerDesc& GetDesc() const override { return m_Desc; }

    bool Encode(CommandList& cmd, const TemporalDenoisedUpscalerFrame& frame) override
    {
        auto feature = m_Feature.lock();
        if (!feature || !frame.Color.IsValid() || !frame.Depth.IsValid() || !frame.Motion.IsValid() ||
            !frame.DiffuseAlbedo.IsValid() || !frame.SpecularAlbedo.IsValid() || !frame.Normal.IsValid() ||
            !frame.Roughness.IsValid() || !frame.Output.IsValid())
            return false;
        auto& commands = static_cast<VulkanCommandList&>(cmd);
        VkCommandBuffer buffer = commands.GetVkCommandBuffer();
        if (!buffer)
            return false;
        commands.InvalidateExternalComputeBindings();
        if (!feature->Handle)
        {
            NVSDK_NGX_DLSSD_Create_Params create{};
            create.InDenoiseMode = NVSDK_NGX_DLSS_Denoise_Mode_DLUnified;
            create.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Unpacked;
            create.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_HW;
            create.InWidth = m_Desc.InputWidth;
            create.InHeight = m_Desc.InputHeight;
            create.InTargetWidth = m_Desc.OutputWidth;
            create.InTargetHeight = m_Desc.OutputHeight;
            create.InPerfQualityValue =
                Quality(m_Desc.InputWidth, m_Desc.InputHeight, m_Desc.OutputWidth, m_Desc.OutputHeight);
            create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR |
                                          NVSDK_NGX_DLSS_Feature_Flags_MVLowRes |
                                          NVSDK_NGX_DLSS_Feature_Flags_DepthInverted |
                                          (m_Desc.AutoExposureEnabled ? NVSDK_NGX_DLSS_Feature_Flags_AutoExposure : 0);
            const auto result = NGX_VULKAN_CREATE_DLSSD_EXT1(m_Device.GetVkDevice(), buffer, 1, 1, &feature->Handle,
                                                             feature->Parameters, &create);
            if (NVSDK_NGX_FAILED(result) || !feature->Handle)
            {
                Logger::Log::Warning("DLSS Ray Reconstruction creation failed ({:#x})", static_cast<uint32_t>(result));
                return false;
            }
        }

        auto color = Resource(m_Device, frame.Color);
        auto depth = Resource(m_Device, frame.Depth, m_Desc.DepthFormat == TextureFormat::D32_FLOAT);
        auto motion = Resource(m_Device, frame.Motion);
        auto diffAlbedo = Resource(m_Device, frame.DiffuseAlbedo);
        auto specAlbedo = Resource(m_Device, frame.SpecularAlbedo);
        auto normal = Resource(m_Device, frame.Normal);
        auto roughness = Resource(m_Device, frame.Roughness);
        auto output = Resource(m_Device, frame.Output, false, true);
        if (!color.Resource.ImageViewInfo.ImageView || !depth.Resource.ImageViewInfo.ImageView ||
            !motion.Resource.ImageViewInfo.ImageView || !diffAlbedo.Resource.ImageViewInfo.ImageView ||
            !specAlbedo.Resource.ImageViewInfo.ImageView || !normal.Resource.ImageViewInfo.ImageView ||
            !roughness.Resource.ImageViewInfo.ImageView || !output.Resource.ImageViewInfo.ImageView)
            return false;

        NVSDK_NGX_Resource_VK exposure{};
        NVSDK_NGX_Resource_VK specHitDist{};
        NVSDK_NGX_Resource_VK reactive{};
        NVSDK_NGX_Resource_VK transparency{};
        std::array<float, 16> worldToView{};
        std::array<float, 16> viewToClip{};
        std::memcpy(worldToView.data(), frame.WorldToView.Data(), sizeof(worldToView));
        std::memcpy(viewToClip.data(), frame.ViewToClip.Data(), sizeof(viewToClip));

        NVSDK_NGX_VK_DLSSD_Eval_Params eval{};
        eval.pInColor = &color;
        eval.pInOutput = &output;
        eval.pInDepth = &depth;
        eval.pInMotionVectors = &motion;
        eval.pInDiffuseAlbedo = &diffAlbedo;
        eval.pInSpecularAlbedo = &specAlbedo;
        eval.pInNormals = &normal;
        eval.pInRoughness = &roughness;
        eval.pInWorldToViewMatrix = worldToView.data();
        eval.pInViewToClipMatrix = viewToClip.data();
        eval.InJitterOffsetX = frame.JitterX;
        eval.InJitterOffsetY = frame.JitterY;
        eval.InMVScaleX = frame.MotionScaleX;
        eval.InMVScaleY = frame.MotionScaleY;
        eval.InRenderSubrectDimensions = {m_Desc.InputWidth, m_Desc.InputHeight};
        eval.InReset = frame.Reset;
        eval.InPreExposure = frame.PreExposure;
        eval.InExposureScale = 1.0f;
        if (frame.Exposure.IsValid())
        {
            exposure = Resource(m_Device, frame.Exposure);
            if (!exposure.Resource.ImageViewInfo.ImageView)
                return false;
            eval.pInExposureTexture = &exposure;
        }
        if (frame.SpecularHitDistance.IsValid())
        {
            specHitDist = Resource(m_Device, frame.SpecularHitDistance);
            if (specHitDist.Resource.ImageViewInfo.ImageView)
                eval.pInSpecularHitDistance = &specHitDist;
        }
        if (frame.ReactiveMask.IsValid())
        {
            reactive = Resource(m_Device, frame.ReactiveMask);
            if (reactive.Resource.ImageViewInfo.ImageView)
                eval.pInResponsivityMask = &reactive;
        }
        if (frame.TransparencyOverlay.IsValid())
        {
            transparency = Resource(m_Device, frame.TransparencyOverlay);
            if (transparency.Resource.ImageViewInfo.ImageView)
                eval.pInTransparencyLayer = &transparency;
        }
        const auto result = NGX_VULKAN_EVALUATE_DLSSD_EXT(buffer, feature->Handle, feature->Parameters, &eval);
        if (NVSDK_NGX_FAILED(result))
            Logger::Log::Warning("DLSS Ray Reconstruction evaluation failed ({:#x})", static_cast<uint32_t>(result));
        return NVSDK_NGX_SUCCEED(result);
    }

  private:
    VulkanDevice& m_Device;
    TemporalDenoisedUpscalerDesc m_Desc;
    std::weak_ptr<DlssFeature> m_Feature;
};
#endif

namespace
{
bool AppendFeatureExtensions(VkInstance instance, VkPhysicalDevice physicalDevice,
                             const std::vector<VkExtensionProperties>& available,
                             NVSDK_NGX_Feature featureId, bool requiredFeature,
                             std::vector<const char*>& enabled)
{
    NVSDK_NGX_FeatureDiscoveryInfo discovery{};
    discovery.SDKVersion = NVSDK_NGX_Version_API;
    discovery.FeatureID = featureId;
    discovery.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
    discovery.Identifier.v.ProjectDesc = {kProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, GE_DLSS_ENGINE_VERSION};
    uint32_t count = 0;
    VkExtensionProperties* required = nullptr;
    const auto result = physicalDevice ?
        NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements(instance, physicalDevice, &discovery, &count, &required) :
        NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements(&discovery, &count, &required);
    if (NVSDK_NGX_FAILED(result))
        return !requiredFeature;
    for (uint32_t extIndex = 0; extIndex < count; ++extIndex)
    {
        const std::string_view name = required[extIndex].extensionName;
        if (std::none_of(available.begin(), available.end(), [name](const auto& ext){ return name == ext.extensionName; }))
            return !requiredFeature;
    }
    for (uint32_t extIndex = 0; extIndex < count; ++extIndex)
        if (std::find(enabled.begin(), enabled.end(), std::string_view(required[extIndex].extensionName)) == enabled.end())
            enabled.push_back(required[extIndex].extensionName);
    return true;
}
} // namespace

bool VulkanDlss::AddRequiredExtensions(VkInstance instance, VkPhysicalDevice physicalDevice,
                                       std::vector<const char*>& enabled)
{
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

    if (!AppendFeatureExtensions(instance, physicalDevice, available, NVSDK_NGX_Feature_SuperSampling, true, enabled))
        return false;
#ifdef GE_HAS_NGX_DLSSD
    AppendFeatureExtensions(instance, physicalDevice, available, NVSDK_NGX_Feature_RayReconstruction, false, enabled);
#endif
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
#ifdef GE_HAS_NGX_DLSSD
    int rrAvailable = 0;
    m_RayReconstructionAvailable =
        NVSDK_NGX_SUCCEED(capabilities->Get(NVSDK_NGX_Parameter_SuperSamplingDenoising_Available, &rrAvailable)) &&
        rrAvailable;
#endif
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

std::unique_ptr<ITemporalDenoisedUpscaler> VulkanDlss::CreateDenoisedView(const TemporalDenoisedUpscalerDesc& desc)
{
#ifdef GE_HAS_NGX_DLSSD
    if (!m_RayReconstructionAvailable || !ValidateDenoisedDesc(desc))
        return nullptr;
    constexpr auto sampled = static_cast<uint32_t>(TextureUsage::ShaderResource);
    constexpr auto storage = sampled | static_cast<uint32_t>(TextureUsage::UnorderedAccess);
    if (!m_Device.IsTextureFormatSupported(desc.ColorFormat, storage | static_cast<uint32_t>(TextureUsage::RenderTarget)) ||
        !m_Device.IsTextureFormatSupported(desc.MotionFormat, storage) ||
        !m_Device.IsTextureFormatSupported(desc.DiffuseAlbedoFormat, storage) ||
        !m_Device.IsTextureFormatSupported(desc.SpecularAlbedoFormat, storage) ||
        !m_Device.IsTextureFormatSupported(desc.NormalFormat, storage) ||
        !m_Device.IsTextureFormatSupported(desc.RoughnessFormat, storage) ||
        !m_Device.IsTextureFormatSupported(desc.DepthFormat, sampled))
        return nullptr;
    auto feature = std::make_shared<DlssFeature>();
    if (NVSDK_NGX_FAILED(NVSDK_NGX_VULKAN_GetCapabilityParameters(&feature->Parameters)) || !feature->Parameters)
        return nullptr;
    const auto qualityMode = SelectPerfQuality(desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
    void* callback = nullptr;
    NVSDK_NGX_Parameter_GetVoidPointer(feature->Parameters, NVSDK_NGX_Parameter_DLSSDOptimalSettingsCallback, &callback);
    if (!callback)
        return nullptr;
    NVSDK_NGX_Parameter_SetUI(feature->Parameters, NVSDK_NGX_Parameter_Width, desc.OutputWidth);
    NVSDK_NGX_Parameter_SetUI(feature->Parameters, NVSDK_NGX_Parameter_Height, desc.OutputHeight);
    NVSDK_NGX_Parameter_SetI(feature->Parameters, NVSDK_NGX_Parameter_PerfQualityValue,
                             Quality(desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight));
    NVSDK_NGX_Parameter_SetI(feature->Parameters, NVSDK_NGX_Parameter_RTXValue, false);
    const auto pfnCallback = reinterpret_cast<PFN_NVSDK_NGX_DLSS_GetOptimalSettingsCallback>(callback);
    if (NVSDK_NGX_FAILED(pfnCallback(feature->Parameters)))
        return nullptr;
    if (qualityMode != DlssPerfQuality::Dlaa)
    {
        unsigned optimalWidth = 0, optimalHeight = 0;
        NVSDK_NGX_Parameter_GetUI(feature->Parameters, NVSDK_NGX_Parameter_OutWidth, &optimalWidth);
        NVSDK_NGX_Parameter_GetUI(feature->Parameters, NVSDK_NGX_Parameter_OutHeight, &optimalHeight);
        unsigned minWidth = optimalWidth, maxWidth = optimalWidth;
        unsigned minHeight = optimalHeight, maxHeight = optimalHeight;
        NVSDK_NGX_Parameter_GetUI(feature->Parameters, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Width, &minWidth);
        NVSDK_NGX_Parameter_GetUI(feature->Parameters, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Width, &maxWidth);
        NVSDK_NGX_Parameter_GetUI(feature->Parameters, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Height, &minHeight);
        NVSDK_NGX_Parameter_GetUI(feature->Parameters, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Height, &maxHeight);
        if (desc.InputWidth < minWidth || desc.InputWidth > maxWidth ||
            desc.InputHeight < minHeight || desc.InputHeight > maxHeight)
            return nullptr;
    }
    m_Features.push_back(feature);
    return std::make_unique<VulkanDlssRRView>(m_Device, desc, feature);
#else
    (void)desc;
    return nullptr;
#endif
}

void VulkanDlss::Retire(const QueueTimelineProgress& progress)
{
    std::erase_if(m_Features, [&progress](const auto& feature)
    {
        return feature->Lifetime.CanRetire(progress);
    });
}
} // namespace GameEngine::Rendering
