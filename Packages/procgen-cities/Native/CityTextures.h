#pragma once

#include "ProcgenCitiesTypes.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

namespace GameEngine::ProcgenCities
{

enum class CityPbrPreset : std::uint8_t
{
    Road = 0,     // Cobblestone
    Building,     // BrickWall
    Stone,        // MossyStone
    Bark          // WoodPlanks
};

struct PbrTextureSetPaths
{
    std::filesystem::path AlbedoPath;
    std::filesystem::path NormalPath;
    std::filesystem::path RoughnessPath;
};

struct CityDefaultTextureSets
{
    PbrTextureSetPaths Road;
    PbrTextureSetPaths Building;
    PbrTextureSetPaths Stone;
    PbrTextureSetPaths Bark;
    std::vector<std::filesystem::path> WrittenFiles;
};

bool WriteFacadeAtlas(const std::filesystem::path& path);
inline constexpr std::array kRoadSurfaceNames{
    "Asphalt", "Race asphalt", "Weathered asphalt", "Concrete", "Brick paving", "Gravel", "Packed dirt"
};
static_assert(kRoadSurfaceNames.size() == static_cast<std::size_t>(RoadSurface::Count));
bool WriteRoadSurface(const std::filesystem::path& path, RoadSurface surface, float wear, std::uint32_t seed);

// Generates seamless PBR albedo, normal, and roughness PNG maps via Engine/Modules/ProceduralMaterial.
// Skips writing any file that already exists on disk.
bool WriteProceduralPbrMaps(const std::filesystem::path& outputDir,
                            std::string_view baseName,
                            CityPbrPreset preset,
                            std::uint32_t size,
                            std::uint32_t seed,
                            PbrTextureSetPaths& outPaths,
                            std::vector<std::filesystem::path>& outWrittenFiles);

// Generates or reuses cached default city PBR texture sets (road, building, stone, bark).
bool WriteCityDefaultTextures(const std::filesystem::path& defaultsDir,
                              std::uint32_t size,
                              std::uint32_t seed,
                              CityDefaultTextureSets& outSets);

} // namespace GameEngine::ProcgenCities
