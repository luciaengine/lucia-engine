#include "Rendering/Camera/CameraOptics.h"

#include "Mathematics/Angle.h"
#include "Mathematics/MatrixOps.h"

#include <algorithm>
#include <cmath>

namespace GameEngine
{
namespace Rendering
{

namespace
{

bool IsIdentityDistortion(const LensDistortionParams& params)
{
    return !params.Enabled ||
           (params.K1 == 0.0f && params.K2 == 0.0f && params.K3 == 0.0f &&
            params.P1 == 0.0f && params.P2 == 0.0f);
}

void EvaluateDistortionAndJacobian(float32 x,
                                   float32 y,
                                   const LensDistortionParams& params,
                                   float32& outXd,
                                   float32& outYd,
                                   float32& dXdDx,
                                   float32& dXdDy,
                                   float32& dYdDx,
                                   float32& dYdDy)
{
    const float32 r2 = x * x + y * y;
    const float32 r4 = r2 * r2;
    const float32 r6 = r4 * r2;
    const float32 radial = 1.0f + params.K1 * r2 + params.K2 * r4 + params.K3 * r6;
    const float32 dRadialDr2 = params.K1 + 2.0f * params.K2 * r2 + 3.0f * params.K3 * r4;

    outXd = x * radial + 2.0f * params.P1 * x * y + params.P2 * (r2 + 2.0f * x * x);
    outYd = y * radial + params.P1 * (r2 + 2.0f * y * y) + 2.0f * params.P2 * x * y;

    const float32 dRadialDx = dRadialDr2 * (2.0f * x);
    const float32 dRadialDy = dRadialDr2 * (2.0f * y);

    dXdDx = radial + x * dRadialDx + 2.0f * params.P1 * y + 6.0f * params.P2 * x;
    dXdDy = x * dRadialDy + 2.0f * params.P1 * x + 2.0f * params.P2 * y;
    dYdDx = y * dRadialDx + 2.0f * params.P1 * x + 2.0f * params.P2 * y;
    dYdDy = radial + y * dRadialDy + 6.0f * params.P1 * y + 2.0f * params.P2 * x;
}

} // namespace

Mathematics::Vector2 DistortNormalizedPoint(const Mathematics::Vector2& undistorted,
                                            const LensDistortionParams& params)
{
    if (IsIdentityDistortion(params))
    {
        return undistorted;
    }

    const float32 x = undistorted.x;
    const float32 y = undistorted.y;
    const float32 r2 = x * x + y * y;
    const float32 r4 = r2 * r2;
    const float32 r6 = r4 * r2;
    const float32 radial = 1.0f + params.K1 * r2 + params.K2 * r4 + params.K3 * r6;

    const float32 xd = x * radial + 2.0f * params.P1 * x * y + params.P2 * (r2 + 2.0f * x * x);
    const float32 yd = y * radial + params.P1 * (r2 + 2.0f * y * y) + 2.0f * params.P2 * x * y;
    return Mathematics::Vector2(xd, yd);
}

Mathematics::Vector2 UndistortNormalizedPoint(const Mathematics::Vector2& distorted,
                                              const LensDistortionParams& params,
                                              uint32 maxIterations,
                                              float32 tolerance)
{
    if (IsIdentityDistortion(params))
    {
        return distorted;
    }

    float32 x = distorted.x;
    float32 y = distorted.y;
    const float32 tolSq = tolerance * tolerance;

    for (uint32 iter = 0; iter < maxIterations; ++iter)
    {
        float32 xd = 0.0f;
        float32 yd = 0.0f;
        float32 j00 = 1.0f, j01 = 0.0f, j10 = 0.0f, j11 = 1.0f;
        EvaluateDistortionAndJacobian(x, y, params, xd, yd, j00, j01, j10, j11);

        const float32 errX = xd - distorted.x;
        const float32 errY = yd - distorted.y;
        if (errX * errX + errY * errY <= tolSq)
        {
            break;
        }

        const float32 det = j00 * j11 - j01 * j10;
        if (std::abs(det) < 1.0e-7f)
        {
            // Fall back to damped fixed-point update when Jacobian nears singularity.
            x -= 0.5f * errX;
            y -= 0.5f * errY;
            continue;
        }

        const float32 invDet = 1.0f / det;
        const float32 dx = ( j11 * errX - j01 * errY) * invDet;
        const float32 dy = (-j10 * errX + j00 * errY) * invDet;

        // Clamp step size so strong radial polynomials cannot overshoot out of convergence basin.
        const float32 stepSq = dx * dx + dy * dy;
        const float32 maxStep = 0.25f;
        const float32 scale = (stepSq > maxStep * maxStep) ? (maxStep / std::sqrt(stepSq)) : 1.0f;
        x -= dx * scale;
        y -= dy * scale;
    }

    return Mathematics::Vector2(x, y);
}

Mathematics::Vector2 DistortScreenUv(const Mathematics::Vector2& uv,
                                     float32 aspectRatio,
                                     float32 tanHalfFovY,
                                     const LensDistortionParams& params)
{
    if (!params.Enabled)
    {
        return uv;
    }

    const float32 safeAspect = std::max(aspectRatio, 1.0e-4f);
    const float32 safeTan = std::max(tanHalfFovY, 1.0e-4f);
    const float32 cx = 0.5f + params.PrincipalOffsetX;
    const float32 cy = 0.5f + params.PrincipalOffsetY;

    const float32 nx = (uv.x - cx) * 2.0f * safeTan * safeAspect;
    const float32 ny = (uv.y - cy) * 2.0f * safeTan;
    const Mathematics::Vector2 d = DistortNormalizedPoint(Mathematics::Vector2(nx, ny), params);

    const float32 outU = cx + d.x / (2.0f * safeTan * safeAspect);
    const float32 outV = cy + d.y / (2.0f * safeTan);
    return Mathematics::Vector2(outU, outV);
}

Mathematics::Vector2 UndistortScreenUv(const Mathematics::Vector2& distortedUv,
                                       float32 aspectRatio,
                                       float32 tanHalfFovY,
                                       const LensDistortionParams& params,
                                       uint32 maxIterations,
                                       float32 tolerance)
{
    if (!params.Enabled)
    {
        return distortedUv;
    }

    const float32 safeAspect = std::max(aspectRatio, 1.0e-4f);
    const float32 safeTan = std::max(tanHalfFovY, 1.0e-4f);
    const float32 cx = 0.5f + params.PrincipalOffsetX;
    const float32 cy = 0.5f + params.PrincipalOffsetY;

    const float32 nxd = (distortedUv.x - cx) * 2.0f * safeTan * safeAspect;
    const float32 nyd = (distortedUv.y - cy) * 2.0f * safeTan;
    const Mathematics::Vector2 u =
        UndistortNormalizedPoint(Mathematics::Vector2(nxd, nyd), params, maxIterations, tolerance);

    const float32 outU = cx + u.x / (2.0f * safeTan * safeAspect);
    const float32 outV = cy + u.y / (2.0f * safeTan);
    return Mathematics::Vector2(outU, outV);
}

Mathematics::Matrix4x4 MakeOffAxisPerspectiveLH_ZO_ReverseZ(
    float32 left, float32 right, float32 bottom, float32 top, float32 nearZ, float32 farZ)
{
    const float32 width = std::max(right - left, 1.0e-6f);
    const float32 height = std::max(top - bottom, 1.0e-6f);
    const float32 invDepth = 1.0f / std::max(farZ - nearZ, 1.0e-5f);

    glm::mat4 m(0.0f);
    m[0][0] = (2.0f * nearZ) / width;
    m[1][1] = (2.0f * nearZ) / height;
    m[2][0] = -(right + left) / width;
    m[2][1] = -(top + bottom) / height;
    m[2][2] = -nearZ * invDepth;
    m[2][3] = 1.0f;
    m[3][2] = (nearZ * farZ) * invDepth;
    return Mathematics::Matrix4x4(m);
}

StereoRigViews DeriveStereoViews(const Mathematics::Vector3& centerPosition,
                                 const Mathematics::Quaternion& rotation,
                                 float32 fovYDegrees,
                                 float32 aspectRatio,
                                 float32 nearZ,
                                 float32 farZ,
                                 const StereoCameraParams& params)
{
    const float32 safeNear = std::max(nearZ, 1.0e-4f);
    const float32 safeFar = std::max(farZ, safeNear + 1.0f);
    const float32 safeAspect = std::max(aspectRatio, 1.0e-4f);
    const float32 safeFovRad = Mathematics::ToRadians(std::clamp(fovYDegrees, 1.0f, 175.0f));
    const float32 convergence = std::max(params.ConvergenceMeters, safeNear + 1.0e-2f);
    const float32 halfIpd = 0.5f * std::max(params.IpdMeters, 0.0f);

    // Lucia uses left-handed +X right, +Y up, +Z forward.
    const Mathematics::Vector3 rightAxis = rotation.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f)).Normalize();
    const Mathematics::Vector3 upAxis = rotation.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f)).Normalize();
    const Mathematics::Vector3 forwardAxis = rotation.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f)).Normalize();

    const float32 halfH = safeNear * std::tan(0.5f * safeFovRad);
    const float32 halfW = halfH * safeAspect;
    const float32 frustumShift = (halfIpd * safeNear) / convergence;

    StereoRigViews rig{};

    rig.Left.EyePosition = centerPosition - rightAxis * halfIpd;
    rig.Left.ViewMatrix = Mathematics::MakeLookAtLH(rig.Left.EyePosition, rig.Left.EyePosition + forwardAxis, upAxis);
    rig.Left.ProjMatrix = MakeOffAxisPerspectiveLH_ZO_ReverseZ(
        -halfW + frustumShift, halfW + frustumShift, -halfH, halfH, safeNear, safeFar);
    rig.Left.ViewProjMatrix = rig.Left.ProjMatrix * rig.Left.ViewMatrix;

    rig.Right.EyePosition = centerPosition + rightAxis * halfIpd;
    rig.Right.ViewMatrix = Mathematics::MakeLookAtLH(rig.Right.EyePosition, rig.Right.EyePosition + forwardAxis, upAxis);
    rig.Right.ProjMatrix = MakeOffAxisPerspectiveLH_ZO_ReverseZ(
        -halfW - frustumShift, halfW - frustumShift, -halfH, halfH, safeNear, safeFar);
    rig.Right.ViewProjMatrix = rig.Right.ProjMatrix * rig.Right.ViewMatrix;

    return rig;
}

