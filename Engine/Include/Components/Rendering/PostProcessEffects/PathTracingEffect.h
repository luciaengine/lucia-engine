#pragma once

#include "Types/Types.h"

namespace GameEngine {
namespace Components {

// Per-world hardware ray-traced path tracing override on a PostProcessVolume.
// When present and Enabled on the world's dominant volume, PathTracingNode replaces
// primary-hit raster shading with hardware ray-traced direct/indirect PBR lighting and an
// edge-avoiding A-Trous wavelet denoiser while preserving sky/atmosphere/ocean misses.
struct PathTracingEffect {
    static constexpr int32   kMaxBouncesMin = 1;
    static constexpr int32   kMaxBouncesMax = 12;
    static constexpr int32   kSamplesPerPixelMin = 1;
    static constexpr int32   kSamplesPerPixelMax = 16;
    static constexpr float32 kDenoiseStrengthMax = 2.0f;
    static constexpr int32   kDenoiseIterationsMin = 1;
    static constexpr int32   kDenoiseIterationsMax = 5;
    static constexpr float32 kSkyIntensityMax = 16.0f;
    static constexpr float32 kRadianceClampMax = 256.0f;
    static constexpr float32 kInteractiveScaleMin = 0.5f;
    static constexpr float32 kInteractiveScaleMax = 1.0f;
    static constexpr float32 kInternalScaleMin = 0.5f;
    static constexpr float32 kInternalScaleMax = 1.0f;

    bool    Enabled                    {false};
    static constexpr bool KeepsOwnEnabledField = true;
    int32   MaxBounces                 {4};
    int32   SamplesPerPixel            {1};
    bool    Accumulate                 {true};
    bool    Denoise                    {true};
    float32 DenoiseStrength            {1.0f};
    int32   DenoiseIterations          {3};
    float32 SkyIntensity               {1.0f};
    float32 RadianceClamp              {32.0f};
    bool    AdaptiveResolution         {true};
    float32 InteractiveResolutionScale {0.65f};
    float32 InternalResolutionScale    {1.0f};
    bool    TemporalUpscale            {true};
    bool    RadianceCache              {true};
    bool    RestirGi                   {true};
    bool    CheckerboardTracing        {false};
    bool    HybridGBufferPrimary       {true};
    bool    WavefrontSorting           {true};
    bool    RasterAlbedoReuse          {false};
};

} // namespace Components
} // namespace GameEngine
