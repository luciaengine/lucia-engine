#include "Assets/ClusterLOD/MeshletCompression.h"

#include "Mathematics/Interpolation.h"
#include "Mathematics/Octahedral.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace GameEngine
{
namespace
{

constexpr uint32 kBitsPerWord = 32u;
constexpr uint32 kBytesPerWord = 4u;
constexpr uint32 kRawCompactVertexBytes = 32u; // float3 position + float3 normal + float2 texcoord
constexpr uint32 kRawTriangleBytes = 12u;      // 3 * uint32 indices

bool IsFinite(float value)
{
    return std::isfinite(value);
}

bool ValidateBitRange(uint32 bits, uint32 minBits, uint32 maxBits, const char* name, String& error)
{
    if (bits < minBits || bits > maxBits)
    {
        error = String(name) + " must be in range [" + std::to_string(minBits) + ", " +
                std::to_string(maxBits) + "].";
        return false;
    }
    return true;
}

uint32 MaxQuantizedValue(uint32 bitWidth)
{
    if (bitWidth == 0u)
        return 0u;
    return (1u << bitWidth) - 1u;
}

uint32 QuantizeFloat(float value, float minimum, float inverseScale, uint32 bitWidth)
{
    if (bitWidth == 0u)
        return 0u;
    const uint32 maxQ = MaxQuantizedValue(bitWidth);
    const float scaled = (value - minimum) * inverseScale;
    const float rounded = std::round(scaled);
    if (rounded <= 0.0f)
        return 0u;
    const float maxQF = static_cast<float>(maxQ);
    if (rounded >= maxQF)
        return maxQ;
    return static_cast<uint32>(rounded);
}

uint32 QuantizeUnorm(float value, uint32 bitWidth)
{
    if (bitWidth == 0u)
        return 0u;
    const uint32 maxQ = MaxQuantizedValue(bitWidth);
    const float clamped = Math::Clamp01(value);
    return static_cast<uint32>(std::round(clamped * static_cast<float>(maxQ)));
}

float DequantizeUnorm(uint32 quantized, uint32 bitWidth)
{
    if (bitWidth == 0u)
        return 0.0f;
    const uint32 maxQ = MaxQuantizedValue(bitWidth);
    return static_cast<float>(quantized) / static_cast<float>(maxQ);
}

void WriteBits(Vector<uint32>& words, uint32 baseWord, uint64 bitOffset, uint32 bitWidth, uint32 value)
{
    if (bitWidth == 0u)
        return;
    const uint32 mask = MaxQuantizedValue(bitWidth);
    const uint64 masked = static_cast<uint64>(value & mask);
    const size_t wordIndex = static_cast<size_t>(baseWord) + static_cast<size_t>(bitOffset >> 5u);
    const uint32 shift = static_cast<uint32>(bitOffset & 31u);
    words[wordIndex] |= static_cast<uint32>(masked << shift);
    if (shift + bitWidth > kBitsPerWord)
    {
        words[wordIndex + 1u] |= static_cast<uint32>(masked >> (kBitsPerWord - shift));
    }
}

uint32 ReadBits(std::span<const uint32> words, uint32 baseWord, uint64 bitOffset, uint32 bitWidth)
{
    if (bitWidth == 0u)
        return 0u;
    const size_t wordIndex = static_cast<size_t>(baseWord) + static_cast<size_t>(bitOffset >> 5u);
    const uint32 shift = static_cast<uint32>(bitOffset & 31u);
    uint64 value = static_cast<uint64>(words[wordIndex]) >> shift;
    if (shift + bitWidth > kBitsPerWord)
    {
        value |= static_cast<uint64>(words[wordIndex + 1u]) << (kBitsPerWord - shift);
    }
    return static_cast<uint32>(value) & MaxQuantizedValue(bitWidth);
}

void WritePackedByte(Vector<uint32>& words, uint32 baseWord, uint32 byteIndex, uint8 value)
{
    const size_t wordIndex = static_cast<size_t>(baseWord) + static_cast<size_t>(byteIndex >> 2u);
    const uint32 shift = (byteIndex & 3u) * 8u;
    words[wordIndex] |= static_cast<uint32>(value) << shift;
}

uint8 ReadPackedByte(std::span<const uint32> words, uint32 baseWord, uint32 byteIndex)
{
    const size_t wordIndex = static_cast<size_t>(baseWord) + static_cast<size_t>(byteIndex >> 2u);
    const uint32 shift = (byteIndex & 3u) * 8u;
    return static_cast<uint8>((words[wordIndex] >> shift) & 0xFFu);
}

uint64 ComputeVertexWordCount(uint32 vertexCount, uint32 vertexStrideBits)
{
    const uint64 totalBits = static_cast<uint64>(vertexCount) * static_cast<uint64>(vertexStrideBits);
    return (totalBits + kBitsPerWord - 1u) / kBitsPerWord;
}

uint64 ComputeTriangleWordCount(uint32 triangleCount)
{
    const uint64 totalBytes = static_cast<uint64>(triangleCount) * 3u;
    return (totalBytes + kBytesPerWord - 1u) / kBytesPerWord;
}

Mathematics::Vector3 SafeNormalizeNormal(const float rawNormal[3])
{
    const Mathematics::Vector3 n(rawNormal[0], rawNormal[1], rawNormal[2]);
    return n.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
}

bool ComputeQuantizationAxis(float minVal,
                             float maxVal,
                             uint32 configuredBits,
                             bool adaptive,
                             uint32& outBits,
                             float& outScale,
                             float& outInverseScale)
{
    const float extent = maxVal - minVal;
    if (!IsFinite(extent))
        return false;
    if (adaptive && extent == 0.0f)
    {
        outBits = 0u;
        outScale = 0.0f;
        outInverseScale = 0.0f;
        return true;
    }
    outBits = configuredBits;
    const uint32 maxQ = MaxQuantizedValue(outBits);
    if (extent <= 0.0f || maxQ == 0u)
    {
        outScale = 0.0f;
        outInverseScale = 0.0f;
        return true;
    }
    outScale = extent / static_cast<float>(maxQ);
    outInverseScale = static_cast<float>(maxQ) / extent;
    return IsFinite(outScale) && IsFinite(outInverseScale);
}

bool ValidateDescriptorWidths(const CompressedMeshletDescriptor& descriptor)
{
    const uint32 posX = descriptor.GetPositionBitsX();
    const uint32 posY = descriptor.GetPositionBitsY();
    const uint32 posZ = descriptor.GetPositionBitsZ();
    const uint32 normalAxis = descriptor.GetNormalBitsPerAxis();
    const uint32 uvU = descriptor.GetTexCoordBitsU();
    const uint32 uvV = descriptor.GetTexCoordBitsV();

    if (posX > MeshletCompressionConfig::kMaxPositionBits ||
        posY > MeshletCompressionConfig::kMaxPositionBits ||
        posZ > MeshletCompressionConfig::kMaxPositionBits ||
        normalAxis > MeshletCompressionConfig::kMaxNormalBits ||
        uvU > MeshletCompressionConfig::kMaxTexCoordBits ||
        uvV > MeshletCompressionConfig::kMaxTexCoordBits)
    {
        return false;
    }

    const uint32 expectedStride = posX + posY + posZ + (normalAxis * 2u) + uvU + uvV;
    return descriptor.VertexStrideBits == expectedStride;
}

} // namespace

bool ValidateMeshletCompressionConfig(const MeshletCompressionConfig& config, String& error)
{
    if (!ValidateBitRange(config.PositionBitsX,
                          MeshletCompressionConfig::kMinPositionBits,
                          MeshletCompressionConfig::kMaxPositionBits,
                          "PositionBitsX",
                          error))
        return false;
    if (!ValidateBitRange(config.PositionBitsY,
                          MeshletCompressionConfig::kMinPositionBits,
                          MeshletCompressionConfig::kMaxPositionBits,
                          "PositionBitsY",
                          error))
        return false;
    if (!ValidateBitRange(config.PositionBitsZ,
                          MeshletCompressionConfig::kMinPositionBits,
                          MeshletCompressionConfig::kMaxPositionBits,
                          "PositionBitsZ",
                          error))
        return false;
    if (!ValidateBitRange(config.NormalBitsPerAxis,
                          MeshletCompressionConfig::kMinNormalBits,
                          MeshletCompressionConfig::kMaxNormalBits,
                          "NormalBitsPerAxis",
                          error))
        return false;
    if (!ValidateBitRange(config.TexCoordBitsU,
                          MeshletCompressionConfig::kMinTexCoordBits,
                          MeshletCompressionConfig::kMaxTexCoordBits,
                          "TexCoordBitsU",
                          error))
        return false;
    if (!ValidateBitRange(config.TexCoordBitsV,
                          MeshletCompressionConfig::kMinTexCoordBits,
                          MeshletCompressionConfig::kMaxTexCoordBits,
                          "TexCoordBitsV",
                          error))
        return false;
    return true;
}

bool EncodeMeshletStream(const MeshletGeometry& geometry,
                         std::span<const Vertex> vertices,
                         const MeshletCompressionConfig& config,
                         CompressedMeshletStream& output,
                         String& error)
{
    if (!ValidateMeshletCompressionConfig(config, error))
        return false;

    CompressedMeshletStream encoded;
    encoded.Descriptors.reserve(geometry.Ranges.size());

    for (size_t rangeIndex = 0u; rangeIndex < geometry.Ranges.size(); ++rangeIndex)
    {
        const MeshletGeometry::Range& range = geometry.Ranges[rangeIndex];

        if (range.VertexCount > MeshletCompressionConfig::kMaxVerticesPerMeshlet)
        {
            error = "Meshlet vertex count exceeds 256 limit.";
            return false;
        }
        if (static_cast<uint64>(range.FirstVertex) + range.VertexCount > geometry.Vertices.size())
        {
            error = "Meshlet vertex range exceeds geometry vertex list.";
            return false;
        }
        if (static_cast<uint64>(range.FirstTriangle) + range.TriangleCount > geometry.Triangles.size())
        {
            error = "Meshlet triangle range exceeds geometry triangle list.";
            return false;
        }

        CompressedMeshletDescriptor descriptor{};
        descriptor.VertexCount = range.VertexCount;
        descriptor.TriangleCount = range.TriangleCount;

        if (range.VertexCount > 0u)
        {
            constexpr float kMaxF = std::numeric_limits<float>::max();
            constexpr float kLowestF = std::numeric_limits<float>::lowest();
            Mathematics::Vector3 minPos(kMaxF, kMaxF, kMaxF);
            Mathematics::Vector3 maxPos(kLowestF, kLowestF, kLowestF);
            Mathematics::Vector2 minUv(kMaxF, kMaxF);
            Mathematics::Vector2 maxUv(kLowestF, kLowestF);

            for (uint32 localV = 0u; localV < range.VertexCount; ++localV)
            {
                const uint32 globalV = geometry.Vertices[range.FirstVertex + localV];
                if (globalV >= vertices.size())
                {
                    error = "Meshlet references out-of-bounds vertex index.";
                    return false;
                }
                const Vertex& vertex = vertices[globalV];
                if (!IsFinite(vertex.Position[0]) || !IsFinite(vertex.Position[1]) || !IsFinite(vertex.Position[2]) ||
                    !IsFinite(vertex.Normal[0]) || !IsFinite(vertex.Normal[1]) || !IsFinite(vertex.Normal[2]) ||
                    !IsFinite(vertex.TexCoords[0]) || !IsFinite(vertex.TexCoords[1]))
                {
                    error = "Meshlet contains non-finite vertex attribute.";
                    return false;
                }

                minPos.x = std::min(minPos.x, vertex.Position[0]);
                minPos.y = std::min(minPos.y, vertex.Position[1]);
                minPos.z = std::min(minPos.z, vertex.Position[2]);
                maxPos.x = std::max(maxPos.x, vertex.Position[0]);
                maxPos.y = std::max(maxPos.y, vertex.Position[1]);
                maxPos.z = std::max(maxPos.z, vertex.Position[2]);

                minUv.x = std::min(minUv.x, vertex.TexCoords[0]);
                minUv.y = std::min(minUv.y, vertex.TexCoords[1]);
                maxUv.x = std::max(maxUv.x, vertex.TexCoords[0]);
                maxUv.y = std::max(maxUv.y, vertex.TexCoords[1]);
            }

            uint32 posBitsX = 0u;
            uint32 posBitsY = 0u;
            uint32 posBitsZ = 0u;
            uint32 uvBitsU = 0u;
            uint32 uvBitsV = 0u;
            Mathematics::Vector3 invPosScale{};
            Mathematics::Vector2 invUvScale{};

            if (!ComputeQuantizationAxis(minPos.x, maxPos.x, config.PositionBitsX, config.UseAdaptiveBitWidths,
                                         posBitsX, descriptor.PositionScale.x, invPosScale.x) ||
                !ComputeQuantizationAxis(minPos.y, maxPos.y, config.PositionBitsY, config.UseAdaptiveBitWidths,
                                         posBitsY, descriptor.PositionScale.y, invPosScale.y) ||
                !ComputeQuantizationAxis(minPos.z, maxPos.z, config.PositionBitsZ, config.UseAdaptiveBitWidths,
                                         posBitsZ, descriptor.PositionScale.z, invPosScale.z) ||
                !ComputeQuantizationAxis(minUv.x, maxUv.x, config.TexCoordBitsU, config.UseAdaptiveBitWidths,
                                         uvBitsU, descriptor.TexCoordScale.x, invUvScale.x) ||
                !ComputeQuantizationAxis(minUv.y, maxUv.y, config.TexCoordBitsV, config.UseAdaptiveBitWidths,
                                         uvBitsV, descriptor.TexCoordScale.y, invUvScale.y))
            {
                error = "Meshlet bounds overflow quantization scale.";
                return false;
            }

            const uint32 normalBits = config.NormalBitsPerAxis;
            descriptor.MinPosition = minPos;
            descriptor.MinTexCoord = minUv;
            descriptor.PackedBitWidths = CompressedMeshletDescriptor::PackBitWidths(
                posBitsX, posBitsY, posBitsZ, normalBits, uvBitsU, uvBitsV);
            descriptor.VertexStrideBits = posBitsX + posBitsY + posBitsZ + (normalBits * 2u) + uvBitsU + uvBitsV;

            const uint64 vertexWords = ComputeVertexWordCount(range.VertexCount, descriptor.VertexStrideBits);
            if (encoded.WordStream.size() + vertexWords > std::numeric_limits<uint32>::max())
            {
                error = "Compressed meshlet stream exceeds 32-bit word offset limit.";
                return false;
            }
            descriptor.VertexWordOffset = static_cast<uint32>(encoded.WordStream.size());
            encoded.WordStream.resize(encoded.WordStream.size() + static_cast<size_t>(vertexWords), 0u);

            for (uint32 localV = 0u; localV < range.VertexCount; ++localV)
            {
                const Vertex& vertex = vertices[geometry.Vertices[range.FirstVertex + localV]];
                const uint32 qx = QuantizeFloat(vertex.Position[0], minPos.x, invPosScale.x, posBitsX);
                const uint32 qy = QuantizeFloat(vertex.Position[1], minPos.y, invPosScale.y, posBitsY);
                const uint32 qz = QuantizeFloat(vertex.Position[2], minPos.z, invPosScale.z, posBitsZ);

                const Mathematics::Vector3 unitNormal = SafeNormalizeNormal(vertex.Normal);
                const Mathematics::Vector2 oct = Mathematics::OctahedralEncode(unitNormal);
                const uint32 qnx = QuantizeUnorm(oct.x, normalBits);
                const uint32 qny = QuantizeUnorm(oct.y, normalBits);

                const uint32 qu = QuantizeFloat(vertex.TexCoords[0], minUv.x, invUvScale.x, uvBitsU);
                const uint32 qv = QuantizeFloat(vertex.TexCoords[1], minUv.y, invUvScale.y, uvBitsV);

                uint64 bitCursor = static_cast<uint64>(localV) * static_cast<uint64>(descriptor.VertexStrideBits);
                WriteBits(encoded.WordStream, descriptor.VertexWordOffset, bitCursor, posBitsX, qx);
                bitCursor += posBitsX;
                WriteBits(encoded.WordStream, descriptor.VertexWordOffset, bitCursor, posBitsY, qy);
                bitCursor += posBitsY;
                WriteBits(encoded.WordStream, descriptor.VertexWordOffset, bitCursor, posBitsZ, qz);
                bitCursor += posBitsZ;
                WriteBits(encoded.WordStream, descriptor.VertexWordOffset, bitCursor, normalBits, qnx);
                bitCursor += normalBits;
                WriteBits(encoded.WordStream, descriptor.VertexWordOffset, bitCursor, normalBits, qny);
                bitCursor += normalBits;
                WriteBits(encoded.WordStream, descriptor.VertexWordOffset, bitCursor, uvBitsU, qu);
                bitCursor += uvBitsU;
                WriteBits(encoded.WordStream, descriptor.VertexWordOffset, bitCursor, uvBitsV, qv);
            }
        }
        else
        {
            descriptor.VertexWordOffset = static_cast<uint32>(encoded.WordStream.size());
        }

        const uint64 triangleWords = ComputeTriangleWordCount(range.TriangleCount);
        if (encoded.WordStream.size() + triangleWords > std::numeric_limits<uint32>::max())
        {
            error = "Compressed meshlet stream exceeds 32-bit word offset limit.";
            return false;
        }
        descriptor.TriangleWordOffset = static_cast<uint32>(encoded.WordStream.size());
        encoded.WordStream.resize(encoded.WordStream.size() + static_cast<size_t>(triangleWords), 0u);

        for (uint32 localT = 0u; localT < range.TriangleCount; ++localT)
        {
            const uint32 packed = geometry.Triangles[range.FirstTriangle + localT];
            const uint32 i0 = packed & 0xFFu;
            const uint32 i1 = (packed >> 8u) & 0xFFu;
            const uint32 i2 = (packed >> 16u) & 0xFFu;
            if (i0 >= range.VertexCount || i1 >= range.VertexCount || i2 >= range.VertexCount)
            {
                error = "Meshlet triangle references out-of-bounds local vertex index.";
                return false;
            }

            // Lossless mod-256 delta relative to the triangle's first local vertex index.
            const uint8 b0 = static_cast<uint8>(i0);
            const uint8 b1 = static_cast<uint8>(i1 - i0);
            const uint8 b2 = static_cast<uint8>(i2 - i0);
            const uint32 byteBase = localT * 3u;
            WritePackedByte(encoded.WordStream, descriptor.TriangleWordOffset, byteBase + 0u, b0);
            WritePackedByte(encoded.WordStream, descriptor.TriangleWordOffset, byteBase + 1u, b1);
            WritePackedByte(encoded.WordStream, descriptor.TriangleWordOffset, byteBase + 2u, b2);
        }

        encoded.Descriptors.push_back(descriptor);
    }

    output = std::move(encoded);
    return true;
}

bool DecodeMeshletVertex(const CompressedMeshletStream& stream,
                         uint32 meshletIndex,
                         uint32 localVertexIndex,
                         DecodedMeshletVertex& output)
{
    if (meshletIndex >= stream.Descriptors.size())
        return false;

    const CompressedMeshletDescriptor& descriptor = stream.Descriptors[meshletIndex];
    if (localVertexIndex >= descriptor.VertexCount)
        return false;
    if (!ValidateDescriptorWidths(descriptor))
        return false;

    const uint64 vertexWords = ComputeVertexWordCount(descriptor.VertexCount, descriptor.VertexStrideBits);
    if (static_cast<uint64>(descriptor.VertexWordOffset) + vertexWords > stream.WordStream.size())
        return false;

    const uint32 posBitsX = descriptor.GetPositionBitsX();
    const uint32 posBitsY = descriptor.GetPositionBitsY();
    const uint32 posBitsZ = descriptor.GetPositionBitsZ();
    const uint32 normalBits = descriptor.GetNormalBitsPerAxis();
    const uint32 uvBitsU = descriptor.GetTexCoordBitsU();
    const uint32 uvBitsV = descriptor.GetTexCoordBitsV();

    uint64 bitCursor = static_cast<uint64>(localVertexIndex) * static_cast<uint64>(descriptor.VertexStrideBits);
    const std::span<const uint32> words(stream.WordStream);

    const uint32 qx = ReadBits(words, descriptor.VertexWordOffset, bitCursor, posBitsX);
    bitCursor += posBitsX;
    const uint32 qy = ReadBits(words, descriptor.VertexWordOffset, bitCursor, posBitsY);
    bitCursor += posBitsY;
    const uint32 qz = ReadBits(words, descriptor.VertexWordOffset, bitCursor, posBitsZ);
    bitCursor += posBitsZ;
    const uint32 qnx = ReadBits(words, descriptor.VertexWordOffset, bitCursor, normalBits);
    bitCursor += normalBits;
    const uint32 qny = ReadBits(words, descriptor.VertexWordOffset, bitCursor, normalBits);
    bitCursor += normalBits;
    const uint32 qu = ReadBits(words, descriptor.VertexWordOffset, bitCursor, uvBitsU);
    bitCursor += uvBitsU;
    const uint32 qv = ReadBits(words, descriptor.VertexWordOffset, bitCursor, uvBitsV);

    output.Position = Mathematics::Vector3(
        descriptor.MinPosition.x + static_cast<float>(qx) * descriptor.PositionScale.x,
        descriptor.MinPosition.y + static_cast<float>(qy) * descriptor.PositionScale.y,
        descriptor.MinPosition.z + static_cast<float>(qz) * descriptor.PositionScale.z);

    if (normalBits > 0u)
    {
        const Mathematics::Vector2 oct(DequantizeUnorm(qnx, normalBits), DequantizeUnorm(qny, normalBits));
        output.Normal = Mathematics::OctahedralDecode(oct);
    }
    else
    {
        output.Normal = Mathematics::Vector3(0.0f, 0.0f, 1.0f);
    }

    output.TexCoord = Mathematics::Vector2(
        descriptor.MinTexCoord.x + static_cast<float>(qu) * descriptor.TexCoordScale.x,
        descriptor.MinTexCoord.y + static_cast<float>(qv) * descriptor.TexCoordScale.y);

    return true;
}

bool DecodeMeshletTriangle(const CompressedMeshletStream& stream,
                           uint32 meshletIndex,
                           uint32 localTriangleIndex,
                           DecodedMeshletTriangle& output)
{
    if (meshletIndex >= stream.Descriptors.size())
        return false;

    const CompressedMeshletDescriptor& descriptor = stream.Descriptors[meshletIndex];
    if (localTriangleIndex >= descriptor.TriangleCount)
        return false;

    const uint64 triangleWords = ComputeTriangleWordCount(descriptor.TriangleCount);
    if (static_cast<uint64>(descriptor.TriangleWordOffset) + triangleWords > stream.WordStream.size())
        return false;

    const std::span<const uint32> words(stream.WordStream);
    const uint32 byteBase = localTriangleIndex * 3u;
    const uint8 b0 = ReadPackedByte(words, descriptor.TriangleWordOffset, byteBase + 0u);
    const uint8 b1 = ReadPackedByte(words, descriptor.TriangleWordOffset, byteBase + 1u);
    const uint8 b2 = ReadPackedByte(words, descriptor.TriangleWordOffset, byteBase + 2u);

    output.I0 = b0;
    output.I1 = static_cast<uint8>(b0 + b1);
    output.I2 = static_cast<uint8>(b0 + b2);
    return true;
}

MeshletCompressionStats ComputeCompressionStats(const MeshletGeometry& geometry,
                                                std::span<const Vertex> vertices,
                                                const CompressedMeshletStream& stream)
{
    MeshletCompressionStats stats{};
    stats.MeshletCount = static_cast<uint32>(stream.Descriptors.size());
    stats.DescriptorBytes = static_cast<uint64>(stream.Descriptors.size()) * sizeof(CompressedMeshletDescriptor);
    stats.StreamBytes = static_cast<uint64>(stream.WordStream.size()) * sizeof(uint32);
    stats.CompressedBytes = stats.DescriptorBytes + stats.StreamBytes;

    const size_t meshletCount = std::min(geometry.Ranges.size(), stream.Descriptors.size());
    for (size_t meshletIndex = 0u; meshletIndex < meshletCount; ++meshletIndex)
    {
        const MeshletGeometry::Range& range = geometry.Ranges[meshletIndex];
        stats.TotalVertices += range.VertexCount;
        stats.TotalTriangles += range.TriangleCount;

        for (uint32 localV = 0u; localV < range.VertexCount; ++localV)
        {
            if (static_cast<uint64>(range.FirstVertex) + localV >= geometry.Vertices.size())
                break;
            const uint32 globalV = geometry.Vertices[range.FirstVertex + localV];
            if (globalV >= vertices.size())
                break;

            DecodedMeshletVertex decoded{};
            if (!DecodeMeshletVertex(stream, static_cast<uint32>(meshletIndex), localV, decoded))
                continue;

            const Vertex& original = vertices[globalV];
            const float dx = std::abs(decoded.Position.x - original.Position[0]);
            const float dy = std::abs(decoded.Position.y - original.Position[1]);
            const float dz = std::abs(decoded.Position.z - original.Position[2]);
            const float axisErr = std::max({dx, dy, dz});
            const float distErr = std::sqrt(dx * dx + dy * dy + dz * dz);
            stats.MaxPositionAxisError = std::max(stats.MaxPositionAxisError, axisErr);
            stats.MaxPositionError = std::max(stats.MaxPositionError, distErr);

            const Mathematics::Vector3 origNormal = SafeNormalizeNormal(original.Normal);
            const double dot = std::clamp(
                static_cast<double>(origNormal.x) * static_cast<double>(decoded.Normal.x) +
                static_cast<double>(origNormal.y) * static_cast<double>(decoded.Normal.y) +
                static_cast<double>(origNormal.z) * static_cast<double>(decoded.Normal.z),
                -1.0,
                1.0);
            const float angleRad = static_cast<float>(std::acos(dot));
            stats.MaxNormalAngleErrorRadians = std::max(stats.MaxNormalAngleErrorRadians, angleRad);

            const float du = std::abs(decoded.TexCoord.x - original.TexCoords[0]);
            const float dv = std::abs(decoded.TexCoord.y - original.TexCoords[1]);
            stats.MaxTexCoordError = std::max(stats.MaxTexCoordError, std::max(du, dv));
        }
    }

    stats.RawBytes = static_cast<uint64>(stats.TotalVertices) * kRawCompactVertexBytes +
                     static_cast<uint64>(stats.TotalTriangles) * kRawTriangleBytes;
    stats.RawFullVertexBytes = static_cast<uint64>(stats.TotalVertices) * sizeof(Vertex) +
                               static_cast<uint64>(stats.TotalTriangles) * kRawTriangleBytes;

    if (stats.RawBytes > 0u)
    {
        stats.CompressionRatio = static_cast<float>(
            static_cast<double>(stats.CompressedBytes) / static_cast<double>(stats.RawBytes));
    }
    if (stats.RawFullVertexBytes > 0u)
    {
        stats.FullVertexCompressionRatio = static_cast<float>(
            static_cast<double>(stats.CompressedBytes) / static_cast<double>(stats.RawFullVertexBytes));
    }

    constexpr float kRadiansToDegrees = 180.0f / std::numbers::pi_v<float>;
    stats.MaxNormalAngleErrorDegrees = stats.MaxNormalAngleErrorRadians * kRadiansToDegrees;
    return stats;
}

} // namespace GameEngine
