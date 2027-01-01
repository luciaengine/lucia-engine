#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::Editor
{

// Editor preferences key: the parent folder the last project was created or imported in. Distinct from
// lastProjectPath, which is the opened project's own folder.
inline constexpr const char* kNewProjectLocationPrefKey = "newProjectLocation";

enum class ProjectDestinationConflictKind
{
    None,
    InsideExistingProject,
    ExistingProject,
    ExistingFolder
};

struct ProjectDestinationConflict
{
    ProjectDestinationConflictKind Kind = ProjectDestinationConflictKind::None;
    std::filesystem::path TargetPath;
    std::filesystem::path ExistingProjectRoot;
    std::string SuggestedName;
    std::string BadgeText;
};

// The folder the project picker's Location field opens at: the parent folder of the last project
// created or imported, while that folder exists; `fallback` otherwise.
std::filesystem::path LoadNewProjectLocation(const std::filesystem::path& fallback);

// Remembers `parent` as the folder the next new project starts in.
void SaveNewProjectLocation(const std::filesystem::path& parent);

// True when `dir` is an existing directory containing `game.config` (regular file) or `Assets/` (directory).
bool IsExistingLuciaProjectDirectory(const std::filesystem::path& dir);

// Returns the first unused sibling folder name under `parent` starting from `baseName` ("<base> 2", ...).
std::string SuggestUniqueProjectName(const std::filesystem::path& parent, std::string_view baseName);

// Resolves a single portable name next to the active project. Never reuses an existing folder.
bool ResolveNewGameDestination(const std::filesystem::path& projectRoot, std::string_view name,
                               std::filesystem::path& destination, std::string& error);

// Checks whether creating or importing a project named `projectName` under `parent` would nest inside or
// collide with an existing project, folder, or file.
ProjectDestinationConflict InspectProjectDestinationConflict(
    const std::filesystem::path& parent, std::string_view projectName);

} // namespace GameEngine::Editor
