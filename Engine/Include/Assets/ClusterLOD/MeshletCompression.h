#pragma once

#include "Assets/ClusterLOD/MeshletGeometry.h"
#include "Assets/ModelAsset.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>

namespace GameEngine
{

/// Configurable bit budgets for lossless-topology, quantized-attribute meshlet compression.
struct MeshletCompressionConfig
{
    static constexpr uint32 kMinPositionBits = 8u;
    static constexpr uint32 kMaxPositionBits = 16u;
    static constexpr uint32 kMinNormalBits = 8u;
    static constexpr uint32 kMaxNormalBits = 12u;
    static constexpr uint32 kMinTexCoordBits = 10u;
    static constexpr uint32 kMaxTexCoordBits = 16u;
    static constexpr uint32 kMaxVerticesPerMeshlet = 256u;

    uint32 PositionBitsX = 12u;
    uint32 PositionBitsY = 12u;
    uint32 PositionBitsZ = 12u;
    // Octahedral 2xN encoding for unit normals (valid range: [8, 12], typically 8 or 12).
    uint32 NormalBitsPerAxis = 8u;
    uint32 TexCoordBitsU = 12u;
    uint32 TexCoordBitsV = 12u;
    // Collapse constant per-meshlet position or UV axes to 0 bits when true.
    bool UseAdaptiveBitWidths = true;
};

/// Fixed 64-byte per-meshlet decode descriptor aligned for independent per-lane GPU access.
/// Each vertex record uses fixed bit width `VertexStrideBits` starting at `VertexWordOffset`,
/// and triangle indices start at `TriangleWordOffset` as 8-bit local delta triples packed 4/word.
struct CompressedMeshletDescriptor
{
    Mathematics::Vector3 MinPosition{};
    uint32 VertexWordOffset = 0u;

    Mathematics::Vector3 PositionScale{};
    uint32 TriangleWordOffset = 0u;

    Mathematics::Vector2 MinTexCoord{};
    Mathematics::Vector2 TexCoordScale{};

    uint32 VertexCount = 0u;
    uint32 TriangleCount = 0u;
    uint32 PackedBitWidths = 0u;
    uint32 VertexStrideBits = 0u;

    static constexpr uint32 PackBitWidths(uint32 posX,
                                          uint32 posY,
                                          uint32 posZ,
                                          uint32 normalAxis,
                                          uint32 uvU,
                                          uint32 uvV)
    {
        return (posX & 0x1Fu)
             | ((posY & 0x1Fu) << 5u)
             | ((posZ & 0x1Fu) << 10u)
             | ((normalAxis & 0x1Fu) << 15u)
             | ((uvU & 0x1Fu) << 20u)
             | ((uvV & 0x1Fu) << 25u);
    }

    constexpr uint32 GetPositionBitsX() const { return PackedBitWidths & 0x1Fu; }
    constexpr uint32 GetPositionBitsY() const { return (PackedBitWidths >> 5u) & 0x1Fu; }
    constexpr uint32 GetPositionBitsZ() const { return (PackedBitWidths >> 10u) & 0x1Fu; }
    constexpr uint32 GetNormalBitsPerAxis() const { return (PackedBitWidths >> 15u) & 0x1Fu; }
    constexpr uint32 GetTexCoordBitsU() const { return (PackedBitWidths >> 20u) & 0x1Fu; }
    constexpr uint32 GetTexCoordBitsV() const { return (PackedBitWidths >> 25u) & 0x1Fu; }
};

static_assert(sizeof(CompressedMeshletDescriptor) == 64u);

/// Contiguous compressed meshlet payload suitable for GPU structured buffer upload.
struct CompressedMeshletStream
{
    Vector<CompressedMeshletDescriptor> Descriptors;
    Vector<uint32> WordStream;
};

struct DecodedMeshletVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{};
    Mathematics::Vector2 TexCoord{};
};

struct DecodedMeshletTriangle
{
    uint32 I0 = 0u;
    uint32 I1 = 0u;
    uint32 I2 = 0u;
};

struct MeshletCompressionStats
{
    uint64 RawBytes = 0u;
    uint64 RawFullVertexBytes = 0u;
    uint64 CompressedBytes = 0u;
    uint64 DescriptorBytes = 0u;
    uint64 StreamBytes = 0u;
    uint32 MeshletCount = 0u;
    uint32 TotalVertices = 0u;
    uint32 TotalTriangles = 0u;
    float CompressionRatio = 0.0f;
    float FullVertexCompressionRatio = 0.0f;
    float MaxPositionError = 0.0f;
    float MaxPositionAxisError = 0.0f;
    float MaxNormalAngleErrorRadians = 0.0f;
    float MaxNormalAngleErrorDegrees = 0.0f;
    float MaxTexCoordError = 0.0f;
};

/// Validates configured bit budgets and returns false with a descriptive message when invalid.
bool ValidateMeshletCompressionConfig(const MeshletCompressionConfig& config, String& error);

/// Compresses all meshlet ranges in `geometry` referencing `vertices` into a contiguous word stream.
/// Leaves `output` unchanged and populates `error` on failure.
bool EncodeMeshletStream(const MeshletGeometry& geometry,
                         std::span<const Vertex> vertices,
                         const MeshletCompressionConfig& config,
                         CompressedMeshletStream& output,
                         String& error);

/// Independently decodes one vertex from `meshletIndex` with zero cross-lane dependencies.
bool DecodeMeshletVertex(const CompressedMeshletStream& stream,
                         uint32 meshletIndex,
                         uint32 localVertexIndex,
                         DecodedMeshletVertex& output);

/// Independently decodes one triangle's local vertex indices with zero cross-lane dependencies.
bool DecodeMeshletTriangle(const CompressedMeshletStream& stream,
                           uint32 meshletIndex,
                           uint32 localTriangleIndex,
                           DecodedMeshletTriangle& output);

/// Decodes the compressed stream and measures size ratios and maximum reconstruction errors.
MeshletCompressionStats ComputeCompressionStats(const MeshletGeometry& geometry,
                                                std::span<const Vertex> vertices,
                                                const CompressedMeshletStream& stream);

} // namespace GameEngine
