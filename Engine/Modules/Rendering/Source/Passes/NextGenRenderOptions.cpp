#include "Rendering/Passes/NextGenRenderOptions.h"

#include "Mathematics/Interpolation.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <string_view>

namespace GameEngine::Rendering::Passes
{
namespace
{

VrsMode InitialVrsMode()
{
    if (const char* env = std::getenv("GE_VRS_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "adaptive" || sv == "Adaptive" || sv == "1")
            return VrsMode::Adaptive;
        if (sv == "foveated" || sv == "Foveated" || sv == "2")
            return VrsMode::Foveated;
    }
    return VrsMode::Off;
}

TransparencyMode InitialTransparencyMode()
{
    if (const char* env = std::getenv("GE_OIT_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "avboit" || sv == "AVBOIT" || sv == "AdaptiveVoxelOit" || sv == "1")
            return TransparencyMode::AdaptiveVoxelOit;
    }
    return TransparencyMode::Sorted;
}

DirectLightingMode InitialDirectLightingMode()
{
    if (const char* env = std::getenv("GE_DIRECT_LIGHTING_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "restir" || sv == "RestirDI" || sv == "1")
            return DirectLightingMode::RestirDI;
    }
    return DirectLightingMode::Clustered;
}

GiMode InitialGiMode()
{
    if (const char* env = std::getenv("GE_GI_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "wrc" || sv == "gi1" || sv == "WorldRadianceCache" || sv == "1")
            return GiMode::WorldRadianceCache;
    }
    return GiMode::DDGI;
}

SpecularGiMode InitialSpecularGiMode()
{
    if (const char* env = std::getenv("GE_SPECULAR_GI_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "restir" || sv == "RestirSpecularGI" || sv == "1")
            return SpecularGiMode::RestirSpecularGI;
    }
    return SpecularGiMode::SSSR;
}

DenoiserMode InitialDenoiserMode()
{
    if (const char* env = std::getenv("GE_DENOISER_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "svgf" || sv == "SVGF" || sv == "SpatiotemporalSVGF" || sv == "1")
            return DenoiserMode::SpatiotemporalSVGF;
    }
    return DenoiserMode::Off;
}

DenoisedUpscaleMode InitialDenoisedUpscaleMode()
{
    if (const char* env = std::getenv("GE_DENOISED_UPSCALE_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "auto" || sv == "Auto" || sv == "1")
            return DenoisedUpscaleMode::Auto;
        if (sv == "force" || sv == "Force" || sv == "2")
            return DenoisedUpscaleMode::Force;
    }
    return DenoisedUpscaleMode::Off;
}

FrameGenerationMode InitialFrameGenerationMode()
{
    if (const char* env = std::getenv("GE_FRAME_GEN_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "metalfx" || sv == "MetalFX" || sv == "1")
            return FrameGenerationMode::MetalFX;
    }
    return FrameGenerationMode::Off;
}

ClusterLodMode InitialClusterLodMode()
{
    if (const char* env = std::getenv("GE_CLUSTER_LOD_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "compute" || sv == "Compute" || sv == "1")
            return ClusterLodMode::Compute;
        if (sv == "mesh" || sv == "MeshShader" || sv == "2")
            return ClusterLodMode::MeshShader;
    }
    return ClusterLodMode::Off;
}

NextGenDebugView InitialNextGenDebugView()
{
    if (const char* env = std::getenv("GE_NEXTGEN_DEBUG_VIEW"))
    {
        const std::string_view sv(env);
        if (sv == "vrs" || sv == "VrsRate" || sv == "1")
            return NextGenDebugView::VrsRate;
        if (sv == "restir" || sv == "RestirConfidence" || sv == "2")
            return NextGenDebugView::RestirConfidence;
        if (sv == "gi" || sv == "GiCacheCells" || sv == "3")
            return NextGenDebugView::GiCacheCells;
        if (sv == "reactive" || sv == "ReactiveMask" || sv == "4")
            return NextGenDebugView::ReactiveMask;
        if (sv == "clusterlod" || sv == "ClusterLodId" || sv == "5")
            return NextGenDebugView::ClusterLodId;
    }
    return NextGenDebugView::Off;
}

float InitialNextGenDebugSplitPosition()
{
    if (const char* env = std::getenv("GE_NEXTGEN_DEBUG_SPLIT"))
    {
        size_t consumed = 0;
        if (const auto parsed = ParseFloat(env, &consumed); parsed && consumed > 0 && *parsed == *parsed)
            return Math::Clamp01(*parsed);
    }
    return 1.0f;
}

uint32_t InitialNextGenDebugIsolatedInstance()
{
    if (const char* env = std::getenv("GE_NEXTGEN_DEBUG_INSTANCE"))
    {
        if (const auto parsed = ParseUnsigned(env, 10); parsed && *parsed <= 0xFFFFFFFEul)
            return static_cast<uint32_t>(*parsed);
    }
    return 0xFFFFFFFFu;
}

VolumetricFroxelLightingMode InitialVolumetricFroxelLightingMode()
{
    if (const char* env = std::getenv("GE_VOLUMETRIC_FROXEL_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "unified" || sv == "Unified" || sv == "1")
            return VolumetricFroxelLightingMode::Unified;
    }
    return VolumetricFroxelLightingMode::Off;
}

VirtualShadowsMode InitialVirtualShadowsMode()
{
    if (const char* env = std::getenv("GE_VSM_MODE"))
    {
        const std::string_view sv(env);
        if (sv == "on" || sv == "On" || sv == "1" || sv == "true")
            return VirtualShadowsMode::On;
        if (sv == "off" || sv == "Off" || sv == "0" || sv == "false")
            return VirtualShadowsMode::Off;
    }
    return VirtualShadowsMode::Auto;
}

std::atomic<VrsMode> g_VrsMode{InitialVrsMode()};
std::atomic<float> g_VrsFoveationRadius{0.45f};
std::atomic<TransparencyMode> g_TransparencyMode{InitialTransparencyMode()};
std::atomic<DirectLightingMode> g_DirectLightingMode{InitialDirectLightingMode()};
std::atomic<GiMode> g_GiMode{InitialGiMode()};
std::atomic<SpecularGiMode> g_SpecularGiMode{InitialSpecularGiMode()};
std::atomic<DenoiserMode> g_DenoiserMode{InitialDenoiserMode()};
std::atomic<DenoisedUpscaleMode> g_DenoisedUpscaleMode{InitialDenoisedUpscaleMode()};
std::atomic<FrameGenerationMode> g_FrameGenerationMode{InitialFrameGenerationMode()};
std::atomic<ClusterLodMode> g_ClusterLodMode{InitialClusterLodMode()};
std::atomic<NextGenDebugView> g_NextGenDebugView{InitialNextGenDebugView()};
std::atomic<float> g_NextGenDebugSplitPosition{InitialNextGenDebugSplitPosition()};
std::atomic<uint32_t> g_NextGenDebugIsolatedInstance{InitialNextGenDebugIsolatedInstance()};
std::atomic<VolumetricFroxelLightingMode> g_VolumetricFroxelLightingMode{InitialVolumetricFroxelLightingMode()};
std::atomic<VirtualShadowsMode> g_VirtualShadowsMode{InitialVirtualShadowsMode()};

} // namespace

VrsMode GetVrsMode()
{
    return g_VrsMode.load(std::memory_order_relaxed);
}

void SetVrsMode(VrsMode mode)
{
    g_VrsMode.store(mode, std::memory_order_relaxed);
}

float GetVrsFoveationRadius()
{
    return g_VrsFoveationRadius.load(std::memory_order_relaxed);
}

void SetVrsFoveationRadius(float radius)
{
    g_VrsFoveationRadius.store(std::clamp(radius, 0.05f, 1.0f), std::memory_order_relaxed);
}

TransparencyMode GetTransparencyMode()
{
    return g_TransparencyMode.load(std::memory_order_relaxed);
}

void SetTransparencyMode(TransparencyMode mode)
{
    g_TransparencyMode.store(mode, std::memory_order_relaxed);
}

DirectLightingMode GetDirectLightingMode()
{
    return g_DirectLightingMode.load(std::memory_order_relaxed);
}

void SetDirectLightingMode(DirectLightingMode mode)
{
    g_DirectLightingMode.store(mode, std::memory_order_relaxed);
}

GiMode GetGiMode()
{
    return g_GiMode.load(std::memory_order_relaxed);
}

void SetGiMode(GiMode mode)
{
    g_GiMode.store(mode, std::memory_order_relaxed);
}

SpecularGiMode GetSpecularGiMode()
{
    return g_SpecularGiMode.load(std::memory_order_relaxed);
}

void SetSpecularGiMode(SpecularGiMode mode)
{
    g_SpecularGiMode.store(mode, std::memory_order_relaxed);
}

DenoiserMode GetDenoiserMode()
{
    return g_DenoiserMode.load(std::memory_order_relaxed);
}

void SetDenoiserMode(DenoiserMode mode)
{
    g_DenoiserMode.store(mode, std::memory_order_relaxed);
}

DenoisedUpscaleMode GetDenoisedUpscaleMode()
{
    return g_DenoisedUpscaleMode.load(std::memory_order_relaxed);
}

void SetDenoisedUpscaleMode(DenoisedUpscaleMode mode)
{
    g_DenoisedUpscaleMode.store(mode, std::memory_order_relaxed);
}

FrameGenerationMode GetFrameGenerationMode()
{
    return g_FrameGenerationMode.load(std::memory_order_relaxed);
}

void SetFrameGenerationMode(FrameGenerationMode mode)
{
    g_FrameGenerationMode.store(mode, std::memory_order_relaxed);
}

ClusterLodMode GetClusterLodMode()
{
    return g_ClusterLodMode.load(std::memory_order_relaxed);
}

void SetClusterLodMode(ClusterLodMode mode)
{
    g_ClusterLodMode.store(mode, std::memory_order_relaxed);
}

NextGenDebugView GetNextGenDebugView()
{
    return g_NextGenDebugView.load(std::memory_order_relaxed);
}

void SetNextGenDebugView(NextGenDebugView view)
{
    g_NextGenDebugView.store(view, std::memory_order_relaxed);
}

float GetNextGenDebugSplitPosition()
{
    return g_NextGenDebugSplitPosition.load(std::memory_order_relaxed);
}

void SetNextGenDebugSplitPosition(float splitPosition)
{
    const float clamped = (splitPosition == splitPosition) ? Math::Clamp01(splitPosition) : 1.0f;
    g_NextGenDebugSplitPosition.store(clamped, std::memory_order_relaxed);
}

uint32_t GetNextGenDebugIsolatedInstance()
{
    return g_NextGenDebugIsolatedInstance.load(std::memory_order_relaxed);
}

void SetNextGenDebugIsolatedInstance(uint32_t instanceIndex)
{
    g_NextGenDebugIsolatedInstance.store(instanceIndex, std::memory_order_relaxed);
}

VolumetricFroxelLightingMode GetVolumetricFroxelLightingMode()
{
    return g_VolumetricFroxelLightingMode.load(std::memory_order_relaxed);
}

void SetVolumetricFroxelLightingMode(VolumetricFroxelLightingMode mode)
{
    g_VolumetricFroxelLightingMode.store(mode, std::memory_order_relaxed);
}

VirtualShadowsMode GetVirtualShadowsMode()
{
    return g_VirtualShadowsMode.load(std::memory_order_relaxed);
}

void SetVirtualShadowsMode(VirtualShadowsMode mode)
{
    g_VirtualShadowsMode.store(mode, std::memory_order_relaxed);
}

bool IsAnyNextGenGBufferConsumerActive()
{
    return GetDirectLightingMode() == DirectLightingMode::RestirDI ||
           GetGiMode() == GiMode::WorldRadianceCache ||
           GetSpecularGiMode() == SpecularGiMode::RestirSpecularGI ||
           GetDenoiserMode() == DenoiserMode::SpatiotemporalSVGF ||
           GetDenoisedUpscaleMode() != DenoisedUpscaleMode::Off ||
           GetNextGenDebugView() != NextGenDebugView::Off;
}

} // namespace GameEngine::Rendering::Passes
