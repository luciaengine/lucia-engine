#pragma once

#include "PixelArtTools.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::PixelAndTileTools
{

/// Encodes an RGBA8 pixel buffer as PNG via Image::EncodePng and writes it to outputPath,
/// creating parent directories when needed.
bool ExportPixelRgbaToPng(const std::filesystem::path& outputPath,
                          std::uint32_t width,
                          std::uint32_t height,
                          const std::vector<std::uint8_t>& rgbaPixels,
                          std::string* outError = nullptr);

/// Exports all frames of a PixelCanvas packed horizontally into a nearest-neighbor scaled
/// RGBA8 sprite sheet PNG via Image::EncodePng.
bool ExportCanvasSpriteSheetToPng(const PixelCanvas& canvas,
                                  const std::filesystem::path& outputPath,
                                  std::uint32_t scale = 1u,
                                  std::uint32_t* outWidth = nullptr,
                                  std::uint32_t* outHeight = nullptr,
                                  std::string* outError = nullptr);

/// Exports a single frame of a PixelCanvas as a nearest-neighbor scaled RGBA8 PNG via
/// Image::EncodePng.
bool ExportCanvasFrameToPng(const PixelCanvas& canvas,
                            std::size_t frameIndex,
                            const std::filesystem::path& outputPath,
                            std::uint32_t scale = 1u,
                            std::uint32_t* outWidth = nullptr,
                            std::uint32_t* outHeight = nullptr,
                            std::string* outError = nullptr);

} // namespace GameEngine::PixelAndTileTools
