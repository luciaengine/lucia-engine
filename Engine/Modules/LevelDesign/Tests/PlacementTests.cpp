#include "LevelDesign/AssemblyRecipe.h"
#include "LevelDesign/SpatialPlacement.h"
#include "Mathematics/Angle.h"

#include <array>
#include <limits>

#include <gtest/gtest.h>

namespace GameEngine::LevelDesign
{
namespace
{

TEST(SpatialPlacement, ResolvesSupportBeforeDependents)
{
    const PlacementObject objects[] = {
        { "box", {}, {}, { 0.5f, 0.5f, 0.5f } },
        { "shelf", {}, {}, { 2, 0.5f, 1 } },
        { "wall", { 0, 0, -2 }, {}, { 5, 5, 0.5f }, true }
    };
    const PlacementConstraint constraints[] = {
        { PlacementRelation::On, "box", "shelf", {}, { 1, 0, 0 }, {}, 0.25f },
        { PlacementRelation::Against, "shelf", "wall", {}, {}, {}, 0 },
        { PlacementRelation::Ground, "shelf", {}, {}, {}, {}, 0 }
    };
    const auto result = SolvePlacement(objects, constraints);
    EXPECT_TRUE(result.Issues.empty());
    EXPECT_NEAR(result.Objects[0].Position.x, 1.0f, 0.001f);
    EXPECT_NEAR(result.Objects[0].Position.y, 1.75f, 0.001f);
    EXPECT_NEAR(result.Objects[0].Position.z, -0.5f, 0.001f);
}

TEST(SpatialPlacement, ResolvesSpanAndFacingAndMeasuresClearance)
{
    const PlacementObject objects[] = {
        { "start", { -2, 0, 0 }, {}, {}, true },
        { "end", { 2, 0, 0 }, {}, {}, true },
        { "span", {}, {}, { 0.25f, 0.25f, 1 } },
        { "look", { 0, 0, 2 }, {}, {} },
        { "spare", {}, {}, { 0.25f, 0.25f, 0.25f } }
    };
    const PlacementConstraint constraints[] = {
        { PlacementRelation::Span, "span", "start", "end", {}, {}, 0.5f },
        { PlacementRelation::Facing, "look", "span", {}, {}, {}, 0 },
        { PlacementRelation::Clearance, "spare", "span", {}, {}, {}, 1 }
    };
    const auto result = SolvePlacement(objects, constraints);
    EXPECT_TRUE(result.Issues.empty());
    EXPECT_NEAR(result.Objects[2].HalfExtents.z, 1.5f, 0.001f);
    EXPECT_NEAR(result.Objects[2].Rotation.Rotate({ 0, 0, 1 }).x, 1.0f, 0.001f);
    EXPECT_NEAR(result.Objects[3].Rotation.Rotate({ 0, 0, 1 }).z, -1.0f, 0.001f);
    EXPECT_NEAR(result.Objects[4].Position.y, 1.5f, 0.001f);
}

TEST(SpatialPlacement, SettlesGroundAfterFacingChangesTheVerticalExtent)
{
    const PlacementObject objects[] = {
        { "pole", {}, {}, { 0.1f, 0.25f, 3.0f } },
        { "aim", { 0, 10, 0 }, {}, {}, true }
    };
    const PlacementConstraint constraints[] = {
        { PlacementRelation::Ground, "pole", {}, {}, {}, {}, 0 },
        { PlacementRelation::Facing, "pole", "aim", {}, {}, {}, 0 }
    };
    const auto result = SolvePlacement(objects, constraints);
    ASSERT_TRUE(result.Issues.empty());
    EXPECT_NEAR(result.Objects[0].Position.y, 3.0f, 0.001f);
    EXPECT_NEAR(result.Objects[0].Rotation.Rotate({ 0, 0, 1 }).y, 1.0f, 0.001f);
}

TEST(SpatialPlacement, SettlesWallContactAfterYawChangesTheDepth)
{
    const PlacementObject objects[] = {
        { "crate", {}, {}, { 0.25f, 0.5f, 2.0f } },
        { "wall", {}, {}, { 5, 5, 0.5f }, true },
        { "aim", { 20, 0, 0.75f }, {}, {}, true }
    };
    const PlacementConstraint constraints[] = {
        { PlacementRelation::Against, "crate", "wall", {}, {}, {}, 0 },
        { PlacementRelation::Facing, "crate", "aim", {}, {}, {}, 0 }
    };
    const auto result = SolvePlacement(objects, constraints);
    ASSERT_TRUE(result.Issues.empty());
    EXPECT_NEAR(result.Objects[0].Position.z, 0.75f, 0.001f);
    EXPECT_NEAR(result.Objects[0].Rotation.Rotate({ 0, 0, 1 }).x, 1.0f, 0.001f);
}

TEST(SpatialPlacement, ChecksPinnedObjectsAndExclusionDepth)
{
    const PlacementObject object{ "fixed", {}, {}, { 1, 1, 1 }, true };
    const PlacementConstraint ground{ PlacementRelation::Ground, "fixed", {}, {}, {}, {}, 0 };
    const PlacementExclusion zone{ "doorway", { 0.75f, -1, -1 }, { 2, 1, 1 } };
    const auto result = SolvePlacement(std::span(&object, 1), std::span(&ground, 1), std::span(&zone, 1));
    ASSERT_EQ(result.Issues.size(), 2u);
    EXPECT_EQ(result.Issues[0].Kind, PlacementIssueKind::Unsatisfied);
    EXPECT_NEAR(result.Issues[0].Error, 1.0f, 0.001f);
    EXPECT_EQ(result.Issues[1].Kind, PlacementIssueKind::ExclusionOverlap);
    EXPECT_NEAR(result.Issues[1].Error, 0.25f, 0.001f);
    EXPECT_FLOAT_EQ(result.Objects[0].Position.y, 0.0f);
}

TEST(SpatialPlacement, ReportsCyclesAndMissingTargets)
{
    const PlacementObject objects[] = {
        { "a", {}, {}, {} },
        { "b", {}, {}, {} },
        { "c", {}, {}, {} }
    };
    const PlacementConstraint constraints[] = {
        { PlacementRelation::On, "a", "b", {}, {}, {}, 0 },
        { PlacementRelation::On, "b", "a", {}, {}, {}, 0 },
        { PlacementRelation::Clearance, "c", "missing", {}, {}, {}, 1 }
    };
    const auto result = SolvePlacement(objects, constraints);
    ASSERT_EQ(result.Issues.size(), 3u);
    EXPECT_EQ(result.Issues[0].Kind, PlacementIssueKind::InvalidInput);
    EXPECT_EQ(result.Issues[1].Kind, PlacementIssueKind::DependencyCycle);
    EXPECT_EQ(result.Issues[2].Kind, PlacementIssueKind::DependencyCycle);
}

TEST(SpatialPlacement, GearRatioUsesSignedWorldTwistAndPreservesSwing)
{
    using Mathematics::Quaternion;
    using Mathematics::ToRadians;
    constexpr Mathematics::Vector3 axis{0, 0, 1};
    const auto swing = Quaternion::FromAxisAngle({1, 0, 0}, ToRadians(20.0f));
    const auto driverRotation = Quaternion::FromAxisAngle(axis, ToRadians(60.0f)).GetGLM();
    const PlacementObject objects[] = {
        { "driven", { 3, 4, 5 }, swing, { 1, 2, 3 } },
        { "driver", {}, Quaternion(-driverRotation), {}, true }
    };
    const PlacementConstraint relation{
        .Relation = PlacementRelation::GearRatio, .Object = "driven", .Target = "driver",
        .GearRatio = -2.0f, .GearPhase = ToRadians(30.0f), .GearAxis = {0, 0, 2}
    };
    const auto result = SolvePlacement(objects, std::span(&relation, 1));
    ASSERT_TRUE(result.Issues.empty());
    const auto& driven = result.Objects[0];
    const auto expected = Quaternion::FromAxisAngle(axis, ToRadians(-90.0f)) * swing;
    EXPECT_NEAR(std::abs(glm::dot(driven.Rotation.GetGLM(), expected.GetGLM())), 1.0f, 1e-5f);
    EXPECT_FLOAT_EQ((driven.Position - objects[0].Position).Length(), 0.0f);
    EXPECT_FLOAT_EQ((driven.HalfExtents - objects[0].HalfExtents).Length(), 0.0f);
}

TEST(SpatialPlacement, PinnedGearReportsShortestResidualAcrossTheAngleWrap)
{
    using Mathematics::Quaternion;
    using Mathematics::ToRadians;
    const auto pose = Quaternion::FromAxisAngle({0, 1, 0}, ToRadians(179.0f));
    const PlacementObject objects[] = {
        { "driven", {}, pose, {}, true },
        { "driver", {}, pose, {}, true }
    };
    PlacementConstraint relation{
        .Relation = PlacementRelation::GearRatio, .Object = "driven", .Target = "driver",
        .GearPhase = ToRadians(3.0f)
    };
    const auto result = SolvePlacement(objects, std::span(&relation, 1));
    ASSERT_EQ(result.Issues.size(), 1u);
    EXPECT_EQ(result.Issues[0].Kind, PlacementIssueKind::Unsatisfied);
    EXPECT_NEAR(result.Issues[0].Error, ToRadians(3.0f), 1e-5f);
    EXPECT_EQ(result.Objects[0].Rotation.GetGLM(), pose.GetGLM());

    relation.GearPhase = ToRadians(360.0f);
    EXPECT_TRUE(SolvePlacement(objects, std::span(&relation, 1)).Issues.empty());
}

TEST(SpatialPlacement, GearRatioRejectsInvalidInputsAndUndefinedTwist)
{
    const PlacementConstraint valid{
        .Relation = PlacementRelation::GearRatio, .Object = "driven", .Target = "driver"
    };
    const PlacementObject objects[] = {
        { "driven", {}, {}, {} },
        { "driver", {}, {}, {}, true }
    };
    std::array invalid{valid, valid, valid, valid, valid, valid};
    invalid[0].GearRatio = 0.0f;
    invalid[1].GearRatio = std::numeric_limits<float>::infinity();
    invalid[2].GearPhase = std::numeric_limits<float>::quiet_NaN();
    invalid[3].GearAxis = {};
    invalid[4].Target = "missing";
    invalid[5].Target = "driven";
    for (const auto& relation : invalid)
    {
        const auto result = SolvePlacement(objects, std::span(&relation, 1));
        ASSERT_EQ(result.Issues.size(), 1u);
        EXPECT_EQ(result.Issues[0].Kind, PlacementIssueKind::InvalidInput);
    }

    const PlacementObject singular[] = {
        objects[0], { "driver", {}, Mathematics::Quaternion(0, 1, 0, 0), {}, true }
    };
    const auto result = SolvePlacement(singular, std::span(&valid, 1));
    ASSERT_EQ(result.Issues.size(), 1u);
    EXPECT_EQ(result.Issues[0].Kind, PlacementIssueKind::InvalidInput);
    EXPECT_NE(result.Issues[0].Message.find("perpendicular half-turn"), std::string::npos);
}

TEST(AssemblyRecipe, ExpandsPartsInTheRecipeFrame)
{
    AssemblyRecipe recipe;
    recipe.Id = "platform";
    recipe.Origin = { 10, 0, 10 };
    recipe.Rotation = Mathematics::Quaternion::FromAxisAngle({ 0, 1, 0 }, std::acos(-1.0f) / 2.0f);
    recipe.Parts = {{ { "panel", { 0, 1, 0 }, {}, { 1, 0.25f, 1 } }, "Panel.prefab" }};
    recipe.Rows = 2;
    recipe.Columns = 2;
    const auto result = ExpandAssemblyRecipe(recipe);
    ASSERT_TRUE(result.Issues.empty());
    ASSERT_EQ(result.Parts.size(), 4u);
    EXPECT_EQ(result.Parts[3].Object.Id, "platform/1/1/panel");
    EXPECT_EQ(result.Parts[3].Prefab, "Panel.prefab");
    EXPECT_NEAR(result.Parts[3].Object.Position.x, 11.0f, 0.001f);
    EXPECT_NEAR(result.Parts[3].Object.Position.y, 1.0f, 0.001f);
    EXPECT_NEAR(result.Parts[3].Object.Position.z, 9.0f, 0.001f);
}

} // namespace
} // namespace GameEngine::LevelDesign
