#include "GameView/GamePicture.h"

#include "Mathematics/MatrixOps.h"
#include "Mathematics/Ray.h"

#include <cmath>
#include <numbers>

namespace GameEngine::Editor
{
std::optional<GameImageFrame> GamePicture::FitImage(const Mathematics::WorldPosition& point, float width,
                                                     uint32_t pixelsWide, uint32_t pixelsHigh) const
{
    if (!point.IsFinite() || !pixelsWide || !pixelsHigh || !(width >= 0.1f && width <= 100.0f))
        return {};
    const float height = width * static_cast<float>(pixelsHigh) / static_cast<float>(pixelsWide);
    if (Orthographic)
        return GameImageFrame{point, {}, width, height, true};

    // PlaneSpriteUv has its top row at +Z and its face normal at +Y.
    const auto turn = Mathematics::Quaternion::FromAxisAngle({1, 0, 0}, -std::numbers::pi_v<float> * 0.5f);
    return GameImageFrame{point + Rotation.Rotate({0, height * 0.5f, 0}), Rotation * turn, width, height, false};
}

std::optional<Mathematics::Rect> GamePicture::ProjectImage(const GameImageFrame& image) const
{
    const auto delta = image.Center - Eye;
    const auto center = EyeToClip.Transform({delta.x, delta.y, delta.z, 1});
    if (!(center.w > 0 && center.z >= 0 && center.z <= center.w))
        return {};
    // The preview faces the current camera. Project the span as a direction
    // so a corner outside the picture does not make the entire image vanish.
    const auto size = Rotation.Rotate({image.Width, image.Height, 0});
    const auto clip = EyeToClip.Transform({size.x, size.y, size.z, 0});
    const float w = std::abs(clip.x), h = std::abs(clip.y);
    if (!(w > 0 && h > 0 && std::abs(center.x) < center.w + w * 0.5f && std::abs(center.y) < center.w + h * 0.5f))
        return {};
    const auto scale = Extent * (0.5f / center.w);
    return Mathematics::Rect{
        Offset.x + (center.w + center.x - w * 0.5f) * scale.x,
        Offset.y + (center.w - center.y - h * 0.5f) * scale.y,
        w * scale.x, h * scale.y};
}

void GamePicture::Crop(uint32_t paddedWidth, uint32_t paddedHeight, Mathematics::Vector2 origin,
                       float width, float height)
{
    Mathematics::Matrix4x4 crop;
    crop[0][0] = static_cast<float>(paddedWidth) / width;
    crop[1][1] = static_cast<float>(paddedHeight) / height;
    crop[3][0] = crop[0][0] - 1 - 2 * origin.x / width;
    crop[3][1] = 1 - crop[1][1] + 2 * origin.y / height;
    EyeToClip = crop * EyeToClip;
}

std::optional<Mathematics::WorldRay> GamePicture::ToRay(Mathematics::Vector2 point) const
{
    const auto pixel = point - Offset;
    if (!(pixel.x >= 0 && pixel.y >= 0 && pixel.x < Extent.x && pixel.y < Extent.y))
        return {};
    const auto ray = Mathematics::MakePictureRay(Mathematics::Inverse(EyeToClip), pixel, Extent);
    const auto origin = Eye + ray.origin;
    if (!origin.IsFinite() || !(ray.direction.LengthSquared() > 0.99f))
        return {};
    return Mathematics::WorldRay{origin, ray.direction};
}

std::optional<Mathematics::Vector2> GamePicture::Project(const Mathematics::WorldPosition& position) const
{
    const auto delta = position - Eye;
    const auto clip = EyeToClip.Transform({delta.x, delta.y, delta.z, 1});
    if (!(clip.w > 0 && clip.z >= 0 && clip.z <= clip.w &&
          std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w))
        return {};
    return Mathematics::Vector2{
        Offset.x + (0.5f + 0.5f * clip.x / clip.w) * Extent.x,
        Offset.y + (0.5f - 0.5f * clip.y / clip.w) * Extent.y};
}
} // namespace GameEngine::Editor
