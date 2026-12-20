#pragma once

#include "Components/AssetRef.h"
#include "Types/Color.h"
#include "Mathematics/Vector2.h"

namespace GameEngine::Components
{
/// Projects an RGBA image through the entity's local unit box onto visible surfaces.
struct DecalProjector
{
    // @ge-tooltip Image projected across local X and Z. An empty texture uses solid white.
    TextureRef Texture;
    // @ge-tooltip Multiplies the image color and opacity.
    ColorLinear Tint{1.0f, 1.0f, 1.0f, 1.0f};
    // @ge-tooltip Higher values draw over lower values where projectors overlap.
    int32 SortOrder = 0;
    // @ge-tooltip Strength of the whole decal, multiplied by texture alpha and tint alpha.
    float32 Opacity = 1.0f; // @ge-range 0 1
    // @ge-tooltip Texture repetitions across the projector footprint.
    Mathematics::Vector2 Tiling{1.0f, 1.0f};
    // @ge-tooltip Texture offset in UV units after tiling.
    Mathematics::Vector2 Offset{0.0f, 0.0f};
    // @ge-tooltip Softens the footprint edges inward. One fades from each edge to the center.
    float32 EdgeFeather = 0.0f; // @ge-range 0 1
    // @ge-tooltip Maximum camera distance from the projector center in meters. Zero is unlimited.
    float32 DrawDistance = 0.0f; // @ge-range 0
    // @ge-tooltip Fraction of draw distance where fading begins. One gives a hard cutoff.
    float32 DistanceFadeStart = 0.9f; // @ge-range 0 1
    // @ge-tooltip Fade on surfaces oblique to the projection axis.
    bool AngleFade = false;
    // @ge-tooltip Surface angle in degrees where fading begins.
    float32 StartAngle = 60.0f; // @ge-range 0 90
    // @ge-tooltip Surface angle in degrees where the decal disappears.
    float32 EndAngle = 85.0f; // @ge-range 0 90
    // @ge-tooltip Use the texture alpha as a stencil and paint it with the tint color.
    bool AlphaMaskOnly = false;
    // @ge-tooltip Linear brightness multiplier applied after tinting. Opacity is independent.
    float32 Intensity = 1.0f; // @ge-range 0
    // @ge-tooltip Tint the lit receiver through the texture instead of supplying absolute scene radiance.
    bool ModulateSurface = false;
};
}
