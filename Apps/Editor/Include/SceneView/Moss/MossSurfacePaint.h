#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include <span>

namespace GameEngine
{
class SceneViewController;
}

namespace GameEngine::Editor
{
void BakeMossSurface(SceneViewController& view, ECS::EntityHandle receiver, std::span<const GUID> brushTextures);
}
