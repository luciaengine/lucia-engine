#include "IntertidalViewportTools.h"

#include "IntertidalCamera.h"
#include "IntertidalComponent.h"
#include "IntertidalSystem.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Input/KeyCodes.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewGizmos.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>

namespace GameEngine::IntertidalEditor
{
namespace
{

constexpr const char* kStirToolId = "intertidal-stir";
constexpr const char* kStirIcon = "intertidal:Icons/intertidal-water.svg";
constexpr float kDomainMaxX = 2.076f;
constexpr float kDomainMaxY = 1.74f;

bool HasAnyIntertidalWaterEntity(ECS::World* world)
{
    if (!world)
        return false;
    bool found = false;
    world->Query<ECS::Read<Components::IntertidalWater>>().Each(
        [&found](ECS::EntityHandle, const Components::IntertidalWater&) { found = true; });
    return found;
}

bool IntersectRayPlane(const Mathematics::WorldRay& ray,
                       const Mathematics::WorldPosition& planePoint,
                       const Mathematics::Vector3& planeNormal,
                       Mathematics::WorldPosition& outHit)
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
    outHit = Mathematics::WorldPosition(
        ray.Origin.X + static_cast<double>(ray.Direction.x) * t,
        ray.Origin.Y + static_cast<double>(ray.Direction.y) * t,
        ray.Origin.Z + static_cast<double>(ray.Direction.z) * t);
    return true;
}

void ResolveWaterWorldPose(const ECS::World& world,
                           ECS::EntityHandle entity,
                           Mathematics::WorldPosition& outPos,
                           Mathematics::Quaternion& outRot,
                           float& outScale)
{
    outPos = Mathematics::WorldPosition{};
    outRot = Mathematics::Quaternion::Identity();
    outScale = 1.0f;

    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        outPos = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        outScale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            outRot = Mathematics::Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            outRot = xf->GetRotation().Normalized();
        }
        return;
    }

    if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        outPos = xf->Position;
        outRot = xf->GetRotation().Normalized();
        const Mathematics::Vector3 s = xf->GetScale();
        outScale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
    }
}

class IntertidalStirTool final : public Editor::SceneTools::ISceneTool
{
public:
    explicit IntertidalStirTool(SceneViewController& view)
        : m_View(view)
    {
    }

    ~IntertidalStirTool() override { ReleaseStir(); }

    const char* GetName() const override { return "Intertidal Stir"; }

    void OnActivated() override { ReleaseStir(); }
    void OnDeactivated() override { ReleaseStir(); }
    void OnPointerLeave() override { ReleaseStir(); }

    bool OnKeyEvent(const Editor::SceneTools::SceneKeyEvent& event) override
    {
        if (event.pressed && event.keyCode == static_cast<std::uint32_t>(Input::kKeyCode_Escape) && m_Dragging)
        {
            ReleaseStir();
            return true;
        }
        return false;
    }

