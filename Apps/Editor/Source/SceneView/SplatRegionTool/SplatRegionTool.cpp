#include "SceneView/SplatRegionTool/SplatRegionTool.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/SplatDemo/SplatDemoHandlers.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "Input/KeyCodes.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Quaternion.h"
#include "SceneView/SceneViewController.h"
#include "UI/EditorIcons.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace GameEngine::Editor::SceneTools
{
namespace
{

using Engine::Renderer::GaussianSplatExtractionSystem;

std::shared_ptr<const GaussianSplatting::SplatCloud> LoadEntityCloud(
    ECS::World& world, ECS::EntityHandle entity)
{
    if (auto overrideCloud = GaussianSplatExtractionSystem::GetEntityCloudOverride(
            world.GetWorldId(), entity.Bits()))
    {
        return overrideCloud;
    }
    const auto* comp = world.GetComponent<Components::GaussianSplatRenderer>(entity);
    if (!comp || comp->AssetPath[0] == '\0')
        return nullptr;
    return GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(comp->AssetPath);
}

bool HasShadowProxies(ECS::World& world, ECS::EntityHandle entity)
{
    bool found = false;
    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle, const Components::Parent& parent, const Components::Name& name)
              {
                  if (!found && parent.Entity == entity &&
                      name.View().starts_with("SplatShadowProxy_"))
                  {
                      found = true;
                  }
              });
    return found;
}

Mathematics::Matrix4x4 EntityWorldMatrix(ECS::World& world, ECS::EntityHandle entity)
{
    if (const auto* wt = world.GetComponent<Components::WorldTransform>(entity))
    {
        const Mathematics::Vector3 pos{static_cast<float>(wt->Position.X),
                                       static_cast<float>(wt->Position.Y),
                                       static_cast<float>(wt->Position.Z)};
        return Mathematics::Matrix4x4::FromBasis(wt->Basis, pos);
    }
    if (const auto* t = world.GetComponent<Components::Transform>(entity))
    {
        const Mathematics::Vector3 pos{static_cast<float>(t->Position.X),
                                       static_cast<float>(t->Position.Y),
                                       static_cast<float>(t->Position.Z)};
        return Mathematics::Matrix4x4::FromBasis(t->Basis, pos);
    }
    return Mathematics::Matrix4x4::Identity();
}

} // namespace

void SplatRegionGizmo::Render(GizmoRenderContext& context)
{
    if (!Active)
        return;

    const Color boxColor(0.20f, 0.88f, 1.0f, 0.95f);
    const Color pivotColor(1.0f, 0.82f, 0.25f, 1.0f);
    context.DrawWireBox(context.ToDrawFrame(BoundsCenter), BoundsHalfExtents, boxColor, 2.0f);

    constexpr float kCross = 0.35f;
    context.DrawColoredLine(context.ToDrawFrame(Pivot + Mathematics::Vector3(-kCross, 0.0f, 0.0f)),
                            context.ToDrawFrame(Pivot + Mathematics::Vector3(kCross, 0.0f, 0.0f)),
                            pivotColor, 2.0f);
    context.DrawColoredLine(context.ToDrawFrame(Pivot + Mathematics::Vector3(0.0f, 0.0f, -kCross)),
                            context.ToDrawFrame(Pivot + Mathematics::Vector3(0.0f, 0.0f, kCross)),
                            pivotColor, 2.0f);
    context.DrawColoredLine(context.ToDrawFrame(Pivot + Mathematics::Vector3(0.0f, -kCross, 0.0f)),
                            context.ToDrawFrame(Pivot + Mathematics::Vector3(0.0f, kCross, 0.0f)),
                            pivotColor, 2.0f);
}

SplatRegionTool::SplatRegionTool(SceneViewController& owner)
    : m_Owner(owner)
{
}

void SplatRegionTool::OnActivated()
{
    m_Dragging = false;
    UpdateGizmoAndStatus();
}

void SplatRegionTool::OnDeactivated()
{
    m_Dragging = false;
    m_Gizmo.Active = false;
}

ECS::EntityHandle SplatRegionTool::ResolveTargetEntity() const
{
    ECS::World& world = m_Owner.GetWorld();
    for (ECS::EntityHandle sel : m_Owner.GetSelectedEntities())
    {
        if (world.IsValid(sel) && world.HasComponent<Components::GaussianSplatRenderer>(sel))
            return sel;
    }
    ECS::EntityHandle first{};
    world.Query<ECS::Read<Components::GaussianSplatRenderer>>()
        .Each([&](ECS::EntityHandle e, const Components::GaussianSplatRenderer&)
              {
                  if (!first.IsValid())
                      first = e;
              });
    return first;
}

