#pragma once

#include "Assets/ModelAsset.h"
#include "LevelDesign/PolyMesh.h"
#include "Types/Types.h"

#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::LevelDesign
{

struct LevelMeshConversionOptions
{
    std::string BaseName = "LevelMesh";
    bool IncludeColor0 = true;
    bool IncludeUv1 = true;
};

/// Converts a single BuiltLevelMesh into a GameEngine::Mesh suitable for MeshGPURegistry
/// upload or asset serialization.
GameEngine::Mesh ConvertBuiltLevelMeshToEngineMesh(const BuiltLevelMesh& built,
                                                   std::string_view name = "LevelMesh",
                                                   uint32 materialIndex = 0,
                                                   bool includeColor0 = true,
                                                   bool includeUv1 = true);

/// Splits a BuiltLevelMesh by TriangleMaterialSlots into compact per-material GameEngine::Mesh
/// instances sorted by ascending material slot id.
std::vector<GameEngine::Mesh> SplitBuiltLevelMeshByMaterial(
    const BuiltLevelMesh& built, const LevelMeshConversionOptions& options = {});

} // namespace GameEngine::LevelDesign