    void OnPointerEvent(const Editor::SceneTools::ScenePointerEvent& event) override
    {
        if (event.phase == Editor::SceneTools::PointerPhase::Up &&
            event.button == Editor::SceneTools::PointerButton::Left)
        {
            ReleaseStir();
            return;
        }
        if (event.phase == Editor::SceneTools::PointerPhase::Move && !m_Dragging)
            return;
        if (event.phase == Editor::SceneTools::PointerPhase::Down &&
            event.button != Editor::SceneTools::PointerButton::Left)
        {
            return;
        }

        ECS::World& world = m_View.GetWorld();
        const ECS::EntityHandle entity = m_Dragging ? m_ActiveEntity : ResolveWaterEntity(world);
        if (!entity.IsValid() || !world.IsValid(entity))
            return;

        Mathematics::WorldPosition waterPos{};
        Mathematics::Quaternion waterRot{};
        float waterScale = 1.0f;
        ResolveWaterWorldPose(world, entity, waterPos, waterRot, waterScale);

        const Mathematics::Vector3 planeNormal = waterRot.Rotate({0.0f, 1.0f, 0.0f});
        Mathematics::WorldPosition hitW{};
        if (!IntersectRayPlane(event.Ray, waterPos, planeNormal, hitW))
            return;

        const Mathematics::Quaternion invRot = waterRot.Conjugated();
        const Mathematics::Vector3 localYUp = invRot.Rotate({
            static_cast<float>(hitW.X - waterPos.X),
            static_cast<float>(hitW.Y - waterPos.Y),
            static_cast<float>(hitW.Z - waterPos.Z),
        });
        const Mathematics::Vector3 hitI{
            Intertidal::kIntertidalSceneCenter.x + localYUp.x / waterScale,
            Intertidal::kIntertidalSceneCenter.y + localYUp.z / waterScale,
            Intertidal::kIntertidalSceneCenter.z + localYUp.y / waterScale,
        };

        if (hitI.x < 0.0f || hitI.x > kDomainMaxX || hitI.y < 0.0f || hitI.y > kDomainMaxY)
            return;

        const auto now = std::chrono::steady_clock::now();
        Mathematics::Vector3 velI{0.0f, 0.0f, -0.35f};
        if (m_Dragging && m_HasPrevHit)
        {
            const float dt = std::clamp(
                std::chrono::duration<float>(now - m_PrevTime).count(), 1.0f / 240.0f, 0.1f);
            velI = {
                (hitI.x - m_PrevHitI.x) / dt,
                (hitI.y - m_PrevHitI.y) / dt,
                0.0f,
            };
            const float speed = std::hypot(velI.x, velI.y);
            if (speed > 3.5f)
            {
                const float s = 3.5f / speed;
                velI.x *= s;
                velI.y *= s;
            }
        }

        m_Dragging = true;
        m_ActiveEntity = entity;
        m_ActiveWorldId = world.GetWorldId();
        m_PrevHitI = hitI;
        m_PrevTime = now;
        m_HasPrevHit = true;

        Intertidal::IntertidalStirCommand cmd{};
        cmd.PositionZUp = hitI;
        cmd.VelocityZUp = velI;
        cmd.Strength = 0.85f;
        cmd.Radius = 0.11f;
        cmd.TtlSeconds = 0.18f;
        Intertidal::SetInteractiveStir(m_ActiveWorldId, entity.Bits(), cmd);
    }

    void GatherGizmos(Editor::SceneTools::GizmoCollector& /*collector*/) override {}

private:
    ECS::EntityHandle ResolveWaterEntity(ECS::World& world) const
    {
        for (const ECS::EntityHandle entity : m_View.GetSelectedEntities())
        {
            if (entity.IsValid() && world.IsValid(entity) &&
                world.HasComponent<Components::IntertidalWater>(entity))
            {
                return entity;
            }
        }
        ECS::EntityHandle first{};
        world.Query<ECS::Read<Components::IntertidalWater>>().Each(
            [&first](ECS::EntityHandle entity, const Components::IntertidalWater&) {
                if (!first.IsValid())
                    first = entity;
            });
        return first;
    }

    void ReleaseStir()
    {
        if (m_ActiveEntity.IsValid())
            Intertidal::ClearInteractiveStir(m_ActiveWorldId, m_ActiveEntity.Bits());
        m_Dragging = false;
        m_HasPrevHit = false;
        m_ActiveEntity = {};
        m_ActiveWorldId = 0u;
    }

    SceneViewController& m_View;
    bool m_Dragging = false;
    bool m_HasPrevHit = false;
    ECS::EntityHandle m_ActiveEntity{};
    std::uint64_t m_ActiveWorldId = 0u;
    Mathematics::Vector3 m_PrevHitI{};
    std::chrono::steady_clock::time_point m_PrevTime{};
};

} // namespace

void RegisterIntertidalViewportTools()
{
    Editor::SceneViewToolStripEntry entry{};
    entry.Id = kStirToolId;
    entry.Tooltip = "Intertidal Wave Stir (Drag on water to create splashes and wakes)";
    entry.Icon = kStirIcon;
    entry.IsAvailable = &HasAnyIntertidalWaterEntity;
    entry.UnavailableReason = "Add an Intertidal Water entity to stir waves in the Scene View";
    entry.CreateTool = [](SceneViewController& view) -> std::unique_ptr<Editor::SceneTools::ISceneTool> {
        return std::make_unique<IntertidalStirTool>(view);
    };
    Editor::SceneViewToolStripRegistry::Get().Register(std::move(entry));
}

void UnregisterIntertidalViewportTools()
{
    Editor::SceneViewToolStripRegistry::Get().Unregister(kStirToolId);
}

} // namespace GameEngine::IntertidalEditor