bool SplatRegionTool::IntersectDragPlane(const ScenePointerEvent& event,
                                         Mathematics::WorldPosition& outHit) const
{
    const GizmoRay& ray = event.AnchorRay;
    if (std::abs(ray.direction.y) < 1.0e-5f)
        return false;
    const float planeOffsetY = static_cast<float>(m_DragPlaneY - event.Anchor.Y);
    const float t = (planeOffsetY - ray.origin.y) / ray.direction.y;
    if (t < 0.0f)
        return false;
    outHit = event.Anchor + Mathematics::Vector3(ray.origin.x + ray.direction.x * t,
                                                 0.0f,
                                                 ray.origin.z + ray.direction.z * t);
    outHit.Y = m_DragPlaneY;
    return true;
}

void SplatRegionTool::RefreshShadowProxiesIfPresent(ECS::EntityHandle entity) const
{
    ECS::World& world = m_Owner.GetWorld();
    if (HasShadowProxies(world, entity))
        SyncSplatShadowProxies(world, EngineCore::GetInstance().GetRenderServices(), entity);
}

void SplatRegionTool::UpdateGizmoAndStatus()
{
    m_Gizmo.Active = false;
    if (!m_ActiveEntity.IsValid() || m_SelectedRegionId == 0u)
    {
        m_Status = "Click a splat object to segment & select (Q/E rotate, D duplicate, H hide)";
        return;
    }

    ECS::World& world = m_Owner.GetWorld();
    const auto table = GaussianSplatExtractionSystem::GetEntityRegionTable(
        world.GetWorldId(), m_ActiveEntity.Bits());
    const auto cloud = LoadEntityCloud(world, m_ActiveEntity);
    if (!table || !cloud || m_SelectedRegionId >= table->Regions.size())
    {
        m_SelectedRegionId = 0u;
        m_Status = "Click a splat object to segment & select (Q/E rotate, D duplicate, H hide)";
        return;
    }

    const auto& reg = table->Regions[m_SelectedRegionId];
    const Mathematics::Matrix4x4 localMat = reg.ToLocalMatrix();
    const Mathematics::Matrix4x4 worldMat = EntityWorldMatrix(world, m_ActiveEntity);
    const Mathematics::Matrix4x4 combined = worldMat * localMat;

    Mathematics::AABB worldBounds = Mathematics::AABB::Empty();
    size_t count = 0u;
    for (size_t i = 0u; i < cloud->Splats.size() && i < table->SplatRegionIds.size(); ++i)
    {
        if (table->SplatRegionIds[i] != m_SelectedRegionId)
            continue;
        worldBounds.Expand(combined.TransformPoint(cloud->Splats[i].Position));
        ++count;
    }
    if (worldBounds.IsEmpty())
        return;

    const Mathematics::Vector3 center = (worldBounds.min + worldBounds.max) * 0.5f;
    const Mathematics::Vector3 half = (worldBounds.max - worldBounds.min) * 0.5f;
    const Mathematics::Vector3 pivotW = worldMat.TransformPoint(reg.Pivot + reg.Translation);

    m_Gizmo.Active = true;
    m_Gizmo.BoundsCenter = Mathematics::WorldPosition(center.x, center.y, center.z);
    m_Gizmo.BoundsHalfExtents = {std::max(half.x, 0.1f), std::max(half.y, 0.1f), std::max(half.z, 0.1f)};
    m_Gizmo.Pivot = Mathematics::WorldPosition(pivotW.x, pivotW.y, pivotW.z);
    m_Status = "Region #" + std::to_string(m_SelectedRegionId) + " (" + std::to_string(count) +
               " splats) — drag to move, Q/E rotate, D duplicate, H/Del hide";
}

