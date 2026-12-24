#pragma once

#include "Rendering/Materials/MaterialDocument.h"

namespace GameEngine::ProcThreeTree
{

/// Builds the canonical runtime MaterialDocument shape for ProcThreeTree wood/rock surfaces.
/// Shared by ProcThreeTreeService::BuildVariant and MaterialVariantCook so Web/WGSL pre-cooked
/// variants hash to the exact same intern identity as runtime materials.
MaterialDocument MakeWoodRuntimeMaterialShape();

/// Builds the canonical runtime MaterialDocument shape for ProcThreeTree foliage surfaces.
/// Shared by ProcThreeTreeService::BuildVariant and MaterialVariantCook so Web/WGSL pre-cooked
/// variants hash to the exact same intern identity as runtime materials.
MaterialDocument MakeFoliageRuntimeMaterialShape();

} // namespace GameEngine::ProcThreeTree
