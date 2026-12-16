#pragma once

// Data-driven .grass recipe parser, loader, and serializer for TerrainGrass components.
// Adapted in part from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).

#include "Components/Terrain/TerrainGrass.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::TerrainGrass
{

/// Descriptive metadata carried alongside a .grass procedural grass recipe.
struct GrassRecipeMetadata
{
    std::string Name;
    std::string Description;
    std::string BasePreset;
};

/// Directory entry returned when scanning a folder for .grass recipe files.
struct GrassRecipeInfo
{
    std::string Name;
    std::filesystem::path Path;
};

/// Parses a .grass recipe (JSON or Solstice-style `key = value` text) into `outGrass`,
/// clamping all fields via ClampFields and reconciling TerrainGrassPreset.
bool ParseTerrainGrassRecipe(std::string_view text,
                             Components::TerrainGrass& outGrass,
                             GrassRecipeMetadata* outMeta = nullptr,
                             std::string* outError = nullptr);

/// Loads and parses a .grass recipe file from disk.
bool LoadTerrainGrassRecipeFile(const std::filesystem::path& path,
                                Components::TerrainGrass& outGrass,
                                GrassRecipeMetadata* outMeta = nullptr,
                                std::string* outError = nullptr);

/// Serializes `grass` and optional metadata into canonical JSON .grass recipe text.
std::string SerializeTerrainGrassRecipe(const Components::TerrainGrass& grass,
                                        const GrassRecipeMetadata& meta = {});

/// Lists .grass recipe files in `directory` sorted ascending by recipe Name.
std::vector<GrassRecipeInfo> ListTerrainGrassRecipes(const std::filesystem::path& directory);

} // namespace GameEngine::TerrainGrass
