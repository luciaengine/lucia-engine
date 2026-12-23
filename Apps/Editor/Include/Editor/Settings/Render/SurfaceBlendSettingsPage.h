#pragma once

#include <filesystem>
#include <functional>

namespace GameEngine::Engine::Renderer
{
class SurfaceBlendFeature;
struct SurfaceBlendSettings;
} // namespace GameEngine::Engine::Renderer

namespace GameEngine::Editor
{

/// Registers the Surface Blending category under Project Settings (EditorSettingsRegistry).
void RegisterSurfaceBlendSettingsCategory(std::function<void()> onProjectRenderSettingsChanged = {});

/// Applies settings from the Scene View Surface Blend panel live and optionally persists
/// project-level fields (with DebugMode/SplitPosition stripped) into `.Editor/ProjectSettings.json`.
bool ApplySurfaceBlendToolSettings(Engine::Renderer::SurfaceBlendFeature& feature,
                                   const std::filesystem::path& workspaceRoot,
                                   const Engine::Renderer::SurfaceBlendSettings& settings,
                                   bool persistToProject);

} // namespace GameEngine::Editor
