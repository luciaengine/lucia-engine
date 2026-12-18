#pragma once

#include "Components/Rendering/PostProcessEffects/PathTracingEffect.h"
#include "Types/Types.h"

namespace GameEngine {
namespace Engine {
namespace Renderer {

struct ResolvedPathTracingSettings {
    bool    HasOverride        = false;
    bool    Enabled            = false;
    int32   MaxBounces         = 4;
    int32   SamplesPerPixel    = 1;
    bool    Accumulate         = true;
    bool    Denoise            = true;
    float32 DenoiseStrength    = 1.0f;
    int32   DenoiseIterations  = 3;
    float32 SkyIntensity              = 1.0f;
    float32 RadianceClamp             = 32.0f;
    bool    AdaptiveResolution        = true;
    float32 InteractiveResolutionScale = 0.65f;
    float32 InternalResolutionScale    = 1.0f;
    bool    TemporalUpscale            = true;
    bool    RadianceCache              = true;
    bool    RestirGi                   = true;
    bool    CheckerboardTracing        = false;
    bool    HybridGBufferPrimary       = true;
    bool    WavefrontSorting           = true;
    bool    RasterAlbedoReuse          = false;
};

} // namespace Renderer
} // namespace Engine
} // namespace GameEngine
