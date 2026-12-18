#include "Placement/PlacementGizmos.h"

#include "ECS/Entity.h"
#include "GizmoTestCamera.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "SceneView/SceneViewGizmos.h"

#include <gtest/gtest.h>

namespace GameEngine::Editor::SceneTools
{
namespace
{
constexpr Rendering::ViewId kView = 27;

std::size_t DrawPreviewLines(ECS::World& world)
{
    ResetGizmoLineGroups(kView);
    GizmoRenderContext context(kView, kView, TestStubs::MakeGizmoTestCamera());
    ComponentGizmoRegistry::Get().DrawWorld(context, world);
    std::size_t count = 0;
    if (const auto* groups = GetGizmoLineGroups(kView))
        for (const auto& group : *groups)
            count += group.vertices.size() / 6;
    return count;
}

TEST(PlacementGizmos, DrawsProposalExclusionTargetAndOffsetForItsWorld)
{
    ECS::World previewWorld;
    ECS::World otherWorld;
    const LevelDesign::PlacementObject before[] = {
        { "box", { 0, 0, 0 }, {}, { 1, 2, 1 } },
    };
    LevelDesign::PlacementResult result;
    result.Objects = {{ "box", { 0, 2, 0 }, {}, { 1, 2, 1 } }};
    const LevelDesign::PlacementConstraint constraints[] = {
        { LevelDesign::PlacementRelation::Ground, "box", {}, {}, {}, {}, 0 },
    };
    const LevelDesign::PlacementExclusion exclusions[] = {
        { "reserved", { 3, 0, -1 }, { 5, 2, 1 } },
    };
    PlacementGizmos::Register();
    auto& gizmos = PlacementGizmos::Get();
    gizmos.Show(HistoryWorldRef(&previewWorld), {}, before, result, constraints, exclusions);
    EXPECT_EQ(DrawPreviewLines(previewWorld), 26u);
    EXPECT_EQ(DrawPreviewLines(otherWorld), 0u);
    gizmos.Clear();
    EXPECT_EQ(DrawPreviewLines(previewWorld), 0u);

    gizmos.Show(HistoryWorldRef(&previewWorld), {}, before, result, constraints, exclusions);
    EXPECT_EQ(DrawPreviewLines(previewWorld), 26u);
    previewWorld.Clear();
    EXPECT_EQ(DrawPreviewLines(previewWorld), 0u);
    gizmos.Clear();
    ReleaseGizmoGroups(kView);
}
TEST(PlacementGizmos, GroundAnnotationProjectsToThePlaneUnderTheProposal)
{
    ECS::World world;
    LevelDesign::PlacementResult result;
    result.Objects = {{ "box", { 10, 4, 20 }, {}, { 1, 2, 1 } }};
    const LevelDesign::PlacementConstraint constraints[] = {
        { LevelDesign::PlacementRelation::Ground, "box", {}, {}, { 0, 2, 0 }, {}, 0 },
    };
    PlacementGizmos::Register();
    auto& gizmos = PlacementGizmos::Get();
    gizmos.Show(HistoryWorldRef(&world), {}, {}, result, constraints, {});
    EXPECT_EQ(DrawPreviewLines(world), 13u);
    const auto* groups = GetGizmoLineGroups(kView);
    ASSERT_NE(groups, nullptr);
    bool drewProjection = false;
    for (const auto& group : *groups)
        if (group.vertices.size() == 6u)
        {
            EXPECT_FLOAT_EQ(group.vertices[3] - group.vertices[0], 0.0f);
            EXPECT_FLOAT_EQ(group.vertices[4] - group.vertices[1], -2.0f);
            EXPECT_FLOAT_EQ(group.vertices[5] - group.vertices[2], 0.0f);
            drewProjection = true;
        }
    EXPECT_TRUE(drewProjection);
    gizmos.Clear();
    ReleaseGizmoGroups(kView);
}

} // namespace
} // namespace GameEngine::Editor::SceneTools
