#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Rendering
{

struct DecalVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector2 Uv{};
    float32 Alpha = 1.0f;
};

struct DecalTriangle
{
    Mathematics::Vector3 V0{};
    Mathematics::Vector3 V1{};
    Mathematics::Vector3 V2{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
};

struct DecalProjectionDesc
{
    uint32 MaterialId = 0;
    Mathematics::Vector3 Center{};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 HalfExtents{0.5f, 0.5f, 0.5f};
    ColorLinear Tint{1.0f, 1.0f, 1.0f, 1.0f};
    float32 LifetimeSeconds = 30.0f;
    float32 FadeOutSeconds = 5.0f;
    float32 SurfaceOffset = 0.004f;
    float32 MaxAngleDegrees = 85.0f;
    float32 OverlapReplaceRadius = 0.0f; // > 0 removes older decals of same material inside radius
};

struct DecalMeshBatch
{
    uint32 MaterialId = 0;
    std::vector<DecalVertex> Vertices;
    std::vector<uint32> Indices;
};

/// Pooled runtime decal system clipping decals against receiver triangles (left-handed +Z forward, +Y up)
/// into one dynamic vertex/index mesh batch per material with lifetime fade and LRU recycling.
class RuntimeDecalSystem
{
  public:
    explicit RuntimeDecalSystem(uint32 maxDecals = 256);

    void SetMaxDecals(uint32 maxDecals);
    uint32 MaxDecals() const { return m_MaxDecals; }
    size_t ActiveDecalCount() const { return m_Decals.size(); }

    /// Projects a decal OBB onto `receiverTriangles` and adds the clipped mesh. Returns assigned decal id (0 if empty).
    uint64 SpawnDecal(const DecalProjectionDesc& desc, const std::vector<DecalTriangle>& receiverTriangles);

    /// Advances lifetimes, updates fade alpha, and removes expired decals.
    void Update(float32 deltaSeconds);

    /// Removes a specific decal by id.
    bool RemoveDecal(uint64 decalId);
    void Clear();

    /// Builds merged draw batches keyed by material id.
    std::vector<DecalMeshBatch> BuildBatches() const;

  private:
    struct ActiveDecal
    {
        uint64 Id = 0;
        uint32 MaterialId = 0;
        Mathematics::Vector3 Center{};
        float32 AgeSeconds = 0.0f;
        float32 LifetimeSeconds = 30.0f;
        float32 FadeOutSeconds = 5.0f;
        float32 CurrentAlpha = 1.0f;
        std::vector<DecalVertex> Vertices;
        std::vector<uint32> Indices;
    };

    static std::vector<Mathematics::Vector3> ClipPolygonToPlane(const std::vector<Mathematics::Vector3>& poly,
                                                                const Mathematics::Vector3& normal,
                                                                float32 offset);

    uint32 m_MaxDecals = 256;
    uint64 m_NextId = 1;
    std::vector<ActiveDecal> m_Decals;
};

} // namespace GameEngine::Rendering
