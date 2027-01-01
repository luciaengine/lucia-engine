#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace GameEngine::Editor
{
/// Match authored inputs, including a change to an entire source folder.
bool ProjectBackupPath(const std::filesystem::path& relative);

/// Compare saved bytes against a verified revision. Empty revision lists all source paths.
/// Call on the same worker as the backup under its project lock.
nlohmann::json InspectProjectFiles(const std::filesystem::path& project, const std::string& revision, std::string& error);
bool ExportProjectRevision(const std::filesystem::path& project, const std::string& revision,
                           const std::filesystem::path& emptyDirectory, std::string& error);

/// A version of the saved project, independent of Play history. Call on the
/// project I/O channel. Recovery writes a new sibling, never the active game.
nlohmann::json RunProjectRevision(const std::filesystem::path& projectRoot, std::string_view method,
                                  const nlohmann::json& request, std::string& error);
} // namespace GameEngine::Editor
