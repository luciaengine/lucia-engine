#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "Mathematics/WorldPosition.h"
#include <span>

namespace GameEngine
{
class SceneViewController;
class UIElement;
} // namespace GameEngine

namespace GameEngine::Editor
{
struct MossBrushRegion
{
    Mathematics::WorldPosition Center;
    float Radius;
};

void BakeMossSurface(SceneViewController& view, ECS::EntityHandle receiver, std::span<const GUID> brushTextures,
                     std::span<const MossBrushRegion> regions);
void RegisterMossBrush();
void UpdateMossBrushPalette(UIElement& toolbar, SceneViewController& view);
} // namespace GameEngine::Editor
