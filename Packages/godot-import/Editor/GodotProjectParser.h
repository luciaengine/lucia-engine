#pragma once

#include "GodotTypes.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::GodotImport
{

/// Walks up from `inputPath` (file or directory) to locate the directory containing `project.godot`.
/// Returns `inputPath` (or its parent directory for a file) when no `project.godot` is found.
std::filesystem::path FindGodotProjectRoot(const std::filesystem::path& inputPath);

/// Parses `project.godot` (if present), enumerates `.tscn` scenes, and indexes `uid://` mappings.
bool ParseGodotProject(const std::filesystem::path& inputPath, GodotProjectInfo& outInfo, std::string* outError = nullptr);

/// Resolves a `res://...` or `uid://...` path against `project`. Returns empty path on failure
/// or if the path escapes `project.ProjectRoot`.
std::filesystem::path ResolveGodotResourcePath(const GodotProjectInfo& project, std::string_view resourcePath);

/// Converts a filesystem path inside `project.ProjectRoot` to its `res://...` string.
std::string MakeGodotResPath(const GodotProjectInfo& project, const std::filesystem::path& filePath);

} // namespace GameEngine::GodotImport
