#include "SurfaceAging/SurfaceAgingApi.h"

#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"

#include <algorithm>

namespace GameEngine::SurfaceAging
{

bool ApplyPresetToEntity(ECS::World& world, ECS::EntityHandle entity,
                         Components::SurfaceAgingPreset preset)
{
    if (!world.IsValid(entity))
        return false;

    Components::SurfaceAging aging{};
    if (const auto* existing = world.GetComponent<Components::SurfaceAging>(entity))
        aging = *existing;

    ApplySurfaceAgingPreset(aging, preset);
    if (auto* write = world.GetComponentForWrite<Components::SurfaceAging>(entity))
        *write = aging;
    else
        world.AddComponentImmediate(entity, aging);
    return true;
}

bool SetEntityDebugView(ECS::World& world, ECS::EntityHandle entity,
                        Components::SurfaceAgingDebugView view)
{
    if (!world.IsValid(entity))
        return false;
    auto* aging = world.GetComponentForWrite<Components::SurfaceAging>(entity);
    if (!aging)
        return false;
    aging->DebugView = view;
    return true;
}

bool AppendBrushStroke(ECS::World& world, ECS::EntityHandle entity,
                       const Components::SurfaceAgingBrushStroke& stroke)
{
    if (!world.IsValid(entity) || stroke.Radius <= 1.0e-5f)
        return false;

    Components::SurfaceAgingBrushMask mask{};
    if (const auto* existing = world.GetComponent<Components::SurfaceAgingBrushMask>(entity))
        mask = *existing;

    if (mask.StrokeCount < Components::kMaxSurfaceAgingBrushStrokes)
    {
        mask.Strokes[mask.StrokeCount++] = stroke;
    }
    else
    {
        for (uint32 i = 1u; i < Components::kMaxSurfaceAgingBrushStrokes; ++i)
            mask.Strokes[i - 1u] = mask.Strokes[i];
        mask.Strokes[Components::kMaxSurfaceAgingBrushStrokes - 1u] = stroke;
    }
    ++mask.Revision;

    if (auto* write = world.GetComponentForWrite<Components::SurfaceAgingBrushMask>(entity))
        *write = mask;
    else
        world.AddComponentImmediate(entity, mask);
    return true;
}

bool ClearBrushMask(ECS::World& world, ECS::EntityHandle entity)
{
    if (!world.IsValid(entity))
        return false;
    auto* mask = world.GetComponentForWrite<Components::SurfaceAgingBrushMask>(entity);
    if (!mask)
        return false;
    mask->StrokeCount = 0u;
    ++mask->Revision;
    return true;
}

SurfaceAgingMaskSample QueryEntityMasksAtPoint(ECS::World& world, ECS::EntityHandle entity,
                                               const Mathematics::Vector3& worldPosition,
                                               const Mathematics::Vector3& worldNormal,
                                               float32 signedCurvature,
                                               float32 localHeight01)
{
    if (!world.IsValid(entity))
        return {};
    const auto* aging = world.GetComponent<Components::SurfaceAging>(entity);
    if (!aging)
        return {};

    SurfaceSampleInput input;
    input.WorldPosition = worldPosition;
    input.LocalPosition = worldPosition;
    input.WorldNormal = worldNormal;
    input.LocalNormal = worldNormal;
    input.SignedCurvature = std::clamp(signedCurvature, -1.0f, 1.0f);
    input.Convexity = std::max(0.0f, input.SignedCurvature);
    input.Cavity = std::max(0.0f, -input.SignedCurvature);
    input.LocalHeight01 = localHeight01;
    input.GroundHeight = aging->Height.GroundHeight;

    if (const auto* wt = world.GetComponent<Components::WorldTransform>(entity))
    {
        const glm::vec3 rel(static_cast<float>(worldPosition.x - wt->Position.X),
                            static_cast<float>(worldPosition.y - wt->Position.Y),
                            static_cast<float>(worldPosition.z - wt->Position.Z));
        const glm::mat3 invBasis = glm::inverse(wt->Basis.GetGLM());
        const glm::vec3 loc = invBasis * rel;
        const glm::vec3 locN = invBasis * glm::vec3(worldNormal.x, worldNormal.y, worldNormal.z);
        input.LocalPosition = Mathematics::Vector3(loc.x, loc.y, loc.z);
        input.LocalNormal = Mathematics::Vector3(locN.x, locN.y, locN.z).NormalizeOr(worldNormal);
    }

    const auto* brushMask = world.GetComponent<Components::SurfaceAgingBrushMask>(entity);
    return EvaluateSurfaceAgingMasks(*aging, input, brushMask);
}

SurfaceAgingStats GetEntityAgingStats(const ECS::World& world, ECS::EntityHandle entity)
{
    SurfaceAgingStats stats{};
    if (!world.IsValid(entity))
        return stats;
    if (const auto* ov = world.GetComponent<Components::SurfaceAgingOverride>(entity))
    {
        stats.PeelFlakeCount = ov->GeneratedPeelCount;
        stats.MossTuftCount = ov->GeneratedMossTuftCount;
        stats.MicroScatterCount = ov->GeneratedMicroScatterCount;
        stats.OverlayActive = ov->Active;
    }
    return stats;
}

} // namespace GameEngine::SurfaceAging
