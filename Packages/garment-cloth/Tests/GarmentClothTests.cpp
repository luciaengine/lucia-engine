#include "GarmentCloth.h"
#include "GarmentCoverageCheck.h"
#include "GarmentClothComponent.h"
#include "GarmentClothSceneSchema.h"
#include "GarmentClothSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneIOContext.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_set>
#include <vector>

using namespace GameEngine::GarmentCloth;

namespace
{

constexpr float kPi = 3.14159265358979323846f;

bool AllVectorsFinite(const std::vector<Vector3>& values)
{
    for (const Vector3& v : values)
    {
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
            return false;
    }
    return true;
}

bool PointInSquarePolygon(const Vector2& p, float minX, float minY, float maxX, float maxY)
{
    return p.x >= minX - 1.0e-4f && p.x <= maxX + 1.0e-4f &&
           p.y >= minY - 1.0e-4f && p.y <= maxY + 1.0e-4f;
}

} // namespace

TEST(GarmentClothTests, AutomaticRigBuildsDistributedHandlesAndNormalizedBindings)
{
    const GarmentMesh skirt = BuildGarmentPreset(GarmentPreset::PanelSkirt);
    ASSERT_GT(skirt.GetVertexCount(), 30u);

    ClothRigSettings settings{};
    settings.TargetHandleCount = 18u;
    const ClothRig rig = BuildAutomaticClothRig(skirt, settings);

    EXPECT_EQ(rig.GetHandleCount(), 18u);
    EXPECT_GT(rig.GetProxyTriangleCount(), 0u);
    EXPECT_GT(rig.MinHandleSpacing, 0.02f);
    EXPECT_GT(rig.MeanHandleSpacing, rig.MinHandleSpacing);

    // Selected handle source indices must all be unique.
    std::unordered_set<std::uint32_t> uniqueHandles(
        rig.HandleSourceVertices.begin(), rig.HandleSourceVertices.end());
    EXPECT_EQ(uniqueHandles.size(), rig.GetHandleCount());

    // At least one seam/pinned handle should be selected.
    bool anyPinned = false;
    for (bool pinned : rig.HandlePinned)
        anyPinned = anyPinned || pinned;
    EXPECT_TRUE(anyPinned);

    // Every render vertex must bind to 1..4 handles with normalized weights summing to 1.
    ASSERT_EQ(rig.VertexBindings.size(), skirt.GetVertexCount());
    for (const VertexHandleBinding& binding : rig.VertexBindings)
    {
        EXPECT_GE(binding.Count, 1u);
        EXPECT_LE(binding.Count, kMaxHandlesPerVertex);
        float weightSum = 0.0f;
        for (std::uint32_t k = 0u; k < binding.Count; ++k)
        {
            EXPECT_LT(binding.HandleIndices[k], rig.GetHandleCount());
            EXPECT_GE(binding.Weights[k], 0.0f);
            weightSum += binding.Weights[k];
        }
        EXPECT_NEAR(weightSum, 1.0f, 1.0e-4f);
    }
}

