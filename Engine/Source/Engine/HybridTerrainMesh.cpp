#include "Engine/HybridTerrainMesh.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Mathematics/Geometry.h"
#include "Physics/PhysicsShapes.h"
#include "PhysicsECS/Components/MeshColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/ProceduralMeshColliders.h"
#include "Terrain/HybridTerrain.h"

#include <cmath>
#include <utility>
#include <vector>

namespace GameEngine::Engine
{
namespace
{

Mesh BuildRenderMesh(const Terrain::HybridTerrainBrick& brick)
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
                vertex.TexCoords[0] = plane == 0 ? source.Position.z : source.Position.x;
                vertex.TexCoords[1] = plane == 1 ? source.Position.z : source.Position.y;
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

} // namespace

bool HybridTerrainMesh::Synchronize(ECS::World& world, Rendering::MeshGPURegistry& meshes,
                                    std::span<const Terrain::HybridTerrainBrick> bricks, const GUID& materialGuid,
                                    const Mathematics::Vector3& origin)
{
    const GUID material = materialGuid.IsNull() ? Renderer::PrimitiveGenerator::DefaultMaterialGuid() : materialGuid;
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

        const PublishedBrick replacement = CreateBrick(world, meshes, brick, material, origin);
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
    return true;
}

HybridTerrainMesh::PublishedBrick HybridTerrainMesh::CreateBrick(ECS::World& world, Rendering::MeshGPURegistry& meshes,
                                                                 const Terrain::HybridTerrainBrick& brick,
                                                                 const GUID& material,
                                                                 const Mathematics::Vector3& origin)
{
    Physics::MeshShapeDef collision;
    collision.indices = brick.Indices;
    collision.vertices.reserve(brick.Vertices.size());
    for (const Terrain::HybridTerrainVertex& vertex : brick.Vertices)
        collision.vertices.push_back(vertex.Position);
    const auto colliderHandle = PhysicsECS::ProceduralMeshColliders::Register(std::move(collision));
    if (!colliderHandle.IsValid())
        return {};

    const GUID meshGuid = GUID::Generate();
    const Rendering::MeshGPUKey meshKey{meshGuid, 0};
    const auto renderHandle = meshes.RegisterSubmesh(meshKey, BuildRenderMesh(brick), /*retainCpuMesh=*/true);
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
}

} // namespace GameEngine::Engine
