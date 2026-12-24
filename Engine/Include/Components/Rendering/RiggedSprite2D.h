#pragma once

#include "AssetCore/AssetTypes.h"
#include "Components/AssetRef.h"
#include "Types/Color.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

/**
 * @brief Component describing a 2D skeletal rigged sprite referencing a
 * texture/normal atlas and rendering through the 2D skinning pipeline.
 */
struct RiggedSprite2D
{
    AssetRef<AssetType::Texture> Texture;
    AssetRef<AssetType::Texture> NormalMap;
    // @ge-range 1.0 512.0
    float32 PixelsPerUnit = 100.0f;
    ColorLinear Tint{1.0f, 1.0f, 1.0f, 1.0f};
    // @ge-range 0.0 4.0
    float32 NormalStrength = 1.0f;
    bool Lit = false;
    bool FlipX = false;
    bool FlipY = false;
    bool Visible = true;
    uint32 RenderLayers = 0xFFFFFFFFu;
};

} // namespace GameEngine::Components
