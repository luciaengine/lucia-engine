#pragma once

#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine
{

struct Mesh;
struct Vertex;

/// Options for generating angle-weighted mitered smooth extrusion normals.
struct MiteredSmoothNormalOptions
{
    /// Upper clamp on the miter length multiplier at sharp corners (1 = unit smooth normal,
    /// sqrt(3) ~= 1.732 is exact for a 90-degree cube corner).
    float MaxMiterScale = 2.5f;
    /// Quantization step used to weld split vertices that share a geometric corner.
    float PositionWeldEpsilon = 1.0e-5f;
};

/**
 * @brief Computes angle-weighted mitered smooth extrusion normals for a triangle vertex block.
 *
 * Vertices sharing a quantized geometric position are welded into one bucket so split hard-edge
 * corners receive bit-identical extrusion vectors and remain watertight under outward shell
 * extrusion. Each vertex receives 4 floats in `outPackedVec4`:
 *   - xyz: angle-weighted smooth normal scaled by the corner miter factor (clamped to MaxMiterScale)
 *   - w:   local metres per UV0 repeat (sqrt(area3D / areaUV)), falling back to 1.0 when UVs are degenerate
 *
 * @return False without modifying `outPackedVec4` on invalid options or out-of-range indices.
 */
bool ComputeMiteredSmoothNormals(std::span<const Vertex> vertices,
                                 std::span<const uint32_t> indices,
                                 std::vector<float>& outPackedVec4,
                                 const MiteredSmoothNormalOptions& options = {});

/**
 * @brief Pre-bakes mitered smooth extrusion normals into `mesh.SmoothNormals` and any non-empty
 *        `mesh.ExtraLODVertices` blocks (`mesh.ExtraLODSmoothNormals`).
 *
 * @return False without modifying `mesh` on invalid options, empty vertex/index buffers, or
 *         out-of-range indices.
 */
bool BakeMiteredSmoothNormals(Mesh& mesh, const MiteredSmoothNormalOptions& options = {});

} // namespace GameEngine
