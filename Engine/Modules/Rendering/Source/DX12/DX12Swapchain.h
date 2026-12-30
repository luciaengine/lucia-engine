#pragma once

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12DescriptorHeap.h"
#include "Rendering/Core/Device.h"

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Rendering
{

class DX12Device;

// Flip-discard DXGI swapchain with tearing/VRR probing, frame-latency waitable
// synchronization, and per-backbuffer RTV acquisition.
class DX12Swapchain
{
  public:
    DX12Swapchain() = default;
    ~DX12Swapchain() = default;

    DX12Swapchain(const DX12Swapchain&) = delete;
    DX12Swapchain& operator=(const DX12Swapchain&) = delete;

    bool Initialize(DX12Device& device, void* windowHandle, uint32_t width, uint32_t height,
                    bool vsync, uint32_t bufferCount);
    void Shutdown(DX12Device& device);

    bool Resize(DX12Device& device, uint32_t width, uint32_t height);
    void SetVsync(bool vsync);
    bool IsVsyncEnabled() const noexcept { return m_Vsync; }
    bool SupportsTearing() const noexcept { return m_AllowTearing; }

    bool WaitForFrameLatency(uint32_t timeoutMs = 1000u);
    bool AcquireNextImage(uint32_t& outImageIndex);
    bool Present(uint32_t imageIndex);

    void* GetWindow() const noexcept { return m_WindowHandle; }
    uint32_t GetWidth() const noexcept { return m_Width; }
    uint32_t GetHeight() const noexcept { return m_Height; }
    uint32_t GetBufferCount() const noexcept { return static_cast<uint32_t>(m_BackBuffers.size()); }
    uint32_t GetCurrentBackBufferIndex() const noexcept { return m_CurrentBackBufferIndex; }
    TextureFormat GetFormat() const noexcept { return m_EngineFormat; }
    DXGI_FORMAT GetNativeFormat() const noexcept { return m_NativeFormat; }
    TextureHandle GetBackBufferTexture(uint32_t index) const;
    ID3D12Resource* GetBackBufferResource(uint32_t index) const;

    bool SetHdrMode(DX12Device& device, HdrOutputMode mode, const HdrStaticMetadata* metadata,
                    HdrSwapchainBitDepth bitDepth);
    void SetDisplayPeakNits(float nits) noexcept { m_OverridePeakNits = nits > 0.0f ? nits : 0.0f; }
    HdrOutputMode GetActiveHdrMode() const noexcept { return m_ActiveHdrMode; }
    HdrDisplayInfo GetHdrDisplayInfo() const;

  private:
    bool CreateBackBufferResources(DX12Device& device);
    void ReleaseBackBufferResources(DX12Device& device);
    void QueryTearingSupport(DX12Device& device);

    struct BackBufferSlot
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> Resource;
        TextureHandle TextureHandle{};
        DX12::DescriptorAllocation RtvAlloc{};
    };

    Microsoft::WRL::ComPtr<IDXGISwapChain3> m_SwapChain;
    HANDLE m_FrameLatencyWaitable = nullptr;
    std::vector<BackBufferSlot> m_BackBuffers;

    void* m_WindowHandle = nullptr;
    uint32_t m_Width = 0;
    uint32_t m_Height = 0;
    uint32_t m_BufferCount = 3;
    uint32_t m_CurrentBackBufferIndex = 0;
    bool m_Vsync = true;
    bool m_AllowTearing = false;

    DXGI_FORMAT m_NativeFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    TextureFormat m_EngineFormat = TextureFormat::RGBA8_UNORM;
    HdrOutputMode m_RequestedHdrMode = HdrOutputMode::Off;
    HdrOutputMode m_ActiveHdrMode = HdrOutputMode::Off;
    float m_OverridePeakNits = 0.0f;
    std::string m_HdrStatusReason = "HDR display output is off.";
};

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
