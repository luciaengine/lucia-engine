// The project picker's Location field opens at the parent folder of the last project created,
// not at the opened project's own folder, and at the fallback when that folder is gone.

#include <gtest/gtest.h>

#include "Editor/Settings/SettingsStore.h"
#include "Projects/NewProjectLocation.h"
#include "ScopedEditorUserDataRoot.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using GameEngine::Editor::InspectProjectDestinationConflict;
using GameEngine::Editor::IsExistingLuciaProjectDirectory;
using GameEngine::Editor::LoadNewProjectLocation;
using GameEngine::Editor::ProjectDestinationConflictKind;
using GameEngine::Editor::SaveNewProjectLocation;
using GameEngine::Editor::SuggestUniqueProjectName;

TEST(NewProjectLocation, OpensAtTheLastParentFolderAndFallsBackWhenItIsGone)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("ge_new_project_location_" + std::to_string(stamp));
    fs::create_directories(root / "user");
    fs::create_directories(root / "Games" / "Pong");
    const ScopedEditorUserDataRoot userDataRoot(root / "user");
    const fs::path fallback = root / "home";

    {
        // The opened project's own path is not where the next project is created.
        GameEngine::Editor::SettingsStore prefs = GameEngine::Editor::OpenEditorPreferences();
        (void)prefs.Load();
        prefs.SetString("lastProjectPath", (root / "Games" / "Pong").string());
        ASSERT_TRUE(prefs.Save());
    }
    EXPECT_EQ(LoadNewProjectLocation(fallback), fallback) << "the first run opens at the fallback";

    SaveNewProjectLocation(root / "Games");
    EXPECT_EQ(LoadNewProjectLocation(fallback), root / "Games");

    std::error_code ec;
    fs::remove_all(root / "Games", ec);
    EXPECT_EQ(LoadNewProjectLocation(fallback), fallback);

    fs::remove_all(root, ec);
}

TEST(NewProjectLocation, DetectsDestinationConflictsAndSuggestsUniqueNames)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("ge_project_conflict_" + std::to_string(stamp));
    fs::create_directories(root / "Projects");

    // 1. Clean destination.
    {
        const auto conflict = InspectProjectDestinationConflict(root / "Projects", "Fresh Game");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::None);
        EXPECT_TRUE(conflict.SuggestedName.empty());
    }

    // 2. Existing Lucia project with both game.config and Assets/.
    const fs::path existingProject = root / "Projects" / "RTS Demo";
    fs::create_directories(existingProject / "Assets" / "Scenes");
    {
        std::ofstream(existingProject / "game.config") << "{}";
    }
    EXPECT_TRUE(IsExistingLuciaProjectDirectory(existingProject));
    {
        const auto conflict = InspectProjectDestinationConflict(root / "Projects", "RTS Demo");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::ExistingProject);
        EXPECT_EQ(conflict.ExistingProjectRoot, existingProject);
        EXPECT_EQ(conflict.SuggestedName, "RTS Demo 2");
        EXPECT_EQ(conflict.BadgeText, "Assets/ & game.config");
    }

    // 3. Parent is inside an existing project (both root itself and nested Assets/Sub).
    {
        const auto conflict = InspectProjectDestinationConflict(existingProject, "Nested");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::InsideExistingProject);
        EXPECT_EQ(conflict.ExistingProjectRoot, existingProject);
        EXPECT_EQ(conflict.BadgeText, "Nested path");
    }
    const fs::path nestedParent = existingProject / "Assets" / "Sub";
    fs::create_directories(nestedParent);
    {
        const auto conflict = InspectProjectDestinationConflict(nestedParent, "Deep Nested");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::InsideExistingProject);
        EXPECT_EQ(conflict.ExistingProjectRoot, existingProject);
        EXPECT_EQ(conflict.BadgeText, "Nested path");
    }

    // 4. Existing non-project folder with files, skipping occupied "<name> 2".
    const fs::path existingFolder = root / "Projects" / "Arena";
    fs::create_directories(existingFolder);
    fs::create_directories(root / "Projects" / "Arena 2");
    {
        std::ofstream(existingFolder / "notes.txt") << "hello";
        std::ofstream(existingFolder / "todo.txt") << "world";
    }
    EXPECT_FALSE(IsExistingLuciaProjectDirectory(existingFolder));
    EXPECT_EQ(SuggestUniqueProjectName(root / "Projects", "Arena"), "Arena 3");
    {
        const auto conflict = InspectProjectDestinationConflict(root / "Projects", "Arena");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::ExistingFolder);
        EXPECT_EQ(conflict.SuggestedName, "Arena 3");
        EXPECT_EQ(conflict.BadgeText, "2 items");
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(NewProjectLocation, HardensProjectMarkersSavedLocationAndSymlinks)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("ge_project_safety_" + std::to_string(stamp));
    fs::create_directories(root / "user");
    const ScopedEditorUserDataRoot userDataRoot(root / "user");
    const fs::path fallback = root / "fallback";

    // Project markers beyond game.config and Assets/.
    const fs::path editorOnly = root / "EditorOnlyProject";
    fs::create_directories(editorOnly / ".Editor");
    EXPECT_TRUE(IsExistingLuciaProjectDirectory(editorOnly));
    {
        const auto conflict = InspectProjectDestinationConflict(root, "EditorOnlyProject");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::ExistingProject);
        EXPECT_EQ(conflict.BadgeText, ".Editor/");
    }

    const fs::path dbOnly = root / "DbOnlyProject";
    fs::create_directories(dbOnly);
    std::ofstream(dbOnly / "AssetDatabase.assetdb") << "db";
    EXPECT_TRUE(IsExistingLuciaProjectDirectory(dbOnly));
    {
        const auto conflict = InspectProjectDestinationConflict(root, "DbOnlyProject");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::ExistingProject);
        EXPECT_EQ(conflict.BadgeText, "AssetDatabase.assetdb");
    }

    const fs::path csprojOnly = root / "CsprojOnlyProject";
    fs::create_directories(csprojOnly);
    std::ofstream(csprojOnly / "GameEngine.Scripts.csproj") << "<Project/>";
    EXPECT_TRUE(IsExistingLuciaProjectDirectory(csprojOnly));
    {
        const auto conflict = InspectProjectDestinationConflict(root, "CsprojOnlyProject");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::ExistingProject);
        EXPECT_EQ(conflict.BadgeText, "GameEngine.Scripts.csproj");
    }

    // LoadNewProjectLocation refuses a saved path at or inside an existing project.
    const fs::path nested = editorOnly / "Sub";
    fs::create_directories(nested);
    SaveNewProjectLocation(editorOnly);
    EXPECT_EQ(LoadNewProjectLocation(fallback), fallback);
    SaveNewProjectLocation(nested);
    EXPECT_EQ(LoadNewProjectLocation(fallback), fallback);

