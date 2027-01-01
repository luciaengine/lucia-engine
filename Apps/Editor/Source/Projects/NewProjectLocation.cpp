#include "Projects/NewProjectLocation.h"

#include "Editor/Settings/SettingsStore.h"
#include "Logger/Logger.h"
#if defined(__EMSCRIPTEN__)
#include "Platform/WebPersistentStorage.h"
#endif
#include "Types/PathUtils.h"

#include <algorithm>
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

bool HasEditorDirectory(const std::filesystem::path& dir)
{
    std::error_code ec;
    return std::filesystem::is_directory(dir / ".Editor", ec);
}

bool HasAssetDatabaseFile(const std::filesystem::path& dir)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / "AssetDatabase.assetdb", ec);
}

bool HasScriptsProjectFile(const std::filesystem::path& dir)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / "GameEngine.Scripts.csproj", ec);
}

std::filesystem::path FindContainingLuciaProjectFromChain(const std::filesystem::path& start)
{
    std::filesystem::path cursor = start;
    while (!cursor.empty())
    {
#if defined(__EMSCRIPTEN__)
        // The persistent projects mount contains projects. Above it, /Assets
        // belongs to the editor and would make every new game look nested.
        if (cursor == Platform::Web::kProjectsMount)
            break;
#endif
        if (IsExistingLuciaProjectDirectory(cursor))
            return cursor;
        const std::filesystem::path next = cursor.parent_path();
        if (next == cursor)
            break;
        cursor = next;
    }
    return {};
}

std::filesystem::path FindContainingLuciaProject(const std::filesystem::path& folder)
{
    if (folder.empty())
        return {};
    const std::filesystem::path normalized = folder.lexically_normal();
    if (const std::filesystem::path hit = FindContainingLuciaProjectFromChain(normalized); !hit.empty())
        return hit;

    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(folder, ec);
    if (!ec && !canonical.empty() && canonical != normalized)
        return FindContainingLuciaProjectFromChain(canonical);
    return {};
}

std::string DescribeExistingFolderContents(const std::filesystem::path& target)
{
    std::error_code ec;
    if (std::filesystem::is_symlink(std::filesystem::symlink_status(target, ec)))
        return "Existing link";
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
    if (!std::filesystem::is_directory(folder, ec) || !FindContainingLuciaProject(folder).empty())
        return fallback;
    return folder;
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
    if (HasAssetsDirectory(dir))
        return true;
    if (HasEditorDirectory(dir))
        return true;
    if (HasAssetDatabaseFile(dir))
        return true;
    return HasScriptsProjectFile(dir);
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

bool ResolveNewGameDestination(const std::filesystem::path& projectRoot, std::string_view name,
                               std::filesystem::path& destination, std::string& error)
{
    namespace fs = std::filesystem;
    destination.clear();
    if (name.empty() || name.size() > 128 || name.front() == '.' || name.front() == ' ' || name.back() == '.'
        || name.back() == ' ' || name.find_first_of("/\\:\"<>|?*") != std::string_view::npos
        || std::any_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32; }))
    {
        error = "Use a project name without path separators, reserved characters or leading dots.";
        return false;
    }
    std::error_code ec;
    const auto root = fs::canonical(projectRoot, ec);
    if (ec || root == root.root_path() || !IsExistingLuciaProjectDirectory(root))
    {
        error = "Open a project before creating a sibling project.";
        return false;
    }
    const auto parent = root.parent_path();
    const auto conflict = InspectProjectDestinationConflict(parent, name);
    if (conflict.Kind != ProjectDestinationConflictKind::None)
    {
        error = conflict.SuggestedName.empty() ? "The destination is inside another project."
                                                : "That name is taken. Try " + conflict.SuggestedName + ".";
        return false;
    }
    const auto candidate = parent / PathFromUtf8(name);
    if (fs::symlink_status(candidate, ec).type() != fs::file_type::not_found)
    {
        error = "Choose a new project folder.";
        return false;
    }
    destination = candidate;
    return true;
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
    if (const std::filesystem::path containing = FindContainingLuciaProject(normalizedParent); !containing.empty())
    {
        conflict.Kind = ProjectDestinationConflictKind::InsideExistingProject;
        conflict.ExistingProjectRoot = containing;
        conflict.BadgeText = "Nested path";
        return conflict;
    }

    // 2. Check whether the target folder, file, or symlink (including broken symlinks) already exists.
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::symlink_status(target, ec)))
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
        else if (hasAssets)
            conflict.BadgeText = "Assets/";
        else if (HasEditorDirectory(target))
            conflict.BadgeText = ".Editor/";
        else if (HasAssetDatabaseFile(target))
            conflict.BadgeText = "AssetDatabase.assetdb";
        else
            conflict.BadgeText = "GameEngine.Scripts.csproj";
        return conflict;
    }

    conflict.Kind = ProjectDestinationConflictKind::ExistingFolder;
    conflict.BadgeText = DescribeExistingFolderContents(target);
    return conflict;
}

} // namespace GameEngine::Editor
