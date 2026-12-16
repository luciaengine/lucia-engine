#pragma once

#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GameEngine::Engine::Renderer
{

/// Physically-based normalized Burley subsurface diffusion profile (Christensen & Burley 2015).
struct SubsurfaceProfile
{
    /// World-space RGB mean free path (in meters). Red penetrates furthest in skin/organic tissue.
    Mathematics::Vector3 MeanFreePathMeters{0.012f, 0.004f, 0.002f};
    /// Global multiplier on MeanFreePathMeters.
    float ScatterScale = 1.0f;
    /// Stiffness (1 / m^2) of Gaussian depth edge-stopping across surface contours.
    float DepthFalloff = 120.0f;
    /// Hard cutoff (meters) preventing foreground/background silhouette bleeding.
    float MaxDepthDeltaMeters = 0.05f;
    /// Maximum screen-space kernel radius (pixels) when very close to camera.
    float MaxScreenRadiusPixels = 24.0f;

    static constexpr SubsurfaceProfile Skin()
    {
        return SubsurfaceProfile{{0.012f, 0.004f, 0.002f}, 1.0f, 120.0f, 0.05f, 24.0f};
    }
    static constexpr SubsurfaceProfile Wax()
    {
        return SubsurfaceProfile{{0.018f, 0.012f, 0.006f}, 1.0f, 90.0f, 0.06f, 24.0f};
    }
    static constexpr SubsurfaceProfile Jade()
    {
        return SubsurfaceProfile{{0.006f, 0.016f, 0.008f}, 1.0f, 100.0f, 0.05f, 24.0f};
    }
    static constexpr SubsurfaceProfile Foliage()
    {
        return SubsurfaceProfile{{0.005f, 0.014f, 0.003f}, 1.0f, 80.0f, 0.08f, 20.0f};
    }

    /// Evaluates the 1D separable Burley normalized diffusion kernel R(r) / d.
    static float EvaluateBurleyDiffusion1D(float radiusMeters, float meanFreePathMeters)
    {
        constexpr float kEightPi = 25.1327412f;
        const float d = std::max(meanFreePathMeters, 1e-5f);
        const float r = std::max(radiusMeters, 0.0f);
        return (std::exp(-r / d) + std::exp(-r / (3.0f * d))) / (kEightPi * d);
    }
};

/// Frame-level separable screen-space subsurface scattering settings.
struct SubsurfaceScatteringSettings
{
    bool Enabled = false;
    /// Half-kernel tap count per axis (total taps = 1 + 2 * HalfKernelTaps).
    uint32_t HalfKernelTaps = 8u;
    SubsurfaceProfile Profile = SubsurfaceProfile::Skin();
};

} // namespace GameEngine::Engine::Renderer
