#pragma once

namespace GameEngine
{
class SceneViewController;
class UIElement;
} // namespace GameEngine

namespace GameEngine::Editor
{

/// Registers the Surface Aging Scene View tool in the shared tool strip registry.
void RegisterSurfaceAgingTool();

/// Mounts and synchronizes the bottom Scene View toolbar palette for the Surface Aging tool.
void UpdateSurfaceAgingPalette(UIElement& toolbar, SceneViewController& view);

} // namespace GameEngine::Editor
