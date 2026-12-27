#include "RavineCamera.h"

#include "Engine/Rendering/RenderOrigin.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Camera/CameraTypes.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ravine
{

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
                            RavineCameraMapping& outMapping) noexcept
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
    const Mathematics::Vector3 eyeLocal = invRot.Rotate(eyeDelta) * (1.0f / scale);
    const Mathematics::Vector3 fwdLocal = invRot.Rotate(fwdW);
    const Mathematics::Vector3 upLocal = invRot.Rotate(upNormW);

    const float tanHalfFovX = 1.0f / absP00;
    const float tanHalfFovY = 1.0f / absP11;

    outMapping.EyeRavine = LuciaLocalToRavine(eyeLocal);
    outMapping.ForwardRavine = LuciaLocalToRavine(fwdLocal).NormalizeOr({0.0f, 0.0f, -1.0f});
    outMapping.UpRavine = LuciaLocalToRavine(upLocal).NormalizeOr({0.0f, 1.0f, 0.0f});
    outMapping.EyeRel = eyeRel;
    outMapping.CamForwardW = fwdW;
    outMapping.CamRightW = rgtW;
    outMapping.CamUpW = upNormW;
    outMapping.TanHalfFovX = tanHalfFovX;
    outMapping.TanHalfFovY = tanHalfFovY;
    outMapping.Aspect = std::clamp(tanHalfFovX / tanHalfFovY, 0.1f, 8.0f);
    outMapping.FovYRad = std::clamp(2.0f * std::atan(tanHalfFovY), 0.1f, 2.5f);
    outMapping.UniformScale = scale;
    return true;
}

bool MapLuciaCameraToRavine(const Rendering::CameraData& camera,
                            const Mathematics::Vector3& entityPos,
                            const Mathematics::Quaternion& entityRot,
                            const Mathematics::Vector3& entityScale,
                            RavineCameraMapping& outMapping) noexcept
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

    return MapLuciaCameraToRavine(eyeW, eyeRel, forwardW, rightW, upW,
                                  camera.proj[0][0], camera.proj[1][1],
                                  entityPos, entityRot, entityScale, outMapping);
}

} // namespace GameEngine::Ravine
