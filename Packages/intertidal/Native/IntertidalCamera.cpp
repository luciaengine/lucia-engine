// Ported from jeantimex/Intertidal web/src/render/camera.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalCamera.h"

#include "Engine/Rendering/RenderOrigin.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Camera/CameraTypes.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Intertidal
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegreeToRad = kPi / 180.0f;
constexpr float kOrbitSpeed = 0.004f;
constexpr float kFollowRate = 12.0f;
constexpr float kYawLimitRad = 0.75f;
constexpr float kPitchMinRad = 0.24f;
constexpr float kPitchMaxRad = 1.35f;
constexpr float kDistanceMin = 0.55f;
constexpr float kDistanceMax = 1.75f;

Mathematics::Vector3 Cross(const Mathematics::Vector3& a, const Mathematics::Vector3& b) noexcept
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

} // namespace

IntertidalCamera::IntertidalCamera()
{
    UpdateAxes();
}

void IntertidalCamera::Home() noexcept
{
    m_HasExternalPose = false;
    m_Goal = Pose{};
    m_FovRad = 25.0f * kDegreeToRad;
}

void IntertidalCamera::Orbit(float dxPixels, float dyPixels) noexcept
{
    m_HasExternalPose = false;
    m_Goal.YawRad = std::clamp(m_Goal.YawRad - dxPixels * kOrbitSpeed, -kYawLimitRad, kYawLimitRad);
    m_Goal.PitchRad = std::clamp(m_Goal.PitchRad + dyPixels * kOrbitSpeed, kPitchMinRad, kPitchMaxRad);
}

void IntertidalCamera::Zoom(float factor) noexcept
{
    m_HasExternalPose = false;
    m_Goal.Distance = std::clamp(m_Goal.Distance * factor, kDistanceMin, kDistanceMax);
}

bool IntertidalCamera::Update(float dtSeconds) noexcept
{
    if (m_HasExternalPose)
        return false;

    const float remaining = std::abs(m_Goal.YawRad - m_Current.YawRad) +
                            std::abs(m_Goal.PitchRad - m_Current.PitchRad) +
                            std::abs(m_Goal.Distance - m_Current.Distance);
    if (remaining == 0.0f)
        return false;

    const bool arrives = remaining < 2e-4f;
    const float share = arrives ? 1.0f : (1.0f - std::exp(-std::max(dtSeconds, 0.0f) * kFollowRate));
    m_Current.YawRad += (m_Goal.YawRad - m_Current.YawRad) * share;
    m_Current.PitchRad += (m_Goal.PitchRad - m_Current.PitchRad) * share;
    m_Current.Distance += (m_Goal.Distance - m_Current.Distance) * share;
    if (arrives)
        m_Current = m_Goal;
    UpdateAxes();
    return true;
}

void IntertidalCamera::SetExternalPose(const Mathematics::Vector3& eyeZUp,
                                       const Mathematics::Vector3& forwardZUp,
                                       const Mathematics::Vector3& rightZUp,
                                       const Mathematics::Vector3& upZUp,
                                       float fovYRad) noexcept
{
    m_HasExternalPose = true;
    m_Eye = eyeZUp;
    m_Forward = forwardZUp;
    m_Right = rightZUp;
    m_Up = upZUp;
    m_FovRad = std::clamp(fovYRad, 0.1f, 2.5f);
}

std::optional<Mathematics::Vector3> IntertidalCamera::Hit(float ndcX, float ndcY, float aspect,
                                                          float zPlane) const noexcept
{
    const float halfHeight = std::tan(m_FovRad * 0.5f);
    const Mathematics::Vector3 ray{
        m_Forward.x + m_Right.x * (ndcX * halfHeight * aspect) + m_Up.x * (ndcY * halfHeight),
        m_Forward.y + m_Right.y * (ndcX * halfHeight * aspect) + m_Up.y * (ndcY * halfHeight),
        m_Forward.z + m_Right.z * (ndcX * halfHeight * aspect) + m_Up.z * (ndcY * halfHeight),
    };
    if (ray.z > -0.02f)
        return std::nullopt;
    const float t = (zPlane - m_Eye.z) / ray.z;
    return Mathematics::Vector3{
        m_Eye.x + ray.x * t,
        m_Eye.y + ray.y * t,
        m_Eye.z + ray.z * t,
    };
}

void IntertidalCamera::UpdateAxes() noexcept
{
    const float level = std::cos(m_Current.PitchRad);
    m_Forward = {
        -std::sin(m_Current.YawRad) * level,
        std::cos(m_Current.YawRad) * level,
        -std::sin(m_Current.PitchRad),
    };
    m_Right = {std::cos(m_Current.YawRad), std::sin(m_Current.YawRad), 0.0f};
    m_Up = Cross(m_Right, m_Forward);
    m_Eye = {
        m_Current.Target.x - m_Forward.x * m_Current.Distance,
        m_Current.Target.y - m_Forward.y * m_Current.Distance,
        m_Current.Target.z - m_Forward.z * m_Current.Distance,
    };
}

