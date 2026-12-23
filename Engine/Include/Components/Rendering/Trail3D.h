#pragma once

#include "AssetCore/AssetTypes.h"
#include "Components/AssetRef.h"
#include "Types/Color.h"
#include "Types/Types.h"

namespace GameEngine {
namespace Components {

enum class Trail3DLimitMode : uint32 {
    Lifetime = 0,
    Length = 1,
};

enum class Trail3DAlignment : uint32 {
    View = 0,
    TransformY = 1,
    TransformZ = 2,
};

enum class Trail3DTextureMode : uint32 {
    Stretch = 0,
    Tile = 1,
};

enum class Trail3DBlendMode : uint32 {
    Alpha = 0,
    Additive = 1,
};

// Standalone 3D ribbon trail component for melee slashes, projectiles, and tracks.
// Records the owning entity's WorldTransform path each frame without requiring a particle stack.
struct Trail3D {
    // @ge-tooltip Enable or disable trail recording and ribbon rendering.
    bool Enabled{true};

    // @ge-tooltip Record new trail points as the entity moves; turning off lets existing segments fade cleanly.
    bool Emitting{true};

    // @ge-tooltip Prune tail segments by age (Lifetime) or by physical arc length (Length).
    Trail3DLimitMode LimitMode{Trail3DLimitMode::Lifetime};

    // @ge-tooltip Seconds each trail point persists before expiring in Lifetime mode.
    // @ge-range 0.01 60
    float32 Lifetime{0.5f};

    // @ge-tooltip Maximum physical trail length in meters in Length mode.
    // @ge-range 0.05 1000
    float32 MaxLength{5.0f};

    // @ge-tooltip Maximum number of recorded trail samples kept in the ring buffer.
    // @ge-range 2 512
    uint32 MaxPoints{64u};

    // @ge-tooltip Minimum movement distance in meters before locking a new trail section vertex.
    // @ge-range 0.001 50
    float32 MinSectionLength{0.05f};

    // @ge-tooltip Ribbon width in meters at the newest (head) end of the trail.
    // @ge-range 0.001 100
    float32 Width{0.25f};

    // @ge-tooltip Width multiplier at the oldest (tail) end; 0 tapers to a tip, 1 keeps uniform width.
    // @ge-range 0 2
    float32 EndWidthScale{0.0f};

    // @ge-tooltip View billboards toward the camera; TransformY / TransformZ align width to the entity's local axis.
    Trail3DAlignment Alignment{Trail3DAlignment::View};

    // @ge-tooltip Stretch maps U from 0..1 along the trail; Tile repeats every TextureRepeatLength meters.
    Trail3DTextureMode TextureMode{Trail3DTextureMode::Stretch};

    // @ge-tooltip World meters per horizontal texture repeat when TextureMode is Tile.
    // @ge-range 0.01 1000
    float32 TextureRepeatLength{1.0f};

    // @ge-tooltip Alpha blends smoothly over the scene; Additive adds glow for slashes and projectiles.
    Trail3DBlendMode BlendMode{Trail3DBlendMode::Alpha};

    // @ge-tooltip Linear RGBA color at the head (newest end) of the ribbon.
    ColorLinear StartColor{1.0f, 1.0f, 1.0f, 1.0f};

    // @ge-tooltip Linear RGBA color at the tail (oldest end) of the ribbon.
    ColorLinear EndColor{1.0f, 1.0f, 1.0f, 0.0f};

    // @ge-tooltip Emissive radiance multiplier applied to ribbon RGB for HDR bloom.
    // @ge-range 0 50
    float32 EmissiveIntensity{1.0f};

    // @ge-tooltip Optional ribbon texture multiplied by the vertex color gradient (defaults to white when unset).
    AssetRef<AssetType::Texture> Texture;
};

} // namespace Components
} // namespace GameEngine
