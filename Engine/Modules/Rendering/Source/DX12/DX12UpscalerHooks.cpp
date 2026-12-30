#include "DX12UpscalerHooks.h"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace GameEngine::Rendering::DX12
{

namespace
{

#if defined(_WIN32)
bool IsRuntimeLibraryAvailable(const wchar_t* dllName) noexcept
{
    if (HMODULE existing = ::GetModuleHandleW(dllName))
    {
        (void)existing;
        return true;
    }
    HMODULE loaded = ::LoadLibraryExW(dllName, nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (loaded != nullptr)
    {
        ::FreeLibrary(loaded);
        return true;
    }
    return false;
}
#endif

class Dx12FsrUpscalerProvider final : public ITemporalUpscalerProvider
{
  public:
    explicit Dx12FsrUpscalerProvider(bool available) : m_Available(available) {}

    TemporalUpscalerBackend GetBackend() const override { return TemporalUpscalerBackend::Fsr; }

    TemporalUpscalerProviderCapabilities GetCapabilities() const override
    {
        TemporalUpscalerProviderCapabilities caps{};
        caps.Backend = TemporalUpscalerBackend::Fsr;
        caps.Available = m_Available;
        caps.SupportsHdr = true;
        caps.SupportsReactiveMask = true;
        caps.SupportsAutoExposure = true;
        caps.RequiresPreparedDepth = true;
        caps.MinScaleRatio = 0.5f;
        caps.MaxScaleRatio = 1.0f;
        caps.MaxOutputWidth = 7680u;
        caps.MaxOutputHeight = 4320u;
        caps.ProviderName = "DX12_FSR";
        return caps;
    }

    bool IsAvailable() const override { return m_Available; }

    std::unique_ptr<ITemporalUpscaler> CreateUpscaler(IDevice& /*device*/,
                                                      const TemporalUpscalerDesc& /*desc*/) override
    {
        // Native FSR DX12 SDK binding activates when the optional runtime DLL is loaded.
        return nullptr;
    }

  private:
    bool m_Available = false;
};

class Dx12XessUpscalerProvider final : public ITemporalUpscalerProvider
{
  public:
    explicit Dx12XessUpscalerProvider(bool available) : m_Available(available) {}

    TemporalUpscalerBackend GetBackend() const override { return TemporalUpscalerBackend::Xess; }

    TemporalUpscalerProviderCapabilities GetCapabilities() const override
    {
        TemporalUpscalerProviderCapabilities caps{};
        caps.Backend = TemporalUpscalerBackend::Xess;
        caps.Available = m_Available;
        caps.SupportsHdr = true;
        caps.SupportsReactiveMask = true;
        caps.SupportsAutoExposure = true;
        caps.RequiresPreparedDepth = true;
        caps.MinScaleRatio = 0.333f;
        caps.MaxScaleRatio = 1.0f;
        caps.MaxOutputWidth = 7680u;
        caps.MaxOutputHeight = 4320u;
        caps.ProviderName = "DX12_XeSS";
        return caps;
    }

    bool IsAvailable() const override { return m_Available; }

    std::unique_ptr<ITemporalUpscaler> CreateUpscaler(IDevice& /*device*/,
                                                      const TemporalUpscalerDesc& /*desc*/) override
    {
        return nullptr;
    }

  private:
    bool m_Available = false;
};

class Dx12FsrFrameGenProvider final : public IFrameGenerationProvider
{
  public:
    explicit Dx12FsrFrameGenProvider(bool available) : m_Available(available) {}

    FrameGenerationBackend GetBackend() const override { return FrameGenerationBackend::FsrFrameGen; }

    FrameGenerationProviderCapabilities GetCapabilities() const override
    {
        FrameGenerationProviderCapabilities caps{};
        caps.Backend = FrameGenerationBackend::FsrFrameGen;
        caps.Available = m_Available;
        caps.SupportsHudlessInput = true;
        caps.SupportsAsyncCompute = true;
        caps.SupportsOwnedSwapchain = false;
        caps.MaxGeneratedFramesPerRealFrame = 1u;
        caps.ProviderName = "DX12_FSR_FrameGen";
        return caps;
    }

    bool IsAvailable() const override { return m_Available; }

    std::unique_ptr<IFrameInterpolator> CreateInterpolator(IDevice& /*device*/,
                                                             const FrameInterpolatorDesc& /*desc*/) override
    {
        return nullptr;
    }

  private:
    bool m_Available = false;
};

} // namespace

Dx12ExternalUpscalerRuntimeStatus ProbeDx12UpscalerRuntimes(uint32_t vendorId) noexcept
{
    Dx12ExternalUpscalerRuntimeStatus status{};
    status.VendorId = vendorId;
#if defined(_WIN32)
    status.FsrLibraryPresent = IsRuntimeLibraryAvailable(L"amd_fidelityfx_dx12.dll") ||
                               IsRuntimeLibraryAvailable(L"ffx_fsr3_x64.dll");
    status.FsrFrameGenLibraryPresent = IsRuntimeLibraryAvailable(L"amd_fidelityfx_dx12.dll") ||
                                       IsRuntimeLibraryAvailable(L"ffx_frameinterpolation_x64.dll");
    status.XessLibraryPresent = IsRuntimeLibraryAvailable(L"libxess.dll");
    status.DirectStorageRuntimePresent = IsRuntimeLibraryAvailable(L"dstorage.dll");
#endif
    return status;
}

std::shared_ptr<ITemporalUpscalerProvider> CreateDx12FsrUpscalerProvider(
    const Dx12ExternalUpscalerRuntimeStatus& status)
{
    return std::make_shared<Dx12FsrUpscalerProvider>(status.FsrLibraryPresent);
}

std::shared_ptr<ITemporalUpscalerProvider> CreateDx12XessUpscalerProvider(
    const Dx12ExternalUpscalerRuntimeStatus& status)
{
    return std::make_shared<Dx12XessUpscalerProvider>(status.XessLibraryPresent);
}

std::shared_ptr<IFrameGenerationProvider> CreateDx12FsrFrameGenProvider(
    const Dx12ExternalUpscalerRuntimeStatus& status)
{
    return std::make_shared<Dx12FsrFrameGenProvider>(status.FsrFrameGenLibraryPresent);
}

void RegisterDx12UpscalingProviders(UpscalingProviderRegistry& registry,
                                    const Dx12ExternalUpscalerRuntimeStatus& status)
{
    registry.RegisterUpscalerProvider(CreateDx12FsrUpscalerProvider(status));
    registry.RegisterUpscalerProvider(CreateDx12XessUpscalerProvider(status));
    registry.RegisterFrameGenProvider(CreateDx12FsrFrameGenProvider(status));
}

void RegisterDefaultDx12UpscalingProviders(uint32_t vendorId)
{
    RegisterDx12UpscalingProviders(GetDefaultUpscalingProviderRegistry(), ProbeDx12UpscalerRuntimes(vendorId));
}

} // namespace GameEngine::Rendering::DX12
