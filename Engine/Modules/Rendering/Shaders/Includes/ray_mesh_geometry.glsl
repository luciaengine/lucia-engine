#ifndef GE_RAY_MESH_GEOMETRY_GLSL
#define GE_RAY_MESH_GEOMETRY_GLSL

struct GE_MeshGeometryDesc
{
    uint64_t VertexAddress;
    uint64_t IndexAddress;
    uint VertexStrideBytes;
    uint FirstVertex;
    uint FirstIndex;
    uint IndexKind;         // 0 = uint16, 1 = uint32
    uint UV0OffsetBytes;    // 0xFFFFFFFFu when absent
    uint NormalOffsetBytes; // 0xFFFFFFFFu when absent
    uint64_t UV1Address;    // mesh-local vertex zero, or zero when absent
};

#endif
