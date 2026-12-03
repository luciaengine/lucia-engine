#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

namespace GameEngine
{

/// Mesh-local geometry of the meshlets in one indexed LOD cut.
struct MeshletGeometry
{
    struct Range
    {
        Mathematics::Vector3 MinBounds;
        uint32 FirstVertex = 0;
        Mathematics::Vector3 MaxBounds;
        uint32 FirstTriangle = 0;
        uint32 VertexCount = 0;
        uint32 TriangleCount = 0;
    };

    Vector<Range> Ranges;
    Vector<uint32> Vertices;
    // The low three bytes index Vertices relative to the range's FirstVertex.
    Vector<uint32> Triangles;

    uint64 ElementBytes() const
    {
        return Ranges.size() * sizeof(Range) + (Vertices.size() + Triangles.size()) * sizeof(uint32);
    }
};

} // namespace GameEngine
