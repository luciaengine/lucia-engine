#pragma once

#include "Types/Types.h"

namespace GameEngine {
namespace Components {

// Per-pixel camera and object motion blur using velocity and depth.
// Attach to the same entity as a PostProcessVolume.
struct MotionBlurEffect {
    static constexpr float32 kIntensityMax = 2.0f;
    static constexpr float32 kMaxVelocityMax = 128.0f;
    static constexpr int32 kSampleCountMin = 4;
    static constexpr int32 kSampleCountMax = 32;
    static constexpr float32 kVelocityThresholdMax = 8.0f;

    bool Enabled{true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;

    // 0 = bypass, 1 = full shutter exposure scale.
    float32 Intensity{1.0f};
    // Maximum blur radius in pixels (clamps extreme velocity spikes).
    float32 MaxVelocityPixels{32.0f};
    // Gather tap count per pixel (4..32).
    int32 SampleCount{12};
    // Minimum speed in pixels below which pixels stay sharp.
    float32 VelocityThreshold{0.5f};
    // Bilateral depth weighting strength [0, 1] to avoid background bleed over foreground edges.
    float32 DepthWeight{1.0f};
};

} // namespace Components
} // namespace GameEngine