void UnprojectDistortedScreenUvToRay(const Mathematics::Vector2& distortedUv,
                                     float32 aspectRatio,
                                     float32 tanHalfFovY,
                                     const LensDistortionParams& params,
                                     const Mathematics::Matrix4x4& invView,
                                     Mathematics::Vector3& outOrigin,
                                     Mathematics::Vector3& outDir)
{
    const float32 safeAspect = std::max(aspectRatio, 1.0e-4f);
    const float32 safeTan = std::max(tanHalfFovY, 1.0e-4f);
    const Mathematics::Vector2 undistortedUv =
        UndistortScreenUv(distortedUv, safeAspect, safeTan, params);
    const float32 ndcX = undistortedUv.x * 2.0f - 1.0f;
    const float32 ndcY = 1.0f - undistortedUv.y * 2.0f;

    const glm::vec3 dirView = glm::normalize(glm::vec3(ndcX * safeTan * safeAspect, ndcY * safeTan, 1.0f));
    const glm::vec4 worldDir4 = invView.GetGLM() * glm::vec4(dirView, 0.0f);
    outOrigin = Mathematics::Vector3{invView[3][0], invView[3][1], invView[3][2]};
    outDir = Mathematics::Vector3{worldDir4.x, worldDir4.y, worldDir4.z}.NormalizeOr(
        Mathematics::Vector3{0.0f, 0.0f, 1.0f});
}

} // namespace Rendering
} // namespace GameEngine
