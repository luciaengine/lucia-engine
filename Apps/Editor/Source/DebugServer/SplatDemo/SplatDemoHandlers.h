#pragma once

#include <cstddef>

namespace GameEngine
{
class EditorDebugServer;
namespace ECS
{
class World;
struct EntityHandle;
}
namespace Engine::Renderer
{
class RenderServices;
}

namespace Editor
{
class PlayModeManager;
class SceneEditorController;
} // namespace Editor

/// Rebuilds ShadowsOnly proxy cube children for elevated splat occupancy boxes under `splatEntity`.
size_t SyncSplatShadowProxies(ECS::World& world,
                              Engine::Renderer::RenderServices* rs,
                              ECS::EntityHandle splatEntity);

void RegisterSplatDemoHandlers(EditorDebugServer& server,
                               Editor::SceneEditorController* scene,
                               Editor::PlayModeManager* play);

} // namespace GameEngine