#if !defined(_WIN32)
    // Symlink pointing into an existing project is caught as InsideExistingProject.
    const fs::path linkIntoProject = root / "LinkToNested";
    std::error_code symEc;
    fs::create_directory_symlink(nested, linkIntoProject, symEc);
    ASSERT_FALSE(symEc);
    {
        const auto conflict = InspectProjectDestinationConflict(linkIntoProject, "Sneaky");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::InsideExistingProject);
    }

    // Broken symlink at destination is treated as an existing conflict.
    const fs::path brokenLink = root / "BrokenTarget";
    fs::create_symlink(root / "does_not_exist", brokenLink, symEc);
    ASSERT_FALSE(symEc);
    {
        const auto conflict = InspectProjectDestinationConflict(root, "BrokenTarget");
        EXPECT_EQ(conflict.Kind, ProjectDestinationConflictKind::ExistingFolder);
        EXPECT_EQ(conflict.BadgeText, "Existing link");
    }
#endif

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(NewProjectLocation, CreatorGamesAreNewSiblingsAndRejectStaleDestinations)
{
    using GameEngine::Editor::ResolveNewGameDestination;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto parent = fs::temp_directory_path() / ("creator_games_" + std::to_string(stamp));
    const auto root = parent / "Open";
    fs::create_directories(root / "Assets");
    fs::create_directories(parent / "Already empty");
    fs::path destination;
    std::string error;
    ASSERT_TRUE(ResolveNewGameDestination(root, "Lantern Point", destination, error)) << error;
    EXPECT_EQ(destination, fs::canonical(parent) / "Lantern Point");
    for (const char* name : {"Already empty", "Open", "../Escape", ".hidden", "a/b", "sub\\dir", "D:game", " game", "game."})
    {
        EXPECT_FALSE(ResolveNewGameDestination(root, name, destination, error)) << name;
        EXPECT_TRUE(destination.empty());
    }
    std::error_code ec;
    fs::create_directory_symlink(parent / "missing", parent / "link", ec);
    if (!ec)
        EXPECT_FALSE(ResolveNewGameDestination(root, "link", destination, error));
    fs::remove_all(parent, ec);
}
