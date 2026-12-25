#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace GameEngine {

struct PresetCategoryInfo
{
    std::string Id;
    std::string Label;
    std::string IconClass;
    std::vector<std::filesystem::path> Files;
};

// All CSS icon classes assigned by preset classification (for clearing recycled UI rows/cells).
std::span<const char* const> AllPresetIconClasses();

// Returns the CSS icon class for a preset file or a virtual "preset://<categoryId>" path,
// or an empty string if the path is not a preset asset.
std::string PresetIconClassForPath(const std::filesystem::path& path);

// Classifies a real or virtual preset path into its category ID, display label, and icon class.
// Returns false if the path does not match any known preset type or "*preset*" extension.
bool TryClassifyPresetPath(const std::filesystem::path& path,
                           std::string& outCategoryId,
                           std::string& outLabel,
                           std::string& outIconClass);

// Recursively scans assetsRoot for preset files (skipping dot-prefixed directories such as
// .Editor and .Cache). Returns known categories in canonical order followed by auto-discovered
// custom "*preset*" categories sorted alphabetically by label. Empty categories are omitted.
std::vector<PresetCategoryInfo> DiscoverPresetCategories(const std::filesystem::path& assetsRoot);

} // namespace GameEngine
