#include "Engine/Rendering/Camera.h"

#include "Components/Transform.h"
#include "Engine/Rendering/CameraAntiAliasing.h"
#include "Engine/Rendering/CameraAspectRatio.h"
#include "Engine/Rendering/CameraExposureHelpers.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Angle.h"
#include "Mathematics/MatrixOps.h"
#include "Logger/Logger.h"
#include "Rendering/Common/Math.h"
#include "Rendering/Core/HzbCullingStrategy.h"

#include <algorithm>
#include <atomic>

namespace GameEngine::Engine::Renderer { using namespace ::GameEngine::Rendering; }

namespace GameEngine::Engine::Renderer {
using namespace ::GameEngine::Rendering;

void Camera::SetPose(const Mathematics::Matrix4x4& basis, const Mathematics::WorldPosition& eye)
{
    m_WorldTransform = basis;
    m_WorldTransform[3][0] = static_cast<float>(eye.X);
    m_WorldTransform[3][1] = static_cast<float>(eye.Y);
    m_WorldTransform[3][2] = static_cast<float>(eye.Z);
    m_Eye = eye;
}

Mathematics::Matrix4x4 Camera::ComputeViewMatrix() const
{
    return Mathematics::Inverse(m_WorldTransform);
}

Mathematics::Matrix4x4 Camera::ComputeProjectionMatrix(float aspectRatio,
                                                       std::optional<float> orthoHeightOverride) const
{
    const float safeAspect = std::max(aspectRatio, 0.0001f);
    if (params.Perspective)
    {
        const float effectiveFovDeg =
            (params.FisheyeEnabled && params.FisheyeStrength > 1.0e-4f)
                ? Components::ComputeFisheyeRenderFovYDeg(params.FovY, params.FisheyeStrength, params.FisheyeCircular)
                : params.FovY;
        const float fovRad = Mathematics::ToRadians(effectiveFovDeg);
        const float squeeze = std::clamp(params.AnamorphicSqueeze, 1.0f, 4.0f);
        return Mathematics::MakePerspectiveLH_ZO_ReverseZ(fovRad, safeAspect * squeeze, params.NearZ, params.FarZ);
    }

    const float requestedHeight = orthoHeightOverride.value_or(params.OrthographicSize);
    const float orthoHeight = std::max(requestedHeight, 0.0001f);
    const float halfH = orthoHeight * 0.5f;
    const float halfW = halfH * safeAspect;
    return Mathematics::MakeOrthographicLH_ZO_ReverseZ(-halfW, halfW, -halfH, halfH, params.NearZ, params.FarZ);
}

Mathematics::Matrix4x4 Camera::ComputeViewProjectionMatrix(float aspectRatio,
                                                           std::optional<float> orthoHeightOverride) const
{
    return ComputeProjectionMatrix(aspectRatio, orthoHeightOverride) * ComputeViewMatrix();
}

Rendering::CameraData Camera::ToCameraData(float aspectRatio,
                                           std::optional<float> orthoHeightOverride) const
{
    const Mathematics::Matrix4x4 viewM = ComputeViewMatrix();
    const Mathematics::Matrix4x4 projM = ComputeProjectionMatrix(aspectRatio, orthoHeightOverride);
    const Mathematics::Matrix4x4 viewProjM = projM * viewM;

    Rendering::CameraData data{};
    data.view = viewM;
    data.proj = projM;
    data.viewProj = viewProjM;

    data.cameraPos.w = 0.0f;
    Engine::Renderer::SetCameraEye(data, m_Eye);

    return data;
}

Rendering::CameraRanges Camera::ToCameraRanges() const
{
    if (params.NearZ > 0.0f && params.FarZ > params.NearZ)
        return {params.NearZ, params.FarZ};

    // The game camera calls this every frame: report each entity once, not once per frame.
    static std::atomic<ECS::EntityHandle> s_LastReportedEntity{ECS::EntityHandle{}};
    const Components::Camera defaults{};
    if (s_LastReportedEntity.exchange(entity) != entity)
    {
        Logger::Log::Error("Camera on entity={} has NearZ {} and FarZ {}: NearZ must be above 0 and FarZ above "
                           "NearZ. Set them in the Camera component; until then it draws with NearZ {} and FarZ {}.",
                           entity.ToString(), params.NearZ, params.FarZ, defaults.NearZ, defaults.FarZ);
    }
    return {defaults.NearZ, defaults.FarZ};
}

namespace
{
// The render snapshot of the camera of `entity`.
Camera SnapshotCamera(ECS::World& world, ECS::EntityHandle entity, const Components::Camera& component)
{
    Camera result{};
    // A WorldTransform that holds no pose yet gives way to the camera's own Transform.
    const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
    const bool hasLocal = world.HasComponent<Components::Transform>(entity);
    if (worldXf && worldXf->HoldsPose(hasLocal))
    {
        result.SetPose(worldXf->ToMatrix4x4(Mathematics::Vector3{}), worldXf->GetPosition());
    }
    else if (hasLocal)
    {
        if (auto* xf = world.GetComponent<Components::Transform>(entity))
            result.SetPose(xf->ToMatrix4x4(Mathematics::Vector3{}), xf->GetPosition());
    }
    result.params = component;
    result.entity = entity;
    // The snapshot holds the density this frame renders at; the component holds the authored intent.
    if (result.params.PixelPerfect && !result.params.Perspective)
        result.params.PixelPerfectPixelsPerUnit = ResolvePixelPerfectPixelsPerUnit(world, result.params);
    return result;
}
} // namespace

std::optional<Camera> FindActiveCamera(ECS::World& world)
{
    std::optional<Camera> result;
    auto q = world.Query<ECS::Read<Components::Camera>>();
    q.Each([&](ECS::EntityHandle e, const Components::Camera& cam)
    {
        if (!result)
            result = SnapshotCamera(world, e, cam);
    });
    return result;
}

std::optional<Camera> FindCamera(ECS::World& world, ECS::EntityHandle entity)
{
    if (!world.IsValid(entity))
        return std::nullopt;
    const auto* component = world.GetComponent<Components::Camera>(entity);
    if (!component)
        return std::nullopt;
    return SnapshotCamera(world, entity, *component);
}

GameCameraViewState ApplyGameCameraToView(RenderServices& rs, Rendering::ViewId view, Rendering::CameraId cameraId,
                                          const Camera& camera, uint64 worldId, uint32_t width, uint32_t height)
{
    ViewRegistry& views = rs.Views();
    DeclareGameCameraView(views, view, &camera);
    views.SetViewWorldId(view, worldId);
    // Two-phase HZB occlusion, default on; GE_HZB_OCCLUSION=0 reverts to frustum-only.
    views.SetViewCullingStrategy(view, Rendering::MakeDefaultOcclusionStrategyOrNull());

    GameCameraViewState state{};
    const CameraAspectResolution aspect = ResolveCameraAspect(camera.params, width, height);
    state.SampleCount = ApplyCameraAntiAliasing(rs, view, camera, aspect).SampleCount;
    state.Letterboxed = aspect.letterbox.active;
    state.IncludeUIInPostProcessing = camera.params.IncludeUIInPostProcessing;
    ApplyActiveCameraAspect(rs, view, cameraId, camera, width, height);
    views.SetCameraVolumeLayers(cameraId, camera.params.VolumeLayers);
    views.SetCameraExposure(cameraId, ToCameraExposure(camera.params));
    // An explicit render scale pins the view to it, outside the dynamic controller; 0 follows the engine default.
    views.SetViewRenderScale(view, camera.params.RenderScale > 0.0f ? std::optional<float>(camera.params.RenderScale)
                                                                    : std::nullopt);
    return state;
}

void DeclareGameCameraView(ViewRegistry& views, Rendering::ViewId view, const Camera* activeCamera)
{
    if (!activeCamera)
        return;
    views.RequestViewFrame(view);
    views.SetViewRenderLayerMask(view, activeCamera->params.VisibleLayers);
    views.SetViewWorldPaused(view, activeCamera->params.WorldDrawingPaused);
    views.SetViewWorldPauseFollowsActiveCamera(view);
}

void ApplyActiveCameraWorldPause(ViewRegistry& views, ECS::World& world)
{
    if (const std::optional<Camera> activeCamera = FindActiveCamera(world))
        views.SetActiveCameraViewsWorldPaused(world.GetWorldId(), activeCamera->params.WorldDrawingPaused);
}

} // namespace GameEngine::Engine::Renderer
