#pragma once

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Mathematics/Matrix4x4.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Engine::Renderer
{
/// One runtime clipped-decal GPU mesh. The handle is owned by MeshDecalRuntime
/// and stays registered until the decal, target or deformation signature changes.
struct MeshDecalGeometry
{
    Rendering::MeshGPUHandle Handle{};
    bool Skinned = false;

    bool IsValid() const;
};

/// Clips a deforming target's CPU source mesh against a projector and keeps the
/// clipped GPU mesh in MeshGPURegistry. Static targets never call this; they stay
/// on the projected-decal path.
class MeshDecalRuntime
{
  public:
    MeshDecalGeometry Acquire(Rendering::MeshGPURegistry& registry,
                              uint64 worldId,
                              uint64 decalEntity,
                              uint64 targetEntity,
                              const Mathematics::Matrix4x4& projectorWorldToLocal,
                              const Mathematics::Matrix4x4& targetModel,
                              const Mesh& sourceMesh,
                              uint64 sourceRevision,
                              const float* morphWeights,
                              uint32 morphWeightCount,
                              uint32 morphVersion,
                              bool skinned);

    /// Drops entries and registry meshes that were not acquired this frame.
    void EndFrame(Rendering::MeshGPURegistry& registry);

  private:
    struct Entry
    {
        uint64 WorldId = 0;
        uint64 DecalEntity = 0;
        uint64 TargetEntity = 0;
        Mathematics::Matrix4x4 ProjectorMatrix{};
        Mathematics::Matrix4x4 TargetModel{};
        uint64 SourceRevision = 0;
        uint32 MorphWeightCount = 0;
        uint32 MorphVersion = 0;
        float MorphWeights[64] = {};
        bool Skinned = false;
        bool GeometrySkinned = false;
        Rendering::MeshGPUHandle Handle{};
        bool HasGeometry = false;
        uint64 LastSeenFrame = 0;
    };

    std::vector<Entry> m_Entries;
    uint64 m_Frame = 0;
};
}
