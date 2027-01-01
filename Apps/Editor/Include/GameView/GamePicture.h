#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Rect.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/WorldRay.h"

#include <cstdint>
#include <optional>
#include <string>

namespace GameEngine::Editor
{
struct GameImageFrame
{
    Mathematics::WorldPosition Center;
    Mathematics::Quaternion Rotation;
    float Width = 0, Height = 0;
    bool Sprite = false;
};

/// The camera and drawn rectangle of one Game View declaration. The matrices
/// use coordinates relative to the exact eye, even far from the world origin.
struct GamePicture
{
    std::string Scene;
    uint64_t Generation = 0;
    uint64_t Frame = 0;
    Mathematics::WorldPosition Eye;
    Mathematics::Quaternion Rotation;
    bool Orthographic = false;
    Mathematics::Matrix4x4 EyeToClip;
    Mathematics::Vector2 Offset{0, 0}, Extent{1, 1};

    /// Place a sprite at the cursor in 2D. In 3D stand a card on its lower edge, facing the game camera.
    std::optional<GameImageFrame> FitImage(const Mathematics::WorldPosition& point, float width,
                                           uint32_t pixelsWide, uint32_t pixelsHigh) const;

    /// Normalized preview bounds, without clipping off the parts beyond the picture.
    std::optional<Mathematics::Rect> ProjectImage(const GameImageFrame& image) const;

    /// Use the same sample window as a pixel-perfect camera's integer upscale.
    void Crop(uint32_t paddedWidth, uint32_t paddedHeight, Mathematics::Vector2 origin, float width, float height);

    /// Points use the full viewport, measured from its top left in [0, 1].
    std::optional<Mathematics::WorldRay> ToRay(Mathematics::Vector2 point) const;
    std::optional<Mathematics::Vector2> Project(const Mathematics::WorldPosition& position) const;
};
} // namespace GameEngine::Editor
