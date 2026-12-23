#pragma once

#include "LevelDesign/SemanticWorldMap.h"

namespace GameEngine
{
class EditorDebugServer;
namespace ECS
{
class World;
}

namespace Editor
{
class PlayModeManager;
class SceneEditorController;
} // namespace Editor

LevelDesign::SemanticWorldMap& GetSharedSemanticWorldMap();
void SyncSemanticMapDirtyChunks(ECS::World& world, Editor::SceneEditorController* scene);
void LoadSemanticMapDemoTown(ECS::World& world, Editor::SceneEditorController* scene);
void ResetSemanticMapWorld(ECS::World& world,
                           Editor::SceneEditorController* scene,
                           const LevelDesign::SemanticWorldMapConfig& cfg = {});

void RegisterSemanticMapHandlers(EditorDebugServer& server,
                                 Editor::SceneEditorController* scene,
                                 Editor::PlayModeManager* play);

} // namespace GameEngine
