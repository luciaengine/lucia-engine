// Ported from jeantimex/Intertidal web/src/render/camera.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalCamera.h"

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

} // namespace GameEngine::Intertidal
