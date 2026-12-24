#pragma once

#include "GodotTypes.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine::GodotImport
{

struct GodotConvertProgress
{
    std::string Phase;
    size_t Completed = 0;
    size_t Total = 0;
};

using GodotProgressCallback = std::function<void(const GodotConvertProgress&)>;

/// Converts one or more Godot `.tscn` scenes from `project` into native Lucia `.scene`, `.material`,
/// converted/procedural mesh, and texture assets staged under `options.StageAssetsRoot / options.RelativeDestination`.
bool ConvertGodotScenes(const GodotProjectInfo& project,
                        const std::vector<std::filesystem::path>& scenePaths,
                        const GodotImportOptions& options,
                        GodotImportReport& outReport,
                        const GodotProgressCallback& onProgress = {});

} // namespace GameEngine::GodotImport
