#pragma once

#include "Engine/HybridTerrainMesh.h"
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

    Terrain::HybridTerrain m_Surface;
    Engine::HybridTerrainMesh m_Publication;
    Mathematics::Vector3 m_Origin;
    GUID m_Material;
    std::vector<Change> m_Changes;
    size_t m_Next = 0;
    uint64 m_Frame = 0;
    uint64 m_WorldId = 0;
};

} // namespace GameEngine
