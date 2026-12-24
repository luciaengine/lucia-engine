#pragma once

#include "GodotTypes.h"
#include "Types/FlatMap.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::GodotImport
{

struct GodotMaterialEmitContext
{
    const GodotProjectInfo* Project = nullptr;
    std::filesystem::path StageAssetsRoot;
    std::string RelativeDestination; // e.g. "GodotImport/MyProj"
    FlatMap<std::string, std::string> CopiedTextures; // src canonical path -> project-assets-relative path
    FlatMap<std::string, std::string> PackedMrTextures; // cache key -> project-assets-relative path
    FlatMap<std::string, std::string> EmittedMaterials; // cache key -> project-assets-relative path
    GodotImportReport* Report = nullptr;
};

/// Resolves a Godot material (StandardMaterial3D / ORMMaterial3D) from properties, sub-resources, or
/// external `.tres` file, stages referenced textures, and writes a native Lucia schemaVersion 3 `.material`.
/// Returns the project-assets-relative path (e.g. "GodotImport/Demo/Materials/wood.material"), or empty on skip.
std::string EmitGodotMaterial(std::string_view typeName,
                              const GodotPropertyMap& props,
                              const std::vector<GodotExtResource>& extResources,
                              const std::vector<GodotSubResource>& subResources,
                              std::string_view nameHint,
                              GodotMaterialEmitContext& ctx);

/// Resolves and copies a single texture file into `<StageAssetsRoot>/<RelativeDestination>/Textures/`.
/// Returns the project-assets-relative path, or empty if missing.
std::string StageGodotTexture(const std::filesystem::path& sourcePath, GodotMaterialEmitContext& ctx);

} // namespace GameEngine::GodotImport
