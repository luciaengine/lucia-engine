#include "DX12Swapchain.h"

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12Device.h"
#include "DX12Mappings.h"
#include "Logger/Logger.h"
#include "Platform/NativeWindowHandles.h"

#include <algorithm>

namespace GameEngine::Rendering
{

namespace
{
HWND ResolveHwnd(void* windowHandle)
{
    if (windowHandle == nullptr)
    {
        return nullptr;
    }
    const Platform::Win32WindowHandles handles =
        Platform::GetWin32WindowHandles(static_cast<GLFWwindow*>(windowHandle));
    if (handles.Window != nullptr)
    {
        return static_cast<HWND>(handles.Window);
    }
    return static_cast<HWND>(windowHandle);
}
} // namespace

bool DX12Swapchain::Initialize(DX12Device& device, void* windowHandle, uint32_t width, uint32_t height,
                               bool vsync, uint32_t bufferCount)
{
    Shutdown(device);

    IDXGIFactory4* factory = device.GetDxgiFactory();
    ID3D12CommandQueue* directQueue = device.GetDirectQueue();
    if (factory == nullptr || directQueue == nullptr || windowHandle == nullptr)
    {
        Logger::Log::Error("DX12Swapchain::Initialize: invalid factory, queue, or window handle");
        return false;
    }

    HWND hwnd = ResolveHwnd(windowHandle);
    if (hwnd == nullptr || !::IsWindow(hwnd))
    {
        Logger::Log::Error("DX12Swapchain::Initialize: failed to resolve a valid Win32 HWND");
        return false;
    }

    m_WindowHandle = windowHandle;
    m_Width = std::max(1u, width);
    m_Height = std::max(1u, height);
    m_Vsync = vsync;
    m_BufferCount = std::clamp(bufferCount, 2u, IDevice::kMaxSupportedFramesInFlight);

    QueryTearingSupport(device);

    m_NativeFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    m_EngineFormat = TextureFormat::RGBA8_UNORM;

    UINT flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (m_AllowTearing)
    {
        flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    }

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = m_Width;
    scDesc.Height = m_Height;
    scDesc.Format = m_NativeFormat;
    scDesc.Stereo = FALSE;
    scDesc.SampleDesc.Count = 1;
    scDesc.SampleDesc.Quality = 0;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = m_BufferCount;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    scDesc.Flags = flags;

    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain1;
    HRESULT hr = factory->CreateSwapChainForHwnd(directQueue, hwnd, &scDesc, nullptr, nullptr, &swapChain1);
    if (FAILED(hr))
    {
        Logger::Log::Error("DX12Swapchain::Initialize: CreateSwapChainForHwnd failed (hr=0x{:08x})",
                           static_cast<uint32_t>(hr));
        Shutdown(device);
        return false;
    }

    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    hr = swapChain1.As(&m_SwapChain);
    if (FAILED(hr))
    {
        Logger::Log::Error("DX12Swapchain::Initialize: QueryInterface(IDXGISwapChain3) failed (hr=0x{:08x})",
                           static_cast<uint32_t>(hr));
        Shutdown(device);
        return false;
    }

    m_SwapChain->SetMaximumFrameLatency(m_BufferCount);
    m_FrameLatencyWaitable = m_SwapChain->GetFrameLatencyWaitableObject();
    m_CurrentBackBufferIndex = m_SwapChain->GetCurrentBackBufferIndex();

    if (!CreateBackBufferResources(device))
    {
        Shutdown(device);
        return false;
    }

    return true;
}

void DX12Swapchain::Shutdown(DX12Device& device)
{
    ReleaseBackBufferResources(device);
    if (m_FrameLatencyWaitable != nullptr)
    {
        ::CloseHandle(m_FrameLatencyWaitable);
        m_FrameLatencyWaitable = nullptr;
    }
    m_SwapChain.Reset();
    m_WindowHandle = nullptr;
    m_Width = 0;
    m_Height = 0;
    m_CurrentBackBufferIndex = 0;
}

bool DX12Swapchain::Resize(DX12Device& device, uint32_t width, uint32_t height)
{
    if (!m_SwapChain)
    {
        return false;
    }

    const uint32_t clampedWidth = std::max(1u, width);
    const uint32_t clampedHeight = std::max(1u, height);
    if (clampedWidth == m_Width && clampedHeight == m_Height)
    {
        return true;
    }

    device.WaitForIdle();
    ReleaseBackBufferResources(device);

    UINT flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (m_AllowTearing)
    {
        flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    }

    const HRESULT hr = m_SwapChain->ResizeBuffers(m_BufferCount, clampedWidth, clampedHeight, m_NativeFormat, flags);
    if (FAILED(hr))
    {
        Logger::Log::Error("DX12Swapchain::Resize: ResizeBuffers failed (hr=0x{:08x})",
                           static_cast<uint32_t>(hr));
        device.RecordDeviceFailure(hr, "IDXGISwapChain3::ResizeBuffers");
        return false;
    }

    m_Width = clampedWidth;
    m_Height = clampedHeight;
    m_CurrentBackBufferIndex = m_SwapChain->GetCurrentBackBufferIndex();
    return CreateBackBufferResources(device);
}

void DX12Swapchain::SetVsync(bool vsync)
{
    m_Vsync = vsync;
}

bool DX12Swapchain::WaitForFrameLatency(uint32_t timeoutMs)
{
    if (m_FrameLatencyWaitable == nullptr)
    {
        return true;
    }
    const DWORD result = ::WaitForSingleObjectEx(m_FrameLatencyWaitable, timeoutMs, TRUE);
    return result == WAIT_OBJECT_0 || result == WAIT_IO_COMPLETION;
}

bool DX12Swapchain::AcquireNextImage(uint32_t& outImageIndex)
{
    if (!m_SwapChain)
    {
        return false;
    }
    WaitForFrameLatency(1000u);
    m_CurrentBackBufferIndex = m_SwapChain->GetCurrentBackBufferIndex();
    outImageIndex = m_CurrentBackBufferIndex;
    return true;
}

bool DX12Swapchain::Present(uint32_t /*imageIndex*/)
{
    if (!m_SwapChain)
    {
        return false;
    }
    const UINT syncInterval = m_Vsync ? 1u : 0u;
    UINT presentFlags = 0u;
    if (!m_Vsync && m_AllowTearing)
    {
        presentFlags |= DXGI_PRESENT_ALLOW_TEARING;
    }

    const HRESULT hr = m_SwapChain->Present(syncInterval, presentFlags);
    if (FAILED(hr))
    {
        Logger::Log::Error("DX12Swapchain::Present: Present failed (hr=0x{:08x})",
                           static_cast<uint32_t>(hr));
        return false;
    }
    m_CurrentBackBufferIndex = m_SwapChain->GetCurrentBackBufferIndex();
    return true;
}

TextureHandle DX12Swapchain::GetBackBufferTexture(uint32_t index) const
{
    if (index >= m_BackBuffers.size())
    {
        return INVALID_TEXTURE_HANDLE;
    }
    return m_BackBuffers[index].TextureHandle;
}

ID3D12Resource* DX12Swapchain::GetBackBufferResource(uint32_t index) const
{
    if (index >= m_BackBuffers.size())
    {
        return nullptr;
    }
    return m_BackBuffers[index].Resource.Get();
}

bool DX12Swapchain::SetHdrMode(DX12Device& device, HdrOutputMode mode, const HdrStaticMetadata* metadata,
                               HdrSwapchainBitDepth bitDepth)
{
    m_RequestedHdrMode = mode;
    if (!m_SwapChain)
    {
        m_ActiveHdrMode = HdrOutputMode::Off;
        m_HdrStatusReason = "Swapchain is not initialized.";
        return false;
    }

    Microsoft::WRL::ComPtr<IDXGISwapChain4> swapChain4;
    if (FAILED(m_SwapChain.As(&swapChain4)) || !swapChain4)
    {
        m_ActiveHdrMode = HdrOutputMode::Off;
        m_HdrStatusReason = "IDXGISwapChain4 is unavailable on this DXGI runtime.";
        return mode == HdrOutputMode::Off;
    }

    auto resizeToFormat = [this, &device](DXGI_FORMAT targetFmt, TextureFormat engineFmt) -> bool
    {
        if (targetFmt == m_NativeFormat)
        {
            return true;
        }
        device.WaitForIdle();
        ReleaseBackBufferResources(device);
        UINT flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        if (m_AllowTearing)
        {
            flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        }
        const HRESULT resizeHr = m_SwapChain->ResizeBuffers(m_BufferCount, m_Width, m_Height, targetFmt, flags);
        if (FAILED(resizeHr))
        {
            // Restore previous format so the swapchain remains usable on failure.
            m_SwapChain->ResizeBuffers(m_BufferCount, m_Width, m_Height, m_NativeFormat, flags);
            CreateBackBufferResources(device);
            return false;
        }
        m_NativeFormat = targetFmt;
        m_EngineFormat = engineFmt;
        m_CurrentBackBufferIndex = m_SwapChain->GetCurrentBackBufferIndex();
        return CreateBackBufferResources(device);
    };

    if (mode == HdrOutputMode::Off)
    {
        resizeToFormat(DXGI_FORMAT_R8G8B8A8_UNORM, TextureFormat::RGBA8_UNORM);
        swapChain4->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        m_ActiveHdrMode = HdrOutputMode::Off;
        m_HdrStatusReason = "HDR display output is off.";
        return true;
    }

    UINT pqSupport = 0u;
    UINT scRgbSupport = 0u;
    const bool supportsPq = SUCCEEDED(swapChain4->CheckColorSpaceSupport(
                                DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, &pqSupport)) &&
                            ((pqSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0u);
    const bool supportsScRgb = SUCCEEDED(swapChain4->CheckColorSpaceSupport(
                                   DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709, &scRgbSupport)) &&
                               ((scRgbSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0u);

    const DX12::HdrNegotiationPlan plan = DX12::PlanDx12HdrSwapchain(mode, bitDepth, supportsPq, supportsScRgb);
    if (!plan.Valid)
    {
        m_ActiveHdrMode = HdrOutputMode::Off;
        m_HdrStatusReason = "Display/swapchain does not support requested HDR color space.";
        return false;
    }

    const DXGI_FORMAT prevNative = m_NativeFormat;
    const TextureFormat prevEngine = m_EngineFormat;
    const auto targetNative = static_cast<DXGI_FORMAT>(plan.Format);
    if (!resizeToFormat(targetNative, plan.EngineFormat))
    {
        m_ActiveHdrMode = HdrOutputMode::Off;
        m_HdrStatusReason = "IDXGISwapChain3::ResizeBuffers rejected the requested HDR backbuffer format.";
        return false;
    }

    const auto dxgiSpace = static_cast<DXGI_COLOR_SPACE_TYPE>(plan.ColorSpace);
    const HRESULT hr = swapChain4->SetColorSpace1(dxgiSpace);
    if (FAILED(hr))
    {
        resizeToFormat(prevNative, prevEngine);
        m_ActiveHdrMode = HdrOutputMode::Off;
        m_HdrStatusReason = "IDXGISwapChain4::SetColorSpace1 rejected the requested HDR color space.";
        return false;
    }

    if (metadata != nullptr && plan.ResolvedMode == HdrOutputMode::HDR10_PQ)
    {
        DXGI_HDR_METADATA_HDR10 hdr10{};
        hdr10.RedPrimary[0] = static_cast<UINT16>(metadata->redPrimary[0] * 50000.0f);
        hdr10.RedPrimary[1] = static_cast<UINT16>(metadata->redPrimary[1] * 50000.0f);
        hdr10.GreenPrimary[0] = static_cast<UINT16>(metadata->greenPrimary[0] * 50000.0f);
        hdr10.GreenPrimary[1] = static_cast<UINT16>(metadata->greenPrimary[1] * 50000.0f);
        hdr10.BluePrimary[0] = static_cast<UINT16>(metadata->bluePrimary[0] * 50000.0f);
        hdr10.BluePrimary[1] = static_cast<UINT16>(metadata->bluePrimary[1] * 50000.0f);
        hdr10.WhitePoint[0] = static_cast<UINT16>(metadata->whitePoint[0] * 50000.0f);
        hdr10.WhitePoint[1] = static_cast<UINT16>(metadata->whitePoint[1] * 50000.0f);
        hdr10.MaxMasteringLuminance = static_cast<UINT>(metadata->maxMasteringLuminance * 10000.0f);
        hdr10.MinMasteringLuminance = static_cast<UINT>(metadata->minMasteringLuminance * 10000.0f);
        hdr10.MaxContentLightLevel = static_cast<UINT16>(metadata->maxContentLightLevel);
        hdr10.MaxFrameAverageLightLevel = static_cast<UINT16>(metadata->maxFrameAverageLightLevel);
        swapChain4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10, sizeof(hdr10), &hdr10);
    }

    m_ActiveHdrMode = plan.ResolvedMode;
    m_HdrStatusReason = (plan.ResolvedMode == HdrOutputMode::ScRGB)
                            ? "HDR scRGB (linear FP16) negotiated on DX12 swapchain."
                            : "HDR10 PQ (Rec.2020) negotiated on DX12 swapchain.";
    return true;
}

HdrDisplayInfo DX12Swapchain::GetHdrDisplayInfo() const
{
    HdrDisplayInfo info{};
    info.swapchainFormat = m_EngineFormat;
    info.nativeFormat = static_cast<uint32_t>(m_NativeFormat);
    info.width = m_Width;
    info.height = m_Height;
    info.requestedMode = m_RequestedHdrMode;
    info.resolvedMode = m_ActiveHdrMode;
    info.hdrActive = (m_ActiveHdrMode != HdrOutputMode::Off);
    info.colorSpaces.emplace_back("RGB_FULL_G22_NONE_P709");

    if (m_SwapChain)
    {
        Microsoft::WRL::ComPtr<IDXGIOutput> output;
        if (SUCCEEDED(m_SwapChain->GetContainingOutput(&output)) && output)
        {
            Microsoft::WRL::ComPtr<IDXGIOutput6> output6;
            if (SUCCEEDED(output.As(&output6)) && output6)
            {
                DXGI_OUTPUT_DESC1 desc1{};
                if (SUCCEEDED(output6->GetDesc1(&desc1)))
                {
                    info.maxLuminance = desc1.MaxLuminance;
                    info.minLuminance = desc1.MinLuminance;
                    info.maxFullFrameLuminance = desc1.MaxFullFrameLuminance;
                    info.hdrAvailable = (desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
                    info.supportsHDR10_PQ = info.hdrAvailable;
                    info.supportsScRGB = info.hdrAvailable;
                    info.nativeColorSpace = static_cast<uint32_t>(desc1.ColorSpace);
                    if (info.hdrAvailable)
                    {
                        info.colorSpaces.emplace_back("RGB_FULL_G2084_NONE_P2020");
                        info.colorSpaces.emplace_back("RGB_FULL_G10_NONE_P709");
                    }
                }
            }
        }
    }

    if (m_OverridePeakNits > 0.0f && info.maxLuminance <= 0.0f)
    {
        info.maxLuminance = m_OverridePeakNits;
    }
    info.diagnosticHints.push_back(m_HdrStatusReason);
    return info;
}

bool DX12Swapchain::CreateBackBufferResources(DX12Device& device)
{
    m_BackBuffers.resize(m_BufferCount);
    ID3D12Device* d3dDevice = device.GetD3D12Device();
    for (uint32_t i = 0; i < m_BufferCount; ++i)
    {
        BackBufferSlot& slot = m_BackBuffers[i];
        const HRESULT hr = m_SwapChain->GetBuffer(i, IID_PPV_ARGS(&slot.Resource));
        if (FAILED(hr) || !slot.Resource)
        {
            Logger::Log::Error("DX12Swapchain: GetBuffer({}) failed (hr=0x{:08x})",
                               i, static_cast<uint32_t>(hr));
            return false;
        }

        if (!device.AllocateRtv(slot.RtvAlloc))
        {
            Logger::Log::Error("DX12Swapchain: failed to allocate RTV for backbuffer {}", i);
            return false;
        }

        D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
        rtvDesc.Format = m_NativeFormat;
        rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        d3dDevice->CreateRenderTargetView(slot.Resource.Get(), &rtvDesc,
                                          D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(slot.RtvAlloc.CpuHandle)});

        slot.TextureHandle = device.RegisterSwapchainBackBuffer(
            slot.Resource.Get(), m_Width, m_Height, m_EngineFormat, m_NativeFormat, slot.RtvAlloc);
        if (!slot.TextureHandle.IsValid())
        {
            return false;
        }
    }
    return true;
}

void DX12Swapchain::ReleaseBackBufferResources(DX12Device& device)
{
    for (BackBufferSlot& slot : m_BackBuffers)
    {
        if (slot.TextureHandle.IsValid())
        {
            device.UnregisterSwapchainBackBuffer(slot.TextureHandle);
            slot.TextureHandle = INVALID_TEXTURE_HANDLE;
        }
        if (slot.RtvAlloc.IsValid())
        {
            device.FreeRtv(slot.RtvAlloc);
            slot.RtvAlloc = {};
        }
        slot.Resource.Reset();
    }
    m_BackBuffers.clear();
}

void DX12Swapchain::QueryTearingSupport(DX12Device& device)
{
    m_AllowTearing = false;
    IDXGIFactory4* factory4 = device.GetDxgiFactory();
    if (factory4 == nullptr)
    {
        return;
    }
    Microsoft::WRL::ComPtr<IDXGIFactory5> factory5;
    if (SUCCEEDED(factory4->QueryInterface(IID_PPV_ARGS(&factory5))))
    {
        BOOL allowTearing = FALSE;
        if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                                    &allowTearing, sizeof(allowTearing))))
        {
            m_AllowTearing = (allowTearing == TRUE);
        }
    }
}

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
