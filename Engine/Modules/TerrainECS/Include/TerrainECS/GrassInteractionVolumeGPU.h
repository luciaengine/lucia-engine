#pragma once

#include "Rendering/Core/VegetationInteractionVolumeGPU.h"

#include <cstddef>

namespace GameEngine::TerrainECS
{

// Alias to the shared vegetation interaction capsule so TerrainGrass SSBOs and ForwardLightUBO
// mesh-foliage interaction lanes share one std140/std430 binary layout.
using GrassInteractionVolumeGPU = Rendering::VegetationInteractionVolumeGPU;
static_assert(sizeof(GrassInteractionVolumeGPU) == 48u);
static_assert(offsetof(GrassInteractionVolumeGPU, Radius) == 12u);
static_assert(offsetof(GrassInteractionVolumeGPU, Strength) == 28u);
static_assert(offsetof(GrassInteractionVolumeGPU, DirectionalWeight) == 44u);

} // namespace GameEngine::TerrainECS
