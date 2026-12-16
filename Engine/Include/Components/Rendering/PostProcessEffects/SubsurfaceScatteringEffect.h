#pragma once

#include "Types/Types.h"

namespace GameEngine {
namespace Components {

// Physically-based separable Burley normalized diffusion subsurface scattering.
// Attach to the same entity as a PostProcessVolume.
struct SubsurfaceScatteringEffect {
    static constexpr float32 kScatterScaleMax = 4.0f;
    static constexpr float32 kMeanFreePathMin = 0.0001f;
    static constexpr float32 kMeanFreePathMax = 0.25f;
    static constexpr float32 kDepthFalloffMin = 1.0f;
    static constexpr float32 kDepthFalloffMax = 2000.0f;
    static constexpr float32 kMaxDepthDeltaMin = 0.001f;
    static constexpr float32 kMaxDepthDeltaMax = 1.0f;
    static constexpr float32 kMaxScreenRadiusMin = 1.0f;
    static constexpr float32 kMaxScreenRadiusMax = 64.0f;
    static constexpr int32 kHalfKernelTapsMin = 2;
    static constexpr int32 kHalfKernelTapsMax = 16;

    bool Enabled{true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;

    // Global subsurface scatter strength multiplier (0 = inactive / passthrough).
    float32 ScatterScale{0.0f};
    // Normalized diffusion mean free path in meters per RGB channel (skin defaults).
    float32 MeanFreePathR{0.012f};
    float32 MeanFreePathG{0.004f};
    float32 MeanFreePathB{0.002f};
    // Gaussian depth edge-stopping stiffness across surface contours (1 / m^2).
    float32 DepthFalloff{120.0f};
    // Hard depth delta cutoff in meters preventing silhouette bleeding.
    float32 MaxDepthDeltaMeters{0.05f};
    // Maximum screen-space filter radius in pixels for close-up geometry.
    float32 MaxScreenRadiusPixels{24.0f};
    // Half-kernel sample count per separable axis [2, 16].
    int32 HalfKernelTaps{8};
};

} // namespace Components
} // namespace GameEngine
