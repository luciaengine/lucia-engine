#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace GameEngine::AnimaJs
{

/// Sanitizes a species key into a safe filename stem (alnum, '-', '_').
std::string SanitizeAnimaSpeciesKey(const char* key);

/// Renders a 144x96 PNG thumbnail for a species using upstream vertex colors and
/// embedded baseColorTexture when cached (or downloaded if allowNetworkDownload is true),
/// falling back cleanly to the procedural builder otherwise.
bool RenderAnimaSpeciesThumbnailPng(uint16_t speciesIndex,
                                    const std::filesystem::path& destPath,
                                    bool preferSculpted = true,
                                    bool allowNetworkDownload = false,
                                    bool* outUsedUpstreamGlb = nullptr,
                                    bool* outIsSculpted = nullptr);

} // namespace GameEngine::AnimaJs
