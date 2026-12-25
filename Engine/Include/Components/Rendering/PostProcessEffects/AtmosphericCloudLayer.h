#pragma once

#include "Types/Types.h"

namespace GameEngine {
namespace Components {

inline constexpr float32 kAtmosphericCloudColorMaxIntensity = 8.0f;

// World-space atmospheric cloud volume. Attach to the same entity as a PostProcessVolume.
struct AtmosphericCloudLayer {
    bool Enabled{true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;
    float32 SkyFill{0.50f};
    float32 VaporMass{0.58f};
    float32 CloudColor[3]{1.0f, 1.0f, 1.0f};
    float32 Opacity{1.0f};
    float32 FloorHeight{1100.0f};
    float32 LayerDepth{1600.0f};
    float32 BodyFrequency{0.68f};
    float32 EdgeFrequency{2.8f};
    float32 EdgeBreakup{0.62f};
    float32 DriftAngle{24.0f};
    float32 DriftRate{0.08f};
    float32 SunFade{0.55f};
    float32 SkyBounce{0.45f};
    float32 RimBoost{0.55f};
    float32 Occlusion{0.52f};
    float32 HistoryWeight{0.90f};
    float32 PixelScale{0.75f};
};

} // namespace Components
} // namespace GameEngine
