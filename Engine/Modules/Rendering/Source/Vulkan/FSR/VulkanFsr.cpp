#include "VulkanFsr.h"

#include "../VulkanCommandList.h"
#include "../VulkanDevice/VulkanDevice.h"
#include "../VulkanQueue/TemporalFeatureLifetime.h"
#include "Logger/Logger.h"

#include <FidelityFX/host/backends/vk/ffx_vk.h>
#include <FidelityFX/host/ffx_fsr3upscaler.h>

#include <algorithm>
#include <array>
#include <mutex>

// The pinned Linux backend imports this callback but omits its Win32 swapchain implementation.
// Lucia owns presentation and exposes only super resolution through this provider.
extern "C" FfxErrorCode ffxSetFrameGenerationConfigToSwapchainVK(const FfxFrameGenerationConfig*)
{
    return static_cast<FfxErrorCode>(FFX_ERROR_INCOMPLETE_INTERFACE);
}

namespace GameEngine::Rendering
{
static_assert(FFX_FSR3UPSCALER_VERSION_MAJOR == 3 && FFX_FSR3UPSCALER_VERSION_MINOR == 1 &&
              FFX_FSR3UPSCALER_VERSION_PATCH == 4);

// The Linux SDK stores one Vulkan dispatch table and caches physical-device memory types
// process-wide. Other logical devices use Lucia's resolve while this device owns the SDK.
struct FsrDevice
{
    FfxDevice Handle;
    size_t ScratchBytes;

    static std::shared_ptr<FsrDevice> Acquire(VulkanDevice& device)
    {
        static std::mutex mutex;
        static std::weak_ptr<FsrDevice> owner;
        static std::optional<std::array<uint8_t, VK_UUID_SIZE>> cachedGpu;
        std::lock_guard lock(mutex);
        if (!owner.expired())
            return nullptr;
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
        vkGetPhysicalDeviceProperties2(device.GetVkPhysicalDevice(), &properties);
        const auto uuid = std::to_array(id.deviceUUID);
        if (cachedGpu && *cachedGpu != uuid)
            return nullptr;
        cachedGpu = uuid;
        VkDeviceContext vk{device.GetVkDevice(), device.GetVkPhysicalDevice(), vkGetDeviceProcAddr,
                           vkGetInstanceProcAddr, device.GetVkInstance()};
        auto backend = std::make_shared<FsrDevice>();
        backend->Handle = ffxGetDeviceVK(&vk);
        backend->ScratchBytes = ffxGetScratchMemorySizeVK(vk.vkPhysicalDevice, 1);
        owner = backend;
        return backend;
    }
};

struct FsrContext
{
    TemporalFeatureLifetime Lifetime;
    std::vector<std::byte> Scratch;
    FfxInterface Backend{};
    FfxFsr3UpscalerContext Context{};
    std::array<FfxResourceInternal, 3> Shared{};
    size_t SharedCount = 0;
    bool Initialized = false;
    bool FirstDispatch = true;

    ~FsrContext()
    {
        for (size_t i = 0; i < SharedCount; ++i)
            Backend.fpDestroyResource(&Backend, Shared[i], 0);
        if (Initialized)
            ffxFsr3UpscalerContextDestroy(&Context);
    }

    bool Initialize(const FsrDevice& device, const TemporalUpscalerDesc& desc)
    {
        Scratch.resize(device.ScratchBytes);
        if (ffxGetInterfaceVK(&Backend, device.Handle, Scratch.data(), Scratch.size(), 1) != FFX_OK)
            return false;
        FfxFsr3UpscalerContextDescription create{};
        create.flags = FFX_FSR3UPSCALER_ENABLE_HIGH_DYNAMIC_RANGE | FFX_FSR3UPSCALER_ENABLE_DEPTH_INVERTED;
        create.backendInterface = Backend;
        create.maxRenderSize = {desc.InputWidth, desc.InputHeight};
        create.maxUpscaleSize = {desc.OutputWidth, desc.OutputHeight};
        Initialized = ffxFsr3UpscalerContextCreate(&Context, &create) == FFX_OK;
        if (!Initialized)
            return false;
        FfxFsr3UpscalerSharedResourceDescriptions resources{};
        if (ffxFsr3UpscalerGetSharedResourceDescriptions(&Context, &resources) != FFX_OK)
            return false;
        for (auto* resource : {&resources.dilatedDepth, &resources.dilatedMotionVectors,
                               &resources.reconstructedPrevNearestDepth})
        {
            if (Backend.fpCreateResource(&Backend, resource, 0, &Shared[SharedCount]) != FFX_OK)
                return false;
            ++SharedCount;
        }
        return true;
    }
};

namespace
{
FfxResource Image(VulkanDevice& device, TextureHandle texture, bool output = false)
{
    const VkImage image = device.GetVkImage(texture);
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = device.GetVkImageFormat(texture);
    info.extent = device.GetVkImageExtent(texture);
    info.mipLevels = info.arrayLayers = 1;
    info.usage = output ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT;
    return ffxGetResourceVK(image, ffxGetImageResourceDescriptionVK(image, info), nullptr,
                            output ? FFX_RESOURCE_STATE_UNORDERED_ACCESS : FFX_RESOURCE_STATE_COMPUTE_READ);
}

class FsrView final : public ITemporalUpscaler
{
  public:
    FsrView(VulkanDevice& device, const TemporalUpscalerDesc& desc, const std::shared_ptr<FsrContext>& context)
        : m_Device(device), m_Desc(desc), m_Context(context) {}
    ~FsrView() override
    {
        if (auto context = m_Context.lock())
            context->Lifetime.Detach();
    }
    const TemporalUpscalerDesc& GetDesc() const override { return m_Desc; }

