#pragma once

#include "Types/Types.h"

#include <span>
#include <string>
#include <vector>

namespace GameEngine
{

enum class ExrCompression : uint8
{
    None = 0,
    Rle = 1,
    Zips = 2,
    Zip = 3,
};

struct DecodedHdrImage
{
    bool Valid = false;
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 Channels = 4; // Always expands to RGBA float32
    std::vector<float32> Pixels; // Width * Height * 4
    std::string Error;
};

struct DecodedLdrImage
{
    bool Valid = false;
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 Channels = 4; // RGBA8
    std::vector<uint8> Pixels; // Width * Height * 4
    std::string Error;
};

/// A nonzero maxPixels limits the image area before pixel allocation.
/// Decodes an OpenEXR (.exr) scanline image (NONE, RLE, ZIPS, ZIP; HALF and FLOAT) into RGBA32F.
DecodedHdrImage DecodeExrImage(std::span<const uint8> bytes, uint64 maxPixels = 0);

/// Encodes an RGBA32F image into an OpenEXR scanline container for testing or HDR export.
std::vector<uint8> EncodeExrImage(uint32 width,
                                  uint32 height,
                                  std::span<const float32> rgbaPixels,
                                  ExrCompression compression = ExrCompression::Zips,
                                  bool halfFloat = false);

/// A nonzero maxPixels limits the image area before pixel allocation.
/// Decodes a RIFF WebP container (native lossless VP8L + VP8X/ALPH) into RGBA8.
DecodedLdrImage DecodeWebpImage(std::span<const uint8> bytes, uint64 maxPixels = 0);

/// Encodes an RGBA8 image into a lossless RIFF WebP (VP8L) bitstream.
std::vector<uint8> EncodeWebpLosslessImage(uint32 width,
                                           uint32 height,
                                           std::span<const uint8> rgbaPixels);

} // namespace GameEngine
