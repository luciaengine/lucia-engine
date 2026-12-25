#pragma once

#include "ProcThreeTreeTypes.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{

struct ExportOutputSummary
{
    bool Success = false;
    std::filesystem::path OutputDirectory;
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

    /// Bakes wood & foliage meshes (OBJ), PBR PNG maps, and native Lucia .material files into Assets/TreeGen/<slug>/.
    static ExportOutputSummary BakeToProjectAssets(const std::filesystem::path& projectAssetsDir,
                                                   const std::string& species,
                                                   const std::string& recipeJson);

    /// Bakes a procedural grass tile (ground + blades OBJ + PBR PNG maps) into Assets/TreeGen/grass_<preset>/.
    static ExportOutputSummary BakeGrassTile(const std::filesystem::path& projectAssetsDir,
                                             const std::string& preset,
                                             const std::string& configJson);

    /// Bakes a procedural hanging plant (foliage OBJ + PBR PNG maps) into Assets/TreeGen/hanging_<species>/.
    static ExportOutputSummary BakeHangingPlant(const std::filesystem::path& projectAssetsDir,
                                                const std::string& species,
                                                const std::string& configJson);

    /// Directory holding temporary GLB previews for Library preset selection (never under project Assets/).
    static std::filesystem::path ResolvePreviewCacheDir();

    /// Evicts oldest cached preview GLBs until total cache size is at or below maxBytes.
    static void PrunePreviewCacheIfNeeded(uint64_t maxBytes = 256ull * 1024ull * 1024ull);

    /// Returns the cached preview GLB path for a species + variant pair.
    static std::filesystem::path ResolvePresetPreviewGlbPath(const std::string& species,
                                                             const std::string& variant);

    /// Generates and caches a self-contained PBR GLB preview if not already present on disk.
    static bool EnsurePresetPreviewGlb(const std::string& species,
                                       const std::string& variant,
                                       const std::string& recipeJson,
                                       std::filesystem::path& outGlbPath,
                                       std::string* outError = nullptr);
};

} // namespace GameEngine::ProcThreeTreeEditor
