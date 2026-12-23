#pragma once

#include "Types/Types.h"

namespace GameEngine {
namespace Components {

enum class AOMode : uint32 {
    GTAO = 0,
    RayTraced = 1
};

// Per-volume ambient occlusion (GTAO or hardware RayTraced) controls. Attach to
// the same entity as a PostProcessVolume. Drives the AmbientOcclusion render node.
struct AmbientOcclusionEffect {
    bool Enabled{true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;
    float32 Intensity{1.0f}; // pow() strength on visibility; 0 = off, 1 = physical, >1 darker
    float32 Radius{1.5f};    // world-space sampling radius
    float32 Thickness{1.0f}; // occluder thickness for the visibility-bitmask back horizon
    AOMode Mode{AOMode::GTAO};
    uint32 RtSamplesPerPixel{2u};
    float32 RtRayBias{0.01f};
    bool MultiBounce{true};            // albedo-tinted multi-bounce indirect diffuse recovery
    float32 MultiBounceStrength{1.0f}; // [0, 1] blend from single-bounce scalar AO to multi-bounce albedo recovery
};

} // namespace Components
} // namespace GameEngine