void SplatRegionTool::OnPointerEvent(const ScenePointerEvent& event)
{
    ECS::World& world = m_Owner.GetWorld();
    if (event.phase == PointerPhase::Down && event.button == PointerButton::Left)
    {
        const ECS::EntityHandle target = ResolveTargetEntity();
        if (!target.IsValid())
        {
            m_Status = "No GaussianSplatRenderer entity in scene";
            return;
        }
        const auto cloud = LoadEntityCloud(world, target);
        if (!cloud || cloud->Empty())
            return;

        const Mathematics::Matrix4x4 worldMat = EntityWorldMatrix(world, target);
        const Mathematics::Matrix4x4 invWorld = Mathematics::Inverse(worldMat);

        const Mathematics::Vector3 rayOriginW{
            static_cast<float>(event.Anchor.X + event.AnchorRay.origin.x),
            static_cast<float>(event.Anchor.Y + event.AnchorRay.origin.y),
            static_cast<float>(event.Anchor.Z + event.AnchorRay.origin.z)};
        const Mathematics::Vector3 localOrigin = invWorld.TransformPoint(rayOriginW);
        const Mathematics::Vector4 localDir4 = invWorld.Transform(
            Mathematics::Vector4{event.AnchorRay.direction.x,
                                 event.AnchorRay.direction.y,
                                 event.AnchorRay.direction.z, 0.0f});
        const Mathematics::Vector3 localDir =
            Mathematics::Vector3{localDir4.x, localDir4.y, localDir4.z}.NormalizeOr({0.0f, 0.0f, 1.0f});

        const GaussianSplatting::SplatOccupancyGrid grid =
            GaussianSplatting::SplatOccupancyGrid::Build(*cloud, 0.25f, 0.05f);
        const std::optional<uint32> hitCell = grid.PickCell(Mathematics::Ray3D{localOrigin, localDir});
        if (!hitCell.has_value())
            return;

        const auto existing = GaussianSplatExtractionSystem::GetEntityRegionTable(
            world.GetWorldId(), target.Bits());
        uint32 pickedRegion = 0u;
        if (existing && !grid.Cells[*hitCell].SplatIndices.empty())
        {
            const uint32 sIdx = grid.Cells[*hitCell].SplatIndices[0];
            if (sIdx < existing->SplatRegionIds.size())
                pickedRegion = existing->SplatRegionIds[sIdx];
        }

        if (pickedRegion == 0u)
        {
            const GaussianSplatting::SplatRegionSelection sel =
                GaussianSplatting::GrowConnectedRegion(grid, *hitCell);
            if (sel.SplatIndices.empty())
                return;
            auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>();
            if (existing)
                *nextTable = *existing;
            pickedRegion = nextTable->CreateRegionFromSelection(*cloud, sel);
            GaussianSplatExtractionSystem::SetEntityCloudOverride(
                world.GetWorldId(), target.Bits(), cloud, nextTable);
        }

        m_ActiveEntity = target;
        m_SelectedRegionId = pickedRegion;
        UpdateGizmoAndStatus();

        if (const auto table = GaussianSplatExtractionSystem::GetEntityRegionTable(
                world.GetWorldId(), target.Bits());
            table && pickedRegion < table->Regions.size())
        {
            m_DragPlaneY = m_Gizmo.Pivot.Y;
            m_DragStartTranslation = table->Regions[pickedRegion].Translation;
            if (IntersectDragPlane(event, m_DragStartHit))
                m_Dragging = true;
        }
        return;
    }

    if (event.phase == PointerPhase::Move && m_Dragging && m_ActiveEntity.IsValid() && m_SelectedRegionId > 0u)
    {
        Mathematics::WorldPosition curHit{};
        if (!IntersectDragPlane(event, curHit))
            return;
        const Mathematics::Vector3 deltaW{
            static_cast<float>(curHit.X - m_DragStartHit.X),
            0.0f,
            static_cast<float>(curHit.Z - m_DragStartHit.Z)};
        const Mathematics::Matrix4x4 invWorld =
            Mathematics::Inverse(EntityWorldMatrix(world, m_ActiveEntity));
        const Mathematics::Vector4 deltaL4 = invWorld.Transform(
            Mathematics::Vector4{deltaW.x, deltaW.y, deltaW.z, 0.0f});
        const Mathematics::Vector3 deltaL{deltaL4.x, deltaL4.y, deltaL4.z};

        const auto existing = GaussianSplatExtractionSystem::GetEntityRegionTable(
            world.GetWorldId(), m_ActiveEntity.Bits());
        if (!existing || m_SelectedRegionId >= existing->Regions.size())
            return;
        auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
        nextTable->Regions[m_SelectedRegionId].Translation = m_DragStartTranslation + deltaL;
        GaussianSplatExtractionSystem::SetEntityRegionTable(
            world.GetWorldId(), m_ActiveEntity.Bits(), nextTable);
        UpdateGizmoAndStatus();
        return;
    }

    if (event.phase == PointerPhase::Up && m_Dragging)
    {
        m_Dragging = false;
        if (m_ActiveEntity.IsValid())
            RefreshShadowProxiesIfPresent(m_ActiveEntity);
    }
}

