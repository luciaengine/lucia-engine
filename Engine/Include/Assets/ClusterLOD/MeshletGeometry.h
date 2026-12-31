#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace GameEngine
{

/// Packed normal-cone value indicating backface cone culling is disabled for a meshlet.
inline constexpr uint32 kMeshletConeDisabled = 0x7F000000u;

/// Pack a unit outward LH cone axis and sin(halfAngle) cutoff into signed int8x4 bits
/// (x: 0..7, y: 8..15, z: 16..23, cutoff: 24..31). Rounds cutoff upward with a +2/127
/// quantization safety margin so cone culling stays conservative.
inline uint32 PackMeshletNormalCone(const Mathematics::Vector3& outwardAxis, float cutoff)
{
    if (!std::isfinite(outwardAxis.x) || !std::isfinite(outwardAxis.y) || !std::isfinite(outwardAxis.z) ||
        !std::isfinite(cutoff) || cutoff < 0.0f)
    {
        return kMeshletConeDisabled;
    }
    const float lenSq = outwardAxis.LengthSquared();
    if (!(lenSq > 1.0e-12f))
        return kMeshletConeDisabled;
    const float invLen = 1.0f / std::sqrt(lenSq);
    const float safeCutoff = cutoff + (2.0f / 127.0f);
    if (safeCutoff >= 1.0f)
        return kMeshletConeDisabled;
    const int cutoffInt = static_cast<int>(std::ceil(safeCutoff * 127.0f));
    if (cutoffInt >= 127)
        return kMeshletConeDisabled;
    const auto packS8 = [](float value) -> uint32
    {
        const int q = std::clamp(static_cast<int>(std::lround(value * 127.0f)), -127, 127);
        return static_cast<uint32>(static_cast<uint8_t>(static_cast<int8_t>(q)));
    };
    const uint32 px = packS8(outwardAxis.x * invLen);
    const uint32 py = packS8(outwardAxis.y * invLen);
    const uint32 pz = packS8(outwardAxis.z * invLen);
    const uint32 pc = static_cast<uint32>(std::clamp(cutoffInt, 0, 126));
    return px | (py << 8u) | (pz << 16u) | (pc << 24u);
}

namespace Detail
{
template <typename IndexT>
inline uint32 ComputeMeshletNormalConeImpl(std::span<const float> positionsXyz, size_t positionStrideFloats,
                                           std::span<const uint32> localVertices,
                                           std::span<const IndexT> localIndices)
{
    if (positionStrideFloats < 3u || localVertices.empty() || localIndices.size() < 3u ||
        (localIndices.size() % 3u) != 0u)
    {
        return kMeshletConeDisabled;
    }
    const size_t maxVerts = positionsXyz.size() / positionStrideFloats;
    const auto loadPos = [&](uint32 localIdx, Mathematics::Vector3& outPos) -> bool
    {
        if (localIdx >= localVertices.size())
            return false;
        const size_t globalIdx = localVertices[localIdx];
        if (globalIdx >= maxVerts)
            return false;
        const float* p = positionsXyz.data() + globalIdx * positionStrideFloats;
        outPos = Mathematics::Vector3(p[0], p[1], p[2]);
        return std::isfinite(outPos.x) && std::isfinite(outPos.y) && std::isfinite(outPos.z);
    };

    const size_t triCount = localIndices.size() / 3u;
    Vector<Mathematics::Vector3> normals;
    normals.reserve(triCount);
    Mathematics::Vector3 axis(0.0f, 0.0f, 0.0f);
    for (size_t t = 0u; t < triCount; ++t)
    {
        Mathematics::Vector3 p0, p1, p2;
        if (!loadPos(static_cast<uint32>(localIndices[t * 3u + 0u]), p0) ||
            !loadPos(static_cast<uint32>(localIndices[t * 3u + 1u]), p1) ||
            !loadPos(static_cast<uint32>(localIndices[t * 3u + 2u]), p2))
        {
            return kMeshletConeDisabled;
        }
        // Left-handed (+Z forward, +Y up) CCW front-facing outward normal.
        const Mathematics::Vector3 n = Mathematics::Vector3::Cross(p2 - p0, p1 - p0);
        const float lenSq = n.LengthSquared();
        if (!(lenSq > 1.0e-12f))
            continue;
        const Mathematics::Vector3 unitN = n * (1.0f / std::sqrt(lenSq));
        normals.push_back(unitN);
        axis = axis + unitN;
    }
    if (normals.empty())
        return kMeshletConeDisabled;
    const float axisLenSq = axis.LengthSquared();
    if (!(axisLenSq > 1.0e-12f))
        return kMeshletConeDisabled;
    axis = axis * (1.0f / std::sqrt(axisLenSq));

    float minDot = 1.0f;
    for (const Mathematics::Vector3& n : normals)
        minDot = std::min(minDot, Mathematics::Vector3::Dot(n, axis));
    if (!(minDot > 0.1f))
        return kMeshletConeDisabled;
    const float cutoff = std::sqrt(std::max(0.0f, 1.0f - minDot * minDot));
    return PackMeshletNormalCone(axis, cutoff);
}
} // namespace Detail

inline uint32 ComputeMeshletNormalCone(std::span<const float> positionsXyz, size_t positionStrideFloats,
                                       std::span<const uint32> localVertices,
                                       std::span<const uint8> localIndices)
{
    return Detail::ComputeMeshletNormalConeImpl(positionsXyz, positionStrideFloats, localVertices, localIndices);
}

inline uint32 ComputeMeshletNormalCone(std::span<const float> positionsXyz, size_t positionStrideFloats,
                                       std::span<const uint32> localVertices,
                                       std::span<const uint32> localIndices)
{
    return Detail::ComputeMeshletNormalConeImpl(positionsXyz, positionStrideFloats, localVertices, localIndices);
}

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
        uint32 PackedCone = kMeshletConeDisabled;
        uint32 Reserved = 0;
    };
    static_assert(sizeof(Range) == 12u * sizeof(uint32));

    Vector<Range> Ranges;
    Vector<uint32> Vertices;
    // The low three bytes index Vertices relative to the range's FirstVertex.
    Vector<uint32> Triangles;

};

} // namespace GameEngine
