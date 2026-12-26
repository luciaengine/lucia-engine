#pragma once

#include "ProcgenCitiesTypes.h"

#include <filesystem>

namespace GameEngine::ProcgenCities
{
bool WriteFacadeAtlas(const std::filesystem::path& path);
inline constexpr std::array kRoadSurfaceNames{
    "Asphalt", "Race asphalt", "Weathered asphalt", "Concrete", "Brick paving", "Gravel", "Packed dirt"
};
static_assert(kRoadSurfaceNames.size() == static_cast<std::size_t>(RoadSurface::Count));
bool WriteRoadSurface(const std::filesystem::path& path, RoadSurface surface, float wear, std::uint32_t seed);
}