bool SplatRegionTool::OnKeyEvent(const SceneKeyEvent& event)
{
    if (!event.pressed || !m_ActiveEntity.IsValid() || m_SelectedRegionId == 0u)
        return false;

    ECS::World& world = m_Owner.GetWorld();
    const auto existing = GaussianSplatExtractionSystem::GetEntityRegionTable(
        world.GetWorldId(), m_ActiveEntity.Bits());
    if (!existing || m_SelectedRegionId >= existing->Regions.size())
        return false;

    const int key = static_cast<int>(event.keyCode);
    if (key == Input::kKeyCode_Q || key == Input::kKeyCode_E)
    {
        const float deg = (key == Input::kKeyCode_Q) ? -15.0f : 15.0f;
        auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
        const auto deltaRot = Mathematics::Quaternion::FromAxisAngle(
            {0.0f, 1.0f, 0.0f}, Mathematics::ToRadians(deg));
        nextTable->Regions[m_SelectedRegionId].Rotation =
            (deltaRot * nextTable->Regions[m_SelectedRegionId].Rotation).Normalized();
        GaussianSplatExtractionSystem::SetEntityRegionTable(
            world.GetWorldId(), m_ActiveEntity.Bits(), nextTable);
        RefreshShadowProxiesIfPresent(m_ActiveEntity);
        UpdateGizmoAndStatus();
        return true;
    }
    if (key == Input::kKeyCode_D)
    {
        const auto cloud = LoadEntityCloud(world, m_ActiveEntity);
        if (!cloud || cloud->Empty())
            return false;
        auto nextCloud = std::make_shared<GaussianSplatting::SplatCloud>(*cloud);
        auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
        m_SelectedRegionId = nextTable->DuplicateRegion(*nextCloud, m_SelectedRegionId, {2.0f, 0.0f, 0.0f});
        GaussianSplatExtractionSystem::SetEntityCloudOverride(
            world.GetWorldId(), m_ActiveEntity.Bits(), nextCloud, nextTable);
        RefreshShadowProxiesIfPresent(m_ActiveEntity);
        UpdateGizmoAndStatus();
        return true;
    }
    if (key == Input::kKeyCode_H)
    {
        auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
        const bool nextVis = !nextTable->Regions[m_SelectedRegionId].Visible;
        nextTable->SetRegionVisible(m_SelectedRegionId, nextVis);
        GaussianSplatExtractionSystem::SetEntityRegionTable(
            world.GetWorldId(), m_ActiveEntity.Bits(), nextTable);
        RefreshShadowProxiesIfPresent(m_ActiveEntity);
        UpdateGizmoAndStatus();
        return true;
    }
    return false;
}

bool SplatRegionTool::DeleteSelection()
{
    if (!m_ActiveEntity.IsValid() || m_SelectedRegionId == 0u)
        return false;
    ECS::World& world = m_Owner.GetWorld();
    const auto existing = GaussianSplatExtractionSystem::GetEntityRegionTable(
        world.GetWorldId(), m_ActiveEntity.Bits());
    if (!existing || m_SelectedRegionId >= existing->Regions.size())
        return false;
    auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
    nextTable->SetRegionVisible(m_SelectedRegionId, false);
    GaussianSplatExtractionSystem::SetEntityRegionTable(
        world.GetWorldId(), m_ActiveEntity.Bits(), nextTable);
    RefreshShadowProxiesIfPresent(m_ActiveEntity);
    m_SelectedRegionId = 0u;
    UpdateGizmoAndStatus();
    return true;
}

void SplatRegionTool::GatherGizmos(GizmoCollector& collector)
{
    if (m_Gizmo.Active)
        collector.AddGizmo(&m_Gizmo);
}

} // namespace GameEngine::Editor::SceneTools

namespace GameEngine::Editor
{

SceneViewToolStripEntry MakeSplatRegionToolStripEntry()
{
    SceneViewToolStripEntry entry;
    entry.Id = SceneTools::kSplatRegionToolId;
    entry.Tooltip = "Splat Region Tool (click to segment, drag to move, Q/E rotate, D duplicate)";
    entry.Icon = EditorIcons::kSparkles;
    entry.CreateTool = [](SceneViewController& owner) -> std::unique_ptr<SceneTools::ISceneTool>
    {
        return std::make_unique<SceneTools::SplatRegionTool>(owner);
    };
    entry.UnavailableReason = "Add a GaussianSplatRenderer entity to edit splat regions";
    entry.IsAvailable = [](ECS::World* world) -> bool
    {
        if (!world)
            return false;
        bool hasSplat = false;
        world->Query<ECS::Read<Components::GaussianSplatRenderer>>()
            .Each([&](ECS::EntityHandle, const Components::GaussianSplatRenderer&)
                  { hasSplat = true; });
        return hasSplat;
    };
    return entry;
}

} // namespace GameEngine::Editor
