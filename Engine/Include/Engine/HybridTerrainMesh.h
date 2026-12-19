#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "GenerationalVector/GenerationalHandle.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <array>
#include <span>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Rendering
{
class MeshGPURegistry;
}

namespace GameEngine::Terrain
{
struct HybridTerrainBrick;
}

namespace GameEngine::Engine
{

/// Publishes edited terrain bricks to the ordinary renderer and static physics systems.
class HybridTerrainMesh
{
public:
    HybridTerrainMesh() = default;
    HybridTerrainMesh(const HybridTerrainMesh&) = delete;
    HybridTerrainMesh& operator=(const HybridTerrainMesh&) = delete;

    /// Worker-side geometry for one publication. Keep the source lattice alive and pass the
    /// same brick storage, revisions and origin to Synchronize. No world, physics or device access.
    struct Prepared;
    static SharedPtr<Prepared> Prepare(std::span<const Terrain::HybridTerrainBrick> bricks, uint64 afterRevision,
                                       const GUID& rainStack = {}, const Mathematics::Vector3& origin = {},
                                       float32 metersPerTile = 1.0f);

    /// Call on the world-owning thread between schedule runs. Unchanged revisions retain their entities.
    /// A null material uses the built-in default. A registration failure retains the preceding publication.
    bool Synchronize(ECS::World& world, Rendering::MeshGPURegistry& meshes,
                     std::span<const Terrain::HybridTerrainBrick> bricks, const GUID& materialGuid,
                     const Mathematics::Vector3& origin, Prepared* prepared = nullptr);

    /// Release the published bricks before tearing down the world or mesh registry.
    void Clear(ECS::World& world, Rendering::MeshGPURegistry& meshes);

private:
    struct PublishedBrick
    {
        ECS::EntityHandle Entity;
        GUID MeshGuid;
        GenerationalVector::Handle Collider;
        uint64 Revision = 0;
        GUID MaterialGuid;
        Mathematics::Vector3 Origin;
    };

    static PublishedBrick CreateBrick(ECS::World& world, Rendering::MeshGPURegistry& meshes,
                                     const Terrain::HybridTerrainBrick& brick, const GUID& material,
                                     const Mathematics::Vector3& origin, Prepared* prepared);
    static void RemoveBrick(ECS::World& world, Rendering::MeshGPURegistry& meshes, const PublishedBrick& brick);

    FlatMap<std::array<uint32, 3>, PublishedBrick> m_Bricks;
};

} // namespace GameEngine::Engine
