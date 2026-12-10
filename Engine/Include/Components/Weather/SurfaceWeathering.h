#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{
/// Per-object moisture and oxidation from automatic overhead mesh exposure. Saved with the entity.
struct SurfaceWeathering
{
    float32 SecondsToRust = 3600.0f; // @ge-range 1 31536000
    float32 Wetness = 0.0f; // @ge-range 0 1
    float64 Rust = 0.0; // @ge-range 0 1
};
}