    bool RequiresPreparedDepth() const override { return true; }

    bool Encode(CommandList& cmd, const TemporalUpscalerFrame& frame) override
    {
        auto context = m_Context.lock();
        auto& commands = static_cast<VulkanCommandList&>(cmd);
        if (!context || !commands.GetVkCommandBuffer() || !(frame.CameraNearMeters > 0.0f) ||
            !(frame.CameraFarMeters > frame.CameraNearMeters) || !(frame.VerticalFovRadians > 0.0f) ||
            !frame.Color.IsValid() || !frame.Output.IsValid() || !frame.Motion.IsValid() ||
            !frame.Depth.IsValid() || !frame.Exposure.IsValid() ||
            m_Device.GetVkImageFormat(frame.Depth) != VK_FORMAT_R32_SFLOAT ||
            m_Device.GetTextureSampledInGeneralLayout(frame.Depth))
            return false;
        FfxFsr3UpscalerDispatchDescription dispatch{};
        dispatch.commandList = ffxGetCommandListVK(commands.GetVkCommandBuffer());
        dispatch.color = Image(m_Device, frame.Color);
        dispatch.depth = Image(m_Device, frame.Depth);
        dispatch.motionVectors = Image(m_Device, frame.Motion);
        dispatch.exposure = Image(m_Device, frame.Exposure);
        dispatch.output = Image(m_Device, frame.Output, true);
        auto& backend = context->Backend;
        dispatch.dilatedDepth = backend.fpGetResource(&backend, context->Shared[0]);
        dispatch.dilatedMotionVectors = backend.fpGetResource(&backend, context->Shared[1]);
        dispatch.reconstructedPrevNearestDepth = backend.fpGetResource(&backend, context->Shared[2]);
        dispatch.motionVectorScale = {frame.MotionScaleX, frame.MotionScaleY};
        dispatch.jitterOffset = {frame.JitterX, frame.JitterY};
        dispatch.renderSize = {m_Desc.InputWidth, m_Desc.InputHeight};
        dispatch.upscaleSize = {m_Desc.OutputWidth, m_Desc.OutputHeight};
        dispatch.frameTimeDelta = frame.FrameTimeMilliseconds;
        dispatch.preExposure = frame.PreExposure;
        dispatch.reset = frame.Reset;
        // The FSR dispatch contract swaps the physical clip planes for reverse-Z.
        dispatch.cameraNear = frame.CameraFarMeters;
        dispatch.cameraFar = frame.CameraNearMeters;
        dispatch.cameraFovAngleVertical = frame.VerticalFovRadians;
        dispatch.viewSpaceToMetersFactor = 1.0f;
        commands.InvalidateExternalComputeBindings();
        if (ffxFsr3UpscalerContextDispatch(&context->Context, &dispatch) != FFX_OK)
            return false;
        if (context->FirstDispatch)
        {
            Logger::Log::Info("FSR 3.1.4 Vulkan upscale: {}x{} to {}x{}", m_Desc.InputWidth, m_Desc.InputHeight,
                              m_Desc.OutputWidth, m_Desc.OutputHeight);
            context->FirstDispatch = false;
        }
        return true;
    }

  private:
    VulkanDevice& m_Device;
    TemporalUpscalerDesc m_Desc;
    std::weak_ptr<FsrContext> m_Context;
};
} // namespace

VulkanFsrCapabilities VulkanFsr::QueryCapabilities() const
{
    VulkanFsrCapabilities caps{};
    caps.UpscalingAvailable = m_Device.SupportsFsrShaders() &&
                              m_Device.GetFramesInFlight() <= FFX_MAX_QUEUED_FRAMES;
    // The engine owns presentation and the pinned Linux backend omits swapchain frame generation.
    caps.FrameGenerationAvailable = false;
    caps.SupportsHdr = true;
    caps.SupportsPreparedDepth = true;
    caps.OwnsSwapchain = false;
    caps.ApiVersionMajor = FFX_FSR3UPSCALER_VERSION_MAJOR;
    caps.ApiVersionMinor = FFX_FSR3UPSCALER_VERSION_MINOR;
    caps.ApiVersionPatch = FFX_FSR3UPSCALER_VERSION_PATCH;
    caps.FrameGenerationUnavailableReason =
        "Swapchain frame generation is not linked; only temporal upscaling is active.";
    return caps;
}

std::unique_ptr<ITemporalUpscaler> VulkanFsr::CreateView(const TemporalUpscalerDesc& desc)
{
    if (!desc.InputWidth || !desc.InputHeight || desc.InputWidth > desc.OutputWidth ||
        desc.InputHeight > desc.OutputHeight || desc.ColorFormat != TextureFormat::R16G16B16A16_FLOAT ||
        desc.OutputFormat != desc.ColorFormat || desc.MotionFormat != TextureFormat::R16G16_FLOAT ||
        (desc.DepthFormat != TextureFormat::D32_FLOAT && desc.DepthFormat != TextureFormat::R32_FLOAT))
        return nullptr;
    if (m_Device.GetFramesInFlight() > FFX_MAX_QUEUED_FRAMES)
        return nullptr;
    if (!m_Backend)
        m_Backend = FsrDevice::Acquire(m_Device);
    if (!m_Backend)
        return nullptr;
    auto context = std::make_shared<FsrContext>();
    if (!context->Initialize(*m_Backend, desc))
        return nullptr;
    m_Contexts.push_back(context);
    return std::make_unique<FsrView>(m_Device, desc, context);
}

void VulkanFsr::Retire(const QueueTimelineProgress& progress)
{
    std::erase_if(m_Contexts, [&progress](const auto& context) { return context->Lifetime.CanRetire(progress); });
}
} // namespace GameEngine::Rendering
