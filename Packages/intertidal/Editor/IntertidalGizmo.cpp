#include "IntertidalGizmo.h"

#include "IntertidalCamera.h"
#include "IntertidalComponent.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace GameEngine::IntertidalEditor
{
namespace
{

constexpr float kPrimaryThickness = 1.6f;
constexpr float kBandThickness = 1.0f;
constexpr float kArrowThickness = 1.8f;

constexpr float kDomainMaxX = 2.076f;
constexpr float kDomainMaxY = 1.74f;
constexpr float kPackMinX = 0.06f;
constexpr float kPackMaxX = 2.016f;
constexpr float kPackMinY = 0.09f;
constexpr float kPackMaxY = 1.68f;

// Matches WAVE_DIRECTION in IntertidalWaves.cpp / shared/waves.wgsl.
constexpr float kWaveDirX = -0.42f;
constexpr float kWaveDirY = 0.907f;

void DrawRect(Editor::SceneTools::GizmoLineBatch& batch,
              const auto& toWorld,
              float x0, float y0, float x1, float y1, float z)
{
    const auto c0 = toWorld(x0, y0, z);
    const auto c1 = toWorld(x1, y0, z);
    const auto c2 = toWorld(x1, y1, z);
    const auto c3 = toWorld(x0, y1, z);
    batch.AddLine(c0, c1);
    batch.AddLine(c1, c2);
    batch.AddLine(c2, c3);
    batch.AddLine(c3, c0);
}

} // namespace

void DrawIntertidalWaterGizmo(Editor::SceneTools::GizmoRenderContext& context,
                              const ECS::World& world,
                              ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::IntertidalWater>(entity);
    if (!comp)
        return;

    Mathematics::WorldPosition worldPos{};
    Mathematics::Quaternion waterRot = Mathematics::Quaternion::Identity();
    float waterScale = 1.0f;

    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        worldPos = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        waterScale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            const glm::quat q = glm::normalize(glm::quat_cast(rotMat));
            waterRot = Mathematics::Quaternion{q.x, q.y, q.z, q.w};
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            waterRot = xf->GetRotation().Normalized();
        }
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        worldPos = xf->Position;
        waterRot = xf->GetRotation().Normalized();
        const Mathematics::Vector3 s = xf->GetScale();
        waterScale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
    }
    else
    {
        return;
    }

    const Editor::SceneTools::GizmoPoint center = context.ToDrawFrame(worldPos);
    const auto toWorld = [&](float ix, float iy, float iz) -> Editor::SceneTools::GizmoPoint {
        const Mathematics::Vector3 localYUp{
            (ix - Intertidal::kIntertidalSceneCenter.x) * waterScale,
            (iz - Intertidal::kIntertidalSceneCenter.z) * waterScale,
            (iy - Intertidal::kIntertidalSceneCenter.y) * waterScale,
        };
        return center + waterRot.Rotate(localYUp);
    };

    const float surfaceZ = Intertidal::kIntertidalSceneCenter.z;
    const float seabedZ = surfaceZ - std::max(0.01f, comp->SeabedDepth);

    // 1. Primary water-surface simulation domain rectangle.
    {
        const Color kSurfaceColor(0.22f, 0.86f, 0.98f, 0.95f);
        Editor::SceneTools::GizmoLineBatch batch(context, kSurfaceColor, kPrimaryThickness);
        DrawRect(batch, toWorld, 0.0f, 0.0f, kDomainMaxX, kDomainMaxY, surfaceZ);
    }

    // 2. Seabed depth plane and vertical corner struts.
    {
        const Color kDepthColor(0.22f, 0.86f, 0.98f, 0.32f);
        Editor::SceneTools::GizmoLineBatch batch(context, kDepthColor, kBandThickness);
        DrawRect(batch, toWorld, 0.0f, 0.0f, kDomainMaxX, kDomainMaxY, seabedZ);
        batch.AddLine(toWorld(0.0f, 0.0f, seabedZ), toWorld(0.0f, 0.0f, surfaceZ));
        batch.AddLine(toWorld(kDomainMaxX, 0.0f, seabedZ), toWorld(kDomainMaxX, 0.0f, surfaceZ));
        batch.AddLine(toWorld(kDomainMaxX, kDomainMaxY, seabedZ), toWorld(kDomainMaxX, kDomainMaxY, surfaceZ));
        batch.AddLine(toWorld(0.0f, kDomainMaxY, seabedZ), toWorld(0.0f, kDomainMaxY, surfaceZ));
    }

    // 3. Inner feather boundary matching kScenePackWgsl in SceneIntersection mode.
    if (comp->Mode == Intertidal::IntertidalMode::SceneIntersection)
    {
        const float feather = std::max(0.02f, comp->BoundaryFeather);
        const float halfW = (kPackMaxX - kPackMinX) * 0.5f;
        const float halfH = (kPackMaxY - kPackMinY) * 0.5f;
        const float inset = std::min(feather, std::min(halfW, halfH) - 0.02f);
        if (inset > 0.0f)
        {
            const Color kFeatherColor(0.58f, 0.95f, 1.0f, 0.45f);
            Editor::SceneTools::GizmoLineBatch batch(context, kFeatherColor, kBandThickness);
            DrawRect(batch, toWorld,
                     kPackMinX + inset, kPackMinY + inset,
                     kPackMaxX - inset, kPackMaxY - inset,
                     surfaceZ);
        }
    }

    // 4. Incoming wave-direction arrow centered on the water surface.
    {
        const float dirLen = std::hypot(kWaveDirX, kWaveDirY);
        const float dx = kWaveDirX / dirLen;
        const float dy = kWaveDirY / dirLen;
        const float px = -dy;
        const float py = dx;

        const float cx = Intertidal::kIntertidalSceneCenter.x;
        const float cy = Intertidal::kIntertidalSceneCenter.y;
        const float halfArrow = 0.225f;
        const float tipX = cx + dx * halfArrow;
        const float tipY = cy + dy * halfArrow;
        const float tailX = cx - dx * halfArrow;
        const float tailY = cy - dy * halfArrow;
        const float headBack = 0.09f;
        const float headWing = 0.055f;

        const Color kArrowColor(0.88f, 0.98f, 1.0f, 0.95f);
        Editor::SceneTools::GizmoLineBatch batch(context, kArrowColor, kArrowThickness);
        batch.AddLine(toWorld(tailX, tailY, surfaceZ), toWorld(tipX, tipY, surfaceZ));
        batch.AddLine(toWorld(tipX, tipY, surfaceZ),
                      toWorld(tipX - dx * headBack + px * headWing,
                              tipY - dy * headBack + py * headWing,
                              surfaceZ));
        batch.AddLine(toWorld(tipX, tipY, surfaceZ),
                      toWorld(tipX - dx * headBack - px * headWing,
                              tipY - dy * headBack - py * headWing,
                              surfaceZ));
    }
}

} // namespace GameEngine::IntertidalEditor
