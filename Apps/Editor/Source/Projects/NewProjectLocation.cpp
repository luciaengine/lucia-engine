#include "Projects/NewProjectLocation.h"

#include "Editor/Settings/SettingsStore.h"
#include "Logger/Logger.h"

#include <cstddef>
#include <string>
#include <system_error>

namespace GameEngine::Editor
{
namespace
{

bool HasGameConfig(const std::filesystem::path& dir)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / "game.config", ec);
}

bool HasAssetsDirectory(const std::filesystem::path& dir)
{
    std::error_code ec;
    return std::filesystem::is_directory(dir / "Assets", ec);
}

std::string DescribeExistingFolderContents(const std::filesystem::path& target)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(target, ec))
        return "Existing file";

    std::size_t count = 0;
    for (std::filesystem::directory_iterator it(target, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::directory_iterator();
         it.increment(ec))
    {
        ++count;
    }

    if (count == 0)
        return "Empty folder";
    if (count == 1)
        return "1 item";
    return std::to_string(count) + " items";
}

} // namespace

std::filesystem::path LoadNewProjectLocation(const std::filesystem::path& fallback)
{
    SettingsStore prefs = OpenEditorPreferences();
    std::string err;
    (void)prefs.Load(&err);
    std::string location;
    if (!prefs.TryGetString(kNewProjectLocationPrefKey, location) || location.empty())
        return fallback;
    const std::filesystem::path folder(location);
    std::error_code ec;
    return std::filesystem::is_directory(folder, ec) ? folder : fallback;
}

void SaveNewProjectLocation(const std::filesystem::path& parent)
{
    SettingsStore prefs = OpenEditorPreferences();
    std::string err;
    (void)prefs.Load(&err);
    prefs.SetString(kNewProjectLocationPrefKey, parent.generic_string());
    if (!prefs.Save(&err))
        Logger::Log::Warning("Project picker: could not remember the new project location: {}", err);
}

bool IsExistingLuciaProjectDirectory(const std::filesystem::path& dir)
{
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec))
        return false;
    if (HasGameConfig(dir))
        return true;
    if (std::filesystem::is_directory(dir / "Assets" / "Scenes", ec))
        return true;
    return HasAssetsDirectory(dir);
}

std::string SuggestUniqueProjectName(const std::filesystem::path& parent, std::string_view baseName)
{
    const std::string stem = baseName.empty() ? std::string("My Project") : std::string(baseName);
    if (parent.empty())
        return stem;
    std::error_code ec;
    std::string candidate = stem;
    for (int i = 2; std::filesystem::exists(parent / candidate, ec); ++i)
        candidate = stem + " " + std::to_string(i);
    return candidate;
}

ProjectDestinationConflict InspectProjectDestinationConflict(
    const std::filesystem::path& parent, std::string_view projectName)
{
    ProjectDestinationConflict conflict;
    if (parent.empty() || projectName.empty())
        return conflict;

    const std::filesystem::path normalizedParent = parent.lexically_normal();
    const std::filesystem::path target = (normalizedParent / projectName).lexically_normal();
    conflict.TargetPath = target;

    // 1. Check whether the chosen parent folder is itself a Lucia project or nested inside one.
    std::filesystem::path cursor = normalizedParent;
    while (!cursor.empty())
    {
        if (IsExistingLuciaProjectDirectory(cursor))
        {
            conflict.Kind = ProjectDestinationConflictKind::InsideExistingProject;
            conflict.ExistingProjectRoot = cursor;
            conflict.BadgeText = "Nested path";
            return conflict;
        }
        const std::filesystem::path next = cursor.parent_path();
        if (next == cursor)
            break;
        cursor = next;
    }

    // 2. Check whether the target folder or file already exists at the destination.
    std::error_code ec;
    if (!std::filesystem::exists(target, ec))
    {
        conflict.TargetPath.clear();
        return conflict;
    }

    conflict.SuggestedName = SuggestUniqueProjectName(normalizedParent, projectName);
    if (IsExistingLuciaProjectDirectory(target))
    {
        conflict.Kind = ProjectDestinationConflictKind::ExistingProject;
        conflict.ExistingProjectRoot = target;
        const bool hasConfig = HasGameConfig(target);
        const bool hasAssets = HasAssetsDirectory(target);
        if (hasConfig && hasAssets)
            conflict.BadgeText = "Assets/ & game.config";
        else if (hasConfig)
            conflict.BadgeText = "game.config";
        else
            conflict.BadgeText = "Assets/";
        return conflict;
    }

    conflict.Kind = ProjectDestinationConflictKind::ExistingFolder;
    conflict.BadgeText = DescribeExistingFolderContents(target);
    return conflict;
}

} // namespace GameEngine::Editor
