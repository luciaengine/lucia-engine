#include "Engine/HybridTerrainMesh.h"

#include "../Core/WorldResources.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Weather/TerrainRainCover.h"
#include "Mathematics/Geometry.h"
#include "Physics/PhysicsShapes.h"
#include "PhysicsECS/Components/MeshColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/ProceduralMeshColliders.h"
#include "Terrain/HybridTerrain.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace GameEngine::Engine
{
namespace
{

Mesh BuildRenderMesh(const Terrain::HybridTerrainBrick& brick, float32 metersPerTile = 1.0f)
{
    Mesh mesh;
    mesh.Name = "Hybrid terrain brick";
    mesh.Indices.reserve(brick.Indices.size());
    mesh.Vertices.reserve(brick.Vertices.size());

    // Split UVs only where the dominant projection changes. Project in patch coordinates
    // so vertical walls retain texture density and neighboring bricks agree on scale.
    std::array<std::vector<uint32>, 3> projections;
    for (auto& indices : projections)
        indices.resize(brick.Vertices.size());
    Mathematics::AABB bounds = Mathematics::AABB::Empty();
    for (size_t i = 0; i < brick.Indices.size(); i += 3)
    {
        const auto& a = brick.Vertices[brick.Indices[i]].Position;
        const auto& b = brick.Vertices[brick.Indices[i + 1]].Position;
        const auto& c = brick.Vertices[brick.Indices[i + 2]].Position;
        const auto face = Mathematics::Vector3::Cross(b - a, c - a);
        size_t plane = std::abs(face.x) > std::abs(face.y) ? 0 : 1;
        if (std::abs(face.z) > std::abs(face[plane]))
            plane = 2;

        for (size_t corner = 0; corner < 3; ++corner)
        {
            const uint32 index = brick.Indices[i + corner];
            uint32& slot = projections[plane][index];
            if (slot == 0)
            {
                const auto& source = brick.Vertices[index];
                Vertex& vertex = mesh.Vertices.emplace_back();
                for (size_t axis = 0; axis < 3; ++axis)
                {
                    vertex.Position[axis] = source.Position[axis];
                    vertex.Normal[axis] = source.Normal[axis];
                }
                const float32 u = plane == 0 ? source.Position.z : source.Position.x;
                const float32 v = plane == 1 ? source.Position.z : source.Position.y;
                // Rotate the tile grid and vary its spacing in patch space across brick boundaries.
                constexpr float32 kRotationCosine = 0.8f;
                constexpr float32 kRotationSine = 0.6f;
                constexpr float32 kWarpAmplitude = 0.45f;
                const float32 rotatedU = kRotationCosine * u - kRotationSine * v;
                const float32 rotatedV = kRotationSine * u + kRotationCosine * v;
                vertex.TexCoords[0] = (rotatedU + kWarpAmplitude * std::sin(0.31f * rotatedV)) / metersPerTile;
                vertex.TexCoords[1] = (rotatedV + kWarpAmplitude * std::sin(0.23f * rotatedU)) / metersPerTile;
                bounds.Expand(source.Position);
                slot = static_cast<uint32>(mesh.Vertices.size());
            }
            mesh.Indices.push_back(slot - 1);
        }
    }
    for (size_t axis = 0; axis < 3; ++axis)
    {
        mesh.MinBounds[axis] = bounds.min[axis];
        mesh.MaxBounds[axis] = bounds.max[axis];
    }
    GenerateMeshTangents(mesh);
    return mesh;
}

Physics::MeshShapeDef BuildCollision(const Terrain::HybridTerrainBrick& brick)
{
    Physics::MeshShapeDef collision;
    collision.indices = brick.Indices;
    collision.vertices.reserve(brick.Vertices.size());
    for (const auto& vertex : brick.Vertices)
        collision.vertices.push_back(vertex.Position);
    return collision;
}

} // namespace

struct HybridTerrainMesh::Prepared
{
    struct Data
    {
        Mesh Geometry;
        Physics::MeshShapeDef Collision;
    };
    FlatMap<uint64, Data> Bricks;
    TerrainRainCover Rain;
    Mathematics::Vector3 Origin;
    const Terrain::HybridTerrainBrick* Source = nullptr;
    std::vector<uint64> Revisions;
    bool Consumed = false;

    bool Matches(std::span<const Terrain::HybridTerrainBrick> bricks, const Mathematics::Vector3& origin) const
    {
        if (Consumed || Source != bricks.data() || Revisions.size() != bricks.size() ||
            Origin.x != origin.x || Origin.y != origin.y || Origin.z != origin.z)
            return false;
        for (size_t i = 0; i < bricks.size(); ++i)
            if (bricks[i].Revision != Revisions[i])
                return false;
        return true;
    }
};

SharedPtr<HybridTerrainMesh::Prepared> HybridTerrainMesh::Prepare(
    std::span<const Terrain::HybridTerrainBrick> bricks, uint64 afterRevision, const GUID& rainStack,
    const Mathematics::Vector3& origin, float32 metersPerTile)
{
    if (!std::isfinite(metersPerTile) || metersPerTile <= 0.0f)
        return {};
    auto result = MakeShared<Prepared>();
    result->Origin = origin;
    result->Source = bricks.data();
    result->Revisions.reserve(bricks.size());
    for (const auto& brick : bricks)
    {
        result->Revisions.push_back(brick.Revision);
        if (brick.Indices.empty() || brick.Revision <= afterRevision)
            continue;
        if (result->Bricks.Contains(brick.Revision) || brick.Indices.size() % 3 != 0 || std::ranges::any_of(brick.Indices, [&](uint32 index)
            { return index >= brick.Vertices.size(); }))
            return {};
        result->Bricks.InsertOrAssign(brick.Revision, {BuildRenderMesh(brick, metersPerTile), BuildCollision(brick)});
    }
    result->Rain.Stack = rainStack;
    if (!rainStack.IsNull())
        BuildTerrainRainCover(result->Rain.Field, bricks, origin);
    return result;
}

const TerrainRainCover* FindTerrainRainCover(const ECS::World& world)
{
    return ECS::WorldResources::Find<TerrainRainCover>(world);
}

bool HybridTerrainMesh::Synchronize(ECS::World& world, Rendering::MeshGPURegistry& meshes,
                                    std::span<const Terrain::HybridTerrainBrick> bricks, const GUID& materialGuid,
                                    const Mathematics::Vector3& origin, Prepared* prepared)
{
    if (prepared)
    {
        if (!prepared->Matches(bricks, origin))
            return false;
        // The collider is moved out of the batch during staging, including on rollback.
        prepared->Consumed = true;
    }
    const GUID material = materialGuid.IsNull() ? Renderer::PrimitiveGenerator::DefaultMaterialGuid() : materialGuid;
    const uint64 beforeRevision = meshes.GetContentRevision();
    decltype(m_Bricks) staged;
    staged.Reserve(bricks.size());

    const auto discardStaged = [&]
    {
        for (const auto& [key, brick] : staged)
        {
            const PublishedBrick* published = m_Bricks.Find(key);
            if (!published || published->Entity != brick.Entity)
                RemoveBrick(world, meshes, brick);
        }
    };

    for (const Terrain::HybridTerrainBrick& brick : bricks)
    {
        if (brick.Indices.empty())
            continue;

        const std::array key{brick.Z, brick.Y, brick.X};
        if (staged.Contains(key))
        {
            discardStaged();
            return false;
        }
        const PublishedBrick* old = m_Bricks.Find(key);
        if (old && old->Revision == brick.Revision && old->MaterialGuid == material && old->Origin.x == origin.x &&
            old->Origin.y == origin.y && old->Origin.z == origin.z && world.IsValid(old->Entity))
        {
            staged.InsertOrAssign(key, *old);
            continue;
        }

        const PublishedBrick replacement = CreateBrick(world, meshes, brick, material, origin, prepared);
        if (!replacement.Entity.IsValid())
        {
            discardStaged();
            return false;
        }
        staged.InsertOrAssign(key, replacement);
    }

    for (const auto& [key, published] : m_Bricks)
    {
        const PublishedBrick* replacement = staged.Find(key);
        if (!replacement || replacement->Entity != published.Entity)
            RemoveBrick(world, meshes, published);
    }
    m_Bricks = std::move(staged);
    auto& rain = ECS::WorldResources::GetOrCreate<TerrainRainCover>(world, [] { return MakeShared<TerrainRainCover>(); });
    if (prepared)
        rain = std::move(prepared->Rain);
    else
        rain.Stack = {};
    rain.Owners.clear();
    rain.Owners.reserve(m_Bricks.Size());
    for (const auto& entry : m_Bricks)
        rain.Owners.push_back(entry.second.Entity.Bits());
    rain.BeforeRevision = beforeRevision;
    rain.AfterRevision = meshes.GetContentRevision();
    return true;
}

HybridTerrainMesh::PublishedBrick HybridTerrainMesh::CreateBrick(ECS::World& world, Rendering::MeshGPURegistry& meshes,
                                                                 const Terrain::HybridTerrainBrick& brick,
                                                                 const GUID& material,
                                                                 const Mathematics::Vector3& origin, Prepared* prepared)
{
    auto* cached = prepared ? prepared->Bricks.Find(brick.Revision) : nullptr;
    auto collision = cached ? std::move(cached->Collision) : BuildCollision(brick);
    const auto colliderHandle = PhysicsECS::ProceduralMeshColliders::Register(std::move(collision));
    if (!colliderHandle.IsValid())
        return {};

    const GUID meshGuid = GUID::Generate();
    const Rendering::MeshGPUKey meshKey{meshGuid, 0};
    const auto renderHandle = cached ? meshes.RegisterSubmesh(meshKey, cached->Geometry, true)
                                     : meshes.RegisterSubmesh(meshKey, BuildRenderMesh(brick), true);
    const auto* entry = renderHandle.IsValid() ? meshes.FindByKey(meshKey) : nullptr;
    if (!entry)
    {
        if (renderHandle.IsValid())
            meshes.UnregisterSubmesh(meshKey);
        PhysicsECS::ProceduralMeshColliders::Release(colliderHandle);
        return {};
    }

    Components::Transform transform{};
    transform.Position = Mathematics::WorldPosition::FromVector3(origin);
    Components::MeshRenderer renderer{};
    renderer.meshGpuHandleId = static_cast<uint64>(renderHandle);
    renderer.modelAssetGuid.Set(meshGuid);
    renderer.materialAssetGuid.Set(material);
    renderer.RenderLayers = Rendering::RenderLayerMask::Default();
    Components::LocalBounds bounds{};
    bounds.Box = entry->bounds;
    bounds.DynamicObject = false;
    Components::PhysicsBody body{};
    body.motionType = Physics::MotionType::Static;
    Components::PhysicsCollider collider{};
    collider.layer = Physics::Layers::Static;

    const ECS::EntityHandle entity = world.CreateHandle(
        transform, renderer, bounds, body, collider, Components::MeshColliderShape{colliderHandle, {}},
        Components::RuntimeOnlyEntity{});
    if (!entity.IsValid())
    {
        meshes.UnregisterSubmesh(meshKey);
        PhysicsECS::ProceduralMeshColliders::Release(colliderHandle);
        return {};
    }

    return {entity, meshGuid, colliderHandle, brick.Revision, material, origin};
}

void HybridTerrainMesh::RemoveBrick(ECS::World& world, Rendering::MeshGPURegistry& meshes, const PublishedBrick& brick)
{
    if (world.IsValid(brick.Entity))
        world.DestroyEntityImmediate(brick.Entity);
    PhysicsECS::ProceduralMeshColliders::Release(brick.Collider);
    meshes.UnregisterSubmesh({brick.MeshGuid, 0});
}

void HybridTerrainMesh::Clear(ECS::World& world, Rendering::MeshGPURegistry& meshes)
{
    for (const auto& entry : m_Bricks)
        RemoveBrick(world, meshes, entry.second);
    m_Bricks.Clear();
    if (ECS::WorldResources::Find<TerrainRainCover>(world))
        ECS::WorldResources::GetOrCreate<TerrainRainCover>(world, [] { return MakeShared<TerrainRainCover>(); }) = {};
}

} // namespace GameEngine::Engine
