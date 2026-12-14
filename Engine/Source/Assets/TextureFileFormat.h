#pragma once

// The texel format that a texture file's header names, as a loader maps it to an engine format.

#include "Assets/TextureAsset.h"

namespace GameEngine {

struct TextureFileFormat
{
    TextureFormat Format = TextureFormat::Unknown;
    uint32 Channels = 0;
    TextureColorSpace ColorSpace = TextureColorSpace::Linear;
    // The file stores blue before red (a BGRA layout), so the loader swaps them.
    bool SwapRedBlue = false;

    constexpr TextureFileFormat AsSrgb() const
    {
        TextureFileFormat format = *this;
        format.ColorSpace = TextureColorSpace::SRGB;
        return format;
    }

    constexpr TextureFileFormat WithRedBlueSwapped() const
    {
        TextureFileFormat format = *this;
        format.SwapRedBlue = true;
        return format;
    }
};

} // namespace GameEngine
