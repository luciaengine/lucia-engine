#pragma once

#include "Assets/ModelAsset.h"
#include "Mathematics/Matrix3x3.h"

namespace GameEngine::Engine
{
const GUID& SnowCoverMaterial();

// Extract exposed ledges in the world-up frame, retaining the host's local coordinates.
Mesh BuildSnowCover(const Mesh& source, const Mathematics::Matrix3x3& basis, bool foliage);
}
