// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Binary .ase/.aseprite reader informed by the Aseprite Document IO library (MIT).

#include "Sprite2D/PixelArt/AsepriteImporter.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>

namespace GameEngine::Sprite2D::PixelArt
{
namespace
{

constexpr uint16 kHeaderMagic = 0xA5E0u;
constexpr uint16 kFrameMagic = 0xF1FAu;
constexpr uint16 kChunkLayer = 0x2004u;
constexpr uint16 kChunkCel = 0x2005u;
constexpr uint16 kChunkTags = 0x2018u;
constexpr uint16 kChunkPalette = 0x2019u;

uint8 ReadU8(const uint8* p) { return p[0]; }
uint16 ReadU16(const uint8* p) { return static_cast<uint16>(p[0]) | (static_cast<uint16>(p[1]) << 8); }
int16 ReadI16(const uint8* p) { return static_cast<int16>(ReadU16(p)); }
uint32 ReadU32(const uint8* p)
{
    return static_cast<uint32>(p[0]) | (static_cast<uint32>(p[1]) << 8) |
           (static_cast<uint32>(p[2]) << 16) | (static_cast<uint32>(p[3]) << 24);
}

std::string ReadAseString(const uint8* data, size_t size, size_t& offset)
{
    if (offset + 2 > size)
        return {};
    const uint16 len = ReadU16(data + offset);
    offset += 2;
    if (offset + len > size)
        return {};
    std::string s(reinterpret_cast<const char*>(data + offset), len);
    offset += len;
    return s;
}

std::vector<uint8> ConvertRawToRgba(const uint8* src,
                                    uint16 width,
                                    uint16 height,
                                    AseColorDepth depth,
                                    const std::vector<AseColor>& palette,
                                    uint8 transparentIndex)
{
    const size_t count = static_cast<size_t>(width) * height;
    std::vector<uint8> out(count * 4u, 0);
    if (depth == AseColorDepth::Rgba)
    {
        std::memcpy(out.data(), src, count * 4u);
    }
    else if (depth == AseColorDepth::Grayscale)
    {
        for (size_t i = 0; i < count; ++i)
        {
            const uint8 v = src[i * 2 + 0];
            const uint8 a = src[i * 2 + 1];
            out[i * 4 + 0] = v;
            out[i * 4 + 1] = v;
            out[i * 4 + 2] = v;
            out[i * 4 + 3] = a;
        }
    }
    else if (depth == AseColorDepth::Indexed)
    {
        for (size_t i = 0; i < count; ++i)
        {
            const uint8 idx = src[i];
            if (idx == transparentIndex)
                continue;
            if (idx < palette.size())
            {
                out[i * 4 + 0] = palette[idx].R;
                out[i * 4 + 1] = palette[idx].G;
                out[i * 4 + 2] = palette[idx].B;
                out[i * 4 + 3] = palette[idx].A;
            }
        }
    }
    return out;
}

void CompositeCelOnto(std::vector<uint8>& dst,
                      uint16 dstW,
                      uint16 dstH,
                      const AseCel& cel,
                      uint8 layerOpacity)
{
    const float32 celAlphaScale = (static_cast<float32>(cel.Opacity) / 255.0f) *
                                  (static_cast<float32>(layerOpacity) / 255.0f);
    for (int32 cy = 0; cy < cel.Height; ++cy)
    {
        const int32 dy = static_cast<int32>(cel.Y) + cy;
        if (dy < 0 || dy >= dstH)
            continue;
        for (int32 cx = 0; cx < cel.Width; ++cx)
        {
            const int32 dx = static_cast<int32>(cel.X) + cx;
            if (dx < 0 || dx >= dstW)
                continue;
            const size_t sIdx = (static_cast<size_t>(cy) * cel.Width + cx) * 4u;
            const size_t dIdx = (static_cast<size_t>(dy) * dstW + dx) * 4u;
            const float32 sa = (static_cast<float32>(cel.PixelsRgba[sIdx + 3]) / 255.0f) * celAlphaScale;
            if (sa <= 0.0f)
                continue;
            const float32 da = static_cast<float32>(dst[dIdx + 3]) / 255.0f;
            const float32 outA = sa + da * (1.0f - sa);
            if (outA <= 0.0f)
                continue;
            for (int32 c = 0; c < 3; ++c)
            {
                const float32 sc = static_cast<float32>(cel.PixelsRgba[sIdx + c]) / 255.0f;
                const float32 dc = static_cast<float32>(dst[dIdx + c]) / 255.0f;
                const float32 oc = (sc * sa + dc * da * (1.0f - sa)) / outA;
                dst[dIdx + c] = static_cast<uint8>(std::clamp(std::lround(oc * 255.0f), 0L, 255L));
            }
            dst[dIdx + 3] = static_cast<uint8>(std::clamp(std::lround(outA * 255.0f), 0L, 255L));
        }
    }
}

} // namespace

bool ParseAseprite(std::span<const uint8> bytes, AseDocument& outDoc, std::string* outError)
{
    if (bytes.size() < 128)
    {
        if (outError)
            *outError = "Aseprite file smaller than 128-byte header.";
        return false;
    }

    const uint8* data = bytes.data();
    if (ReadU16(data + 4) != kHeaderMagic)
    {
        if (outError)
            *outError = "Invalid Aseprite magic number.";
        return false;
    }

    AseDocument doc{};
    const uint16 numFrames = ReadU16(data + 6);
    doc.Width = ReadU16(data + 8);
    doc.Height = ReadU16(data + 10);
    doc.Depth = static_cast<AseColorDepth>(ReadU16(data + 12));
    doc.TransparentIndex = ReadU8(data + 28);

    if (doc.Width == 0 || doc.Height == 0)
    {
        if (outError)
            *outError = "Aseprite document has zero dimensions.";
        return false;
    }

    const size_t bytesPerPixel = (doc.Depth == AseColorDepth::Rgba) ? 4u :
                                 (doc.Depth == AseColorDepth::Grayscale) ? 2u : 1u;

    size_t offset = 128;
    doc.Frames.reserve(numFrames);

    for (uint16 fi = 0; fi < numFrames; ++fi)
    {
        if (offset + 16 > bytes.size())
        {
            if (outError)
                *outError = "Unexpected EOF reading Aseprite frame header.";
            return false;
        }

        const uint32 frameSize = ReadU32(data + offset);
        if (ReadU16(data + offset + 4) != kFrameMagic || frameSize < 16 || offset + frameSize > bytes.size())
        {
            if (outError)
                *outError = "Invalid Aseprite frame header.";
            return false;
        }

        AseFrame frame{};
        const uint16 oldChunks = ReadU16(data + offset + 6);
        frame.DurationMs = ReadU16(data + offset + 8);
        const uint32 newChunks = ReadU32(data + offset + 12);
        const uint32 chunkCount = (newChunks != 0) ? newChunks : oldChunks;

        size_t chunkPos = offset + 16;
        const size_t frameEnd = offset + frameSize;

        for (uint32 ci = 0; ci < chunkCount && chunkPos + 6 <= frameEnd; ++ci)
        {
            const uint32 chunkSize = ReadU32(data + chunkPos);
            const uint16 chunkType = ReadU16(data + chunkPos + 4);
            if (chunkSize < 6 || chunkPos + chunkSize > frameEnd)
                break;

            const uint8* payload = data + chunkPos + 6;
            const size_t payloadSize = chunkSize - 6;

            if (chunkType == kChunkLayer && payloadSize >= 16)
            {
                AseLayer layer{};
                layer.Flags = ReadU16(payload + 0);
                layer.Type = ReadU16(payload + 2);
                layer.ChildLevel = ReadU16(payload + 4);
                layer.BlendMode = ReadU16(payload + 10);
                layer.Opacity = ReadU8(payload + 12);
                size_t nameOff = 16;
                layer.Name = ReadAseString(payload, payloadSize, nameOff);
                doc.Layers.push_back(std::move(layer));
            }
            else if (chunkType == kChunkPalette && payloadSize >= 20)
            {
                const uint32 newSize = ReadU32(payload + 0);
                const uint32 firstIdx = ReadU32(payload + 4);
                const uint32 lastIdx = ReadU32(payload + 8);
                if (doc.Palette.size() < newSize)
                    doc.Palette.resize(newSize);
                size_t pOff = 20;
                for (uint32 idx = firstIdx; idx <= lastIdx && idx < newSize && pOff + 6 <= payloadSize; ++idx)
                {
                    const uint16 flags = ReadU16(payload + pOff);
                    doc.Palette[idx] = AseColor{
                        ReadU8(payload + pOff + 2),
                        ReadU8(payload + pOff + 3),
                        ReadU8(payload + pOff + 4),
                        ReadU8(payload + pOff + 5),
                    };
                    pOff += 6;
                    if (flags & 1u)
                        (void)ReadAseString(payload, payloadSize, pOff);
                }
            }
            else if (chunkType == kChunkTags && payloadSize >= 10)
            {
                const uint16 tagCount = ReadU16(payload + 0);
                size_t tOff = 10;
                for (uint16 ti = 0; ti < tagCount && tOff + 17 <= payloadSize; ++ti)
                {
                    AseTag tag{};
                    tag.FromFrame = ReadU16(payload + tOff + 0);
                    tag.ToFrame = ReadU16(payload + tOff + 2);
                    tag.Direction = static_cast<AseLoopDirection>(ReadU8(payload + tOff + 4));
                    tOff += 17;
                    tag.Name = ReadAseString(payload, payloadSize, tOff);
                    doc.Tags.push_back(std::move(tag));
                }
            }
            else if (chunkType == kChunkCel && payloadSize >= 16)
            {
                AseCel cel{};
                cel.LayerIndex = ReadU16(payload + 0);
                cel.X = ReadI16(payload + 2);
                cel.Y = ReadI16(payload + 4);
                cel.Opacity = ReadU8(payload + 6);
                const uint16 celType = ReadU16(payload + 7);

                if (celType == 0 && payloadSize >= 20)
                {
                    cel.Width = ReadU16(payload + 16);
                    cel.Height = ReadU16(payload + 18);
                    const size_t expected = static_cast<size_t>(cel.Width) * cel.Height * bytesPerPixel;
                    if (payloadSize >= 20 + expected)
                    {
                        cel.PixelsRgba = ConvertRawToRgba(payload + 20, cel.Width, cel.Height,
                                                          doc.Depth, doc.Palette, doc.TransparentIndex);
                        frame.Cels.push_back(std::move(cel));
                    }
                }
                else if (celType == 1 && payloadSize >= 18)
                {
                    const uint16 linkedFrame = ReadU16(payload + 16);
                    if (linkedFrame < doc.Frames.size())
                    {
                        for (const auto& prevCel : doc.Frames[linkedFrame].Cels)
                        {
                            if (prevCel.LayerIndex == cel.LayerIndex)
                            {
                                cel.Width = prevCel.Width;
                                cel.Height = prevCel.Height;
                                cel.PixelsRgba = prevCel.PixelsRgba;
                                frame.Cels.push_back(std::move(cel));
                                break;
                            }
                        }
                    }
                }
                else if (celType == 2 && payloadSize >= 20)
                {
                    cel.Width = ReadU16(payload + 16);
                    cel.Height = ReadU16(payload + 18);
                    const size_t expected = static_cast<size_t>(cel.Width) * cel.Height * bytesPerPixel;
                    std::vector<uint8> raw(expected, 0);
                    uLongf destLen = static_cast<uLongf>(expected);
                    if (uncompress(raw.data(), &destLen, payload + 20, static_cast<uLong>(payloadSize - 20)) == Z_OK &&
                        destLen == expected)
                    {
                        cel.PixelsRgba = ConvertRawToRgba(raw.data(), cel.Width, cel.Height,
                                                          doc.Depth, doc.Palette, doc.TransparentIndex);
                        frame.Cels.push_back(std::move(cel));
                    }
                }
            }

            chunkPos += chunkSize;
        }

        doc.Frames.push_back(std::move(frame));
        offset += frameSize;
    }

    // Composite visible layers for every frame in layer order.
    for (auto& frame : doc.Frames)
    {
        frame.CompositedRgba.assign(static_cast<size_t>(doc.Width) * doc.Height * 4u, 0);
        std::sort(frame.Cels.begin(), frame.Cels.end(),
                  [](const AseCel& a, const AseCel& b) { return a.LayerIndex < b.LayerIndex; });
        for (const auto& cel : frame.Cels)
        {
            if (cel.LayerIndex >= doc.Layers.size())
                continue;
            const auto& layer = doc.Layers[cel.LayerIndex];
            if (!layer.IsVisible() || layer.Type != 0)
                continue;
            CompositeCelOnto(frame.CompositedRgba, doc.Width, doc.Height, cel, layer.Opacity);
        }
    }

    outDoc = std::move(doc);
    return true;
}

} // namespace GameEngine::Sprite2D::PixelArt