TEST(GarmentClothTests, ProxyMeshSkinningPreservesRestIdentityAndRigidTransforms)
{
    const GarmentMesh mesh = BuildGarmentPreset(GarmentPreset::TunicCape);
    ClothRigSettings rigSettings{};
    rigSettings.TargetHandleCount = 20u;
    const ClothRig rig = BuildAutomaticClothRig(mesh, rigSettings);
    ASSERT_GT(rig.GetProxyTriangleCount(), 0u);

    const ProxyMeshSkinningBinding binding = BindMeshToProxy(
        mesh.Positions, mesh.Normals, rig.HandleRestPositions, rig.ProxyIndices);

    // Every render vertex binds to 1..3 proxy triangles.
    for (const ProxyVertexBinding& vb : binding.VertexBindings)
    {
        EXPECT_GE(vb.Count, 1u);
        EXPECT_LE(vb.Count, kMaxProxyTrianglesPerVertex);
        float sum = 0.0f;
        for (std::uint32_t k = 0u; k < vb.Count; ++k)
            sum += vb.Influences[k].Weight;
        EXPECT_NEAR(sum, 1.0f, 1.0e-4f);
    }

    // Rest pose identity check.
    std::vector<Vector3> restPos;
    std::vector<Vector3> restNorm;
    DeformMeshFromProxy(binding, rig.HandleRestPositions, restPos, restNorm);
    ASSERT_EQ(restPos.size(), mesh.Positions.size());
    for (size_t i = 0; i < mesh.Positions.size(); ++i)
    {
        EXPECT_NEAR((restPos[i] - mesh.Positions[i]).Length(), 0.0f, 1.0e-4f);
        EXPECT_NEAR(Vector3::Dot(restNorm[i], mesh.Normals[i]), 1.0f, 1.0e-3f);
    }

    // Arbitrary rigid transform preservation check.
    const Quaternion rot = Quaternion::FromAxisAngle(Vector3{0.2f, 1.0f, -0.3f}.Normalize(), kPi * 0.37f);
    const Vector3 offset{1.75f, -0.6f, 2.3f};

    std::vector<Vector3> transformedProxy(rig.HandleRestPositions.size());
    for (size_t i = 0; i < transformedProxy.size(); ++i)
        transformedProxy[i] = rot.Rotate(rig.HandleRestPositions[i]) + offset;

    std::vector<Vector3> deformedPos;
    std::vector<Vector3> deformedNorm;
    DeformMeshFromProxy(binding, transformedProxy, deformedPos, deformedNorm);

    for (size_t i = 0; i < mesh.Positions.size(); ++i)
    {
        const Vector3 expectedPos = rot.Rotate(mesh.Positions[i]) + offset;
        const Vector3 expectedNorm = rot.Rotate(mesh.Normals[i]).NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
        EXPECT_NEAR((deformedPos[i] - expectedPos).Length(), 0.0f, 1.0e-3f);
        EXPECT_NEAR(Vector3::Dot(deformedNorm[i], expectedNorm), 1.0f, 1.0e-3f);
    }
}

