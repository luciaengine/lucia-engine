#include "SceneView/CameraPreviewSettingsSync.h"

#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/VectorOps.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Editor
{

ViewportPreviewRenderSettings CaptureViewportPreviewRenderSettings(
    const Engine::Renderer::RenderServices& rs,
    Rendering::ViewId sourceViewId,
    Rendering::CameraId sourceCameraId,
    uint64_t worldId)
{
    ViewportPreviewRenderSettings out{};
    const auto& views = rs.Views();

    if (sourceViewId != 0)
    {
        out.PostProcess = rs.GetEffectivePostProcessSettings(sourceViewId, worldId);
        out.HasPostProcess = true;

        if (const auto* fogOverride = views.FindViewVolumetricFogVolumesOverride(sourceViewId))
        {
            out.HasVolumetricFogOverride = true;
            out.VolumetricFogVolumes = *fogOverride;
        }

        if (const auto* aa = views.FindViewAntiAliasing(sourceViewId))
        {
            out.AntiAliasingEnabled = aa->Enabled;
            out.AntiAliasingMode = aa->Mode;
            out.TaaSequenceLength = std::max(aa->SequenceLength, 1u);
        }

        if (const Rendering::ViewDesc* desc = views.FindViewDesc(sourceViewId))
        {
            out.RenderLayerMask = desc->renderLayerMask;
            out.ClearConfig.clearColor = desc->targets.clearColor;
            out.ClearConfig.clearColorValue = desc->targets.clearColorValue;
            out.ClearConfig.clearDepth = desc->targets.clearDepth;
            out.ClearConfig.clearDepthValue = desc->targets.clearDepthValue;
            out.ClearConfig.clearStencil = desc->targets.clearStencil;
            out.ClearConfig.clearStencilValue = desc->targets.clearStencilValue;
            out.HasClearConfig = desc->targets.clearColor || desc->targets.clearDepth;
            out.DropEditorHidden = desc->DropsEditorHidden();
        }
    }

    if (sourceCameraId != 0)
    {
        if (const auto* exposure = views.FindCameraExposure(sourceCameraId))
        {
            out.HasCameraExposure = true;
            out.CameraExposure = *exposure;
        }
    }

    return out;
}

void ApplyViewportPreviewRenderSettings(
    Engine::Renderer::RenderServices& rs,
    Rendering::ViewId previewViewId,
    Rendering::CameraId previewCameraId,
    const ViewportPreviewRenderSettings& settings,
    std::optional<Rendering::RenderLayerMask> cameraRenderLayers)
{
    if (previewViewId == 0)
        return;

    auto& views = rs.Views();

    Rendering::RenderLayerMask effectiveLayers = settings.RenderLayerMask;
    if (cameraRenderLayers.has_value())
    {
        effectiveLayers = Rendering::RenderLayerMask{
            effectiveLayers.Bits & cameraRenderLayers->Bits};
    }
    views.SetViewRenderLayerMask(previewViewId, effectiveLayers);
    views.SetViewDropsEditorHidden(previewViewId, settings.DropEditorHidden);

    if (settings.HasClearConfig)
        views.SetViewClearConfig(previewViewId, settings.ClearConfig);

    if (settings.HasPostProcess)
        views.SetViewPostProcessOverride(previewViewId, settings.PostProcess);

    if (settings.HasVolumetricFogOverride)
        views.SetViewVolumetricFogVolumesOverride(previewViewId, settings.VolumetricFogVolumes);
    else
        views.ClearViewVolumetricFogVolumesOverride(previewViewId);

    // Spatial AA modes (FXAA/SMAA) apply directly to one-shot previews without temporal jitter artifacts;
    // disable temporal jitter accumulation on single-frame previews so they stay crisp.
    const bool spatialAa =
        settings.AntiAliasingEnabled &&
        (settings.AntiAliasingMode == Engine::Renderer::AntiAliasingMode::FXAA ||
         settings.AntiAliasingMode == Engine::Renderer::AntiAliasingMode::SMAA);
    views.SetViewAntiAliasing(previewViewId, spatialAa,
                              spatialAa ? settings.AntiAliasingMode : Engine::Renderer::AntiAliasingMode::Off,
                              settings.TaaSequenceLength);

    if (previewCameraId != 0 && settings.HasCameraExposure)
        views.SetCameraExposure(previewCameraId, settings.CameraExposure);
}

std::optional<SceneViewCameraPose> BuildPreviewPoseFromCameraEntity(
    const ECS::World& world,
    ECS::EntityHandle entity)
{
    if (!entity.IsValid())
        return std::nullopt;

    const auto* transform = world.GetComponent<Components::Transform>(entity);
    const auto* camera = world.GetComponent<Components::Camera>(entity);
    if (!transform || !camera)
        return std::nullopt;

    // Camera forward is local +Z in Lucia's left-handed coordinate system.
    const Vector3 rawForward = transform->Basis.Transform(Vector3(0.0f, 0.0f, 1.0f));
    const float lenSq = rawForward.LengthSquared();
    const Vector3 forward =
        (lenSq > 1e-12f) ? (rawForward * (1.0f / std::sqrt(lenSq))) : Vector3(0.0f, 0.0f, 1.0f);

    // SceneViewCameraPose convention: yaw 0 looks along +X, yaw 90 along +Z.
    const float yawRad = std::atan2(forward.z, forward.x);
    const float clampedY = std::clamp(forward.y, -1.0f, 1.0f);
    const float pitchRad = std::asin(clampedY);

    SceneViewCameraPose pose{};
    pose.Position = transform->Position;
    pose.YawDeg = yawRad * (180.0f / 3.14159265358979323846f);
    pose.PitchDeg = std::clamp(pitchRad * (180.0f / 3.14159265358979323846f), -89.0f, 89.0f);
    pose.Distance = camera->Perspective ? 5.0f : std::max(camera->OrthographicSize * 2.0f, 0.5f);
    pose.Is2D = !camera->Perspective;
    return pose;
}

} // namespace GameEngine::Editor
