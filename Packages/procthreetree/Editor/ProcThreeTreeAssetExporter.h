#pragma once

#include "ProcThreeTreeTypes.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{

struct ExportOutputSummary
{
    bool Success = false;
    std::filesystem::path OutputDirectory;
    std::filesystem::path PrimaryAssetPath;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Message;
};

class ProcThreeTreeAssetExporter
{
public:
    static std::string SlugifyName(const std::string& name);

    /// Exports recipe JSON, OBJ/MTL (+PNG maps), PLY, STL, leaf transforms, or GLSL to Assets/TreeGen/<slug>/.
    static ExportOutputSummary ExportFormat(const std::filesystem::path& projectAssetsDir,
                                            const std::string& species,
                                            const std::string& recipeJson,
                                            const std::string& format);

    /// Bakes wood & foliage meshes (OBJ), PBR TGA maps, and recipe JSON into Assets/TreeGen/<slug>/.
    static ExportOutputSummary BakeToProjectAssets(const std::filesystem::path& projectAssetsDir,
                                                   const std::string& species,
                                                   const std::string& recipeJson);

    /// Bakes a procedural grass tile (ground + blades OBJ + PBR TGA maps) into Assets/TreeGen/grass_<preset>/.
    static ExportOutputSummary BakeGrassTile(const std::filesystem::path& projectAssetsDir,
                                             const std::string& preset,
                                             const std::string& configJson);

    /// Bakes a procedural hanging plant (foliage OBJ + PBR TGA maps) into Assets/TreeGen/hanging_<species>/.
    static ExportOutputSummary BakeHangingPlant(const std::filesystem::path& projectAssetsDir,
                                                const std::string& species,
                                                const std::string& configJson);

    /// Bakes a Matsynth procedural PBR material into Assets/PresetLibrary/Materials/<slug>/
    /// (or `customOutDir` when non-empty): writes albedo, normal, ORM, height TGAs plus a native
    /// Lucia `.material` binding all 5 StandardPBR slots (including heightMap for parallax).
    static ExportOutputSummary BakeMatsynthMaterial(const std::filesystem::path& projectAssetsDir,
                                                    const std::string& presetName,
                                                    uint32_t size = 512,
                                                    uint64_t seed = 1,
                                                    const std::filesystem::path& customOutDir = {});

    /// Directory holding temporary previews for Preset Library selection (never under project Assets/).
    static std::filesystem::path ResolvePreviewCacheDir();

    /// Evicts oldest cached preview GLBs until total cache size is at or below maxBytes.
    static void PrunePreviewCacheIfNeeded(uint64_t maxBytes = 256ull * 1024ull * 1024ull);

    /// Returns the cached preview GLB path for a species + variant pair.
    static std::filesystem::path ResolvePresetPreviewGlbPath(const std::string& species,
                                                             const std::string& variant);

    /// Persistent identifier for saved recipes and baked project assets.
    static std::string VegetationRecipeVariant(std::string_view recipe);

    /// Studio, drag previews and the Assets panel share a versioned cache entry.
    static std::string VegetationPreviewVariant(std::string_view recipe);

    /// Generates and caches a self-contained PBR GLB preview if not already present on disk.
    static bool EnsurePresetPreviewGlb(const std::string& species,
                                       const std::string& variant,
                                       const std::string& recipeJson,
                                       std::filesystem::path& outGlbPath,
                                       std::string* outError = nullptr);

    /// Cached 128x128 albedo thumbnail TGA path for a Matsynth preset + seed.
    static std::filesystem::path ResolveMatsynthThumbPath(const std::string& presetName, uint64_t seed = 1);

    /// Generates and caches a 128x128 albedo thumbnail TGA for a Matsynth preset.
    static bool EnsureMatsynthThumbnail(const std::string& presetName,
                                        uint64_t seed,
                                        std::filesystem::path& outThumbPath,
                                        std::string* outError = nullptr);

    /// Generates and caches a `.material` + textures under the preview cache for 3D Asset View preview.
    static bool EnsureMatsynthPreviewMaterial(const std::string& presetName,
                                              uint32_t size,
                                              uint64_t seed,
                                              std::filesystem::path& outMaterialPath,
                                              std::string* outError = nullptr);

    /// Returns existing sibling PBR texture maps (`_albedo`, `_normal`, `_orm`, `_height`) for a Matsynth material.
    static std::vector<std::filesystem::path> CollectMatsynthPreviewCompanionTextures(
        const std::filesystem::path& materialPath);

    /// Generates and caches a single PBR channel preview TGA ("albedo", "normal", "roughness", "ao", "height").
    static bool EnsureMatsynthChannelPreview(const std::string& presetName,
                                             uint32_t size,
                                             uint64_t seed,
                                             const std::string& channel,
                                             std::filesystem::path& outImagePath,
                                             std::string* outError = nullptr);

    /// Cached 80x80 extracted species thumbnail TGA path.
    static std::filesystem::path ResolveSpeciesThumbPath(int32_t catalogId);

    /// Extracts and caches an 80x80 tile from catalog_thumbs_<page>.png for Assets panel browsing.
    static bool EnsureSpeciesThumbnail(int32_t catalogId,
                                       std::filesystem::path& outThumbPath,
                                       std::string* outError = nullptr);
};

} // namespace GameEngine::ProcThreeTreeEditor
