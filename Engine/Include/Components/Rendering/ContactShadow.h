#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// Marks a horizontal floor/deck/table plane that receives 2D analytical footprint contact shadows.
// Centered on the entity's WorldTransform.Position; Y gives the receiver elevation.
struct ContactShadowReceiver
{
    Mathematics::Vector2 HalfExtents{10.0f, 10.0f};
    float32 MaxCasterGapY = 2.0f;   // @ge-range 0.05 20
    float32 TexelsPerMeter = 8.0f;  // @ge-range 1 64
    float32 Strength = 1.0f;        // @ge-range 0 1
    float32 HeightTolerance = 0.25f;// @ge-range 0.02 5
    float32 EdgeFadeUV = 0.05f;     // @ge-range 0.001 0.5
};

// Marks an entity that casts a soft 2D footprint contact shadow onto nearby ContactShadowReceivers.
// WorldTransform.Position sets bottom-center (or entity origin), scaled by WorldTransform.Scale.
struct ContactShadowCaster
{
    Mathematics::Vector2 HalfExtents{0.5f, 0.5f};
    float32 Height = 1.0f;          // @ge-range 0.01 50
    float32 Opacity = 0.65f;        // @ge-range 0 1
    float32 Softness = 0.25f;       // @ge-range 0.01 5
    bool Dynamic = false;
};

} // namespace GameEngine::Components
