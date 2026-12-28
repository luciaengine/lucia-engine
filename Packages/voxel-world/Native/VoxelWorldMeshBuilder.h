#pragma once

#include "VoxelWorldComponent.h"

#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::VoxelWorld
{

struct VoxelWorldMeshOutput
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::Vector4 BaseColor{0.40f, 0.58f, 0.34f, 1.0f};
    float Roughness = 0.78f;
    float Metallic = 0.0f;
    std::uint64_t Revision = 0u;
};

std::uint64_t ComputeVoxelWorldVolumeRevision(const Components::VoxelWorldVolume& volume) noexcept;

VoxelWorldMeshOutput BuildVoxelWorldMesh(const Components::VoxelWorldVolume& volume);

} // namespace GameEngine::VoxelWorld
