#pragma once

#include "Assets/MeshUVUnwrap.h"

namespace GameEngine::Foil
{

bool FoilUnwrapRawMesh(const UVUnwrapRawMeshInput& input, const UVUnwrapOptions& options, UVUnwrapRawOutput& output);

} // namespace GameEngine::Foil