TEST(GarmentClothTests, HandClothProbesPushHandlesStrictlyTowardBody)
{
    HandClothProbe probe{};
    probe.LocalOffset = Vector3{0.0f, 0.0f, 0.05f};
    probe.Radius = 0.25f;
    probe.Strength = 0.9f;
    probe.MaxPushDistance = 0.2f;
    probe.Enabled = true;

    const Quaternion boneRot = Quaternion::FromAxisAngle(Vector3{0.0f, 1.0f, 0.0f}, kPi * 0.5f);
    const Vector3 bonePos{0.0f, 1.0f, 0.0f};
    // Rotating local +Z by +90 deg around Y maps outward direction to +X.
    UpdateHandProbeFromBonePose(probe, bonePos, boneRot, Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_NEAR(probe.OutwardFromBodyDirection.x, 1.0f, 1.0e-5f);

    std::vector<Vector3> handles = {
        probe.Center + Vector3{0.08f, 0.02f, -0.01f},  // inside probe -> pushed strictly along -X
        probe.Center + Vector3{0.05f, 0.0f, 0.0f},     // pinned -> unchanged
        probe.Center + Vector3{1.0f, 0.0f, 0.0f}       // outside radius -> unchanged
    };
    const std::vector<Vector3> initial = handles;
    const std::vector<std::uint8_t> pinned = {0u, 1u, 0u};

    const HandProbePushResult result = ApplyHandClothProbes(
        std::span<const HandClothProbe>(&probe, 1u), pinned, handles);

    EXPECT_EQ(result.AffectedHandleCount, 1u);
    const Vector3 delta0 = handles[0] - initial[0];
    // Strictly toward body (-OutwardFromBodyDirection).
    EXPECT_LT(Vector3::Dot(delta0, probe.OutwardFromBodyDirection), 0.0f);
    EXPECT_NEAR(delta0.y, 0.0f, 1.0e-6f);
    EXPECT_NEAR(delta0.z, 0.0f, 1.0e-6f);

    // Pinned and far handles remain untouched.
    EXPECT_NEAR((handles[1] - initial[1]).Length(), 0.0f, 1.0e-6f);
    EXPECT_NEAR((handles[2] - initial[2]).Length(), 0.0f, 1.0e-6f);
}

TEST(GarmentClothTests, RobustPredicatesHandleNearCollinearAndCocircularInputs)
{
    const Vector2 a{0.0f, 0.0f};
    const Vector2 b{1.0f, 0.0f};
    const Vector2 c{0.0f, 1.0f};
    const Vector2 d{1.0f, 1.0f};

    EXPECT_GT(RobustOrient2D(a, b, c), 0.0);
    EXPECT_LT(RobustOrient2D(a, c, b), 0.0);
    EXPECT_EQ(RobustOrient2D(a, b, Vector2{2.0f, 0.0f}), 0.0);

    // Four corners of a unit square are exactly cocircular.
    EXPECT_EQ(RobustInCircle2D(a, b, d, c), 0.0);
    // Point strictly inside circumcircle.
    EXPECT_GT(RobustInCircle2D(a, b, c, Vector2{0.3f, 0.3f}), 0.0);
    // Point strictly outside circumcircle.
    EXPECT_LT(RobustInCircle2D(a, b, c, Vector2{2.0f, 2.0f}), 0.0);
}

TEST(GarmentClothTests, SewingPatternSplitsIntersectionsAndRefinesInteriorOnly)
{
    SewingPattern pattern{};
    pattern.Boundary = {
        Vector2{0.0f, 0.0f},
        Vector2{1.0f, 0.0f},
        Vector2{1.0f, 1.0f},
        Vector2{0.0f, 1.0f}
    };
    // Two crossing diagonal dart segments inside the square.
    pattern.InternalSegments.push_back(PatternSegment{Vector2{0.2f, 0.2f}, Vector2{0.8f, 0.8f}, false});
    pattern.InternalSegments.push_back(PatternSegment{Vector2{0.2f, 0.8f}, Vector2{0.8f, 0.2f}, false});

    PatternTriangulationSettings settings{};
    settings.MinAngleDegrees = 18.0f;
    settings.MaxArea = 0.08f;
    settings.MaxSteinerPoints = 150u;
    settings.EnableRefinement = true;

    const PatternTriangulationResult result = TriangulateSewingPattern(pattern, settings);
    ASSERT_GT(result.GetTriangleCount(), 0u);
    EXPECT_EQ(result.InvertedTriangleCount, 0u);
    // Crossing segments must have been split at their center intersection (0.5, 0.5).
    EXPECT_GE(result.SplitSegmentCount, 2u);
    EXPECT_GT(result.SteinerPointCount, 0u);

    // Verify every triangle is strictly CCW and lies strictly inside the outer boundary.
    float totalArea = 0.0f;
    for (std::uint32_t t = 0u; t < result.GetTriangleCount(); ++t)
    {
        const Vector2& v0 = result.Vertices[result.Indices[t * 3u + 0u]];
        const Vector2& v1 = result.Vertices[result.Indices[t * 3u + 1u]];
        const Vector2& v2 = result.Vertices[result.Indices[t * 3u + 2u]];
        EXPECT_GT(RobustOrient2D(v0, v1, v2), 0.0);

        const Vector2 centroid{(v0.x + v1.x + v2.x) / 3.0f, (v0.y + v1.y + v2.y) / 3.0f};
        EXPECT_TRUE(PointInSquarePolygon(centroid, 0.0f, 0.0f, 1.0f, 1.0f));
        totalArea += 0.5f * ((v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x));
    }
    EXPECT_NEAR(totalArea, 1.0f, 1.0e-3f);

    // Verify the intersection vertex (0.5, 0.5) is present in the output triangulation.
    bool foundCenter = false;
    for (const Vector2& v : result.Vertices)
    {
        if (std::abs(v.x - 0.5f) < 1.0e-4f && std::abs(v.y - 0.5f) < 1.0e-4f)
        {
            foundCenter = true;
            break;
        }
    }
    EXPECT_TRUE(foundCenter);
}

TEST(GarmentClothTests, GarmentSessionBuildsAndStepsAllPresetsCleanly)
{
    const GarmentPreset presets[] = {
        GarmentPreset::PanelSkirt,
        GarmentPreset::TunicCape,
        GarmentPreset::FlowingBanner,
        GarmentPreset::TailoredSleeve
    };

    for (GarmentPreset preset : presets)
    {
        GarmentClothSettings settings{};
        settings.Preset = preset;
        settings.HandleCount = 16u;
        settings.VbdIterations = 6u;
        settings.IncludeDartSeams = true;
        settings.EnableHandProbe = true;

        GarmentClothSession session;
        session.Rebuild(settings);
        session.StepSimulation(1.0f / 60.0f);

        const GarmentClothTelemetry& telemetry = session.GetTelemetry();
        EXPECT_GT(telemetry.RenderVertexCount, 0u);
        EXPECT_EQ(telemetry.HandleCount, 16u);
        EXPECT_GT(telemetry.PatternTriangleCount, 0u);
        EXPECT_EQ(telemetry.PatternInvertedTriangles, 0u);
        EXPECT_GT(telemetry.VbdColorBatches, 0u);
        EXPECT_TRUE(AllVectorsFinite(session.GetDeformedPositions()));
        EXPECT_TRUE(AllVectorsFinite(session.GetDeformedNormals()));
    }
}

TEST(GarmentClothComponentTests, ComponentRegistrationFactoryAndSceneSchemaRoundTrip)
{
    namespace ECS = GameEngine::ECS;
    namespace Scene = GameEngine::Scene;
    namespace Components = GameEngine::Components;

    ECS::ComponentRegistry::RegisterComponent<Components::GarmentCloth>("GarmentCloth");
    const Components::GarmentCloth defaults{};
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::GarmentCloth>();
    ECS::ComponentFactory::RegisterDefaultBytes(typeId, &defaults, sizeof(defaults), /*addable=*/true);
    RegisterGarmentClothSceneSchemas();

    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    const auto addable = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(addable.begin(), addable.end(), typeId), addable.end());

    ECS::World world(nullptr);
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Components::GarmentCloth>(entity));

    Components::GarmentCloth modified = *world.GetComponent<Components::GarmentCloth>(entity);
    modified.Enabled = false;
    modified.Preset = Components::GarmentClothPreset::TunicCape;
    modified.HandleCount = 32u;
    modified.VbdIterations = 12u;
    modified.StretchStiffness = 1100.0f;
    modified.IncludeDartSeams = false;
    modified.EnableHandProbe = false;
    modified.HandProbeStrength = 0.45f;
    world.AddComponentImmediate(entity, modified);

    const auto* stored = world.GetComponent<Components::GarmentCloth>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_FALSE(stored->Enabled);
    EXPECT_EQ(stored->Preset, Components::GarmentClothPreset::TunicCape);
    EXPECT_EQ(stored->HandleCount, 32u);
    EXPECT_EQ(stored->VbdIterations, 12u);
    EXPECT_FLOAT_EQ(stored->StretchStiffness, 1100.0f);
    EXPECT_FALSE(stored->IncludeDartSeams);
    EXPECT_FALSE(stored->EnableHandProbe);
    EXPECT_FLOAT_EQ(stored->HandProbeStrength, 0.45f);

    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("GarmentCloth");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle reloaded = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    std::string error;
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(dot + 1u, eq - (dot + 1u));
        const std::string val = line.substr(eq + 3u);
        EXPECT_TRUE(schema->ApplyProperty(world, reloaded, readCtx, prop, val, &error)) << line << ": " << error;
    }

    const auto* roundTripped = world.GetComponent<Components::GarmentCloth>(reloaded);
    ASSERT_NE(roundTripped, nullptr);
    EXPECT_FALSE(roundTripped->Enabled);
    EXPECT_EQ(roundTripped->Preset, Components::GarmentClothPreset::TunicCape);
    EXPECT_EQ(roundTripped->HandleCount, 32u);
    EXPECT_EQ(roundTripped->VbdIterations, 12u);
    EXPECT_FLOAT_EQ(roundTripped->StretchStiffness, 1100.0f);
    EXPECT_FALSE(roundTripped->IncludeDartSeams);
    EXPECT_FALSE(roundTripped->EnableHandProbe);
    EXPECT_FLOAT_EQ(roundTripped->HandProbeStrength, 0.45f);
}

