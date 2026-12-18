#pragma once

#include "LevelDesign/SpatialPlacement.h"
#include "Mathematics/WorldPosition.h"
#include "UndoRedo/History/HistoryWorldRef.h"

#include <span>
#include <vector>

namespace GameEngine::Editor::SceneTools
{
class GizmoRenderContext;

/// Stores the spatial preview for the scene view without changing the world.
class PlacementGizmos
{
public:
    static PlacementGizmos& Get();
    static void Register();

    void Show(HistoryWorldRef world, Mathematics::WorldPosition anchor,
              std::span<const LevelDesign::PlacementObject> before,
              const LevelDesign::PlacementResult& result,
              std::span<const LevelDesign::PlacementConstraint> constraints,
              std::span<const LevelDesign::PlacementExclusion> exclusions);
    void Clear();

    /// Draws only for the world that owns the pending preview.
    void Draw(GizmoRenderContext& context, const ECS::World& world) const;

private:
    struct Box
    {
        Mathematics::Vector3 Position;
        Mathematics::Quaternion Rotation;
        Mathematics::Vector3 HalfExtents;
        bool Warning = false;
        bool Pinned = false;
    };

    struct Path
    {
        Mathematics::Vector3 Start;
        Mathematics::Vector3 End;
    };

    HistoryWorldRef m_World;
    Mathematics::WorldPosition m_Anchor;
    std::vector<Box> m_Proposals;
    std::vector<Box> m_Exclusions;
    std::vector<Path> m_Offsets;
    std::vector<Path> m_Targets;
};
} // namespace GameEngine::Editor::SceneTools
