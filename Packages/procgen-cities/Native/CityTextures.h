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
    Road = 0,     // Cobblestone / pavers
    Building,     // Running-bond residential brick
    Commercial,   // Architectural concrete/stone cladding
    Roof,         // Weathered slate/shingle roof tiles
    Sidewalk,     // Concrete paving slabs
    Grass,        // Natural meadow turf
    Stone,        // MossyStone
    Bark,         // WoodPlanks / bark
    Foliage,      // Dappled leaf canopy
    Leaves        // Fallen autumn leaf litter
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
    PbrTextureSetPaths Commercial;
    PbrTextureSetPaths Roof;
    PbrTextureSetPaths Sidewalk;
    PbrTextureSetPaths Grass;
    PbrTextureSetPaths Stone;
    PbrTextureSetPaths Bark;
    PbrTextureSetPaths Foliage;
    PbrTextureSetPaths Leaves;
    std::vector<std::filesystem::path> WrittenFiles;
};

bool WriteFacadeAtlas(const std::filesystem::path& path);
inline constexpr std::array kRoadSurfaceNames{
    "Asphalt", "Race asphalt", "Weathered asphalt", "Concrete", "Brick paving", "Gravel", "Packed dirt"
};
static_assert(kRoadSurfaceNames.size() == static_cast<std::size_t>(RoadSurface::Count));
bool WriteRoadSurface(const std::filesystem::path& path, RoadSurface surface, float wear, std::uint32_t seed);

// Generates seamless PBR albedo, normal, and roughness PNG maps via Engine/Modules/ProceduralMaterial.
// Skips writing any file that already exists on disk unless forceRegenerate is true.
bool WriteProceduralPbrMaps(const std::filesystem::path& outputDir,
                            std::string_view baseName,
                            CityPbrPreset preset,
                            std::uint32_t size,
                            std::uint32_t seed,
                            PbrTextureSetPaths& outPaths,
                            std::vector<std::filesystem::path>& outWrittenFiles,
                            bool forceRegenerate = false);

// Generates or reuses cached default city PBR texture sets.
bool WriteCityDefaultTextures(const std::filesystem::path& defaultsDir,
                              std::uint32_t size,
                              std::uint32_t seed,
                              CityDefaultTextureSets& outSets,
                              bool forceRegenerate = false);

} // namespace GameEngine::ProcgenCities
