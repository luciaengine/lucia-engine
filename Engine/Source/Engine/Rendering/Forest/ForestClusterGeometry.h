#pragma once

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "JobSystem/TaskHandle.h"

namespace GameEngine::Engine::Renderer
{

inline constexpr size_t kMaxForestClusterCuts = 10;

struct ForestClusterCut
{
    uint32 FirstIndex;
    uint32 IndexCount;
    float Error;
};

constexpr uint32 kForestClusterLevels = Rendering::MeshGPUEntry::kMaxEntryLODs;

struct ForestClusterLevel
{
    Rendering::MeshGPUHandle Geometry;
    std::vector<ForestClusterCut> Cuts;
};

struct ForestClusterPart
{
    Rendering::MeshGPUHandle Source;
    std::array<ForestClusterLevel, kForestClusterLevels> Levels;
    bool Masked = false;
};

struct ForestClusterGeometry
{
    std::vector<ForestClusterPart> Parts;
};

struct ForestClusterBake
{
    ForestClusterGeometry Draws;
    std::vector<std::array<Mesh, kForestClusterLevels>> Meshes;
};

struct ForestClusterModel
{
    GUID Source;
    GUID Derived;
    std::vector<uint64> PartHashes;
    std::vector<bool> Masked;
    JobSystem::TaskHandle Job;
    std::shared_ptr<ForestClusterBake> Bake;
    uint64 DeviceGeneration = 0;
};

/// Consolidates crack-free cuts of the cluster DAG into one resident index stream.
/// Masked parts retain the source vertex attributes and use attribute-aware simplification only.
bool BuildForestClusterGeometry(Mesh& geometry, bool masked, std::vector<ForestClusterCut>& cuts, String& error);

/// Returns the coarsest resident cut that fits the projected model-space error.
uint32 SelectForestClusterCut(std::span<const ForestClusterCut> cuts, float coverage, float modelRadius,
                              float sseScale);

} // namespace GameEngine::Engine::Renderer
