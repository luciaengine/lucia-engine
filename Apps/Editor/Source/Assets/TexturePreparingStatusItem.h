#pragma once

#include "Editor/Registries/StatusBarItemRegistry.h"

#include <cstddef>
#include <functional>
#include <string>

namespace GameEngine::Editor
{

/// What the status bar's background processing item counts.
struct TexturePreparingCounts
{
    /// Textures whose import cook runs now (TextureCookActivity).
    size_t Cooking = 0;
    /// Distinct textures a material binding still waits on (TextureService), which covers the
    /// loads still queued, the cooks running and the uploads not yet bound.
    size_t AwaitedByMaterials = 0;
    /// On-demand shader prewarm tasks still queued or compiling (MaterialSystem).
    size_t ShadersCompiling = 0;
};

/// Reads the live engine counts for texture cooks, awaited material textures, and on-demand shader compiles.
TexturePreparingCounts ReadTexturePreparingCounts();

/// Formats the status bar text and tooltip while textures prepare or on-demand shaders compile;
/// empty when idle. The texture count uses the larger of Cooking and AwaitedByMaterials.
StatusBarItemDisplay TexturePreparingStatusDisplay(const TexturePreparingCounts& counts);

/// The status bar item that reads `counts` at each poll.
StatusBarItem MakeTexturePreparingStatusItem(std::function<TexturePreparingCounts()> counts);

/// Registers the item over the engine's counts: the asset manager's cooks, the render
/// services' pending material texture binds, and on-demand shader prewarms.
void RegisterTexturePreparingStatusItem(StatusBarItemRegistry& registry);

} // namespace GameEngine::Editor
