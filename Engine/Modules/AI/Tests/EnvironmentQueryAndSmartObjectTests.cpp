#include "AI/EnvironmentQuery.h"
#include "AI/SmartObjectRegistry.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <vector>

namespace GameEngine::AI
{
namespace
{

// ---------- EnvironmentQuery Tests ----------

TEST(EnvironmentQueryTests, CircleGridConeAndPathReachableGeneratorsProduceExpectedSamples)
{
    EnvironmentQueryContext ctx;
    ctx.QuerierPosition = {0.0f, 0.0f, 0.0f};
    ctx.QuerierForward = {0.0f, 0.0f, 1.0f};
    ctx.TargetPosition = {0.0f, 0.0f, 10.0f};
    ctx.TargetForward = {0.0f, 0.0f, -1.0f};
    ctx.HasTarget = true;

    // Circle/ring generator: 2 rings * 8 points + center = 17 candidates.
    EqsQuery ringQuery;
    ringQuery.Generator.Type = EqsGeneratorType::CircleRing;
    ringQuery.Generator.InnerRadius = 3.0f;
    ringQuery.Generator.OuterRadius = 6.0f;
    ringQuery.Generator.RingCount = 2u;
    ringQuery.Generator.PointsPerRing = 8u;
    ringQuery.Generator.IncludeCenter = true;
    ringQuery.SelectionMode = EqsSelectionMode::All;
    const EqsQueryResult ringResult = EnvironmentQuery::Execute(ringQuery, ctx);
    EXPECT_EQ(ringResult.GeneratedCount, 17u);
    EXPECT_EQ(ringResult.SurvivingCount, 17u);

    // Grid generator: halfExtent 4, spacing 2 -> 5x5 = 25 points.
    EqsQuery gridQuery;
    gridQuery.Generator.Type = EqsGeneratorType::Grid;
    gridQuery.Generator.GridHalfExtent = 4.0f;
    gridQuery.Generator.GridSpacing = 2.0f;
    gridQuery.SelectionMode = EqsSelectionMode::All;
    const EqsQueryResult gridResult = EnvironmentQuery::Execute(gridQuery, ctx);
    EXPECT_EQ(gridResult.GeneratedCount, 25u);

    // Cone generator around querier looking +Z: all candidates must stay within +/-45 deg of +Z.
    EqsQuery coneQuery;
    coneQuery.Generator.Type = EqsGeneratorType::Cone;
    coneQuery.Generator.Center = EqsReferencePoint::Querier;
    coneQuery.Generator.InnerRadius = 4.0f;
    coneQuery.Generator.OuterRadius = 8.0f;
    coneQuery.Generator.RingCount = 2u;
    coneQuery.Generator.PointsPerRing = 5u;
    coneQuery.Generator.ConeHalfAngleDegrees = 45.0f;
    coneQuery.SelectionMode = EqsSelectionMode::All;
    const EqsQueryResult coneResult = EnvironmentQuery::Execute(coneQuery, ctx);
    ASSERT_EQ(coneResult.GeneratedCount, 10u);
    for (const EqsItem& item : coneResult.Items)
    {
        const Mathematics::Vector3 dir = item.Position.Normalize();
        EXPECT_GE(dir.z, std::cos(45.0f * 3.14159265f / 180.0f) - 1.0e-3f);
    }

    // Path-reachable generator keeps only candidates in the +X half-plane.
    ctx.PathReachableCallback = [](const Mathematics::Vector3&, const Mathematics::Vector3& candidate, float32& outCost) {
        if (candidate.x < 0.0f)
            return false;
        outCost = candidate.Length();
        return true;
    };
    EqsQuery pathQuery;
    pathQuery.Generator.Type = EqsGeneratorType::PathReachable;
    pathQuery.Generator.InnerRadius = 5.0f;
    pathQuery.Generator.OuterRadius = 5.0f;
    pathQuery.Generator.RingCount = 1u;
    pathQuery.Generator.PointsPerRing = 8u;
    pathQuery.SelectionMode = EqsSelectionMode::All;
    const EqsQueryResult pathResult = EnvironmentQuery::Execute(pathQuery, ctx);
    EXPECT_GT(pathResult.GeneratedCount, 0u);
    EXPECT_LT(pathResult.GeneratedCount, 8u);
    for (const EqsItem& item : pathResult.Items)
    {
        EXPECT_GE(item.Position.x, -1.0e-4f);
        EXPECT_TRUE(item.HasPathCost);
    }
}

TEST(EnvironmentQueryTests, CoverAndOcclusionTestsSelectShieldedSpotBehindObstacle)
{
    EnvironmentQueryContext ctx;
    ctx.QuerierPosition = {0.0f, 0.0f, 0.0f};
    ctx.TargetPosition = {0.0f, 0.0f, 10.0f};
    ctx.HasTarget = true;

    // Only the point at (-6, 0, 0) sits behind cover with occluded LOS and cover normal toward threat.
    ctx.LineOfSightCallback = [](const Mathematics::Vector3&, const Mathematics::Vector3& to) {
        return !(to.x < -4.0f && std::abs(to.z) < 1.5f);
    };
    ctx.CoverNormalCallback = [](const Mathematics::Vector3& point,
                                 const Mathematics::Vector3& threat,
                                 Mathematics::Vector3& outCoverNormal) {
        if (point.x < -4.0f && std::abs(point.z) < 1.5f)
        {
            outCoverNormal = (threat - point).Normalize();
            return true;
        }
        return false;
    };
    ctx.NavMeshValidCallback = [](const Mathematics::Vector3& point, Mathematics::Vector3& outProjected) {
        if (std::abs(point.x) > 8.0f)
            return false;
        outProjected = point;
        return true;
    };

    EqsQuery query;
    query.Generator.Type = EqsGeneratorType::CircleRing;
    query.Generator.Center = EqsReferencePoint::Querier;
    query.Generator.InnerRadius = 6.0f;
    query.Generator.OuterRadius = 6.0f;
    query.Generator.RingCount = 1u;
    query.Generator.PointsPerRing = 4u; // (0,0,6), (6,0,0), (0,0,-6), (-6,0,0)
    query.SelectionMode = EqsSelectionMode::Best;

    EqsTest navTest;
    navTest.Type = EqsTestType::NavMeshValidity;
    navTest.FilterMode = EqsFilterMode::FilterOnly;
    navTest.FilterMin = 0.5f;
    navTest.FilterMax = 1.0f;

    EqsTest hiddenTest;
    hiddenTest.Type = EqsTestType::LineOfSight;
    hiddenTest.Reference = EqsReferencePoint::Target;
    hiddenTest.InvertScore = true;
    hiddenTest.FilterMode = EqsFilterMode::FilterAndScore;
    hiddenTest.FilterMin = 0.5f;
    hiddenTest.FilterMax = 1.0f;
    hiddenTest.Weight = 2.0f;

    EqsTest coverTest;
    coverTest.Type = EqsTestType::CoverNormal;
    coverTest.Reference = EqsReferencePoint::Target;
    coverTest.FilterMode = EqsFilterMode::FilterAndScore;
    coverTest.FilterMin = 0.5f;
    coverTest.FilterMax = 1.0f;
    coverTest.Weight = 3.0f;

    query.Tests = {navTest, hiddenTest, coverTest};
    const EqsQueryResult result = EnvironmentQuery::Execute(query, ctx);

    ASSERT_EQ(result.SurvivingCount, 1u);
    const EqsItem* best = result.Best();
    ASSERT_NE(best, nullptr);
    EXPECT_NEAR(best->Position.x, -6.0f, 1.0e-3f);
    EXPECT_NEAR(best->Position.z, 0.0f, 1.0e-3f);
    EXPECT_TRUE(best->HasCover);
    EXPECT_FALSE(best->HasLineOfSight);
    EXPECT_NEAR(best->Score, 1.0f, 1.0e-3f);
}

TEST(EnvironmentQueryTests, FlankDistanceHeightAndTopKSelectionRankCandidatesProperly)
{
    EnvironmentQueryContext ctx;
    ctx.QuerierPosition = {0.0f, 0.0f, 0.0f};
    ctx.TargetPosition = {0.0f, 0.0f, 0.0f};
    ctx.TargetForward = {0.0f, 0.0f, 1.0f};
    ctx.HasTarget = true;

    EqsQuery query;
    query.Generator.Type = EqsGeneratorType::CircleRing;
    query.Generator.Center = EqsReferencePoint::Target;
    query.Generator.InnerRadius = 5.0f;
    query.Generator.OuterRadius = 5.0f;
    query.Generator.RingCount = 1u;
    query.Generator.PointsPerRing = 4u; // +Z (front), +X (flank), -Z (back), -X (flank)
    query.SelectionMode = EqsSelectionMode::TopK;
    query.MaxResults = 2u;

    EqsTest flankTest;
    flankTest.Type = EqsTestType::AngleDot;
    flankTest.Reference = EqsReferencePoint::Target;
    flankTest.DotMode = EqsDotMode::FlankPerpendicular;
    flankTest.FilterMode = EqsFilterMode::FilterAndScore;
    flankTest.FilterMin = 0.5f;
    flankTest.FilterMax = 1.0f;
    flankTest.Weight = 2.0f;

    EqsTest heightTest;
    heightTest.Type = EqsTestType::HeightDelta;
    heightTest.Reference = EqsReferencePoint::Target;
    heightTest.FilterMode = EqsFilterMode::FilterOnly;
    heightTest.FilterRawValue = true;
    heightTest.FilterMin = 0.0f;
    heightTest.FilterMax = 2.0f;

    EqsTest distTest;
    distTest.Type = EqsTestType::Distance;
    distTest.Reference = EqsReferencePoint::Target;
    distTest.MinValue = 0.0f;
    distTest.MaxValue = 10.0f;
    distTest.Equation = EqsScoringEquation::Linear;
    distTest.FilterMode = EqsFilterMode::ScoreOnly;
    distTest.Weight = 1.0f;

    query.Tests = {flankTest, heightTest, distTest};
    const EqsQueryResult result = EnvironmentQuery::Execute(query, ctx);

    ASSERT_EQ(result.SurvivingCount, 2u);
    ASSERT_EQ(result.Items.size(), 2u);
    // Both surviving points are exact perpendicular flanks: (+/-5, 0, 0).
    for (const EqsItem& item : result.Items)
    {
        EXPECT_NEAR(std::abs(item.Position.x), 5.0f, 1.0e-3f);
        EXPECT_NEAR(item.Position.z, 0.0f, 1.0e-3f);
    }
}

// ---------- SmartObjectRegistry Tests ----------

TEST(SmartObjectRegistryTests, ClaimConflictBeginUseReleaseCooldownAndStaleHandleProtection)
{
    SmartObjectRegistry registry;
    constexpr SmartObjectTag kCraftTag = "Craft"_sid;

    SmartObjectSlotDef benchSlot;
    benchSlot.SlotType = 1u;
    benchSlot.LocalOffset = {1.0f, 0.0f, 0.0f};
    benchSlot.LocalFacing = {-1.0f, 0.0f, 0.0f};
    benchSlot.InteractionTags = {kCraftTag};
    benchSlot.EntryCooldownSeconds = 2.0f;
    benchSlot.ReservationTimeoutSeconds = 5.0f;
    benchSlot.MaxUseDurationSeconds = 4.0f;

    const SmartObjectId objId = registry.RegisterObject(
        100u, {10.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(),
        std::span<const SmartObjectSlotDef>(&benchSlot, 1));
    ASSERT_NE(objId, kInvalidSmartObjectId);

    const std::array<SmartObjectTag, 1> actorTags{kCraftTag};
    SmartObjectQuery query;
    query.Position = {10.0f, 0.0f, 0.0f};
    query.MaxRadius = 10.0f;
    query.ActorTags = actorTags;

    SmartObjectSlotMatch found;
    ASSERT_TRUE(registry.FindBestSlot(query, found));
    EXPECT_NEAR(found.WorldPosition.x, 11.0f, 1.0e-4f);

    // First actor claims atomically.
    SmartObjectSlotHandle claimedByA;
    ASSERT_TRUE(registry.ClaimSlot(found.Handle, 11u, claimedByA));
    EXPECT_NE(claimedByA.Generation, found.Handle.Generation);

    // Second actor racing with the stale handle fails cleanly.
    SmartObjectSlotHandle claimedByB;
    EXPECT_FALSE(registry.ClaimSlot(found.Handle, 22u, claimedByB));
    EXPECT_FALSE(registry.ClaimSlot(claimedByA, 22u, claimedByB));

    // Wrong actor cannot begin use or release.
    EXPECT_FALSE(registry.BeginUse(claimedByA, 22u));
    EXPECT_FALSE(registry.ReleaseSlot(claimedByA, 22u));

    // Owner begins use, then releases into cooldown.
    ASSERT_TRUE(registry.BeginUse(claimedByA, 11u));
    SmartObjectSlotStatus status;
    ASSERT_TRUE(registry.GetSlotStatus(claimedByA, status));
    EXPECT_EQ(status.State, SmartObjectSlotState::Occupied);
    EXPECT_EQ(status.ClaimedByActorId, 11u);

    ASSERT_TRUE(registry.ReleaseSlot(claimedByA, 11u));
    ASSERT_TRUE(registry.GetSlotStatus(claimedByA, status));
    EXPECT_EQ(status.State, SmartObjectSlotState::Cooldown);
    EXPECT_FALSE(registry.FindBestSlot(query, found));
    // Double release with stale handle fails.
    EXPECT_FALSE(registry.ReleaseSlot(claimedByA, 11u));

    // Cooldown expires after 2s and slot becomes claimable again.
    registry.Update(1.0f);
    ASSERT_TRUE(registry.GetSlotStatus(claimedByA, status));
    EXPECT_EQ(status.State, SmartObjectSlotState::Cooldown);
    registry.Update(1.5f);
    ASSERT_TRUE(registry.FindBestSlot(query, found));
    EXPECT_EQ(found.Handle.ObjectId, objId);
}

TEST(SmartObjectRegistryTests, ReservationTimeoutAndTagMatchingSelectRightSlot)
{
    SmartObjectRegistry registry;
    constexpr SmartObjectTag kRepairTag = "Repair"_sid;
    constexpr SmartObjectTag kMedicTag = "Medic"_sid;
    constexpr SmartObjectTag kStationTag = "Station"_sid;

    SmartObjectSlotDef repairSlot;
    repairSlot.SlotType = 1u;
    repairSlot.LocalOffset = {0.0f, 0.0f, 0.0f};
    repairSlot.InteractionTags = {kRepairTag};
    repairSlot.ReservationTimeoutSeconds = 3.0f;
    repairSlot.EntryCooldownSeconds = 0.0f;

    SmartObjectSlotDef medicSlot;
    medicSlot.SlotType = 2u;
    medicSlot.LocalOffset = {2.0f, 0.0f, 0.0f};
    medicSlot.InteractionTags = {kMedicTag};
    medicSlot.ReservationTimeoutSeconds = 3.0f;
    medicSlot.EntryCooldownSeconds = 0.0f;

    const std::array<SmartObjectSlotDef, 2> slots{repairSlot, medicSlot};
    const std::array<SmartObjectTag, 1> objectTags{kStationTag};
    const SmartObjectId objId = registry.RegisterObject(
        50u, {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(), slots, objectTags);
    ASSERT_NE(objId, kInvalidSmartObjectId);

    // Medic-only actor matches only slot 1 (not repair slot 0 even though slot 0 is closer).
    const std::array<SmartObjectTag, 1> medicTags{kMedicTag};
    const std::array<SmartObjectTag, 1> reqStation{kStationTag};
    SmartObjectQuery query;
    query.Position = {0.0f, 0.0f, 0.0f};
    query.MaxRadius = 10.0f;
    query.ActorTags = medicTags;
    query.RequiredTags = reqStation;

    SmartObjectSlotMatch claimed;
    ASSERT_TRUE(registry.ClaimBestSlot(query, 99u, claimed));
    EXPECT_EQ(claimed.SlotType, 2u);
    EXPECT_EQ(claimed.Handle.SlotIndex, 1u);

    // After 3.1s without BeginUse, the reservation times out and frees the slot.
    std::vector<SmartObjectSlotHandle> expired;
    const uint32 expiredCount = registry.Update(3.1f, &expired);
    EXPECT_EQ(expiredCount, 1u);
    ASSERT_EQ(expired.size(), 1u);
    EXPECT_EQ(expired[0], claimed.Handle);

    SmartObjectSlotStatus status;
    ASSERT_TRUE(registry.GetSlotStatus(claimed.Handle, status));
    EXPECT_EQ(status.State, SmartObjectSlotState::Free);
    EXPECT_EQ(status.ClaimedByActorId, 0u);

    // Owner cleanup deterministically removes the object.
    EXPECT_EQ(registry.UnregisterByOwner(50u), 1u);
    EXPECT_EQ(registry.GetObjectCount(), 0u);
}

TEST(SmartObjectRegistryTests, ReleaseAllByActorCleansUpMultipleReservations)
{
    SmartObjectRegistry registry;
    SmartObjectSlotDef slot;
    slot.ReservationTimeoutSeconds = 10.0f;
    const SmartObjectId objA = registry.RegisterObject(1u, {0.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(),
                                                       std::span<const SmartObjectSlotDef>(&slot, 1));
    const SmartObjectId objB = registry.RegisterObject(2u, {1.0f, 0.0f, 0.0f}, Mathematics::Quaternion::Identity(),
                                                       std::span<const SmartObjectSlotDef>(&slot, 1));
    ASSERT_NE(objA, kInvalidSmartObjectId);
    ASSERT_NE(objB, kInvalidSmartObjectId);

    SmartObjectQuery query;
    query.MaxRadius = 20.0f;
    SmartObjectSlotMatch m1, m2;
    ASSERT_TRUE(registry.ClaimBestSlot(query, 7u, m1));
    ASSERT_TRUE(registry.ClaimBestSlot(query, 7u, m2));
    EXPECT_EQ(registry.ReleaseAllByActor(7u), 2u);
    EXPECT_EQ(registry.ReleaseAllByActor(7u), 0u);
}

} // namespace
} // namespace GameEngine::AI
