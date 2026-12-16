#pragma once

#include "Types/Types.h"

namespace GameEngine {
namespace Components {

// Spatially-varying bilateral-grid local exposure adaptation.
// Compresses wide dynamic range (dark interior + bright highlights) while
// preserving local contrast and fine detail before tonemapping.
// Attach to the same entity as a PostProcessVolume.
struct LocalExposureEffect {
    static constexpr float32 kContrastMin = 0.0f;
    static constexpr float32 kContrastMax = 1.0f;
    static constexpr float32 kDetailStrengthMax = 2.0f;
    static constexpr float32 kBlurredLuminanceBlendMax = 1.0f;
    static constexpr float32 kMiddleGreyMin = 0.01f;
    static constexpr float32 kMiddleGreyMax = 1.0f;

    bool Enabled{true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;

    // 1.0 = preserve highlight base luminance as-is, < 1.0 = compress bright regions.
    float32 HighlightContrast{0.8f};
    // 1.0 = preserve shadow base luminance as-is, < 1.0 = lift dark regions toward middle grey.
    float32 ShadowContrast{0.8f};
    // Multiplier on high-frequency log-luminance detail relative to the bilateral base.
    float32 DetailStrength{1.0f};
    // Blend factor for coarse spatial-luminance smoothing along the luminance axis [0, 1].
    float32 BlurredLuminanceBlend{0.6f};
    // Pivot linear luminance used when compressing shadows and highlights.
    float32 MiddleGrey{0.18f};
};

} // namespace Components
} // namespace GameEngine
