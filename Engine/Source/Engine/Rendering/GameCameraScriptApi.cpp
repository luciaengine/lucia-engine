#include "Rendering/GameCameraScriptApi.h"

#include "Core/Engine.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/CameraAspectRatio.h"
#include "Input/InputSystem.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Ray.h"
#include "Mathematics/RectInt.h"

#include <cmath>
#include <cstdint>
#include <optional>

namespace GameEngine::Rendering::Script
{

namespace
{

// The pixels of the surface that show the picture, as the host draws them: all of the surface, or the
// letterbox rect between the black bars, rounded to whole pixels.
Mathematics::RectInt ResolveDrawnPicture(const Engine::Renderer::ViewLetterbox& letterbox, uint32 pixelWidth,
                                         uint32 pixelHeight)
{
    if (!letterbox.active)
        return {0, 0, static_cast<int32_t>(pixelWidth), static_cast<int32_t>(pixelHeight)};
    return {static_cast<int32_t>(letterbox.x), static_cast<int32_t>(letterbox.y), static_cast<int32_t>(letterbox.width),
            static_cast<int32_t>(letterbox.height)};
}

} // namespace

bool ScreenPointToRay(ECS::World& world, Mathematics::Vector2 point, WorldRay& ray)
{
    // The host gives the surface to the input system that gives the game the pointer, in the same units.
    const Input::InputSystem* input = EngineCore::GetInstance().GetRuntimeInput();
    if (!input)
        return false;
    const float pixelsPerUnit = input->GetPlaySurfacePixelsPerUnit();
    const Mathematics::Vector2 surface = input->GetPlaySurfaceSize();
    const auto pixelWidth = static_cast<uint32>(std::lround(surface.x * pixelsPerUnit));
    const auto pixelHeight = static_cast<uint32>(std::lround(surface.y * pixelsPerUnit));
    if (pixelWidth == 0 || pixelHeight == 0)
        return false;

    const std::optional<Engine::Renderer::Camera> camera = Engine::Renderer::FindActiveCamera(world);
    // An orthographic pixel-perfect camera draws at an integer zoom that only the editor's Game View applies.
    if (!camera || (camera->params.PixelPerfect && !camera->params.Perspective))
        return false;

    // The host draws in whole pixels, so the point is tested and unprojected in them.
    const Engine::Renderer::CameraAspectResolution aspect =
        Engine::Renderer::ResolveCameraAspect(camera->params, pixelWidth, pixelHeight);
    const Mathematics::RectInt picture = ResolveDrawnPicture(aspect.letterbox, pixelWidth, pixelHeight);
    const Mathematics::Vector2 pixel(point.x * pixelsPerUnit, point.y * pixelsPerUnit);
    // A point off the surface, or not finite, fails here: the integer conversion below is defined only on the surface.
    const bool onSurface = pixel.x >= 0.0f && pixel.x < static_cast<float>(pixelWidth) && pixel.y >= 0.0f &&
                           pixel.y < static_cast<float>(pixelHeight);
    if (!onSurface)
        return false;
    if (!picture.Contains(static_cast<int32_t>(std::floor(pixel.x)), static_cast<int32_t>(std::floor(pixel.y))))
        return false;

    // The ray is built about the eye and moved onto it in double, so it holds far from the origin.
    Mathematics::Matrix4x4 rotation = camera->WorldTransform();
    rotation[3] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    const Mathematics::Matrix4x4 clipToEyeSpace =
        rotation * Mathematics::Inverse(camera->ComputeProjectionMatrix(aspect.projectionAspect));
    const Mathematics::Ray3D eyeRay = Mathematics::MakePictureRay(
        clipToEyeSpace, pixel - Mathematics::Vector2(static_cast<float>(picture.X), static_cast<float>(picture.Y)),
        Mathematics::Vector2(static_cast<float>(picture.Width), static_cast<float>(picture.Height)));
    ray.origin = camera->Eye() + eyeRay.origin;
    ray.direction = eyeRay.direction;
    return true;
}

bool WorldToScreenPoint(ECS::World& world, Mathematics::WorldPosition worldPoint, ScreenPoint& screenPoint)
{
    screenPoint = ScreenPoint{};
    if (!std::isfinite(worldPoint.X) || !std::isfinite(worldPoint.Y) || !std::isfinite(worldPoint.Z))
        return false;

    const Input::InputSystem* input = EngineCore::GetInstance().GetRuntimeInput();
    if (!input)
        return false;
    const float pixelsPerUnit = input->GetPlaySurfacePixelsPerUnit();
    const Mathematics::Vector2 surface = input->GetPlaySurfaceSize();
    const auto pixelWidth = static_cast<uint32>(std::lround(surface.x * pixelsPerUnit));
    const auto pixelHeight = static_cast<uint32>(std::lround(surface.y * pixelsPerUnit));
    if (pixelWidth == 0 || pixelHeight == 0 || pixelsPerUnit <= 0.0f)
        return false;

    const std::optional<Engine::Renderer::Camera> camera = Engine::Renderer::FindActiveCamera(world);
    if (!camera || (camera->params.PixelPerfect && !camera->params.Perspective))
        return false;

    const Engine::Renderer::CameraAspectResolution aspect =
        Engine::Renderer::ResolveCameraAspect(camera->params, pixelWidth, pixelHeight);
    const Mathematics::RectInt picture = ResolveDrawnPicture(aspect.letterbox, pixelWidth, pixelHeight);
    if (picture.Width <= 0 || picture.Height <= 0)
        return false;

    // Subtract the eye in double precision so projection remains accurate far from the origin.
    const Mathematics::WorldPosition eye = camera->Eye();
    const double relX = worldPoint.X - eye.X;
    const double relY = worldPoint.Y - eye.Y;
    const double relZ = worldPoint.Z - eye.Z;
    Mathematics::Matrix4x4 rotation = camera->WorldTransform();
    rotation[3] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    const Mathematics::Matrix4x4 viewRot = Mathematics::Inverse(rotation);
    const glm::vec4 viewPos =
        viewRot.GetGLM() * glm::vec4(static_cast<float>(relX), static_cast<float>(relY), static_cast<float>(relZ), 1.0f);
    const glm::vec4 clip = camera->ComputeProjectionMatrix(aspect.projectionAspect).GetGLM() * viewPos;

    screenPoint.inFront = clip.w > 1e-6f;
    if (!screenPoint.inFront)
    {
        screenPoint.depth = clip.z;
        return true;
    }

    const float ndcX = clip.x / clip.w;
    const float ndcY = clip.y / clip.w;
    const float ndcZ = clip.z / clip.w;
    const float pixelX = static_cast<float>(picture.X) + (ndcX * 0.5f + 0.5f) * static_cast<float>(picture.Width);
    const float pixelY = static_cast<float>(picture.Y) + (0.5f - ndcY * 0.5f) * static_cast<float>(picture.Height);
    screenPoint.position = Mathematics::Vector2(pixelX / pixelsPerUnit, pixelY / pixelsPerUnit);
    screenPoint.depth = ndcZ;
    return true;
}

} // namespace GameEngine::Rendering::Script
