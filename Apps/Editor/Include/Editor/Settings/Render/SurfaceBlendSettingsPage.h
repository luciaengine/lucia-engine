#pragma once

#include <functional>

namespace GameEngine::Editor
{

/// Registers the Surface Blending category under Project Settings (EditorSettingsRegistry).
void RegisterSurfaceBlendSettingsCategory(std::function<void()> onProjectRenderSettingsChanged = {});

} // namespace GameEngine::Editor
