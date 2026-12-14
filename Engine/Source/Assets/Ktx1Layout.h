#pragma once

// The layout of a 2D texture in a KTX1 file, read and checked before libktx reads the levels.

#include "Assets/TextureAsset.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace GameEngine {

// A KTX1 texture that the engine can load: its format, its size and the size of each level.
struct Ktx1Layout
{
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 Channels = 0;
    TextureFormat Format = TextureFormat::Unknown;
    // SRGB for an sRGB glInternalFormat, Linear for every other format.
    TextureColorSpace ColorSpace = TextureColorSpace::Linear;
    // The bytes of all levels, without the image size fields and the padding of the file.
    uint64 DataBytes = 0;
    // Level 0 first. Each Offset counts from the start of level 0 in a chain with no gaps.
    std::vector<TextureMipDesc> MipChain;
};

// The bytes of the KTX1 header: the identifier and 13 32-bit fields.
inline constexpr size_t kKtx1HeaderBytes = 64;

// True when `prefix` starts with the 12-byte KTX1 file identifier.
bool IsKtx1(std::span<const uint8> prefix);

// Reads the header of the KTX1 file that starts with `prefix`. The first kKtx1HeaderBytes bytes are
// enough. Empty, with `error` set to a message that names the cause and the fix, when the file is not
// a KTX1 file, the header is damaged or cut short, the file is not a single 2D texture, or its format
// does not load. A big-endian file reads as a little-endian file does.
std::optional<Ktx1Layout> ReadKtx1Header(std::span<const uint8> prefix, std::string& error);

// Reads the header of the KTX1 file in `file`, as ReadKtx1Header does, and then each image size
// field. Empty, with `error` set, when the key/value data or a level ends past the end of the file,
// or when the image size of a level is not the size of that level in its format.
std::optional<Ktx1Layout> ReadKtx1Layout(std::span<const uint8> file, std::string& error);

} // namespace GameEngine
