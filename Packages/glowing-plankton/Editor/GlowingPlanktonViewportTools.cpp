#include "GlowingPlanktonViewportTools.h"

#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonService.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Input/KeyCodes.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace GameEngine::GlowingPlanktonEditor
{
namespace
{

constexpr const char* kStirToolId = "glowing-plankton-stir";
constexpr const char* kStirIcon = "glowing-plankton:Icons/glowing-plankton.svg";
constexpr std::uint64_t kViewportPointerId = 0x90A057120001ULL;

bool HasAnyEntity(ECS::World* world)
{
    if (!world)
        return false;
    bool found = false;
    world->Query<ECS::Read<Components::GlowingPlankton>>().Each(
        [&found](ECS::EntityHandle, const Components::GlowingPlankton&) { found = true; });
    return found;
}

bool IntersectRayPlane(const Mathematics::WorldRay& ray,
                       const Mathematics::WorldPosition& planePoint,
                       const Mathematics::Vector3& planeNormal,
                       Mathematics::WorldPosition& outHit,
                       double& outDist)
{
    const float denom = ray.Direction.x * planeNormal.x +
                        ray.Direction.y * planeNormal.y +
                        ray.Direction.z * planeNormal.z;
    if (std::abs(denom) < 1e-5f)
        return false;
    const double dx = planePoint.X - ray.Origin.X;
    const double dy = planePoint.Y - ray.Origin.Y;
    const double dz = planePoint.Z - ray.Origin.Z;
    const double t = (dx * planeNormal.x + dy * planeNormal.y + dz * planeNormal.z) / static_cast<double>(denom);
    if (t < 0.0)
        return false;
    outDist = t;
    outHit = Mathematics::WorldPosition(
        ray.Origin.X + static_cast<double>(ray.Direction.x) * t,
        ray.Origin.Y + static_cast<double>(ray.Direction.y) * t,
        ray.Origin.Z + static_cast<double>(ray.Direction.z) * t);
    return true;
}

class GlowingPlanktonStirTool final : public Editor::SceneTools::ISceneTool
{
public:
    explicit GlowingPlanktonStirTool(SceneViewController& view)
        : m_View(view)
    {
    }

    ~GlowingPlanktonStirTool() override { Release(); }

    const char* GetName() const override { return "Glowing Plankton Stir"; }
    void OnActivated() override { Release(); }
    void OnDeactivated() override { Release(); }
    void OnPointerLeave() override { Release(); }

    bool OnKeyEvent(const Editor::SceneTools::SceneKeyEvent& event) override
    {
        if (event.pressed && event.keyCode == static_cast<std::uint32_t>(Input::kKeyCode_Escape) && m_Dragging)
        {
            Release();
            return true;
        }
        if (event.pressed && event.keyCode == static_cast<std::uint32_t>(Input::kKeyCode_Space))
        {
            ECS::World& world = m_View.GetWorld();
            const ECS::EntityHandle entity = ResolveEntity(world);
            if (entity.IsValid())
            {
                if (auto* svc = GlowingPlankton::FindGlowingPlanktonService())
                    svc->TriggerRandomSplash(world.GetWorldId(), entity.Bits());
                return true;
            }
        }
        return false;
    }

    void OnPointerEvent(const Editor::SceneTools::ScenePointerEvent& event) override
    {
        if (event.phase == Editor::SceneTools::PointerPhase::Up &&
            event.button == Editor::SceneTools::PointerButton::Left)
        {
            Release();
            return;
        }
        if (event.phase == Editor::SceneTools::PointerPhase::Move && !m_Dragging)
            return;
        if (event.phase == Editor::SceneTools::PointerPhase::Down &&
            event.button != Editor::SceneTools::PointerButton::Left)
            return;

        ECS::World& world = m_View.GetWorld();
        const ECS::EntityHandle entity = m_Dragging ? m_ActiveEntity : ResolveEntity(world);
        if (!entity.IsValid() || !world.IsValid(entity))
            return;

        Mathematics::WorldPosition pos{};
        Mathematics::Quaternion rot = Mathematics::Quaternion::Identity();
        float scale = 1.0f;
        if (const auto* wxf = world.GetComponent<Components::WorldTransform>(entity);
            wxf && wxf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
        {
            pos = wxf->Position;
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
            pos = xf->Position;
            rot = xf->GetRotation().Normalized();
            const Mathematics::Vector3 s = xf->GetScale();
            scale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
        }

        const Mathematics::Vector3 normal = rot.Rotate({0.0f, 1.0f, 0.0f});
        Mathematics::WorldPosition hitW{};
        double tDist = 0.0;
        if (!IntersectRayPlane(event.Ray, pos, normal, hitW, tDist))
            return;

        const Mathematics::Vector3 localLH = rot.Conjugated().Rotate({
            static_cast<float>(hitW.X - pos.X),
            static_cast<float>(hitW.Y - pos.Y),
            static_cast<float>(hitW.Z - pos.Z),
        });
        // Lucia LH -> Plankton RH (z negated)
        const float px = localLH.x / scale;
        const float pz = -localLH.z / scale;
        if (std::abs(px) > 5.6f || pz < -10.8f || pz > 0.5f)
            return;

        auto* svc = GlowingPlankton::FindGlowingPlanktonService();
        if (!svc)
            return;

        const bool isDown = (event.phase == Editor::SceneTools::PointerPhase::Down);
        m_Dragging = true;
        m_ActiveEntity = entity;
        m_ActiveWorldId = world.GetWorldId();
        svc->SetInteractivePointer(m_ActiveWorldId, entity.Bits(), kViewportPointerId,
                                   px, pz, static_cast<float>(tDist / scale), isDown);
    }

    void GatherGizmos(Editor::SceneTools::GizmoCollector& /*collector*/) override {}

private:
    ECS::EntityHandle ResolveEntity(ECS::World& world) const
    {
        for (const ECS::EntityHandle e : m_View.GetSelectedEntities())
        {
            if (e.IsValid() && world.IsValid(e) && world.HasComponent<Components::GlowingPlankton>(e))
                return e;
        }
        ECS::EntityHandle first{};
        world.Query<ECS::Read<Components::GlowingPlankton>>().Each(
            [&first](ECS::EntityHandle e, const Components::GlowingPlankton&) {
                if (!first.IsValid())
                    first = e;
            });
        return first;
    }

    void Release()
    {
        if (m_ActiveEntity.IsValid())
        {
            if (auto* svc = GlowingPlankton::FindGlowingPlanktonService())
                svc->ReleaseInteractivePointer(m_ActiveWorldId, m_ActiveEntity.Bits(), kViewportPointerId);
        }
        m_Dragging = false;
        m_ActiveEntity = {};
        m_ActiveWorldId = 0u;
    }

    SceneViewController& m_View;
    bool m_Dragging = false;
    ECS::EntityHandle m_ActiveEntity{};
    std::uint64_t m_ActiveWorldId = 0u;
};

} // namespace

void RegisterGlowingPlanktonViewportTools()
{
    Editor::SceneViewToolStripEntry entry{};
    entry.Id = kStirToolId;
    entry.Tooltip = "Glowing Plankton Stir (Click/drag to stir bioluminescent water; Space to splash)";
    entry.Icon = kStirIcon;
    entry.IsAvailable = &HasAnyEntity;
    entry.UnavailableReason = "Add a Glowing Plankton Cove entity to stir the water in Scene View";
    entry.CreateTool = [](SceneViewController& view) -> std::unique_ptr<Editor::SceneTools::ISceneTool> {
        return std::make_unique<GlowingPlanktonStirTool>(view);
    };
    Editor::SceneViewToolStripRegistry::Get().Register(std::move(entry));
}

void UnregisterGlowingPlanktonViewportTools()
{
    Editor::SceneViewToolStripRegistry::Get().Unregister(kStirToolId);
}

} // namespace GameEngine::GlowingPlanktonEditor
