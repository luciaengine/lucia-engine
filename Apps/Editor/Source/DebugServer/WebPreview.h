#pragma once

namespace GameEngine::Editor
{
class PlayModeManager;
class SceneEditorController;

// The browser host borrows these objects for exactly the editor's existing scene attachment.
void AttachWebPreview(PlayModeManager& play, SceneEditorController* scene);
void RememberWebPreviewDraft(PlayModeManager& play);
} // namespace GameEngine::Editor
