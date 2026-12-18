#include "Engine/Rendering/Decals/MeshDecalRuntime.h"

#include "Assets/MeshGeometryUtils.h"
#include "Engine/Rendering/MeshGPURegistry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <format>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
constexpr uint32 kMaxMorphWeights = 64u;

GUID RuntimeMeshDecalGuid(uint64 worldId, uint64 decalEntity, uint64 targetEntity)
{
    return GUID::Derive(GUID::Null(), std::format("mesh-decal/runtime/{}/{}/{}", worldId, decalEntity, targetEntity));
}

bool AnyNonZeroWeight(const float* weights, uint32 count)
{
    for (uint32 index = 0; index < count; ++index)
    {
        if (std::abs(weights[index]) > 1.0e-6f)
            return true;
    }
    return false;
}
}

bool MeshDecalGeometry::IsValid() const
{
    return Handle.IsValid();
}

MeshDecalGeometry MeshDecalRuntime::Acquire(MeshGPURegistry& registry,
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
                                            bool skinned)
{
    if (m_Frame == 0)
        m_Frame = 1;
    if (morphWeights == nullptr)
        morphWeightCount = 0;
    const uint32 weightCount = std::min(morphWeightCount, kMaxMorphWeights);
    Entry* entry = nullptr;
    for (Entry& candidate : m_Entries)
    {
        if (candidate.WorldId == worldId && candidate.DecalEntity == decalEntity &&
            candidate.TargetEntity == targetEntity)
        {
            entry = &candidate;
            break;
        }
    }
    if (entry == nullptr)
    {
        m_Entries.push_back(Entry{});
        entry = &m_Entries.back();
        entry->WorldId = worldId;
        entry->DecalEntity = decalEntity;
        entry->TargetEntity = targetEntity;
    }

    bool sameWeights = entry->MorphWeightCount == weightCount;
    for (uint32 index = 0; sameWeights && index < weightCount; ++index)
        sameWeights = entry->MorphWeights[index] == morphWeights[index];
    const bool sameSignature = entry->SourceRevision == sourceRevision && entry->MorphVersion == morphVersion &&
                               entry->Skinned == skinned && sameWeights &&
                               entry->ProjectorMatrix == projectorWorldToLocal &&
                               entry->TargetModel == targetModel;
    const bool handleLive = !entry->HasGeometry || registry.Find(entry->Handle) != nullptr;
    entry->LastSeenFrame = m_Frame;
    if (sameSignature && handleLive)
    {
        MeshDecalGeometry result{};
        result.Handle = entry->Handle;
        result.Skinned = entry->GeometrySkinned;
        return result;
    }

    entry->ProjectorMatrix = projectorWorldToLocal;
    entry->TargetModel = targetModel;
    entry->SourceRevision = sourceRevision;
    entry->MorphWeightCount = weightCount;
    entry->MorphVersion = morphVersion;
    entry->Skinned = skinned;
    std::fill(std::begin(entry->MorphWeights), std::end(entry->MorphWeights), 0.0f);
    for (uint32 index = 0; index < weightCount; ++index)
        entry->MorphWeights[index] = morphWeights[index];

    const GUID key = RuntimeMeshDecalGuid(worldId, decalEntity, targetEntity);
    const bool applyMorph = weightCount > 0 && sourceMesh.HasMorphTargets() && AnyNonZeroWeight(morphWeights, weightCount);
    Mesh clipped{};
    if (applyMorph)
    {
        Mesh morphed = CreateMorphedMesh(sourceMesh, morphWeights, weightCount);
        const Mathematics::Matrix4x4 projectorInTarget = projectorWorldToLocal * targetModel;
        clipped = MeshGeometryUtils::ClipMeshDecal(morphed, projectorInTarget, Mathematics::Vector3{0.5f, 0.5f, 0.5f});
    }
    else
    {
        const Mathematics::Matrix4x4 projectorInTarget = projectorWorldToLocal * targetModel;
        clipped = MeshGeometryUtils::ClipMeshDecal(sourceMesh, projectorInTarget, Mathematics::Vector3{0.5f, 0.5f, 0.5f});
    }

    if (clipped.Vertices.empty())
    {
        if (entry->Handle.IsValid())
            registry.UnregisterSubmesh({key, 0u});
        entry->Handle = MeshGPUHandle{};
        entry->HasGeometry = false;
        entry->GeometrySkinned = false;
        return MeshDecalGeometry{};
    }

    entry->Handle = registry.RegisterSubmesh({key, 0u}, clipped);
    entry->HasGeometry = entry->Handle.IsValid();
    entry->GeometrySkinned = entry->HasGeometry && skinned && clipped.IsSkinned();
    MeshDecalGeometry result{};
    result.Handle = entry->Handle;
    result.Skinned = entry->GeometrySkinned;
    return result;
}

void MeshDecalRuntime::EndFrame(MeshGPURegistry& registry)
{
    for (size_t index = 0; index < m_Entries.size();)
    {
        Entry& entry = m_Entries[index];
        if (entry.LastSeenFrame == m_Frame)
        {
            ++index;
            continue;
        }
        if (entry.Handle.IsValid())
        {
            const GUID key = RuntimeMeshDecalGuid(entry.WorldId, entry.DecalEntity, entry.TargetEntity);
            registry.UnregisterSubmesh({key, 0u});
        }
        m_Entries.erase(m_Entries.begin() + static_cast<std::ptrdiff_t>(index));
    }
    ++m_Frame;
}
}
