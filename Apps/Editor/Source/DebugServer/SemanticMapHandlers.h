#pragma once

namespace GameEngine
{
class EditorDebugServer;

namespace Editor
{
class PlayModeManager;
class SceneEditorController;
} // namespace Editor

void RegisterSemanticMapHandlers(EditorDebugServer& server,
                                 Editor::SceneEditorController* scene,
                                 Editor::PlayModeManager* play);

} // namespace GameEngine
