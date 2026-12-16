#pragma once

#include "ECS/ECS.h"

#include <filesystem>
#include <functional>

namespace GameEngine
{
class UIElement;
namespace Editor
{
class EditorChangeNotifications;
class UndoRedoService;
} // namespace Editor

/// Overridable file dialogs and search folders for unit tests driving TerrainGrass recipe load/save.
struct GrassRecipeDialogs
{
    std::function<std::filesystem::path(const std::filesystem::path& initialDir)> SelectFile;
    std::function<std::filesystem::path(const std::filesystem::path& initialDir)> SaveFile;
    std::vector<std::filesystem::path> SearchDirs;
};

/// Adds a "Recipe" row below the TerrainGrass preset picker allowing users to load or save
/// reusable `.grass` recipe files in one undo step.
void AddTerrainGrassRecipeRow(UIElement* parent,
                              ECS::World* world,
                              ECS::EntityHandle terrain,
                              Editor::EditorChangeNotifications* notifications,
                              Editor::UndoRedoService* undo,
                              std::function<void()> requestRefresh,
                              GrassRecipeDialogs dialogs = {});

} // namespace GameEngine
