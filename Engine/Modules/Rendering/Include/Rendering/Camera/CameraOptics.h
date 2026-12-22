#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

namespace GameEngine
{
namespace Rendering
{

enum class FisheyeProjection : uint32
{
    Equidistant = 0,
    Equisolid = 1,
    Stereographic = 2,
    Orthographic = 3,
};

// OpenCV Brown-Conrady optical lens distortion and fisheye parameters.
struct LensDistortionParams
{
    bool Enabled = false;
    float32 K1 = 0.0f;
    float32 K2 = 0.0f;
    float32 K3 = 0.0f;
    float32 P1 = 0.0f;
    float32 P2 = 0.0f;
    // Normalized principal point shift in screen UV space around (0.5, 0.5).
    float32 PrincipalOffsetX = 0.0f;
    float32 PrincipalOffsetY = 0.0f;
    // Optical fisheye projection parameters.
    bool FisheyeEnabled = false;
    FisheyeProjection FisheyeModel = FisheyeProjection::Equidistant;
    float32 FisheyeStrength = 1.0f;
    bool FisheyeCircular = false;
};

/// True when either Brown-Conrady distortion or fisheye projection has a non-identity effect.
bool HasActiveOpticsDistortion(const LensDistortionParams& params);

struct StereoCameraParams
{
    bool Enabled = false;
    float32 IpdMeters = 0.064f;
    float32 ConvergenceMeters = 5.0f;
};

enum class StereoEye : uint8
{
    Left = 0,
    Right = 1
};

struct StereoEyeView
{
    Mathematics::Vector3 EyePosition{0.0f, 0.0f, 0.0f};
    Mathematics::Matrix4x4 ViewMatrix;
    Mathematics::Matrix4x4 ProjMatrix;
    Mathematics::Matrix4x4 ViewProjMatrix;
};

struct StereoRigViews
{
    StereoEyeView Left;
    StereoEyeView Right;
};

/// Applies forward Brown-Conrady radial + tangential distortion to normalized camera-plane coords (x = X/Z, y = Y/Z).
Mathematics::Vector2 DistortNormalizedPoint(const Mathematics::Vector2& undistorted, const LensDistortionParams& params);

/// Inverts Brown-Conrady distortion using damped Newton-Raphson iterations.
Mathematics::Vector2 UndistortNormalizedPoint(const Mathematics::Vector2& distorted,
                                              const LensDistortionParams& params,
                                              uint32 maxIterations = 12u,
                                              float32 tolerance = 1.0e-6f);

/// Maps an undistorted screen UV in [0,1]^2 through Brown-Conrady lens distortion into distorted UV space.
Mathematics::Vector2 DistortScreenUv(const Mathematics::Vector2& uv,
                                     float32 aspectRatio,
                                     float32 tanHalfFovY,
                                     const LensDistortionParams& params);

/// Maps a distorted screen UV in [0,1]^2 back to the undistorted rectilinear scene UV.
Mathematics::Vector2 UndistortScreenUv(const Mathematics::Vector2& distortedUv,
                                       float32 aspectRatio,
                                       float32 tanHalfFovY,
                                       const LensDistortionParams& params,
                                       uint32 maxIterations = 12u,
                                       float32 tolerance = 1.0e-6f);

/// Builds LH (+Z forward, +Y up) reverse-Z off-axis asymmetric frustum projection matrix.
Mathematics::Matrix4x4 MakeOffAxisPerspectiveLH_ZO_ReverseZ(
    float32 left, float32 right, float32 bottom, float32 top, float32 nearZ, float32 farZ);

/// Derives synchronized left and right eye views with parallel optical axes and asymmetric convergence frustums.
StereoRigViews DeriveStereoViews(const Mathematics::Vector3& centerPosition,
                                 const Mathematics::Quaternion& rotation,
                                 float32 fovYDegrees,
                                 float32 aspectRatio,
                                 float32 nearZ,
                                 float32 farZ,
                                 const StereoCameraParams& params);

/// Unprojects a distorted screen UV in [0,1]^2 into a world-space ray origin & normalized direction.
void UnprojectDistortedScreenUvToRay(const Mathematics::Vector2& distortedUv,
                                     float32 aspectRatio,
                                     float32 tanHalfFovY,
                                     const LensDistortionParams& params,
                                     const Mathematics::Matrix4x4& invView,
                                     Mathematics::Vector3& outOrigin,
                                     Mathematics::Vector3& outDir);

} // namespace Rendering
} // namespace GameEngine
