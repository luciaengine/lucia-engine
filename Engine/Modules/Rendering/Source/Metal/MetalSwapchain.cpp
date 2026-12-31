#include "MetalSwapchain.h"

#include "Metal4/Metal4Context.h"
#include "MetalDevice.h"
#include "MetalHdrOutput.h"
#include "MetalLayerBridge.h"
#include "MetalMappings.h"

#include "Logger/Logger.h"
#include "Platform/Environment.h"

#include <cmath>

namespace GameEngine
{
namespace Rendering
{

bool MetalSwapchain::Initialize(MetalDevice& device, void* glfwWindow, uint32_t width, uint32_t height, bool vsync,
                                bool steamOverlayCompatibility, bool allowFramebufferOnly)
{
    m_GlfwWindow = glfwWindow;
    m_Width = width;
    m_Height = height;

    CA::MetalLayer* layer = MetalLayerBridge::CreateWindowLayer(glfwWindow);
    if (layer == nullptr)
    {
        Logger::Log::Error("MetalSwapchain: failed to create CAMetalLayer");
        return false;
    }
    m_Layer = layer;

    m_Layer->setDevice(device.GetMTLDevice());
    m_Layer->setPixelFormat(MetalMappings::ToMTLPixelFormat(m_Format));
    // framebufferOnly textures reject blit reads; the engine relies on
    // swapchain readback (thumbnails, tests), so keep it off unless opted in.
    // GE_METAL_FBO_ONLY=1 flips it on for fill-rate A/B experiments (drawable
    // compression) — readback paths will fail while set. Overlay compatibility
    // always disables framebufferOnly so overlay hooks can attach drawable views.
    static const bool kEnvFramebufferOnly = Platform::EnvironmentSwitchEnabled("GE_METAL_FBO_ONLY", false);
    static const bool kEnvSteamOverlay = Platform::EnvironmentSwitchEnabled("GE_METAL_STEAM_OVERLAY", false);
    m_SteamOverlayCompatibility = steamOverlayCompatibility || kEnvSteamOverlay;
    m_FramebufferOnly = ResolveFramebufferOnly(kEnvFramebufferOnly, allowFramebufferOnly, m_SteamOverlayCompatibility);
    m_Layer->setFramebufferOnly(m_FramebufferOnly);
#if !defined(GE_PLATFORM_IOS)
    // Metal 4 queue waits gate every subsequent encoder. Render into private
    // storage and make only the final copy wait for Core Animation.
    if (device.UsesMetal4() && (!m_FramebufferOnly || m_SteamOverlayCompatibility))
    {
        m_PresentQueue = NS::TransferPtr(device.GetMTLDevice()->newCommandQueue());
        m_PresentEvent = NS::TransferPtr(device.GetMTLDevice()->newEvent());
        if (m_PresentQueue && m_PresentEvent)
        {
            m_PresentWorker = dispatch_queue_create("Lucia.Metal.Present",
                dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
            m_ImmediatePresent = std::make_shared<ImmediatePresentState>();
        }
    }
#endif
    m_Layer->setDrawableSize(CGSize{static_cast<double>(width), static_cast<double>(height)});
    m_DisplaySync = vsync;
    MetalLayerBridge::SetLayerDisplaySyncEnabled(m_Layer, vsync);
    MetalLayerBridge::SetLayerMaximumDrawableCount(m_Layer, kImageCount);
    // Metal 4 command buffers do not make drawables resident; the layer's set holds them.
    if (Metal4Context* metal4 = device.GetMetal4Context())
    {
        metal4->AttachResidencySet(m_Layer->residencySet());
    }

    // No frames are in flight during initialization, so no drain is needed.
    SyncDrawableSizeToLayerBounds(nullptr);
    Logger::Log::Info("MetalSwapchain: Created window swapchain {}x{}, MTLPixelFormat={} TextureFormat={} images={} {}",
                      m_Width, m_Height, static_cast<int>(MetalMappings::ToMTLPixelFormat(m_Format)),
                      static_cast<int>(m_Format), kImageCount, MetalMappings::PresentModeLogField(vsync));

    // Discover the screen even on SDR startup so the first settings query reflects this window.
    ApplyHdrOutput(device, HdrOutputMode::Off, nullptr, m_HdrState.swapchainBitDepth);

    // Stable slot handles; the underlying texture is repointed per acquire.
    std::lock_guard<std::recursive_mutex> lock(device.m_ResourceMutex);
    for (uint32_t i = 0; i < kImageCount; ++i)
    {
        MetalTexture slot{};
        slot.format = m_Format;
        slot.width = width;
        slot.height = height;
        slot.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
        slot.isSwapchainSlot = true;
        slot.debugName = "SwapchainSlot" + std::to_string(i);
        m_SlotTextures[i] = FromGeneric<TextureTag>(device.m_Textures.Create(std::move(slot)));
    }
    return true;
}

void MetalSwapchain::WaitForPendingPresent()
{
    if (m_PresentWorker != nullptr)
    {
        dispatch_sync(m_PresentWorker, ^{});
    }
    if (m_ImmediatePresent)
    {
        m_ImmediatePresent->WaitAll();
    }
}

void MetalSwapchain::Shutdown(MetalDevice& device)
{
    m_CopyPending = false;
    WaitForPendingPresent();
    m_ImmediatePresent.reset();
    if (m_PresentWorker != nullptr)
    {
        dispatch_release(m_PresentWorker);
        m_PresentWorker = nullptr;
    }
    if (m_CurrentDrawable != nullptr)
    {
        m_CurrentDrawable->release();
        m_CurrentDrawable = nullptr;
    }
    std::lock_guard<std::recursive_mutex> lock(device.m_ResourceMutex);
    for (auto& handle : m_PresentTextures)
    {
        if (handle.IsValid())
            device.DestroyTexture(handle);
        handle = {};
    }
    for (auto& handle : m_SlotTextures)
    {
        if (handle.IsValid() && device.m_Textures.IsValid(ToGeneric(handle)))
        {
            device.m_Textures.Destroy(ToGeneric(handle));
        }
        handle = TextureHandle{};
    }
    if (m_Layer != nullptr)
    {
        if (Metal4Context* metal4 = device.GetMetal4Context())
        {
            metal4->DetachResidencySet(m_Layer->residencySet());
        }
        m_Layer->release();
        m_Layer = nullptr;
    }
}

void MetalSwapchain::SetDisplaySync(bool enabled)
{
    if (m_Layer != nullptr)
    {
        m_DisplaySync = enabled;
        MetalLayerBridge::SetLayerDisplaySyncEnabled(m_Layer, enabled);
        Logger::Log::Info("MetalSwapchain: {}", MetalMappings::PresentModeLogField(enabled));
    }
}

void MetalSwapchain::SetPresentMinDurationSeconds(double seconds)
{
    m_PresentMinDurationSeconds = (std::isfinite(seconds) && seconds > 0.0) ? seconds : 0.0;
}

static MetalEdrHeadroom ReadWindowHeadroom(void* window)
{
    MetalEdrHeadroom headroom;
    MetalLayerBridge::GetWindowEdrHeadroom(window, headroom.current, headroom.potential);
    static const bool forceEdr = Platform::EnvironmentSwitchEnabled("GE_METAL_FORCE_EDR", false);
    headroom.forced = forceEdr;
    return headroom;
}

void MetalSwapchain::ApplyHdrOutput(MetalDevice& device, HdrOutputMode mode, const HdrStaticMetadata* metadata,
                                    HdrSwapchainBitDepth bitDepth)
{
    const MetalEdrHeadroom headroom = ReadWindowHeadroom(m_GlfwWindow);
    m_HdrState = ResolveMetalHdrOutputState(std::move(m_HdrState), mode, metadata, bitDepth, headroom);
    SetScRGBOutput(device, m_HdrState.activeMode == HdrOutputMode::ScRGB);
    m_HdrState.display.swapchainFormat = m_Format;
    if (m_HdrState.enabled)
        Logger::Log::Info("MetalSwapchain: HDR output requested={} resolved={} headroom current={:.2f} potential={:.2f}",
                          HdrOutputModeToString(mode), HdrOutputModeToString(m_HdrState.activeMode), headroom.current,
                          headroom.potential);
}

void MetalSwapchain::SetScRGBOutput(MetalDevice& device, bool enabled)
{
    if (m_Layer == nullptr)
    {
        return;
    }
    const TextureFormat format = enabled ? TextureFormat::R16G16B16A16_FLOAT : TextureFormat::BGRA8_UNORM;
    if (format == m_Format)
    {
        return;
    }
    // A slot's pixel format must stay fixed until its last submission completes.
    device.WaitForIdle();
    WaitForPendingPresent();
    m_CopyPending = false;
    m_Format = format;
    m_Layer->setPixelFormat(MetalMappings::ToMTLPixelFormat(m_Format));
    MetalLayerBridge::SetLayerExtendedDynamicRange(m_Layer, enabled);

    std::lock_guard<std::recursive_mutex> lock(device.m_ResourceMutex);
    for (const TextureHandle& handle : m_SlotTextures)
    {
        if (MetalTexture* slot = device.m_Textures.Get(ToGeneric(handle)))
        {
            slot->format = m_Format;
        }
    }
}

bool MetalSwapchain::Resize(MetalDevice& device, uint32_t width, uint32_t height)
{
    if (m_Layer == nullptr)
    {
        return false;
    }
    // A monitor change can leave both the drawable size and the saved request unchanged.
    ApplyHdrOutput(device, m_HdrState.requestedMode, nullptr, m_HdrState.swapchainBitDepth);
    if (width == m_Width && height == m_Height)
    {
        return true;
    }
    // In-flight command buffers reference the current-size drawable textures;
    // reallocating them under those CBs faults the GPU. Drain first.
    m_CopyPending = false;
    device.WaitForIdle();
    WaitForPendingPresent();
    m_Width = width;
    m_Height = height;
    m_Layer->setDrawableSize(CGSize{static_cast<double>(width), static_cast<double>(height)});
    return true;
}

void MetalSwapchain::SyncDrawableSizeToLayerBounds(MetalDevice* device)
{
    // CAMetalLayer has no out-of-date signal: if the OS resizes the window
    // without the engine recreating the swapchain (e.g. clamping the frame to
    // the screen during startup), the stale drawable is silently stretched to
    // the layer bounds. Track the bounds the way Vulkan tracks currentExtent.
    // The contentsScale must be refreshed first — it goes stale when the
    // window moves between displays with different backing scales, and a
    // stale scale would clamp the drawable to the wrong pixel size.
    MetalLayerBridge::SyncLayerContentsScale(m_GlfwWindow, m_Layer);
    uint32_t boundsWidth = 0;
    uint32_t boundsHeight = 0;
    if (!MetalLayerBridge::GetWindowPixelSize(m_GlfwWindow, m_Layer, boundsWidth, boundsHeight))
    {
        return;
    }
    if (boundsWidth == m_Width && boundsHeight == m_Height)
    {
        return;
    }
    Logger::Log::Info("MetalSwapchain: drawable {}x{} out of date vs layer bounds {}x{}; resizing",
                      m_Width, m_Height, boundsWidth, boundsHeight);
    m_CopyPending = false;
    // In-flight command buffers from the other frames still bind the old-size
    // drawable textures; reallocating the slots under them faults the GPU
    // (seen as a page-fault storm when uncapped). Drain before resizing.
    if (device != nullptr)
    {
        device->WaitForIdle();
    }
    WaitForPendingPresent();
    m_Width = boundsWidth;
    m_Height = boundsHeight;
    m_Layer->setDrawableSize(CGSize{static_cast<double>(boundsWidth), static_cast<double>(boundsHeight)});
}

bool MetalSwapchain::Acquire(MetalDevice& device, uint32_t& outImageIndex)
{
    if (m_Layer == nullptr)
    {
        return false;
    }
    if (HasCurrentDrawable())
    {
        // Acquire without an intervening present: reuse the current drawable.
        outImageIndex = m_CurrentSlot;
        return true;
    }

    SyncDrawableSizeToLayerBounds(&device);

    // EDR ramps up after the first presentation and varies with brightness even on a stationary window.
    if (m_HdrState.display.hdrActive)
    {
        const auto now = std::chrono::steady_clock::now();
        if (now >= m_NextHeadroomCheck)
        {
            UpdateMetalEdrHeadroom(m_HdrState, ReadWindowHeadroom(m_GlfwWindow));
            m_NextHeadroomCheck = now + std::chrono::milliseconds(100);
        }
    }

    const uint32_t nextSlot = (m_CurrentSlot + 1) % kImageCount;
    MTL::Texture* texture = nullptr;
    if (UsesPresentCopy())
    {
        std::lock_guard<std::recursive_mutex> lock(device.m_ResourceMutex);
        const uint32_t prevA = m_SlotPresentTexture[(nextSlot + kImageCount - 1) % kImageCount];
        const uint32_t prevB = m_SlotPresentTexture[(nextSlot + kImageCount - 2) % kImageCount];
        const uint32_t presenting =
            m_ImmediatePresent ? m_ImmediatePresent->PresentingTexture.load(std::memory_order_acquire)
                               : kNoPresentTexture;
        const uint32_t texIndex = PickFreePresentTexture(m_LastPresentTexture, prevA, prevB, presenting);
        m_SlotPresentTexture[nextSlot] = texIndex;
        m_CurrentPresentTexture = texIndex;
        m_LastPresentTexture = texIndex;
        TextureHandle& target = m_PresentTextures[texIndex];
        const MetalTexture* existing = target.IsValid() ? device.GetMetalTexture(target) : nullptr;
        if (existing == nullptr || existing->width != m_Width || existing->height != m_Height ||
            existing->format != m_Format)
        {
            TextureDesc desc{};
            desc.width = m_Width;
            desc.height = m_Height;
            desc.format = static_cast<uint32_t>(m_Format);
            desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
            desc.debugName = "Metal.PresentColor";
            TextureHandle replacement = device.CreateTexture(desc);
            if (!replacement.IsValid())
                return false;
            if (target.IsValid())
                device.DestroyTexture(target);
            target = replacement;
            existing = device.GetMetalTexture(target);
        }
        if (!existing || !existing->texture)
            return false;
        texture = existing->texture;
        m_CopyPending = true;
    }
    else
    {
        CA::MetalDrawable* drawable = m_Layer->nextDrawable();
        if (drawable == nullptr)
        {
            Logger::Log::Warning("MetalSwapchain: nextDrawable returned null (window occluded or layer detached)");
            return false;
        }
        drawable->retain();
        m_CurrentDrawable = drawable;
        if (device.UsesMetal4())
            device.EnqueueDrawableWait(drawable);
        texture = drawable->texture();
    }
    m_CurrentSlot = nextSlot;

    std::lock_guard<std::recursive_mutex> lock(device.m_ResourceMutex);
    MetalTexture* slot = device.m_Textures.Get(ToGeneric(m_SlotTextures[m_CurrentSlot]));
    if (slot == nullptr)
    {
        return false;
    }
    slot->texture = texture; // Borrowed from the drawable or the private presentation target.
    slot->width = static_cast<uint32_t>(texture->width());
    slot->height = static_cast<uint32_t>(texture->height());

    outImageIndex = m_CurrentSlot;
    return true;
}

bool MetalSwapchain::Present(MTL::CommandBuffer* commandBuffer)
{
    if (m_CurrentDrawable == nullptr || commandBuffer == nullptr)
    {
        return false;
    }
    if (m_DisplaySync && m_PresentMinDurationSeconds > 0.0)
        commandBuffer->presentDrawableAfterMinimumDuration(m_CurrentDrawable, m_PresentMinDurationSeconds);
    else
        commandBuffer->presentDrawable(m_CurrentDrawable);
    m_CurrentDrawable->release();
    m_CurrentDrawable = nullptr;
    return true;
}

CA::MetalDrawable* MetalSwapchain::TakeDrawableForPresent()
{
    CA::MetalDrawable* drawable = m_CurrentDrawable;
    m_CurrentDrawable = nullptr;
    return drawable;
}

} // namespace Rendering
} // namespace GameEngine
