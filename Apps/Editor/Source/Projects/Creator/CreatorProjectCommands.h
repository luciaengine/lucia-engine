#pragma once

#include <functional>
#include <string>

namespace GameEngine::Editor
{
class IProjectBackups;
class PlayModeManager;
class UndoRedoService;

struct CreatorProjectState
{
    bool Closing;
    bool SceneDirty;
    PlayModeManager* PlayMode;
    UndoRedoService* Undo;
    std::string Unsaved() const;
};

/// Native panels and the assistant use the same project workers and save checks.
IProjectBackups& RegisterCreatorProjectCommands(std::function<CreatorProjectState()> current);
} // namespace GameEngine::Editor
