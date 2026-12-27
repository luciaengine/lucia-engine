#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{
// A global post-process volume drives one shared snowpack for every view of its world.
struct SnowEffect
{
    bool Enabled = true;
    static constexpr bool KeepsOwnEnabledField = true;
    float32 Snowfall = 0.75f; // @ge-range 0 100
    float32 Temperature = -6.0f; // @ge-range -35 25
    float32 StartDepth = 0.045f; // @ge-range 0 0.6
    float32 MaxDepth = 0.22f; // @ge-range 0 0.6
    float32 Accumulation = 2.0f; // @ge-range 0 20
    float32 MeltRate = 4.0f; // @ge-range 0 30
    float32 FlakeSize = 10.0f; // @ge-range 1 30
    float32 Glitter = 1.0f; // @ge-range 0 3
    float32 Frost = 0.92f; // @ge-range 0 1
    float32 Freeze = 1.0f; // @ge-range 0 1
    float32 FreezeSeconds = 24.0f; // @ge-range 1 600
    float32 Tracks = 0.065f; // @ge-range 0 0.16
};
}
