#pragma once

// The layout of a 2D texture in a DDS file, read from its header before any texel is read.

#include "Assets/TextureAsset.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace GameEngine {

// A DDS texture that the engine can load: its format, its size and where each level is in the file.
struct DdsLayout
{
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 Channels = 0;
    TextureFormat Format = TextureFormat::Unknown;
    // SRGB for an _SRGB DXGI format, Linear for every other format.
    TextureColorSpace ColorSpace = TextureColorSpace::Linear;
    // The texels are BGRA8. The loader swaps red and blue to get RGBA8.
    bool SwapRedBlue = false;
    // The byte of the file where level 0 starts.
    uint64 DataOffset = 0;
    // The bytes of all levels. The file holds at least DataOffset + DataBytes bytes.
    uint64 DataBytes = 0;
    // Level 0 first. Each Offset counts from DataOffset.
    std::vector<TextureMipDesc> MipChain;
};

// Reads the header of the DDS file in `file`. Empty, with `error` set to a message that names the
// cause, when the file is not a DDS file, is truncated, is a cube map, a volume or an array, or holds
// a format that the engine cannot upload.
std::optional<DdsLayout> ReadDdsLayout(std::span<const uint8> file, std::string& error);

// The most bytes that ReadDdsHeader reads: the magic number, the header and the DX10 extension.
inline constexpr size_t kDdsHeaderMaxBytes = 148;

// Reads the header of the DDS file that starts with `prefix`, as ReadDdsLayout does, but does not
// require the levels to be in `prefix`. The first kDdsHeaderMaxBytes bytes of the file are enough.
std::optional<DdsLayout> ReadDdsHeader(std::span<const uint8> prefix, std::string& error);

} // namespace GameEngine
