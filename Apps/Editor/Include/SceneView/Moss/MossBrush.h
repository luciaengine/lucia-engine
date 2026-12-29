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

// Returns true when the bake completed synchronously; returns false when deferred to the async
// procedural-boulder fallback (or when allowAsyncFallback is false for such a host).
bool BakeMossSurface(SceneViewController& view, ECS::EntityHandle receiver, std::span<const GUID> brushTextures,
                     std::span<const MossBrushRegion> regions, bool allowAsyncFallback = true);
void RegisterMossBrush();
void UpdateMossBrushPalette(UIElement& toolbar, SceneViewController& view);
} // namespace GameEngine::Editor
