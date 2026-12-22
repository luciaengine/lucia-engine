#pragma once

#include "Types/Types.h"

namespace GameEngine {
namespace Components {

// Real-time GPU neural relighting and micro-detail enhancement pass.
// Runs before tonemapping using a compact 2-layer FP16 residual network
// accelerated by VK_KHR_cooperative_matrix (WMMA) when supported.
// Attach to the same entity as a PostProcessVolume.
struct NeuralLookEffect {
    static constexpr float32 kIntensityMax = 1.0f;
    static constexpr float32 kToneIntensityMax = 2.0f;
    static constexpr float32 kStructureIntensityMax = 2.0f;
    static constexpr float32 kHaloGuardMax = 1.0f;
    static constexpr float32 kSkinProtectionMax = 1.0f;

    bool    Enabled{false};
    static constexpr bool KeepsOwnEnabledField = true;

    // Master blend of the neural look pass [0, 1].
    float32 Intensity{1.0f};
    // Strength of low-frequency tonal relighting and shadow/highlight shaping [0, 2].
    float32 ToneIntensity{1.0f};
    // Strength of edge-preserving micro-detail enhancement [0, 2].
    float32 StructureIntensity{0.75f};
    // Suppresses structure residuals across depth/normal silhouettes [0, 1].
    float32 HaloGuard{0.70f};
    // Softens high-frequency structure boost on warm skin hues while preserving tone [0, 1].
    float32 SkinProtection{0.65f};
};

} // namespace Components
} // namespace GameEngine
