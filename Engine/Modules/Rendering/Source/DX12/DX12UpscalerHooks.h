#pragma once

// Portable DirectX 12 temporal upscaling and frame-generation provider hooks.
// Registers FSR, FSR Frame-Gen, and XeSS providers with UpscalingProviderRegistry
// using honest runtime availability probing and automatic BuiltInTaa / None fallback.

#include "Rendering/Upscaling/FrameGenAndUpscalerHooks.h"

#include <cstdint>

namespace GameEngine::Rendering::DX12
{

struct Dx12ExternalUpscalerRuntimeStatus
{
    bool FsrLibraryPresent = false;
    bool FsrFrameGenLibraryPresent = false;
    bool XessLibraryPresent = false;
    bool DirectStorageRuntimePresent = false;
    uint32_t VendorId = 0u;
};

// Probes optional external DX12 upscaling / frame-gen runtimes (honest false on
// non-Windows platforms or when vendor DLLs are absent so fallback selects BuiltInTaa).
Dx12ExternalUpscalerRuntimeStatus ProbeDx12UpscalerRuntimes(uint32_t vendorId = 0u) noexcept;

// Builds DX12 provider instances bound to the supplied runtime status snapshot.
// Useful for both live registration and deterministic unit testing of fallback chains.
std::shared_ptr<ITemporalUpscalerProvider> CreateDx12FsrUpscalerProvider(
    const Dx12ExternalUpscalerRuntimeStatus& status);
std::shared_ptr<ITemporalUpscalerProvider> CreateDx12XessUpscalerProvider(
    const Dx12ExternalUpscalerRuntimeStatus& status);
std::shared_ptr<IFrameGenerationProvider> CreateDx12FsrFrameGenProvider(
    const Dx12ExternalUpscalerRuntimeStatus& status);

// Registers all DX12 upscaler and frame-generation providers into `registry`
// (leaving BuiltInTaa / None fallback intact when optional libraries are absent).
void RegisterDx12UpscalingProviders(UpscalingProviderRegistry& registry,
                                    const Dx12ExternalUpscalerRuntimeStatus& status);

// Convenience helper probing the local machine and registering into the global registry.
void RegisterDefaultDx12UpscalingProviders(uint32_t vendorId = 0u);

} // namespace GameEngine::Rendering::DX12
