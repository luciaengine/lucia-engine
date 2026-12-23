#include "SurfaceAging/SurfaceAgingToolsScriptApi.h"

#include "SurfaceAging/SurfaceAgingApi.h"

namespace GameEngine::SurfaceAging::Script
{

bool ApplyPreset(ECS::World& world, ECS::EntityHandle entity, AgingPreset preset)
{
    return SurfaceAging::ApplyPresetToEntity(
        world, entity, static_cast<Components::SurfaceAgingPreset>(static_cast<uint8>(preset)));
}

bool SetDebugView(ECS::World& world, ECS::EntityHandle entity, AgingDebugView view)
{
    return SurfaceAging::SetEntityDebugView(
        world, entity, static_cast<Components::SurfaceAgingDebugView>(static_cast<uint8>(view)));
}

bool PaintMaskStroke(ECS::World& world, ECS::EntityHandle entity, Mathematics::Vector3 localCenter,
                     float32 radius, float32 strength, AgingBrushMode mode, AgingMaskLayer targetLayer)
{
    Components::SurfaceAgingBrushStroke stroke{};
    stroke.LocalCenter = localCenter;
    stroke.Radius = radius;
    stroke.Strength = strength;
    stroke.Mode = static_cast<Components::SurfaceAgingBrushMode>(static_cast<uint8>(mode));
    stroke.TargetLayer = static_cast<Components::SurfaceAgingMaskLayer>(static_cast<uint8>(targetLayer));
    return SurfaceAging::AppendBrushStroke(world, entity, stroke);
}

bool ClearBrushMask(ECS::World& world, ECS::EntityHandle entity)
{
    return SurfaceAging::ClearBrushMask(world, entity);
}

MaskSample QueryMasks(ECS::World& world, ECS::EntityHandle entity, Mathematics::Vector3 worldPosition,
                      Mathematics::Vector3 worldNormal, float32 signedCurvature, float32 localHeight01)
{
    const SurfaceAgingMaskSample s =
        SurfaceAging::QueryEntityMasksAtPoint(world, entity, worldPosition, worldNormal, signedCurvature, localHeight01);
    MaskSample out{};
    out.Curvature = s.CurvatureMask;
    out.TopOrientation = s.Orientation.Top;
    out.SideOrientation = s.Orientation.Side;
    out.UndersideOrientation = s.Orientation.Underside;
    out.HeightMask = s.HeightMask;
    out.LocalBrushDelta = s.LocalBrushDelta;
    out.EdgeWear = s.EdgeWear;
    out.WearTear = s.WearTear;
    out.Cavities = s.Cavities;
    out.Dirt = s.Dirt;
    out.PaintCoverage = s.PaintCoverage;
    out.PaintPeelEdge = s.PaintPeelEdge;
    out.Moss = s.Moss;
    return out;
}

DetailCounts GetDetailCounts(ECS::World& world, ECS::EntityHandle entity)
{
    const SurfaceAgingStats stats = SurfaceAging::GetEntityAgingStats(world, entity);
    DetailCounts out{};
    out.PeelFlakes = stats.PeelFlakeCount;
    out.MossTufts = stats.MossTuftCount;
    out.MicroScatter = stats.MicroScatterCount;
    out.OverlayActive = stats.OverlayActive;
    return out;
}

} // namespace GameEngine::SurfaceAging::Script
