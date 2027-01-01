#pragma once

#include "ECS/Entity.h"

namespace GameEngine::ECS
{
class World;
}
namespace GameEngine::Editor
{
class EditorChangeNotifications;
class UndoRedoService;
}

namespace GameEngine::ProcThreeTreeEditor
{

struct ActiveSelectionSnapshot
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::UndoRedoService* Undo = nullptr;
    Editor::EditorChangeNotifications* Notifications = nullptr;
};

void SetLastActiveSelection(ECS::World* world,
                            ECS::EntityHandle entity,
                            Editor::UndoRedoService* undo,
                            Editor::EditorChangeNotifications* notifications = nullptr);
ActiveSelectionSnapshot GetLastActiveSelection();

/// Read the live hierarchy selection on the editor thread. A read-only scene has no edit target.
ActiveSelectionSnapshot GetStudioSelection(Editor::UndoRedoService* undo);

void RegisterProcThreeTreeEditorPlugin();
void UnregisterProcThreeTreeEditorPlugin();

} // namespace GameEngine::ProcThreeTreeEditor
