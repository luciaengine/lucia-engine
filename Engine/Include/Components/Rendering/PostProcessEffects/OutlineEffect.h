#pragma once

#include "Types/Color.h"
#include "Types/Types.h"

namespace GameEngine {
namespace Components {

// Per-volume outline of the entities that carry Outlined (and of their descendants), drawn after the look and
// before anti-aliasing. Attach to the same entity as a PostProcessVolume. Both strengths at 0 turn it off.
struct OutlineEffect {
    bool    Enabled {true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;
    // @ge-tooltip Color of the outline. Its alpha scales both edge strengths.
    ColorLinear Color{1.0f, 1.0f, 1.0f, 1.0f};
    // @ge-tooltip Width of the outline in screen pixels.
    // @ge-range 0.5 16.0
    float32 Thickness{2.0f};
    // @ge-tooltip Opacity of the outline around the parts of an outlined object that are in front of the scene.
    // @ge-range 0.0 1.0
    float32 VisibleEdgeStrength{1.0f};
    // @ge-tooltip Opacity of the outline around the parts of an outlined object that the scene hides. Equal to the visible strength, the outline draws through every surface and costs no depth test.
    // @ge-range 0.0 1.0
    float32 HiddenEdgeStrength{0.3f};
};

} // namespace Components
} // namespace GameEngine
