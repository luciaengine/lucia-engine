#pragma once

#include "GroundsJsTypes.h"

#include <cstddef>
#include <string_view>

namespace GameEngine::GroundsJs
{

std::size_t GetGroundSurfaceCount();
const GroundSurfaceDescriptor& GetGroundSurface(std::size_t index);
const GroundSurfaceDescriptor& GetGroundSurfaceById(GroundSurfaceId id);
const GroundSurfaceDescriptor* FindGroundSurfaceByName(std::string_view name);

SoilParameters GetSoilParameters(ReactiveMaterial material);

/// Procedural surface height swell in meters (matches GroundsJS static layer relief).
float EvaluateStaticSurfaceSwell(GroundSurfaceId id, float x, float z, uint32_t seed);

} // namespace GameEngine::GroundsJs
