#pragma once

namespace GameEngine
{
class SceneViewController;
class UIElement;
} // namespace GameEngine

namespace GameEngine::Editor
{
void RegisterMossBrush();
void UpdateMossBrushPalette(UIElement& toolbar, SceneViewController& view);
} // namespace GameEngine::Editor
