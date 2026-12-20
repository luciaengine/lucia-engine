#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include <span>

namespace GameEngine
{
class SceneViewController;
class UIElement;
} // namespace GameEngine

namespace GameEngine::Editor
{
void BakeMossSurface(SceneViewController& view, ECS::EntityHandle receiver, std::span<const GUID> brushTextures);
void RegisterMossBrush();
void UpdateMossBrushPalette(UIElement& toolbar, SceneViewController& view);
} // namespace GameEngine::Editor
