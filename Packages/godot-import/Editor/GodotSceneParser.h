#pragma once

#include "GodotTypes.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::GodotImport
{

/// Parses a Godot text scene (`.tscn`) from text.
bool ParseGodotSceneText(std::string_view text, const std::filesystem::path& sourcePath,
                         GodotSceneDocument& outDoc, std::string* outError = nullptr);

/// Reads and parses a Godot text scene (`.tscn`) file from disk.
bool ParseGodotSceneFile(const std::filesystem::path& path,
                         GodotSceneDocument& outDoc, std::string* outError = nullptr);

/// Parses a Godot text resource (`.tres`) from text.
bool ParseGodotResourceText(std::string_view text, const std::filesystem::path& sourcePath,
                            GodotResourceDocument& outDoc, std::string* outError = nullptr);

/// Reads and parses a Godot text resource (`.tres`) file from disk.
bool ParseGodotResourceFile(const std::filesystem::path& path,
                            GodotResourceDocument& outDoc, std::string* outError = nullptr);

} // namespace GameEngine::GodotImport
