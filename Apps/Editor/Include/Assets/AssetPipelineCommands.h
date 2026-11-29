#pragma once

#include <functional>

namespace GameEngine::Editor
{

class SceneDocumentManager;

// Registers the asset pipeline commands after the scene editor exists.
void RegisterAssetPipelineCommands(std::function<SceneDocumentManager*()> activeDocument);

} // namespace GameEngine::Editor
