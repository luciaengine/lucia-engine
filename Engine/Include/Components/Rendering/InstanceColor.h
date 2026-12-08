#pragma once

#include "Types/Color.h"

namespace GameEngine::Components
{
// A color of one mesh instance. It multiplies the base color of the material of the entity's
// MeshRenderer. Entities with the same mesh and material draw in one instanced batch, whatever
// their colors: extraction writes the color into GPUInstance.custom0 (rgb = color, a = 1).
// The standard PBR surfaces and the unlit solid surface apply it. An entity without this
// component draws with white, which changes nothing.
//
// @ge-tooltip Multiply the material base color of this mesh by a color. Meshes with the same mesh and material still draw in one batch.
struct InstanceColor
{
    // White is the neutral value: there is no off state of its own.
    static constexpr bool NotToggleable = true;

    // @ge-tooltip Linear RGB multiplier of the material base color. Alpha is not used.
    ColorLinear Color{1.0f, 1.0f, 1.0f, 1.0f};
};

} // namespace GameEngine::Components
