#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

namespace GameEngine::Rendering
{
struct CameraData;
}

namespace GameEngine::Ravine
{

// Exact gorge world bounds in Ravine right-handed Y-up space (-Z forward).
inline constexpr Mathematics::Vector3 kRavineBoundsMin{-4.2f, -3.5f, -26.0f};
inline constexpr Mathematics::Vector3 kRavineBoundsMax{5.0f, 9.0f, 12.0f};
inline constexpr Mathematics::Vector3 kRavineBrink{-1.944f, 4.769f, -25.17f};
inline constexpr Mathematics::Vector3 kRavineImpact{-1.586f, 0.0f, -23.612f};

struct RavineCameraMapping
{
    Mathematics::Vector3 EyeRavine{};
    Mathematics::Vector3 ForwardRavine{0.0f, 0.0f, -1.0f};
    Mathematics::Vector3 UpRavine{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 EyeRel{};
    Mathematics::Vector3 CamForwardW{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 CamRightW{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 CamUpW{0.0f, 1.0f, 0.0f};
    float FovYRad = 1.04719755f;
    float TanHalfFovX = 1.0f;
    float TanHalfFovY = 0.57735027f;
    float Aspect = 1.7777778f;
    float UniformScale = 1.0f;
};

// Maps between Lucia LH (+X right, +Y up, +Z forward) and Ravine RH (+X right, +Y up, -Z forward).
inline constexpr Mathematics::Vector3 LuciaLocalToRavine(const Mathematics::Vector3& p) noexcept
{
    return {p.x, p.y, -p.z};
}

inline constexpr Mathematics::Vector3 RavineToLuciaLocal(const Mathematics::Vector3& p) noexcept
{
    return {p.x, p.y, -p.z};
}

bool MapLuciaCameraToRavine(const Mathematics::Vector3& eyeW,
                            const Mathematics::Vector3& eyeRel,
                            const Mathematics::Vector3& forwardW,
                            const Mathematics::Vector3& rightW,
                            const Mathematics::Vector3& upW,
                            float proj00,
                            float proj11,
                            const Mathematics::Vector3& entityPos,
                            const Mathematics::Quaternion& entityRot,
                            const Mathematics::Vector3& entityScale,
                            RavineCameraMapping& outMapping) noexcept;

bool MapLuciaCameraToRavine(const Rendering::CameraData& camera,
                            const Mathematics::Vector3& entityPos,
                            const Mathematics::Quaternion& entityRot,
                            const Mathematics::Vector3& entityScale,
                            RavineCameraMapping& outMapping) noexcept;

} // namespace GameEngine::Ravine
