#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>

namespace GameEngine::PlaytestFiles
{
/// Validates the exact bytes that are hashed, before executing any game input.
/// An empty error string means the plan can run in the requested mode.
std::string Load(const std::filesystem::path& path, bool headless, nlohmann::json& plan, std::string& digest);
std::string Digest(std::string_view bytes);

/// Never replace another run's evidence or a designer's existing test.
bool WriteNew(const std::filesystem::path& path, std::string_view bytes);
} // namespace GameEngine::PlaytestFiles
