#include "AlltagCatalog.h"
#include "AlltagComponent.h"
#include "AlltagExtractionSystem.h"
#include "AlltagMath.h"
#include "AlltagMeshBuilder.h"
#include "AlltagPlacement.h"
#include "AlltagSceneSchema.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

namespace GameEngine::AlltagJs
{
namespace
{

bool IsFiniteVertex(const Vertex& v) noexcept
{
    return std::isfinite(v.Position[0]) && std::isfinite(v.Position[1]) && std::isfinite(v.Position[2]) &&
           std::isfinite(v.Normal[0]) && std::isfinite(v.Normal[1]) && std::isfinite(v.Normal[2]);
}

TEST(AlltagJsTests, CatalogContainsAll460KindsAnd50Collections)
{
    EXPECT_EQ(GetCatalogCount(), 460u);
    EXPECT_EQ(kAlltagCollectionCount, 50u);
    EXPECT_EQ(GetCoreKindIndices().size(), 41u);

    const std::size_t garden = GetKindIndicesByFamily(AlltagFamily::Garden).size();
    const std::size_t market = GetKindIndicesByFamily(AlltagFamily::Market).size();
    const std::size_t street = GetKindIndicesByFamily(AlltagFamily::Street).size();
    EXPECT_EQ(garden + market + street, 460u);
    EXPECT_GT(garden, 100u);
    EXPECT_GT(market, 100u);
    EXPECT_GT(street, 100u);

    EXPECT_NE(FindCatalogEntry("wheelbarrow"), nullptr);
    EXPECT_NE(FindCatalogEntry("wateringCan"), nullptr);
    EXPECT_NE(FindCatalogEntry("foldingChair"), nullptr);
    EXPECT_NE(FindCatalogEntry("handPump"), nullptr);
    EXPECT_NE(FindCatalogEntry("secateurs"), nullptr);
    EXPECT_EQ(FindCatalogEntry("nonexistentKind"), nullptr);
}

TEST(AlltagJsTests, PlansValidateAndRoundTripDeterministically)
{
    for (std::size_t i = 0; i < GetCatalogCount(); ++i)
    {
        const AlltagPlan a = PlanObjectByIndex(i, 1981u);
        const AlltagPlan b = PlanObjectByIndex(i, 1981u);
        EXPECT_EQ(a.Kind, b.Kind);
        EXPECT_EQ(a.Family, b.Family);
        EXPECT_EQ(a.Style.Finish, b.Style.Finish);
        EXPECT_FLOAT_EQ(a.Style.Wear, b.Style.Wear);
        std::string err;
        EXPECT_TRUE(CheckPlan(a, &err)) << err << " for kind " << a.Kind;
    }

    AlltagPlan invalid = PlanObject("wheelbarrow", 1u);
    invalid.Revision = 99u;
    EXPECT_FALSE(CheckPlan(invalid));
}

TEST(AlltagJsTests, WheelbarrowArticulationMovesSkidsWheelAndCargo)
{
    AlltagPlan plan = PlanObject("wheelbarrow", 1981u);
    plan.Control0 = 0.0f; // lift
    plan.Control1 = 0.0f; // load
    plan.Control2 = 0.0f; // distance
    const AlltagObjectPose rest = DescribeObject(plan);
    const AlltagContact* skidL = rest.FindContact("skid.-1");
    ASSERT_NE(skidL, nullptr);
    EXPECT_TRUE(skidL->Active);
    EXPECT_FLOAT_EQ(rest.Cargo.Liters, 0.0f);

    AlltagPlan moved = plan;
    moved.Control0 = 0.85f; // lift
    moved.Control1 = 0.45f; // load
    moved.Control2 = 0.65f; // distance
    const AlltagObjectPose lifted = DescribeObject(moved);
    const AlltagContact* skidLAfter = lifted.FindContact("skid.-1");
    ASSERT_NE(skidLAfter, nullptr);
    EXPECT_FALSE(skidLAfter->Active);
    EXPECT_GT(lifted.WheelAngle, 0.0f);
    EXPECT_GT(lifted.Cargo.Liters, 20.0f);
    EXPECT_GT(lifted.Cargo.Depth, 0.0f);

    const EffectsResult fx = EffectsBetween(plan, moved, AlltagRigidFrame::Identity(), 0.7f, 0.0f, 0.2f);
    EXPECT_FALSE(fx.Patches.empty());
    bool hasTrack = false;
    for (const auto& ev : fx.Events)
        if (ev.Type == AlltagEffectEventType::Track) hasTrack = true;
    EXPECT_TRUE(hasTrack);
}

TEST(AlltagJsTests, FoldingChairAndStepLadderUpdateArticulatedSurfaces)
{
    AlltagPlan chair = PlanObject("foldingChair", 42u);
    chair.Control0 = 0.0f;
    const AlltagObjectPose openChair = DescribeObject(chair);
    EXPECT_FALSE(openChair.Surfaces.empty());
    chair.Control0 = 1.0f;
    const AlltagObjectPose foldedChair = DescribeObject(chair);
    EXPECT_TRUE(foldedChair.Surfaces.empty());

    AlltagPlan ladder = PlanObject("stepLadder", 42u);
    ladder.Control0 = 0.0f;
    const AlltagObjectPose openLadder = DescribeObject(ladder);
    EXPECT_EQ(openLadder.Surfaces.size(), 5u);
    ladder.Control0 = 1.0f;
    const AlltagObjectPose foldedLadder = DescribeObject(ladder);
    EXPECT_TRUE(foldedLadder.Surfaces.empty());
}

TEST(AlltagJsTests, WaterPlaneRespectsFillTiltAndOverflow)
{
    const AlltagWaterPlane half = ComputeWaterPlane(0.121f, 0.121f, 0.014f, 0.286f, 10.0f, 0.5f, Math::kAxisY);
    EXPECT_TRUE(half.Valid);
    EXPECT_NEAR(half.Liters, 5.0f, 0.05f);
    EXPECT_FLOAT_EQ(half.Overflow, 0.0f);

    const AlltagWaterPlane tilted = ComputeWaterPlane(
        0.121f, 0.121f, 0.014f, 0.286f, 10.0f, 0.9f, Math::SafeNormalize(Mathematics::Vector3(0.75f, 0.66f, 0.0f)));
    EXPECT_TRUE(tilted.Valid);
    EXPECT_GT(tilted.Overflow, 0.0f);
    EXPECT_LT(tilted.Liters, 9.0f);
}

TEST(AlltagJsTests, PlaceSetGroundsPropsOnSlopeAndPreservesManualMove)
{
    SiteSurvey site{};
    site.Id = "courtyard/native";
    site.Bounds = MakeRectPolygon(-4.0f, -3.0f, 4.0f, 4.0f);
    site.HeightAt = [](float /*x*/, float z) { return -0.05f * z; };
    site.Paths.push_back(MakeRectPolygon(-3.8f, -3.0f, -2.6f, 4.0f));
    site.Doors.push_back({{-3.5f, -2.0f}, 0.9f, 0.0f, Math::kHalfPi});
    site.Sockets.push_back({"tap", "water", Mathematics::Vector3(1.2f, 0.85f, -1.4f), Math::kAxisZ});
    site.Sockets.push_back({"peg", "hook", Mathematics::Vector3(0.0f, 1.65f, -1.5f), Math::kAxisZ});

    PlaceSetOptions opts{};
    opts.HasExplicitItems = true;
    opts.Seed = 1981u;
    PlacementRequest canReq{};
    canReq.Id = "can";
    canReq.Kind = "wateringCan";
    canReq.Candidates.push_back({true, {1.2f, -0.8f}});
    opts.Items.push_back(canReq);

    PlacementRequest spadeReq{};
    spadeReq.Id = "spade";
    spadeReq.Kind = "spade";
    opts.Items.push_back(spadeReq);

    const PlaceSetResult res = PlaceSet(site, opts);
    ASSERT_GE(res.Placed.size(), 2u);
    const PlacementRow& canRow = res.Placed[0];
    EXPECT_EQ(canRow.Id, "can");
    EXPECT_TRUE(Math::IsRightHandedRigid(canRow.Local));

    AlltagRigidFrame manualFrame = canRow.Local;
    manualFrame.Origin.x += 0.25f;
    const PlacementRow moved = MovePlacement(canRow, manualFrame);
    EXPECT_EQ(moved.Mode, AlltagAttachmentMode::Manual);

    PlaceSetOptions reOpts = opts;
    reOpts.Preserve.push_back(moved);
    const PlaceSetResult reRes = PlaceSet(site, reOpts);
    ASSERT_FALSE(reRes.Placed.empty());
    EXPECT_EQ(reRes.Placed[0].Mode, AlltagAttachmentMode::Manual);
}

TEST(AlltagJsTests, StackObjectsAndFitBicycleEnforceConstraints)
{
    AlltagPlan c1 = PlanObject("crate", 1u, "c1");
    c1.Control0 = 0.0f;
    AlltagPlan c2 = PlanObject("crate", 2u, "c2");
    c2.Control0 = 0.0f;
    c2.Style.Construction = c1.Style.Construction;
    std::vector<StackRow> rows;
    std::string err;
    ASSERT_TRUE(StackObjects({c1, c2}, rows, &err)) << err;
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_GT(rows[1].Matrix[13], rows[0].Matrix[13]);

    AlltagPlan full = c1;
    full.Control0 = 8.0f;
    EXPECT_FALSE(StackObjects({full, c2}, rows, &err));

    const AlltagPlan rack = PlanObject("bikeRack", 5u);
    const BikeFitResult fit = FitBicycle(rack, {0, 0.34f, 0.042f, 0.61f, 1.07f, {}});
    EXPECT_TRUE(fit.Ok);
    const BikeFitResult occ = FitBicycle(rack, {0, 0.34f, 0.042f, 0.61f, 1.07f, {0}});
    EXPECT_FALSE(occ.Ok);
    EXPECT_EQ(occ.Reason, "occupied");
}

TEST(AlltagJsTests, MeshBuilderGeneratesValidGeometryForAllCoreAndSampleCollectionKinds)
{
    for (std::size_t idx : GetCoreKindIndices())
    {
        Components::AlltagObject comp = MakeAlltagObjectComponent(idx, 1981u);
        const AlltagCpuMesh built = BuildAlltagMesh(comp);
        ASSERT_NE(built.CpuMesh, nullptr);
        EXPECT_GT(built.CpuMesh->Vertices.size(), 0u) << GetCatalogEntry(idx).Kind;
        EXPECT_GT(built.CpuMesh->Indices.size(), 0u) << GetCatalogEntry(idx).Kind;
        EXPECT_EQ(built.CpuMesh->Indices.size() % 3u, 0u);
        for (const auto& v : built.CpuMesh->Vertices)
            ASSERT_TRUE(IsFiniteVertex(v)) << GetCatalogEntry(idx).Kind;
        EXPECT_GE(built.LocalBounds.halfExtents.y, 0.0f);
    }

    // Spot-check supplemental collection items
    std::size_t secIdx = 0u;
    ASSERT_TRUE(FindCatalogIndex("secateurs", secIdx));
    const AlltagCpuMesh secMesh = BuildAlltagMesh(MakeAlltagObjectComponent(secIdx, 77u));
    ASSERT_NE(secMesh.CpuMesh, nullptr);
    EXPECT_GT(secMesh.CpuMesh->Vertices.size(), 0u);
}

TEST(AlltagJsTests, WetnessAndWearModulateFinishMaterial)
{
    Components::AlltagObject dry = MakeAlltagObjectComponent(kAlltagDefaultKindIndex, 1981u);
    dry.Wetness = 0.0f;
    Components::AlltagObject wet = dry;
    wet.Wetness = 0.85f;
    const AlltagCpuMesh mDry = BuildAlltagMesh(dry);
    const AlltagCpuMesh mWet = BuildAlltagMesh(wet);
    EXPECT_LT(mWet.Roughness, mDry.Roughness);
    EXPECT_LT(mWet.BaseColor.x, mDry.BaseColor.x);
    EXPECT_NE(mDry.Revision, mWet.Revision);
}

TEST(AlltagJsTests, SceneSchemaRoundTripsComponent)
{
    RegisterAlltagSceneSchemas();
    ASSERT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("AlltagObject"));

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::AlltagObject authored = MakeAlltagObjectComponent(kAlltagDefaultKindIndex, 2026u);
    authored.Finish = static_cast<uint8_t>(AlltagFinish::Oxblood);
    authored.Wear = 0.62f;
    authored.Wetness = 0.45f;
    authored.PrimaryControl = 0.5f;
    world.AddComponentImmediate(entity, authored);

    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("AlltagObject");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    const Scene::SceneWriteContext wctx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, wctx, lines);
    ASSERT_FALSE(lines.empty());

