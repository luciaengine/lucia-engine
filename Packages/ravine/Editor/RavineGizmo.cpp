#include "RavineGizmo.h"

#include "RavineCamera.h"
#include "RavineComponent.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::RavineEditor
{
namespace
{

constexpr float kBoundsThickness = 1.4f;
constexpr float kJetThickness = 2.0f;

} // namespace

void DrawRavineGorgeGizmo(Editor::SceneTools::GizmoRenderContext& context,
                          const ECS::World& world,
                          ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::RavineGorge>(entity);
    if (!comp)
        return;

    Mathematics::WorldPosition worldPos{};
    Mathematics::Quaternion rot = Mathematics::Quaternion::Identity();
    float uniformScale = 1.0f;

    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        worldPos = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        uniformScale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            rot = Mathematics::Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            rot = xf->GetRotation().Normalized();
        }
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        worldPos = xf->Position;
        rot = xf->GetRotation().Normalized();
        const Mathematics::Vector3 s = xf->GetScale();
        uniformScale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
    }
    else
    {
        return;
    }

    const Editor::SceneTools::GizmoPoint origin = context.ToDrawFrame(worldPos);
    const auto toWorld = [&](float rx, float ry, float rz) -> Editor::SceneTools::GizmoPoint {
        const Mathematics::Vector3 local = Ravine::RavineToLuciaLocal({rx, ry, rz}) * uniformScale;
        return origin + rot.Rotate(local);
    };

    // Gorge world bounds wireframe.
    {
        const auto& lo = Ravine::kRavineBoundsMin;
        const auto& hi = Ravine::kRavineBoundsMax;
        const std::array<Editor::SceneTools::GizmoPoint, 8> c = {{
            toWorld(lo.x, lo.y, lo.z),
            toWorld(hi.x, lo.y, lo.z),
            toWorld(hi.x, hi.y, lo.z),
            toWorld(lo.x, hi.y, lo.z),
            toWorld(lo.x, lo.y, hi.z),
            toWorld(hi.x, lo.y, hi.z),
            toWorld(hi.x, hi.y, hi.z),
            toWorld(lo.x, hi.y, hi.z),
        }};
        constexpr std::array<std::pair<int, int>, 12> kEdges = {{
            {0, 1}, {1, 2}, {2, 3}, {3, 0},
            {4, 5}, {5, 6}, {6, 7}, {7, 4},
            {0, 4}, {1, 5}, {2, 6}, {3, 7},
        }};
        const Color kGorgeColor(0.28f, 0.78f, 0.42f, 0.90f);
        Editor::SceneTools::GizmoLineBatch batch(context, kGorgeColor, kBoundsThickness);
        for (const auto& [a, b] : kEdges)
            batch.AddLine(c[a], c[b]);
    }

    // Waterfall brink-to-plunge ballistic arc.
    {
        constexpr int kSteps = 12;
        const Color kWaterColor(0.25f, 0.85f, 0.98f, 0.95f);
        Editor::SceneTools::GizmoLineBatch batch(context, kWaterColor, kJetThickness);
        Editor::SceneTools::GizmoPoint prev = toWorld(
            Ravine::kRavineBrink.x, Ravine::kRavineBrink.y, Ravine::kRavineBrink.z);
        for (int i = 1; i <= kSteps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(kSteps);
            const float x = Ravine::kRavineBrink.x + (Ravine::kRavineImpact.x - Ravine::kRavineBrink.x) * t;
            const float z = Ravine::kRavineBrink.z + (Ravine::kRavineImpact.z - Ravine::kRavineBrink.z) * t;
            const float y = Ravine::kRavineBrink.y * (1.0f - t * t);
            const Editor::SceneTools::GizmoPoint next = toWorld(x, y, z);
            batch.AddLine(prev, next);
            prev = next;
        }
    }
}

} // namespace GameEngine::RavineEditor
