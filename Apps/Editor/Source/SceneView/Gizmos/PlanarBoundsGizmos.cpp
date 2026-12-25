#include "Components/Rendering/ContactShadow.h"
#include "Components/Rendering/Lake.h"
#include "Components/Rendering/ShallowWater.h"
#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Spline/SplineComponent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Ocean/LakeSimulationMath.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "SceneView/SceneViewGizmos.h"
#include "Spline/SplineData.h"
#include "Spline/SplineEvaluator.h"
#include "SplineECS/SplineService.h"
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

void DrawLakeSurfaceGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* lake = world.GetComponent<Components::LakeSurface>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!lake || !xf)
        return;

    const Mathematics::Vector3 scale = ResolveGizmoAxisScale(*xf);
    const float hx = std::abs(lake->HalfExtents.x * scale.x);
    const float hz = std::abs(lake->HalfExtents.y * scale.z);
    if (!(hx > 1e-4f) || !(hz > 1e-4f))
        return;

    const glm::mat3& m = xf->Basis.GetGLM();
    const glm::vec3 xAxis = m[0];
    const float len = std::hypot(xAxis.x, xAxis.z);
    const float cosYaw = (len > 1e-5f) ? (xAxis.x / len) : 1.0f;
    const float sinYaw = (len > 1e-5f) ? (xAxis.z / len) : 0.0f;
    auto toWorldOffset = [&](float lx, float lz) -> Mathematics::Vector3
    {
        return Mathematics::Vector3(cosYaw * lx - sinYaw * lz, 0.0f, sinYaw * lx + cosYaw * lz);
    };

    const GizmoPoint center = context.ToDrawFrame(xf->Position);
    const Color kLakeColor(0.18f, 0.88f, 0.78f, 0.95f);
    GizmoLineBatch batch(context, kLakeColor, kPrimaryThickness);

    if (lake->Shape == Components::LakeShape::Spline)
    {
        const auto* splineComp = world.GetComponent<Components::SplineComponent>(entity);
        auto* splineService = SplineECS::SplineService::TryGet();
        const Spline::SplineData* data = (splineComp && splineService)
            ? splineService->GetSplineData(
                  SplineECS::SplineHandle(splineComp->SplineDataIndex, splineComp->SplineDataGeneration))
            : nullptr;
        if (data && data->Points.size() >= 3u && data->TotalArcLength > 1e-3f)
        {
            const uint32_t sampleCount = std::clamp<uint32_t>(
                static_cast<uint32_t>(std::ceil(data->TotalArcLength / 2.5f)),
                8u,
                Ocean::kMaxLakeSplinePolygonPoints);
            std::vector<Spline::SplineFrame> frames;
            Spline::SampleUniform(*data, sampleCount, frames);
            if (frames.size() >= 3u)
            {
                const glm::mat3& basis = xf->Basis.GetGLM();
                for (size_t i = 0; i < frames.size(); ++i)
                {
                    const auto& a = frames[i].Position;
                    const auto& b = frames[(i + 1u) % frames.size()].Position;
                    const glm::vec3 wa = basis * glm::vec3(a.x, a.y, a.z);
                    const glm::vec3 wb = basis * glm::vec3(b.x, b.y, b.z);
                    batch.AddLine(center + Mathematics::Vector3(wa.x, 0.0f, wa.z),
                                  center + Mathematics::Vector3(wb.x, 0.0f, wb.z));
                }
            }
        }
        else
        {
            constexpr int kSegments = 40;
            constexpr float kTwoPi = 6.28318530718f;
            for (int i = 0; i < kSegments; ++i)
            {
                const float a0 = (static_cast<float>(i) / static_cast<float>(kSegments)) * kTwoPi;
                const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kSegments)) * kTwoPi;
                const GizmoPoint p0 = center + toWorldOffset(std::cos(a0) * hx, std::sin(a0) * hz);
                const GizmoPoint p1 = center + toWorldOffset(std::cos(a1) * hx, std::sin(a1) * hz);
                batch.AddLine(p0, p1);
            }
        }
    }
    else if (lake->Shape == Components::LakeShape::Rectangle)
    {
        const GizmoPoint c0 = center + toWorldOffset(-hx, -hz);
        const GizmoPoint c1 = center + toWorldOffset(hx, -hz);
        const GizmoPoint c2 = center + toWorldOffset(hx, hz);
        const GizmoPoint c3 = center + toWorldOffset(-hx, hz);
        batch.AddLine(c0, c1);
        batch.AddLine(c1, c2);
        batch.AddLine(c2, c3);
        batch.AddLine(c3, c0);
    }
    else
    {
        constexpr int kSegments = 40;
        constexpr float kTwoPi = 6.28318530718f;
        for (int i = 0; i < kSegments; ++i)
        {
            const float a0 = (static_cast<float>(i) / static_cast<float>(kSegments)) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kSegments)) * kTwoPi;
            const GizmoPoint p0 = center + toWorldOffset(std::cos(a0) * hx, std::sin(a0) * hz);
            const GizmoPoint p1 = center + toWorldOffset(std::cos(a1) * hx, std::sin(a1) * hz);
            batch.AddLine(p0, p1);
        }
    }

    if (lake->WhirlpoolEnabled)
    {
        const Color kVortexColor(0.45f, 0.96f, 0.92f, 0.90f);
        GizmoLineBatch vortexBatch(context, kVortexColor, kBandThickness);
        const float r = std::max(0.25f, lake->WhirlpoolRadius);
        const float ox = lake->WhirlpoolOffsetXZ.x;
        const float oz = lake->WhirlpoolOffsetXZ.y;
        constexpr int kSegments = 24;
        constexpr float kTwoPi = 6.28318530718f;
        for (int i = 0; i < kSegments; ++i)
        {
            const float a0 = (static_cast<float>(i) / static_cast<float>(kSegments)) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kSegments)) * kTwoPi;
            const GizmoPoint p0 = center + toWorldOffset(ox + std::cos(a0) * r, oz + std::sin(a0) * r);
            const GizmoPoint p1 = center + toWorldOffset(ox + std::cos(a1) * r, oz + std::sin(a1) * r);
            vortexBatch.AddLine(p0, p1);
        }
    }
}
void DrawShallowWaterGizmo(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* sw = world.GetComponent<Components::ShallowWater>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!sw || !xf)
        return;

    const Mathematics::Vector3 scale = ResolveGizmoAxisScale(*xf);
    const float hx = std::abs(sw->HalfExtents.x * scale.x);
    const float hz = std::abs(sw->HalfExtents.y * scale.z);
    if (!(hx > 1e-4f) || !(hz > 1e-4f))
        return;

    const glm::mat3& m = xf->Basis.GetGLM();
    const glm::vec3 xAxis = m[0];
    const float len = std::hypot(xAxis.x, xAxis.z);
    const float cosYaw = (len > 1e-5f) ? (xAxis.x / len) : 1.0f;
    const float sinYaw = (len > 1e-5f) ? (xAxis.z / len) : 0.0f;
    auto toWorldOffset = [&](float lx, float lz) -> Mathematics::Vector3
    {
        return Mathematics::Vector3(cosYaw * lx - sinYaw * lz, 0.0f, sinYaw * lx + cosYaw * lz);
    };

    const GizmoPoint center = context.ToDrawFrame(xf->Position);
    const Color kShallowWaterColor(0.22f, 0.86f, 0.94f, 0.95f);
    GizmoLineBatch batch(context, kShallowWaterColor, kPrimaryThickness);

    if (sw->Shape == Components::ShallowWaterShape::Rectangle)
    {
        const GizmoPoint c0 = center + toWorldOffset(-hx, -hz);
        const GizmoPoint c1 = center + toWorldOffset(hx, -hz);
        const GizmoPoint c2 = center + toWorldOffset(hx, hz);
        const GizmoPoint c3 = center + toWorldOffset(-hx, hz);
        batch.AddLine(c0, c1);
        batch.AddLine(c1, c2);
        batch.AddLine(c2, c3);
        batch.AddLine(c3, c0);
    }
    else
    {
        constexpr int kSegments = 40;
        constexpr float kTwoPi = 6.28318530718f;
        for (int i = 0; i < kSegments; ++i)
        {
            const float a0 = (static_cast<float>(i) / static_cast<float>(kSegments)) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kSegments)) * kTwoPi;
            const GizmoPoint p0 = center + toWorldOffset(std::cos(a0) * hx, std::sin(a0) * hz);
            const GizmoPoint p1 = center + toWorldOffset(std::cos(a1) * hx, std::sin(a1) * hz);
            batch.AddLine(p0, p1);
        }
    }
}
} // namespace

void RegisterPlanarBoundsGizmos()
{
    auto& registry = ComponentGizmoRegistry::Get();
    registry.Register(ECS::GetComponentTypeId<Components::ContactShadowReceiver>(), DrawContactShadowReceiverGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::WaterRipplePool>(), DrawWaterRipplePoolGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::LakeSurface>(), DrawLakeSurfaceGizmo);
    registry.Register(ECS::GetComponentTypeId<Components::ShallowWater>(), DrawShallowWaterGizmo);
}

} // namespace GameEngine::Editor::SceneTools
