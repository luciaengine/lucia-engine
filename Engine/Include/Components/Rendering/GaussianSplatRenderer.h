#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{

/// Renders a 3D Gaussian Splatting cloud (.ply or .sog) through the active GaussianSplatting render pass.
struct GaussianSplatRenderer
{
    char AssetPath[256]{};
    bool Visible = true;
    float32 OpacityScale = 1.0f;
    float32 NearZ = 0.1f;
    uint32 MaxShDegree = 3u;
};

} // namespace GameEngine::Components