TEST(GarmentClothSystemTests, HeadlessExtractionPublishesDeformingMeshWithValidNormals)
{
    namespace ECS = GameEngine::ECS;
    namespace Components = GameEngine::Components;
    namespace Mathematics = GameEngine::Mathematics;
    namespace Renderer = GameEngine::Engine::Renderer;

    ECS::World world(nullptr);
    const std::uint64_t worldId = world.GetWorldId();
    GarmentClothSystem::ClearWorld(worldId);

    const ECS::EntityHandle entity = world.CreateEntity();
    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition{0.0, 0.0, 0.0};
    wt.Basis = Mathematics::Matrix3x3::Identity();
    wt.Version = 1u;
    world.AddComponentImmediate(entity, wt);

    Components::GarmentCloth comp{};
    comp.Enabled = true;
    comp.Preset = Components::GarmentClothPreset::PanelSkirt;
    comp.HandleCount = 16u;
    comp.VbdIterations = 6u;
    world.AddComponentImmediate(entity, comp);

    GarmentClothSystem system(nullptr);
    system.Update(world, 0.0f);

    Renderer::ExternalProceduralMeshInfo initialInfo{};
    ASSERT_TRUE(Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProceduralProviderId, world, entity, initialInfo));
    ASSERT_NE(initialInfo.CpuMesh, nullptr);
    ASSERT_GT(initialInfo.CpuMesh->Vertices.size(), 10u);
    ASSERT_EQ(initialInfo.CpuMesh->Indices.size() % 3u, 0u);
    EXPECT_GT(initialInfo.GeometryRevision, 0u);
    EXPECT_GT(initialInfo.LocalBoundingRadiusMeters, 0.05f);

    for (const GameEngine::Vertex& v : initialInfo.CpuMesh->Vertices)
    {
        const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_TRUE(std::isfinite(nLen));
        EXPECT_NEAR(nLen, 1.0f, 1.0e-2f);
    }

    const auto initialPositions = initialInfo.CpuMesh->Vertices;
    const std::uint64_t rev0 = initialInfo.GeometryRevision;

    for (int step = 0; step < 12; ++step)
        system.Update(world, 1.0f / 60.0f);

    Renderer::ExternalProceduralMeshInfo steppedInfo{};
    ASSERT_TRUE(Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProceduralProviderId, world, entity, steppedInfo));
    ASSERT_NE(steppedInfo.CpuMesh, nullptr);
    EXPECT_GT(steppedInfo.GeometryRevision, rev0);
    ASSERT_EQ(steppedInfo.CpuMesh->Vertices.size(), initialPositions.size());

    float maxDisp = 0.0f;
    for (std::size_t i = 0; i < initialPositions.size(); ++i)
    {
        const float dx = steppedInfo.CpuMesh->Vertices[i].Position[0] - initialPositions[i].Position[0];
        const float dy = steppedInfo.CpuMesh->Vertices[i].Position[1] - initialPositions[i].Position[1];
        const float dz = steppedInfo.CpuMesh->Vertices[i].Position[2] - initialPositions[i].Position[2];
        maxDisp = std::max(maxDisp, std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    EXPECT_GT(maxDisp, 1.0e-4f);

    // Changing preset rebuilds mesh cleanly.
    Components::GarmentCloth cape = comp;
    cape.Preset = Components::GarmentClothPreset::TunicCape;
    world.AddComponentImmediate(entity, cape);
    system.Update(world, 1.0f / 60.0f);

    Renderer::ExternalProceduralMeshInfo rebuiltInfo{};
    ASSERT_TRUE(Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProceduralProviderId, world, entity, rebuiltInfo));
    EXPECT_GT(rebuiltInfo.GeometryRevision, steppedInfo.GeometryRevision);

    // Clean up entity via Remove/Release.
    world.DestroyEntityImmediate(entity);
    system.Update(world, 1.0f / 60.0f);
    Renderer::ExternalProceduralMeshInfo goneInfo{};
    EXPECT_FALSE(Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kProceduralProviderId, world, entity, goneInfo));
}

