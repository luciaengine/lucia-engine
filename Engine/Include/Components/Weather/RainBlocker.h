#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{
/// A precipitation barrier. The entity transform scales and orients its local box.
struct RainBlocker
{
    float32 Width = 1.0f; // @ge-range 0 100000
    float32 Height = 1.0f; // @ge-range 0 100000
    float32 Depth = 1.0f; // @ge-range 0 100000
};
}
