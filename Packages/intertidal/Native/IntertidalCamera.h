// Ported from jeantimex/Intertidal web/src/render/camera.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <optional>

namespace GameEngine::Rendering
{
struct CameraData;
}

namespace GameEngine::Intertidal
{

// Horizontal domain center (2.076/2, 1.74/2) and resting sea level in Intertidal Z-up meters.
inline constexpr Mathematics::Vector3 kIntertidalSceneCenter{1.038f, 0.87f, 0.34f};

// Orbit camera in Intertidal Z-up world space (x right, y into inlet, z up, meters).
class IntertidalCamera
{
public:
    struct Pose
    {
        float YawRad = 0.0f;
        float PitchRad = 28.0f * (3.14159265358979323846f / 180.0f);
        float Distance = 1.36f;
        Mathematics::Vector3 Target{0.95f, 0.851f, 0.3615f};
    };

    IntertidalCamera();

    void Home() noexcept;
    void Orbit(float dxPixels, float dyPixels) noexcept;
    void Zoom(float factor) noexcept;
    bool Update(float dtSeconds) noexcept;

    // Syncs directly from an external Z-up pose (or Lucia Y-up converted via FromLuciaYUp).
    void SetExternalPose(const Mathematics::Vector3& eyeZUp,
                         const Mathematics::Vector3& forwardZUp,
                         const Mathematics::Vector3& rightZUp,
                         const Mathematics::Vector3& upZUp,
                         float fovYRad) noexcept;

    // Intersects ray through NDC (x, y in [-1, 1]) with horizontal plane at height z.
    std::optional<Mathematics::Vector3> Hit(float ndcX, float ndcY, float aspect, float zPlane) const noexcept;

    static Mathematics::Vector3 FromLuciaYUp(const Mathematics::Vector3& v) noexcept
    {
        return {v.x, v.z, v.y};
    }

    const Mathematics::Vector3& Eye() const noexcept { return m_Eye; }
    const Mathematics::Vector3& Forward() const noexcept { return m_Forward; }
    const Mathematics::Vector3& Right() const noexcept { return m_Right; }
    const Mathematics::Vector3& Up() const noexcept { return m_Up; }
    float FovRad() const noexcept { return m_FovRad; }

    const Pose& Goal() const noexcept { return m_Goal; }
    const Pose& Current() const noexcept { return m_Current; }

private:
    void UpdateAxes() noexcept;

    Pose m_Goal{};
    Pose m_Current{};
    float m_FovRad = 25.0f * (3.14159265358979323846f / 180.0f);

    Mathematics::Vector3 m_Eye{};
    Mathematics::Vector3 m_Forward{};
    Mathematics::Vector3 m_Right{};
    Mathematics::Vector3 m_Up{};
    bool m_HasExternalPose = false;
};

struct IntertidalSceneCameraMapping
{
    IntertidalCamera Camera{};
    Mathematics::Vector3 EyeRel{};
    Mathematics::Vector3 CamForwardW{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 CamRightW{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 CamUpW{0.0f, 1.0f, 0.0f};
    float TanHalfFovX = 1.0f;
    float TanHalfFovY = 1.0f;
    float Aspect = 16.0f / 9.0f;
    float UniformScale = 1.0f;
};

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
                                IntertidalSceneCameraMapping& outMapping) noexcept;

bool MapLuciaCameraToIntertidal(const Rendering::CameraData& camera,
                                const Mathematics::Vector3& entityPos,
                                const Mathematics::Quaternion& entityRot,
                                const Mathematics::Vector3& entityScale,
                                IntertidalSceneCameraMapping& outMapping) noexcept;

} // namespace GameEngine::Intertidal
