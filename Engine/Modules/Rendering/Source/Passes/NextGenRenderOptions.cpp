#include "Rendering/Passes/NextGenRenderOptions.h"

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

std::atomic<VrsMode> g_VrsMode{InitialVrsMode()};
std::atomic<float> g_VrsFoveationRadius{0.45f};
std::atomic<TransparencyMode> g_TransparencyMode{InitialTransparencyMode()};
std::atomic<DirectLightingMode> g_DirectLightingMode{InitialDirectLightingMode()};
std::atomic<GiMode> g_GiMode{InitialGiMode()};
std::atomic<SpecularGiMode> g_SpecularGiMode{InitialSpecularGiMode()};
std::atomic<DenoiserMode> g_DenoiserMode{InitialDenoiserMode()};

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

} // namespace GameEngine::Rendering::Passes
