#pragma once

#include "Types/Color.h"

namespace GameEngine::Components
{
// Multiplies the MeshRenderer material's base color for one entity, through GPUInstance.custom0
// (rgb = color, a = 1), so entities of one mesh and material still draw in one batch. The standard
// PBR and unlit solid surfaces apply it; without the component the color is white.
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
