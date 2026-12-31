#include "Engine/Rendering/ProceduralMeshInstanceService.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>

namespace GameEngine::Engine::Renderer
{
namespace
{

std::shared_ptr<Mesh> MakeUnitTriangleMesh()
{
    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "TestTriangle";
    mesh->Vertices.resize(3u);
    mesh->Vertices[0].Position[0] = 0.0f;
    mesh->Vertices[0].Position[1] = 0.0f;
    mesh->Vertices[0].Position[2] = 0.0f;
    mesh->Vertices[1].Position[0] = 2.0f;
    mesh->Vertices[1].Position[1] = 0.0f;
    mesh->Vertices[1].Position[2] = 0.0f;
    mesh->Vertices[2].Position[0] = 0.0f;
    mesh->Vertices[2].Position[1] = 2.0f;
    mesh->Vertices[2].Position[2] = 0.0f;
    mesh->Indices = {0u, 1u, 2u};
    ProceduralMeshInstanceService::RecomputeSmoothNormals(*mesh);
    return mesh;
}

TEST(ProceduralMeshInstanceServiceTests, ComputesBoundsAndSmoothNormals)
{
    auto mesh = MakeUnitTriangleMesh();
    const auto bounds = ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    EXPECT_NEAR(bounds.center.x, 1.0f, 1e-4f);
    EXPECT_NEAR(bounds.center.y, 1.0f, 1e-4f);
    EXPECT_NEAR(bounds.halfExtents.x, 1.0f, 1e-4f);
    EXPECT_NEAR(bounds.halfExtents.y, 1.0f, 1e-4f);
    for (const Vertex& v : mesh->Vertices)
    {
        EXPECT_NEAR(v.Normal[0], 0.0f, 1e-4f);
        EXPECT_NEAR(v.Normal[1], 0.0f, 1e-4f);
        EXPECT_NEAR(std::abs(v.Normal[2]), 1.0f, 1e-4f);
    }
}

TEST(ProceduralMeshInstanceServiceTests, HeadlessUpsertResolveAndRelease)
{
    constexpr const char* kProvider = "UnitTestProceduralProvider";
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::WorldTransform wt{};
    ProceduralMeshPayload payload{};
    payload.CpuMesh = MakeUnitTriangleMesh();
    payload.GeometryRevision = 42u;
    payload.IsTreeOrFoliage = true;

    auto& svc = ProceduralMeshInstanceService::Get();
    svc.UpsertEntityMesh(kProvider, nullptr, world, entity, wt, payload);

    EXPECT_EQ(svc.GetGeometryRevision(kProvider, world.GetWorldId(), entity), 42u);
    EXPECT_EQ(svc.GetMeshGpuHandleId(kProvider, world.GetWorldId(), entity), 0u);

    ExternalProceduralMeshInfo info{};
    ASSERT_TRUE(svc.ResolveExternalMesh(kProvider, world, entity, info));
    ASSERT_NE(info.CpuMesh, nullptr);
    EXPECT_EQ(info.CpuMesh->Indices.size(), 3u);
    EXPECT_EQ(info.GeometryRevision, 42u);
    EXPECT_TRUE(info.IsTreeOrFoliage);
    EXPECT_FALSE(info.MeshGuid.IsNull());
    EXPECT_GT(info.LocalBoundingRadiusMeters, 0.5f);

    svc.ReleaseEntity(kProvider, world.GetWorldId(), entity, nullptr);
    EXPECT_FALSE(svc.ResolveExternalMesh(kProvider, world, entity, info));
    EXPECT_EQ(svc.GetGeometryRevision(kProvider, world.GetWorldId(), entity), 0u);

    svc.ReleaseProvider(kProvider, nullptr);
}

TEST(ProceduralMeshInstanceServiceTests, EntityMaterialOverridePersistsAndClears)
{
    constexpr const char* kProvider = "UnitTestOverrideProvider";
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::WorldTransform wt{};
    ProceduralMeshPayload payload{};
    payload.CpuMesh = MakeUnitTriangleMesh();
    payload.GeometryRevision = 1u;

    auto& svc = ProceduralMeshInstanceService::Get();
    EXPECT_FALSE(svc.HasEntity(world.GetWorldId(), entity));
    EXPECT_FALSE(svc.SetEntityMaterialOverride(world.GetWorldId(), entity, GUID::Derive(GUID::Null(), "mat-a"), nullptr));

    svc.UpsertEntityMesh(kProvider, nullptr, world, entity, wt, payload);
    EXPECT_TRUE(svc.HasEntity(world.GetWorldId(), entity));
    EXPECT_TRUE(svc.GetEntityMaterialOverride(world.GetWorldId(), entity).IsNull());

    const GUID matA = GUID::Derive(GUID::Null(), "mat-a");
    ASSERT_TRUE(svc.SetEntityMaterialOverride(world.GetWorldId(), entity, matA, nullptr));
    EXPECT_EQ(svc.GetEntityMaterialOverride(world.GetWorldId(), entity), matA);

    // Override survives subsequent geometry revisions.
    payload.GeometryRevision = 2u;
    svc.UpsertEntityMesh(kProvider, nullptr, world, entity, wt, payload);
    EXPECT_EQ(svc.GetEntityMaterialOverride(world.GetWorldId(), entity), matA);

    // Clearing removes the override; releasing the entity also clears state.
    ASSERT_TRUE(svc.SetEntityMaterialOverride(world.GetWorldId(), entity, GUID::Null(), nullptr));
    EXPECT_TRUE(svc.GetEntityMaterialOverride(world.GetWorldId(), entity).IsNull());

    ASSERT_TRUE(svc.SetEntityMaterialOverride(world.GetWorldId(), entity, matA, nullptr));
    svc.ReleaseEntity(kProvider, world.GetWorldId(), entity, nullptr);
    EXPECT_FALSE(svc.HasEntity(world.GetWorldId(), entity));
    EXPECT_TRUE(svc.GetEntityMaterialOverride(world.GetWorldId(), entity).IsNull());
    svc.ReleaseProvider(kProvider, nullptr);
}

TEST(ProceduralMeshInstanceServiceTests, PayloadDefaultsToDefaultRenderLayer)
{
    ProceduralMeshPayload payload{};
    EXPECT_EQ(payload.RenderLayerMaskBits, 1u);
}

} // namespace
} // namespace GameEngine::Engine::Renderer
