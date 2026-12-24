#pragma once

#include "Components/Rendering/Light.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

/**
 * @brief Dedicated 2D light evaluated by lit Sprite2D and AnimatedSprite2D
 * shaders with optional 2D shadow-occluder raycasting.
 *
 * Directional and spot lights shine along the entity's local +X/+Z projection
 * in the XY plane (forward vector derived from Transform basis).
 */
struct Light2D
{
    LightType Type{LightType::Point};
    float32 Color[3]{1.0f, 1.0f, 1.0f};
    // @ge-range 0.0 100.0
    float32 Intensity{1.0f};
    // @ge-range 0.01 1000.0
    float32 Range{10.0f};
    // @ge-range 0.0 3.14159
    float32 InnerAngle{0.4f};
    // @ge-range 0.0 3.14159
    float32 OuterAngle{0.7f};
    LightFalloff Falloff{LightFalloff::SmoothRange};
    // @ge-tooltip Offset along +Z above the 2D sprite plane for normal-mapped highlights.
    float32 ZHeight{1.0f};
    bool CastShadows{false};
    // @ge-range 0.0 2.0
    // @ge-tooltip Light radius in world units controlling 2D shadow penumbra softness.
    float32 ShadowSoftness{0.05f};
    bool Enabled{true};
    uint32 LightLayers{0xFFFFFFFFu};
};

} // namespace GameEngine::Components
