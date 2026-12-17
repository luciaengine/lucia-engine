#include "Inspectors/ThreeppFeatureInspectors.h"

#include "Components/Transform.h"
#include "Components/UI/UIDocument.h"
#include "Components/World/ConveyorBelt.h"
#include "Components/World/FlockAgent.h"
#include "Components/World/GranularEmitter.h"
#include "Components/World/RotorDownwash.h"
#include "Components/World/VesselWake.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/VectorOps.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <algorithm>

namespace GameEngine::Editor::SceneTools
{
namespace
{

const Color kWorldGizmoColor(0.25f, 0.90f, 0.65f, 0.9f);
const Color kUiGizmoColor(0.35f, 0.72f, 1.0f, 0.95f);
constexpr float kThickness = 1.5f;

GizmoFrame DrawWorldTransformFrame(const GizmoRenderContext& context, const Components::WorldTransform& xf)
{
    return context.ToDrawFrame(xf.Position, xf.ToMatrix4x4(Mathematics::Vector3{}));
}

void DrawConveyorBeltGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* belt = world.GetComponent<Components::ConveyorBelt>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!belt || !xf || !belt->Active)
        return;

    const GizmoFrame frame = DrawWorldTransformFrame(context, *xf);
    const float hx = belt->HalfExtents.x;
    const float hy = belt->HalfExtents.y;
    const float hz = belt->HalfExtents.z;

    const auto p000 = frame.TransformPoint({-hx, -hy, -hz});
    const auto p100 = frame.TransformPoint({hx, -hy, -hz});
    const auto p110 = frame.TransformPoint({hx, hy, -hz});
    const auto p010 = frame.TransformPoint({-hx, hy, -hz});
    const auto p001 = frame.TransformPoint({-hx, -hy, hz});
    const auto p101 = frame.TransformPoint({hx, -hy, hz});
    const auto p111 = frame.TransformPoint({hx, hy, hz});
    const auto p011 = frame.TransformPoint({-hx, hy, hz});

    auto line = [&](const GizmoPoint& a, const GizmoPoint& b)
    { context.DrawColoredLine(a, b, kWorldGizmoColor, kThickness); };

    line(p000, p100);
    line(p100, p110);
    line(p110, p010);
    line(p010, p000);
    line(p001, p101);
    line(p101, p111);
    line(p111, p011);
    line(p011, p001);
    line(p000, p001);
    line(p100, p101);
    line(p110, p111);
    line(p010, p011);

    const Mathematics::Vector3 dir =
        belt->DirectionLocal.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const auto start = frame.TransformPoint({0.0f, hy + 0.05f, 0.0f});
    const auto end = frame.TransformPoint(dir * std::max(1.0f, hz * 0.8f) +
                                          Mathematics::Vector3(0.0f, hy + 0.05f, 0.0f));
    context.DrawColoredLine(start, end, kWorldGizmoColor, 2.2f);
}

void DrawRotorDownwashGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* dw = world.GetComponent<Components::RotorDownwash>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!dw || !xf || !dw->Active)
        return;

    const GizmoFrame frame = DrawWorldTransformFrame(context, *xf);
    const auto center = frame.TransformPoint({0.0f, 0.0f, 0.0f});
    const auto axisR = frame.TransformPoint({dw->RotorRadiusMeters, 0.0f, 0.0f}) - center;
    const auto axisF = frame.TransformPoint({0.0f, 0.0f, dw->RotorRadiusMeters}) - center;
    context.DrawWireEllipse(center, axisR, axisF, kWorldGizmoColor, kThickness);

    const float dropY = std::clamp(dw->GroundY - static_cast<float>(xf->Position.Y), -dw->MaxRangeMeters, 0.0f);
    const auto groundCenter = frame.TransformPoint({0.0f, dropY, 0.0f});
    context.DrawWireEllipse(groundCenter, axisR * 1.35f, axisF * 1.35f, kWorldGizmoColor, kThickness);
    context.DrawColoredLine(center, groundCenter, kWorldGizmoColor, kThickness);
}

void DrawVesselWakeGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* wake = world.GetComponent<Components::VesselWake>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!wake || !xf || !wake->Active)
        return;

    const GizmoFrame frame = DrawWorldTransformFrame(context, *xf);
    const float halfBeam = wake->BeamMeters * 0.5f;
    const float wakeLen = std::max(wake->BeamMeters * 3.0f, 2.0f);
    const auto nose = frame.TransformPoint({0.0f, 0.0f, 0.0f});
    const auto leftTail = frame.TransformPoint({-halfBeam * 2.0f, 0.0f, -wakeLen});
    const auto rightTail = frame.TransformPoint({halfBeam * 2.0f, 0.0f, -wakeLen});
    context.DrawColoredLine(nose, leftTail, kWorldGizmoColor, kThickness);
    context.DrawColoredLine(nose, rightTail, kWorldGizmoColor, kThickness);
}

void DrawFlockAgentGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* flock = world.GetComponent<Components::FlockAgent>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!flock || !xf || !flock->Active)
        return;

    const GizmoFrame frame = DrawWorldTransformFrame(context, *xf);
    const auto center = frame.TransformPoint({0.0f, 0.0f, 0.0f});
    const auto axisR = frame.TransformPoint({flock->NeighborRadius, 0.0f, 0.0f}) - center;
    const auto axisF = frame.TransformPoint({0.0f, 0.0f, flock->NeighborRadius}) - center;
    context.DrawWireEllipse(center, axisR, axisF, kWorldGizmoColor, 1.0f);
}

void DrawGranularEmitterGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* emitter = world.GetComponent<Components::GranularEmitter>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!emitter || !xf || !emitter->Enabled)
        return;

    const GizmoFrame frame = DrawWorldTransformFrame(context, *xf);
    const auto center = frame.TransformPoint({0.0f, 0.0f, 0.0f});
    const auto axisR = frame.TransformPoint({emitter->NozzleRadius, 0.0f, 0.0f}) - center;
    const auto axisF = frame.TransformPoint({0.0f, 0.0f, emitter->NozzleRadius}) - center;
    context.DrawWireEllipse(center, axisR, axisF, kWorldGizmoColor, kThickness);
    context.DrawColoredLine(center, frame.TransformPoint({0.0f, -0.6f, 0.0f}), kWorldGizmoColor, kThickness);
}

void DrawWorldSpaceUIPanelGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* doc = world.GetComponent<Components::UIDocument>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!doc || !xf || doc->RenderSpace != Components::UIRenderSpace::WorldSpace)
        return;

    const GizmoFrame frame = DrawWorldTransformFrame(context, *xf);
    const float hw = doc->PanelWidthMeters * 0.5f;
    const float hh = doc->PanelHeightMeters * 0.5f;
    const auto c0 = frame.TransformPoint({-hw, -hh, 0.0f});
    const auto c1 = frame.TransformPoint({hw, -hh, 0.0f});
    const auto c2 = frame.TransformPoint({hw, hh, 0.0f});
    const auto c3 = frame.TransformPoint({-hw, hh, 0.0f});
    context.DrawColoredLine(c0, c1, kUiGizmoColor, kThickness);
    context.DrawColoredLine(c1, c2, kUiGizmoColor, kThickness);
    context.DrawColoredLine(c2, c3, kUiGizmoColor, kThickness);
    context.DrawColoredLine(c3, c0, kUiGizmoColor, kThickness);
    context.DrawColoredLine(frame.TransformPoint({0.0f, 0.0f, 0.0f}),
                            frame.TransformPoint({0.0f, 0.0f, 0.35f}), kUiGizmoColor, kThickness);
}

} // namespace

void RegisterProceduralWorldGizmos()
{
    auto& registry = ComponentGizmoRegistry::Get();
    registry.Register(ECS::GetComponentTypeId<Components::ConveyorBelt>(), DrawConveyorBeltGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::RotorDownwash>(), DrawRotorDownwashGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::VesselWake>(), DrawVesselWakeGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::FlockAgent>(), DrawFlockAgentGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::GranularEmitter>(), DrawGranularEmitterGizmo);
}

void RegisterWorldSpaceUIGizmo()
{
    ComponentGizmoRegistry::Get().Register(
        ECS::GetComponentTypeId<Components::UIDocument>(), DrawWorldSpaceUIPanelGizmo);
}

} // namespace GameEngine::Editor::SceneTools