TEST(GarmentClothTests, CoverageChecksDetectClippingTearsAndExposedSeams)
{
    // Build a planar garment patch facing +Z at z = 0.02 and an inner body sheet at z = 0.0.
    auto makeQuad = [](float z) {
        GarmentMesh m;
        m.Positions = {
            {-0.2f, 0.0f, z},
            { 0.2f, 0.0f, z},
            { 0.2f, 0.4f, z},
            {-0.2f, 0.4f, z},
            { 0.0f, 0.2f, z},
        };
        m.Indices = {0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};
        m.RecomputeNormals();
        if (m.Normals[0].z < 0.0f)
        {
            for (size_t t = 0; t + 2 < m.Indices.size(); t += 3)
                std::swap(m.Indices[t + 1], m.Indices[t + 2]);
            m.RecomputeNormals();
        }
        return m;
    };

    const GarmentMesh garmentRest = makeQuad(0.02f);
    const GarmentMesh bodyRest = makeQuad(0.0f);

    // Rest pose: zero clipping, zero tears, seam within tolerance.
    const GarmentClippingReport restClip = EvaluateGarmentClipping(bodyRest, bodyRest, garmentRest, garmentRest);
    EXPECT_GT(restClip.CoveredVertexCount, 0u);
    EXPECT_TRUE(restClip.IsClean());
    EXPECT_TRUE(EvaluateGarmentTears(garmentRest, garmentRest).IsClean());
    const std::uint32_t seamVerts[] = {0u, 1u};
    EXPECT_TRUE(EvaluateExposedSkinSeams(bodyRest, garmentRest, seamVerts, 0.03f).IsClean());

    // Push center body vertex (4) outward through the garment shell.
    GarmentMesh bodyPoke = bodyRest;
    bodyPoke.Positions[4].z = 0.04f;
    const GarmentClippingReport pokeClip = EvaluateGarmentClipping(bodyRest, bodyPoke, garmentRest, garmentRest);
    EXPECT_FALSE(pokeClip.IsClean());
    EXPECT_GE(pokeClip.PokeThroughCount, 1u);
    EXPECT_GT(pokeClip.MaxPenetrationDepth, 0.015f);

    // Stretch one garment vertex far enough to tear attached edges.
    GarmentMesh garmentTorn = garmentRest;
    garmentTorn.Positions[2].x = 0.9f;
    const GarmentTearReport tearReport = EvaluateGarmentTears(garmentRest, garmentTorn, 1.6f);
    EXPECT_FALSE(tearReport.IsClean());
    EXPECT_GT(tearReport.TornEdgeCount, 0u);
    EXPECT_GT(tearReport.MaxStretchRatio, 1.6f);

    // Pull garment away to open an exposed gap at the seam vertices.
    GarmentMesh garmentGap = garmentRest;
    for (Vector3& p : garmentGap.Positions)
        p.z += 0.1f;
    const GarmentSeamReport seamReport = EvaluateExposedSkinSeams(bodyRest, garmentGap, seamVerts, 0.03f);
    EXPECT_FALSE(seamReport.IsClean());
    EXPECT_EQ(seamReport.ExposedCount, 2u);
}

