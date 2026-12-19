#pragma once

#include "Engine/HybridTerrainMesh.h"
#include "JobSystem/TaskHandle.h"
#include "Mathematics/Vector2.h"
#include "Terrain/HybridTerrain.h"

#include <filesystem>
#include <vector>

namespace GameEngine
{

/// A single planar overlay, owned by the startup world. Edits with equal frame numbers publish together.
class PlayerTerrainPatch
{
public:
    bool Advance(ECS::World& world, Rendering::MeshGPURegistry& meshes, const std::filesystem::path& path);
    bool Finished() const { return m_Next == m_Changes.size(); }
    void Clear(ECS::World& world, Rendering::MeshGPURegistry& meshes);

private:
    struct Change
    {
        uint32 Frame;
        Terrain::HybridTerrainEdit Edit;
    };

    bool Load(ECS::World& world, const std::filesystem::path& path);

    bool ActivateExcavation(ECS::World& world);

    ECS::EntityHandle m_Excavation;
    Mathematics::Vector3 m_ExcavationCenter{};
    Mathematics::Vector2 m_ExcavationHalfExtent{};
    struct Batch
    {
        Terrain::HybridTerrain Surface;
        SharedPtr<Engine::HybridTerrainMesh::Prepared> Prepared;
        uint32 Rebuilt = 0;
        size_t End = 0;
    };

    bool QueueBatch();
    Terrain::HybridTerrain m_Surface;
    SharedPtr<Batch> m_Pending;
    JobSystem::TaskHandle m_Task;
    uint64 m_Revision = 0;
    Engine::HybridTerrainMesh m_Publication;
    Mathematics::Vector3 m_Origin;
    GUID m_Material;
    GUID m_RainStack;
    std::vector<Change> m_Changes;
    size_t m_Next = 0;
    uint64 m_Frame = 0;
    uint64 m_WorldId = 0;
};

} // namespace GameEngine
