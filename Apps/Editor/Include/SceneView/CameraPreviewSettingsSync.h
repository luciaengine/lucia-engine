#pragma once

#include "Engine/Rendering/AntiAliasing.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/VolumetricFogTypes.h"
#include "Rendering/Camera/CameraTypes.h"
#include "SceneView/SceneViewCameraPose.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace GameEngine
{
namespace ECS
{
class World;
struct EntityHandle;
} // namespace ECS

namespace Engine::Renderer
{
class RenderServices;
} // namespace Engine::Renderer

namespace Editor
{

/// Snapshot of a Scene View viewport's rendering settings so a camera/bookmark preview view
/// renders with matching post-processing, exposure, anti-aliasing, layers, and clear state.
struct ViewportPreviewRenderSettings
{
    bool HasPostProcess = false;
    Engine::Renderer::PostProcessSettings PostProcess{};
    bool HasVolumetricFogOverride = false;
    std::vector<Engine::Renderer::VolumetricFogLocalVolume> VolumetricFogVolumes;

    bool AntiAliasingEnabled = false;
    Engine::Renderer::AntiAliasingMode AntiAliasingMode = Engine::Renderer::AntiAliasingMode::Off;
    uint32_t TaaSequenceLength = 8;

    Rendering::RenderLayerMask RenderLayerMask = Rendering::RenderLayerMask::All();
    Rendering::ViewClearConfig ClearConfig{};
    bool HasClearConfig = false;

    bool HasCameraExposure = false;
    Engine::Renderer::ViewRegistry::CameraExposure CameraExposure{};

    bool DropEditorHidden = true;
};

/// Captures the active viewport rendering settings from \p sourceViewId / \p sourceCameraId.
ViewportPreviewRenderSettings CaptureViewportPreviewRenderSettings(
    const Engine::Renderer::RenderServices& rs,
    Rendering::ViewId sourceViewId,
    Rendering::CameraId sourceCameraId,
    uint64_t worldId);

/// Applies \p settings onto \p previewViewId / \p previewCameraId so preview renders match
/// the viewport's post-processing, anti-aliasing, exposure, clear state, and layer filtering.
/// When \p cameraRenderLayers is provided, the preview layer mask is intersected with it.
void ApplyViewportPreviewRenderSettings(
    Engine::Renderer::RenderServices& rs,
    Rendering::ViewId previewViewId,
    Rendering::CameraId previewCameraId,
    const ViewportPreviewRenderSettings& settings,
    std::optional<Rendering::RenderLayerMask> cameraRenderLayers = std::nullopt);

/// Builds a SceneViewCameraPose matching a Camera entity's world transform.
/// Returns std::nullopt if the entity is invalid or lacks Transform / Camera components.
std::optional<SceneViewCameraPose> BuildPreviewPoseFromCameraEntity(
    const ECS::World& world,
    ECS::EntityHandle entity);

} // namespace Editor
} // namespace GameEngine