TEST(GarmentClothTests, CoverageChecksRunOnPanelSkirtPresetWithRigidTransform)
{
    const GarmentMesh skirt = BuildGarmentPreset(GarmentPreset::PanelSkirt);
    const ClothRig rig = BuildAutomaticClothRig(skirt, ClothRigSettings{});
    const ProxyMeshSkinningBinding binding = BindMeshToProxy(
        skirt.Positions, skirt.Normals, rig.HandleRestPositions, rig.ProxyIndices);

    const Quaternion rot = Quaternion::FromAxisAngle(Vector3{0.0f, 1.0f, 0.0f}, 0.5f);
    const Vector3 shift{0.3f, 0.0f, -0.2f};
    std::vector<Vector3> movedProxy(rig.HandleRestPositions.size());
    for (size_t i = 0; i < movedProxy.size(); ++i)
        movedProxy[i] = rot.Rotate(rig.HandleRestPositions[i]) + shift;

    GarmentMesh posedSkirt = skirt;
    DeformMeshFromProxy(binding, movedProxy, posedSkirt.Positions, posedSkirt.Normals);
    const GarmentTearReport tears = EvaluateGarmentTears(skirt, posedSkirt, 1.05f);
    EXPECT_TRUE(tears.IsClean()) << "rigidly transformed skirt must not tear (maxStretch=" << tears.MaxStretchRatio << ")";
}
