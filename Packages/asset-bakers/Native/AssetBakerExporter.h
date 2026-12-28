#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::AssetBakers
{

/// Encodes an RGBA8 image buffer as PNG via Image::EncodePng and writes it to outputPath,
/// creating parent directories when needed.
bool ExportBakedRgbaToPng(const std::filesystem::path& outputPath,
                          std::uint32_t width,
                          std::uint32_t height,
                          const std::vector<std::uint8_t>& rgbaPixels,
                          std::string* outError = nullptr);

/// Runs the existing AO and curvature mesh-texture bakers on the sample crease-corner mesh
/// and writes `<baseName>_ao.png` and `<baseName>_curvature.png` into `dir`.
bool ExportSampleBakeSetToDirectory(const std::filesystem::path& dir,
                                    const std::string& baseName,
                                    std::uint32_t resolution,
                                    std::vector<std::filesystem::path>* outFiles = nullptr,
                                    std::string* outError = nullptr);

} // namespace GameEngine::AssetBakers