    ECS::World restoredWorld;
    const ECS::EntityHandle rEntity = restoredWorld.CreateEntity();
    Scene::SceneReadContext rctx{};
    for (const auto& line : lines)
    {
        const auto dot = line.find('.');
        const auto eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(dot + 1u, eq - (dot + 1u));
        const std::string val = line.substr(eq + 3u);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(restoredWorld, rEntity, rctx, prop, val, &err)) << err << " (" << prop << ")";
    }

    const auto* restored = restoredWorld.GetComponent<Components::AlltagObject>(rEntity);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->KindIndex, authored.KindIndex);
    EXPECT_EQ(restored->Seed, authored.Seed);
    EXPECT_EQ(restored->Finish, authored.Finish);
    EXPECT_NEAR(restored->Wear, authored.Wear, 1e-4f);
    EXPECT_NEAR(restored->Wetness, authored.Wetness, 1e-4f);
    EXPECT_NEAR(restored->PrimaryControl, authored.PrimaryControl, 1e-4f);
}

TEST(AlltagJsTests, ExtractionSystemBuildsAndCachesHeadlessProceduralMesh)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});
    Components::AlltagObject comp = MakeAlltagObjectComponent(kAlltagDefaultKindIndex, 1981u);
    world.AddComponentImmediate(entity, comp);

    AlltagExtractionSystem system(nullptr);
    system.Update(world, 0.016f);
    world.ProcessCommands();

    const uint64_t rev1 = Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
        kAlltagProviderId, world.GetWorldId(), entity);
    EXPECT_NE(rev1, 0u);
    EXPECT_TRUE(world.HasComponent<Components::LocalBounds>(entity));

    comp.PrimaryControl = 0.75f;
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.016f);
    const uint64_t rev2 = Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
        kAlltagProviderId, world.GetWorldId(), entity);
    EXPECT_NE(rev2, rev1);

    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kAlltagProviderId, world.GetWorldId(), entity, nullptr);
}

} // namespace
} // namespace GameEngine::AlltagJs
