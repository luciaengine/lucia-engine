#pragma once

#include <filesystem>

namespace GameEngine::ProcgenCities
{
bool WriteFacadeAtlas(const std::filesystem::path& path);
bool WriteRoadSurface(const std::filesystem::path& path);
}
