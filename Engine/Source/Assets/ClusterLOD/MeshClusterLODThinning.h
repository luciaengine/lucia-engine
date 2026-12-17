#pragma once

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Area-preserving simplification for meshes composed of many small separate pieces
// (grass blades, leaves, needles, twigs, pebbles).

#include "Assets/ModelAsset.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>

namespace GameEngine::ClusterLODInternal
{

struct ThinPieceSet
{
    // Each entry holds local triangle indices (into `mergedIndices / 3`) of one disconnected piece.
    Vector<Vector<uint32>> Pieces;
    // Triangle indices (into `mergedIndices / 3`) that belong to locked, large, or wide surfaces.
    Vector<uint32> RestTriangles;
};

struct ThinnedPieceResult
{
    struct NewVertex
    {
        uint32 SourceVertex = 0;
        uint32 PositionGroup = 0; // Local group id [0..PositionGroupCount) so shared wedges keep one position id.
        Mathematics::Vector3 Position;
    };

    // Triangle vertex indices into `NewVertices` (0..NewVertices.size() - 1).
    Vector<uint32> Triangles;
    Vector<NewVertex> NewVertices;
    uint32 PositionGroupCount = 0;
    float Error = 0.0f;
};

/// Groups `mergedIndices` into unlocked small connected pieces and everything else.
/// `positions` maps vertex index -> canonical welded position ID.
/// `groupBorderLocks` is non-zero ONLY for position IDs shared across group borders (not open source edges).
ThinPieceSet FindThinPieces(std::span<const uint32> mergedIndices, std::span<const uint32> positions,
                            std::span<const uint8> groupBorderLocks, std::span<uint32> scratchPositionToLocal);

/// Moves pieces much wider than the group median into `RestTriangles`, clearing `Pieces` if fewer than 8 remain.
void SetAsideWideThinPieces(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                            std::span<const uint32> positions, ThinPieceSet& set);

/// Keeps pieces in deterministic spatial-hash order until at least `targetTriangles` remain,
/// enlarging survivors to preserve total surface area.
ThinnedPieceResult ThinClusterPieces(std::span<const uint32> mergedIndices, std::span<const Vertex> vertices,
                                     std::span<const uint32> positions, const ThinPieceSet& set,
                                     size_t targetTriangles, float areaScale = 1.0f);

} // namespace GameEngine::ClusterLODInternal
