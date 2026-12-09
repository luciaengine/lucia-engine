#pragma once

#include "Components/Rendering/Camera.h"
#include "Rendering/Camera/CameraTypes.h"

#include <nlohmann/json.hpp>

#include <cstdint>

namespace GameEngine
{
struct SceneViewCameraPose;
} // namespace GameEngine

namespace GameEngine::Editor
{

// The Scene View pose half of the `get_camera` debug response: position [x, y, z] in doubles, yawDeg,
// pitchDeg, distance and is2D.
nlohmann::json DescribeSceneViewPose(const SceneViewCameraPose& pose);

// The pose fields that `set_camera` and `move_camera` take: position [x, y, z] read as doubles, yawDeg,
// pitchDeg and distance. A field that `params` omits keeps its value in `pose`.
void ReadSceneViewPoseParams(const nlohmann::json& params, SceneViewCameraPose& pose);

// The projection half of the `get_camera` debug response.
//
// A pose alone cannot convert screen pixels to world meters — that needs the
// field of view, and the FOV every projection in this engine is built from is
// the VERTICAL one (MakePerspectiveLH_ZO_ReverseZ takes fovYRadians). A caller
// that reads a single "fov" number as horizontal measures a scene that is
// aspect-ratio wide of the truth, so this reports the vertical angle under a
// name that says so, and reports the horizontal angle itself rather than
// leaving the caller to derive it.
//
// Projection values come from the selected view's declared matrix, never from
// settings that may have been clamped or overridden on the way in. Declaration
// does not prove that the GPU completed or presented the frame.
//
// The viewport pixels are provenance for aspect, not its source. Aspect presets
// and letterboxing can make the matrix aspect differ from the panel ratio.
// Orthographic projections report orthoHeight and omit both angle fields.
nlohmann::json DescribeCameraProjection(const Mathematics::Matrix4x4& proj,
                                        std::uint32_t viewportWidthPx,
                                        std::uint32_t viewportHeightPx);

// Game View uses its declared camera matrix, including roll, rather than the
// Scene View orbit pose. The world transform is a column-major 4x4 matrix. The
// exposure reports the camera's mode and, under Auto, its meter ("picture" or
// "lights"; null in the other modes).
nlohmann::json DescribeGameViewCamera(const Rendering::CameraData& camera,
                                      Components::ExposureMode mode,
                                      Components::ExposureMeter meter,
                                      std::uint32_t viewportWidthPx,
                                      std::uint32_t viewportHeightPx);

// A completed GPU meter sample has its own frame provenance, independent of
// the latest camera declaration. Invalid scales have no reportable sample.
nlohmann::json DescribeMeteredExposure(float linearScale, std::uint64_t frameIndex);

} // namespace GameEngine::Editor
