#include "Placement/PlacementGizmos.h"

#include "SceneView/ComponentGizmoRegistry.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace GameEngine::Editor::SceneTools
{
namespace
{
using Mathematics::Vector3;
constexpr float kBoxWidth = 2.0f;
constexpr float kLineWidth = 1.5f;
const Color kProposalColor(0.20f, 0.88f, 0.67f, 0.95f);
const Color kPinnedColor(0.55f, 0.67f, 0.74f, 0.80f);
const Color kWarningColor(1.0f, 0.63f, 0.18f, 0.95f);
const Color kZoneColor(1.0f, 0.28f, 0.36f, 0.92f);
const Color kTargetColor(0.38f, 0.72f, 1.0f, 0.90f);

bool IsFinite(const Vector3& point)
{
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

void DrawPlacementPreview(GizmoRenderContext& context, const ECS::World& world)
{
    PlacementGizmos::Get().Draw(context, world);
}
} // namespace

PlacementGizmos& PlacementGizmos::Get()
{
    static PlacementGizmos gizmos;
    return gizmos;
}

void PlacementGizmos::Register()
{
    ComponentGizmoRegistry::Get().RegisterWorld(&DrawPlacementPreview);
}

void PlacementGizmos::Clear()
{
    m_World = {};
    m_Proposals.clear();
    m_Exclusions.clear();
    m_Offsets.clear();
    m_Targets.clear();
}

void PlacementGizmos::Show(HistoryWorldRef world, Mathematics::WorldPosition anchor,
                           std::span<const LevelDesign::PlacementObject> before,
                           const LevelDesign::PlacementResult& result,
                           std::span<const LevelDesign::PlacementConstraint> constraints,
                           std::span<const LevelDesign::PlacementExclusion> exclusions)
{
    Clear();
    m_World = world;
    m_Anchor = anchor;
    FlatMap<std::string, const LevelDesign::PlacementObject*> objects;
    objects.Reserve(result.Objects.size());
    FastHashSet<std::string_view> warnedObjects;
    warnedObjects.reserve(result.Objects.size());
    for (const auto& issue : result.Issues)
        warnedObjects.insert(issue.Object);
    for (std::size_t index = 0; index < result.Objects.size(); ++index)
    {
        const auto& object = result.Objects[index];
        const float rotationLength = glm::dot(object.Rotation.GetGLM(), object.Rotation.GetGLM());
        if (!IsFinite(object.Position) || !IsFinite(object.HalfExtents) ||
            object.HalfExtents.x < 0 || object.HalfExtents.y < 0 || object.HalfExtents.z < 0 ||
            !std::isfinite(rotationLength) || rotationLength <= 0)
            continue;
        const bool warning = warnedObjects.contains(object.Id);
        m_Proposals.push_back({object.Position, object.Rotation.Normalized(), object.HalfExtents,
                               warning, object.Pinned});
        objects.InsertOrAssign(object.Id, &object);
        if (index < before.size() && IsFinite(before[index].Position) &&
            (before[index].Position - object.Position).LengthSquared() > 0)
            m_Offsets.push_back({before[index].Position, object.Position});
    }

    for (const auto& constraint : constraints)
    {
        const auto object = objects.Find(constraint.Object);
        if (!object)
            continue;
        for (const auto* targetName : { &constraint.Target, &constraint.EndTarget })
        {
            if (const auto target = objects.Find(*targetName))
                m_Targets.push_back({(*object)->Position, (*target)->Position});
        }
        if (constraint.Target.empty() && IsFinite(constraint.Point))
        {
            const auto position = (*object)->Position;
            if (constraint.Relation == LevelDesign::PlacementRelation::Ground &&
                std::isfinite(constraint.Normal.LengthSquared()))
            {
                const auto normal = constraint.Normal.NormalizeOr({0, 1, 0});
                const auto projected = position - normal * Vector3::Dot(position - constraint.Point, normal);
                if (IsFinite(projected))
                    m_Targets.push_back({position, projected});
            }
            if (constraint.Relation == LevelDesign::PlacementRelation::Facing)
                m_Targets.push_back({position, constraint.Point});
        }
    }
    for (const auto& zone : exclusions)
    {
        const auto halfExtents = (zone.Max - zone.Min) * 0.5f;
        const auto center = zone.Min + halfExtents;
        if (IsFinite(center) && IsFinite(halfExtents) && halfExtents.x > 0 &&
            halfExtents.y > 0 && halfExtents.z > 0)
            m_Exclusions.push_back({center, {}, halfExtents, false, false});
    }
}

void PlacementGizmos::Draw(GizmoRenderContext& context, const ECS::World& world) const
{
    if (m_World.Resolve() != &world)
        return;

    for (const auto& region : m_Exclusions)
        context.DrawWireBox(context.ToDrawFrame(m_Anchor + region.Position), region.HalfExtents, kZoneColor, kBoxWidth);
    for (const auto& box : m_Proposals)
    {
        const Color& color = box.Warning ? kWarningColor : (box.Pinned ? kPinnedColor : kProposalColor);
        const Mathematics::Matrix4x4 rotation(glm::mat4_cast(box.Rotation.GetGLM()));
        const auto frame = context.ToDrawFrame(m_Anchor + box.Position, rotation);
        context.DrawTransformedWireBox(frame, box.HalfExtents * -1.0f, box.HalfExtents, color, kBoxWidth);
    }
    for (const auto& line : m_Targets)
        context.DrawColoredLine(context.ToDrawFrame(m_Anchor + line.Start),
                                context.ToDrawFrame(m_Anchor + line.End), kTargetColor, kLineWidth);
    for (const auto& line : m_Offsets)
        context.DrawColoredLine(context.ToDrawFrame(m_Anchor + line.Start),
                                context.ToDrawFrame(m_Anchor + line.End), kProposalColor, kLineWidth);
}

} // namespace GameEngine::Editor::SceneTools
