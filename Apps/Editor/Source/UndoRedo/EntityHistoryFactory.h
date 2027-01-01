#pragma once

#include "Editor/Registries/EditorSceneCommands.h"
#include "UndoRedo/DuplicateEntitiesCommand.h"

namespace GameEngine::Editor
{

// Package tools use the same handle preservation and runtime resource ownership
// as hierarchy edits, without linking the editor executable into a package.
inline std::unique_ptr<IEditorCommand> MakeEntityHistory(
    EditorSceneCommands::EntityChange change, std::string label, ECS::World* world,
    EditorChangeNotifications* notifications, std::vector<ECS::EntityHandle> entities)
{
    if (change == EditorSceneCommands::EntityChange::Created)
        return std::make_unique<DuplicateEntitiesCommand>(
            std::move(label), NewEntitiesKind::Created, world, notifications, std::move(entities), nullptr, nullptr);
    return std::make_unique<DeleteEntitiesCommand>(std::move(label), world, notifications, std::move(entities));
}

} // namespace GameEngine::Editor
