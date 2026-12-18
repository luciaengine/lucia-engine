#pragma once

#include "Types/Types.h"

namespace GameEngine
{

struct Mesh;

/// Offline weighted-normal bake settings. Disabled by default.
struct WeightedNormalBakeOptions
{
    bool Enabled = false;
    /// Exponent applied to each triangle's area. 0 is uniform, 1 is area-weighted,
    /// and values above 1 bias the result toward larger faces.
    float AreaExponent = 2.0f;
    /// Dihedral angle below which adjacent faces share a smooth normal group.
    float AngleThresholdDegrees = 60.0f;
};

struct WeightedNormalBakeStats
{
    uint32 NormalGroups = 0;
    uint32 SplitVertices = 0;
    uint32 DegenerateTrianglesSkipped = 0;
};

/**
 * @brief Bakes deterministic weighted normals into LOD0 of `mesh`.
 *
 * Smoothing groups are the connected components of faces joined across shared
 * geometric edges whose dihedral angle is at most AngleThresholdDegrees.
 * Each corner normal is the normalized sum of pow(faceArea, AreaExponent)
 * weighted face normals in its group at that position. Vertices are split
 * where hard edges require distinct corner normals. Degenerate triangles do
 * not contribute and keep their original normals. All vertex attributes are
 * preserved and index-only LODs, morph targets and skinning streams are
 * remapped to the rebuilt vertex buffer.
 *
 * @return False without modifying `mesh` when disabled, given invalid options,
 *         or given an out-of-range index.
 */
bool BakeWeightedNormals(Mesh& mesh, const WeightedNormalBakeOptions& options,
                         WeightedNormalBakeStats* outStats = nullptr);

} // namespace GameEngine