bool MapLuciaCameraToIntertidal(const Mathematics::Vector3& eyeW,
                                const Mathematics::Vector3& eyeRel,
                                const Mathematics::Vector3& forwardW,
                                const Mathematics::Vector3& rightW,
                                const Mathematics::Vector3& upW,
                                float proj00,
                                float proj11,
                                const Mathematics::Vector3& entityPos,
                                const Mathematics::Quaternion& entityRot,
                                const Mathematics::Vector3& entityScale,
                                IntertidalSceneCameraMapping& outMapping) noexcept
{
    const float absP00 = std::abs(proj00);
    const float absP11 = std::abs(proj11);
    if (absP00 < 1e-5f || absP11 < 1e-5f)
        return false;

    const float scale = std::max(0.01f, (std::abs(entityScale.x) + std::abs(entityScale.y) +
                                         std::abs(entityScale.z)) / 3.0f);
    const Mathematics::Quaternion invRot = entityRot.Normalized().Conjugated();

    const Mathematics::Vector3 fwdW = forwardW.NormalizeOr({0.0f, 0.0f, 1.0f});
    const Mathematics::Vector3 rgtW = rightW.NormalizeOr({1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 upNormW = upW.NormalizeOr({0.0f, 1.0f, 0.0f});

    const Mathematics::Vector3 eyeDelta{eyeW.x - entityPos.x, eyeW.y - entityPos.y, eyeW.z - entityPos.z};
    const Mathematics::Vector3 eyeLocal = invRot.Rotate(eyeDelta);
    const Mathematics::Vector3 eyeI{
        kIntertidalSceneCenter.x + eyeLocal.x / scale,
        kIntertidalSceneCenter.y + eyeLocal.z / scale,
        kIntertidalSceneCenter.z + eyeLocal.y / scale,
    };

    const Mathematics::Vector3 fwdL = invRot.Rotate(fwdW);
    const Mathematics::Vector3 rightL = invRot.Rotate(rgtW);

    const Mathematics::Vector3 fwdI = IntertidalCamera::FromLuciaYUp(fwdL).NormalizeOr({0.0f, 1.0f, 0.0f});
    Mathematics::Vector3 rightI = IntertidalCamera::FromLuciaYUp(rightL).NormalizeOr({1.0f, 0.0f, 0.0f});
    // Re-orthonormalize so Cross(rightI, fwdI) == upI (Intertidal RH Z-up convention).
    Mathematics::Vector3 upI = Cross(rightI, fwdI).NormalizeOr({0.0f, 0.0f, 1.0f});
    rightI = Cross(fwdI, upI).NormalizeOr({1.0f, 0.0f, 0.0f});

    const float tanHalfFovX = 1.0f / absP00;
    const float tanHalfFovY = 1.0f / absP11;
    const float aspect = std::clamp(tanHalfFovX / tanHalfFovY, 0.1f, 8.0f);
    const float fovYRad = 2.0f * std::atan(tanHalfFovY);

    outMapping.Camera.SetExternalPose(eyeI, fwdI, rightI, upI, fovYRad);
    outMapping.EyeRel = eyeRel;
    outMapping.CamForwardW = fwdW;
    outMapping.CamRightW = rgtW;
    outMapping.CamUpW = upNormW;
    outMapping.TanHalfFovX = tanHalfFovX;
    outMapping.TanHalfFovY = tanHalfFovY;
    outMapping.Aspect = aspect;
    outMapping.UniformScale = scale;
    return true;
}

bool MapLuciaCameraToIntertidal(const Rendering::CameraData& camera,
                                const Mathematics::Vector3& entityPos,
                                const Mathematics::Quaternion& entityRot,
                                const Mathematics::Vector3& entityScale,
                                IntertidalSceneCameraMapping& outMapping) noexcept
{
    if (std::abs(camera.proj[3][3]) > 0.5f || camera.cameraPos.w > 0.5f)
        return false;

    const Mathematics::Matrix4x4 worldFromCamera = Mathematics::Inverse(camera.view);
    auto axis = [&worldFromCamera](float x, float y, float z) {
        const Mathematics::Vector4 a = worldFromCamera.Transform(Mathematics::Vector4{x, y, z, 0.0f});
        return Mathematics::Vector3{a.x, a.y, a.z};
    };

    const Mathematics::Vector3 rightW = axis(1.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 upW = axis(0.0f, 1.0f, 0.0f);
    const Mathematics::Vector3 forwardW = axis(0.0f, 0.0f, 1.0f);

    const Mathematics::WorldPosition eyeWp = Engine::Renderer::CameraEye(camera);
    const Mathematics::Vector3 eyeW{
        static_cast<float>(eyeWp.X),
        static_cast<float>(eyeWp.Y),
        static_cast<float>(eyeWp.Z),
    };
    const Mathematics::Vector3 originSectorWS = Engine::Renderer::SectorToWorld(
        Mathematics::Vector3Int{camera.renderOriginSector[0], camera.renderOriginSector[1],
                                camera.renderOriginSector[2]});
    const Mathematics::Vector3 eyeRel{
        static_cast<float>(eyeWp.X - originSectorWS.x),
        static_cast<float>(eyeWp.Y - originSectorWS.y),
        static_cast<float>(eyeWp.Z - originSectorWS.z),
    };

    return MapLuciaCameraToIntertidal(eyeW, eyeRel, forwardW, rightW, upW,
                                      camera.proj[0][0], camera.proj[1][1],
                                      entityPos, entityRot, entityScale, outMapping);
}

} // namespace GameEngine::Intertidal
