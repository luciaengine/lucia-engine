#pragma once

#include "ProcThreeTreeTypes.h"

#include <filesystem>
#include <string>

namespace GameEngine::ProcThreeTree
{

/// Writes a self-contained PBR glTF 2.0 binary (.glb) containing all non-empty
/// parts (wood, cut wood, foliage) with embedded PNG textures for Asset View preview.
/// Emits COLOR_0 only when the part carries genuine RGBA vertex colors (never wind/joint packing).
bool ExportGeneratedAssetToGlb(const GeneratedAsset& asset,
                               const std::filesystem::path& outputPath,
                               std::string* outError = nullptr);

} // namespace GameEngine::ProcThreeTree
