#pragma once

#include "Assets/ModelAsset.h"
#include "Types/Types.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{

struct UsdImportOptions
{
    bool ApplyUpAxisConversion = true; // Convert stage upAxis = "Z" into Lucia +Y up
};

/// Imports OpenUSD meshes from memory (.usda built-in ASCII parser; .usdc/.usdz require -DGE_WITH_USD=ON).
bool LoadUsdFromMemory(std::span<const uint8> bytes,
                       std::string_view virtualPath,
                       std::vector<Mesh>& outMeshes,
                       std::string* outError = nullptr,
                       const UsdImportOptions& options = {});

} // namespace GameEngine
