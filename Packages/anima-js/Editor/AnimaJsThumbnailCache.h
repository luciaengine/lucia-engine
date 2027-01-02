#pragma once

#include <cstdint>
#include <string>

namespace GameEngine::AnimaJs
{

/// Ensures 144x96 PNG thumbnails for all catalog species exist on disk (parallel cold render).
void WarmSpeciesThumbnails();

/// Returns the cached PNG path for `speciesIndex`, rendering it on demand if missing.
std::string GetOrRenderSpeciesThumbnailPath(uint16_t speciesIndex);

} // namespace GameEngine::AnimaJs
