#include "GlowingPlanktonGizmo.h"

#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonService.h"
#include "GlowingPlanktonSim.h"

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

namespace GameEngine::GlowingPlanktonEditor
{
namespace
{

void DrawRect(Editor::SceneTools::GizmoLineBatch& batch,
              const auto& toWorld,
              float x0, float z0, float x1, float z1, float y)
{
    const auto c0 = toWorld(x0, y, z0);
    const auto c1 = toWorld(x1, y, z0);
    const auto c2 = toWorld(x1, y, z1);
    const auto c3 = toWorld(x0, y, z1);
    batch.AddLine(c0, c1);
    batch.AddLine(c1, c2);
    batch.AddLine(c2, c3);
    batch.AddLine(c3, c0);
}

} // namespace

void DrawGlowingPlanktonGizmo(Editor::SceneTools::GizmoRenderContext& context,
                              const ECS::World& world,
                              ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::GlowingPlankton>(entity);
    if (!comp)
        return;

    Mathematics::WorldPosition worldPos{};
    Mathematics::Quaternion rot = Mathematics::Quaternion::Identity();
    float scale = 1.0f;
    if (const auto* wxf = world.GetComponent<Components::WorldTransform>(entity);
        wxf && wxf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        worldPos = wxf->Position;
        const glm::mat3& m = wxf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        scale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
            rot = Mathematics::Quaternion(glm::normalize(glm::quat_cast(glm::mat3(m[0] / sx, m[1] / sy, m[2] / sz))));
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        worldPos = xf->Position;
        rot = xf->GetRotation().Normalized();
        const Mathematics::Vector3 s = xf->GetScale();
        scale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
    }

    const Editor::SceneTools::GizmoPoint center = context.ToDrawFrame(worldPos);
    // Plankton RH (x, y, z) -> Lucia LH (x, y, -z)
    auto toWorld = [&](float px, float py, float pz) -> Editor::SceneTools::GizmoPoint {
        return center + rot.Rotate({px * scale, py * scale, -pz * scale});
    };

    // 1. 12m x 12m plankton simulation square centered at (0, -5.2)
    {
        Editor::SceneTools::GizmoLineBatch batch(context, Color(0.06f, 0.72f, 1.0f, 0.85f), 1.5f);
        DrawRect(batch, toWorld, -6.0f, -11.2f, 6.0f, 0.8f, 0.0f);
    }

    // 2. 7.2m x 7.2m dispersive interactive ripple square centered at (0, -4.6)
    {
        Editor::SceneTools::GizmoLineBatch batch(context, Color(0.35f, 0.96f, 1.0f, 0.65f), 1.1f);
        DrawRect(batch, toWorld, -3.6f, -8.2f, 3.6f, -1.0f, 0.02f);
    }

    // 3. Upstream cove camera vantage marker at (0, 1.38, 0) looking towards -Z (Lucia +Z)
    {
        Editor::SceneTools::GizmoLineBatch batch(context, Color(0.95f, 0.78f, 0.43f, 0.9f), 1.3f);
        const auto eye = toWorld(0.0f, 1.38f, 0.0f);
        batch.AddLine(eye, toWorld(-0.7f, 1.05f, -1.4f));
        batch.AddLine(eye, toWorld(0.7f, 1.05f, -1.4f));
        batch.AddLine(toWorld(-0.7f, 1.05f, -1.4f), toWorld(0.7f, 1.05f, -1.4f));
    }

    // 4. Live fish heading markers
    if (auto* svc = GlowingPlankton::FindGlowingPlanktonService())
    {
        GlowingPlankton::PlanktonTelemetry tel{};
        if (svc->GetTelemetry(world.GetWorldId(), entity.Bits(), tel))
        {
            Editor::SceneTools::GizmoLineBatch batch(context, Color(0.58f, 0.92f, 1.0f, 0.9f), 1.6f);
            for (std::size_t i = 0u; i < GlowingPlankton::kMaxFish; ++i)
            {
                const float fx = tel.FishXZAngle[i * 3u + 0u];
                const float fz = tel.FishXZAngle[i * 3u + 1u];
                const float fa = tel.FishXZAngle[i * 3u + 2u];
                batch.AddLine(
                    toWorld(fx - std::cos(fa) * 0.18f, -0.08f, fz - std::sin(fa) * 0.18f),
                    toWorld(fx + std::cos(fa) * 0.18f, -0.08f, fz + std::sin(fa) * 0.18f));
            }
        }
    }
}

} // namespace GameEngine::GlowingPlanktonEditor
