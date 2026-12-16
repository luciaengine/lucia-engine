#include "SceneView/Gizmos/PlanarBoundsGizmos.h"

#include "Components/Rendering/ContactShadow.h"
#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Editor::SceneTools
{
namespace
{
constexpr float kPrimaryThickness = 1.6f;
constexpr float kBandThickness = 1.0f;

Mathematics::Vector3 ResolveGizmoAxisScale(const Components::WorldTransform& transform)
{
    const glm::mat3& m = transform.Basis.GetGLM();
    const float sx = glm::length(m[0]);
    const float sy = glm::length(m[1]);
    const float sz = glm::length(m[2]);
    return {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};
}

void DrawHorizontalRect(GizmoLineBatch& batch, const GizmoPoint& center, float yOffset, float hx, float hz)
{
    const GizmoPoint c0 = center + Mathematics::Vector3(-hx, yOffset, -hz);
    const GizmoPoint c1 = center + Mathematics::Vector3(hx, yOffset, -hz);
    const GizmoPoint c2 = center + Mathematics::Vector3(hx, yOffset, hz);
    const GizmoPoint c3 = center + Mathematics::Vector3(-hx, yOffset, hz);
    batch.AddLine(c0, c1);
    batch.AddLine(c1, c2);
    batch.AddLine(c2, c3);
    batch.AddLine(c3, c0);
}

void DrawVerticalCornerStruts(GizmoLineBatch& batch, const GizmoPoint& center, float yMin, float yMax, float hx, float hz)
{
    batch.AddLine(center + Mathematics::Vector3(-hx, yMin, -hz), center + Mathematics::Vector3(-hx, yMax, -hz));
    batch.AddLine(center + Mathematics::Vector3(hx, yMin, -hz), center + Mathematics::Vector3(hx, yMax, -hz));
    batch.AddLine(center + Mathematics::Vector3(hx, yMin, hz), center + Mathematics::Vector3(hx, yMax, hz));
    batch.AddLine(center + Mathematics::Vector3(-hx, yMin, hz), center + Mathematics::Vector3(-hx, yMax, hz));
}

void DrawContactShadowReceiverGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* receiver = world.GetComponent<Components::ContactShadowReceiver>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!receiver || !xf)
        return;

    const Mathematics::Vector3 scale = ResolveGizmoAxisScale(*xf);
    const float hx = std::abs(receiver->HalfExtents.x * scale.x);
    const float hz = std::abs(receiver->HalfExtents.y * scale.z);
    if (!(hx > 1e-4f) || !(hz > 1e-4f))
        return;

    const GizmoPoint center = context.ToDrawFrame(xf->Position);
    const Color kPlaneColor(1.0f, 0.72f, 0.24f, 0.95f);
    const Color kGapColor(1.0f, 0.72f, 0.24f, 0.35f);
    {
        GizmoLineBatch planeBatch(context, kPlaneColor, kPrimaryThickness);
        DrawHorizontalRect(planeBatch, center, 0.0f, hx, hz);
    }

    const float gapY = std::max(0.0f, receiver->MaxCasterGapY);
    if (gapY > 1e-3f)
    {
        GizmoLineBatch gapBatch(context, kGapColor, kBandThickness);
        DrawHorizontalRect(gapBatch, center, gapY, hx, hz);
        DrawVerticalCornerStruts(gapBatch, center, 0.0f, gapY, hx, hz);
    }
}

void DrawWaterRipplePoolGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* pool = world.GetComponent<Components::WaterRipplePool>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!pool || !xf)
        return;

    const Mathematics::Vector3 scale = ResolveGizmoAxisScale(*xf);
    const float hx = std::abs(pool->HalfExtents.x * scale.x);
    const float hz = std::abs(pool->HalfExtents.y * scale.z);
    if (!(hx > 1e-4f) || !(hz > 1e-4f))
        return;

    const GizmoPoint center = context.ToDrawFrame(xf->Position);
    const Color kSurfaceColor(0.22f, 0.86f, 0.98f, 0.95f);
    const Color kBandColor(0.22f, 0.86f, 0.98f, 0.32f);
    {
        GizmoLineBatch surfaceBatch(context, kSurfaceColor, kPrimaryThickness);
        DrawHorizontalRect(surfaceBatch, center, 0.0f, hx, hz);
    }

    const float bandY = std::max(0.0f, pool->InteractionHeightBand);
    if (bandY > 1e-3f)
    {
        GizmoLineBatch bandBatch(context, kBandColor, kBandThickness);
        DrawHorizontalRect(bandBatch, center, bandY, hx, hz);
        DrawHorizontalRect(bandBatch, center, -bandY, hx, hz);
        DrawVerticalCornerStruts(bandBatch, center, -bandY, bandY, hx, hz);
    }
}
} // namespace

void RegisterPlanarBoundsGizmos()
{
    auto& registry = ComponentGizmoRegistry::Get();
    registry.Register(ECS::GetComponentTypeId<Components::ContactShadowReceiver>(), DrawContactShadowReceiverGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::WaterRipplePool>(), DrawWaterRipplePoolGizmo);
}

} // namespace GameEngine::Editor::SceneTools
