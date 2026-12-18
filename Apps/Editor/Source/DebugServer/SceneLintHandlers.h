#pragma once

#include <nlohmann/json_fwd.hpp>

namespace GameEngine
{
class AssetRegistry;
class EditorDebugServer;
namespace ECS { class World; }

namespace Editor
{
class UndoRedoService;
class EditorChangeNotifications;
class SceneEditorController;
class PlayModeManager;
}

void RegisterPlacementHandlers(EditorDebugServer& server, Editor::UndoRedoService* undo,
                               Editor::EditorChangeNotifications* notifications,
                               Editor::SceneEditorController* scene, Editor::PlayModeManager* play);

/// Inspect available bounds and references without changing the world.
nlohmann::json InspectLiveSceneForLint(const nlohmann::json& options, ECS::World& world,
                                      const AssetRegistry* registry);

/// Register read-only checks over the active world's mesh bounds, asset references and lights.
void RegisterSceneLintHandlers(EditorDebugServer& server);

} // namespace GameEngine
