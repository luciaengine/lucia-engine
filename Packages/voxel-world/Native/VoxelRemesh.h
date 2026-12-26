#pragma once

#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "VoxelChunk.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::VoxelWorld
{

// --- 1. Analytical Column-Interval Primitive Voxelization ---

enum class PrimitiveType : std::uint8_t
{
    Sphere = 0,
    Box = 1,
    Capsule = 2
};

struct VoxelPrimitive
{
    PrimitiveType Type = PrimitiveType::Sphere;
    Mathematics::Vector3 CenterOrStart{};
    Mathematics::Vector3 HalfExtentsOrEnd{1.0f, 1.0f, 1.0f};
    float Radius = 1.0f;
    VoxelMaterialId Material = kMaterialStone;

    static VoxelPrimitive MakeSphere(const Mathematics::Vector3& center, float radius, VoxelMaterialId mat = kMaterialStone);
    static VoxelPrimitive MakeBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents, VoxelMaterialId mat = kMaterialStone);
    static VoxelPrimitive MakeCapsule(const Mathematics::Vector3& start, const Mathematics::Vector3& end, float radius, VoxelMaterialId mat = kMaterialStone);
};

struct ColumnInterval
{
    float MinY = 0.0f;
    float MaxY = 0.0f;
    VoxelMaterialId Material = kMaterialStone;
};

struct ColumnKey
{
    std::int32_t X = 0;
    std::int32_t Z = 0;

    bool operator==(const ColumnKey&) const = default;
    auto operator<=>(const ColumnKey&) const = default;
};

struct ColumnIntervalMap
{
    FlatMap<ColumnKey, std::vector<ColumnInterval>> Columns;

    void Clear() { Columns.Clear(); }
    void InsertInterval(std::int32_t x, std::int32_t z, float minY, float maxY, VoxelMaterialId material);
    std::size_t CountIntervals() const noexcept;
    std::size_t CountColumns() const noexcept { return Columns.Size(); }
};

ColumnIntervalMap BuildColumnIntervals(std::span<const VoxelPrimitive> primitives,
                                       int minX, int maxX,
                                       int minZ, int maxZ);
VoxelChunk VoxelizePrimitivesToChunk(std::span<const VoxelPrimitive> primitives,
                                     VoxelChunkCoord coord = {});

// --- 2. Signed Distance Field & QEF Dual-Contouring / Surface-Net Remesher ---

enum class RemeshMode : std::uint8_t
{
    GreedyVoxel = 0,
    SurfaceNet = 1,
    DualContouringQef = 2
};

const char* RemeshModeLabel(RemeshMode mode) noexcept;

struct SdfGrid
{
    int SizeX = 0;
    int SizeY = 0;
    int SizeZ = 0;
    Mathematics::Vector3 Origin{};
    float CellSize = 1.0f;
    std::vector<float> Values;

    bool IsValid() const noexcept;
    float Get(int x, int y, int z) const noexcept;
    void Set(int x, int y, int z, float value) noexcept;
    float SampleLinear(const Mathematics::Vector3& worldPos) const noexcept;
    Mathematics::Vector3 ComputeGradient(const Mathematics::Vector3& worldPos) const noexcept;
};

SdfGrid BuildSdfFromPrimitives(std::span<const VoxelPrimitive> primitives,
                               int sizeX,
                               int sizeY,
                               int sizeZ,
                               const Mathematics::Vector3& origin,
                               float cellSize);
SdfGrid BuildSdfFromChunk(const VoxelChunk& chunk, int padding = 2);

struct RemeshQuad
{
    std::array<std::uint32_t, 4> VertexIndices{};
};

struct RemeshMesh
{
    std::vector<Mathematics::Vector3> Vertices;
    std::vector<Mathematics::Vector3> Normals;
    std::vector<RemeshQuad> Quads;
    std::vector<std::uint32_t> Indices;

    std::size_t CountVertices() const noexcept { return Vertices.size(); }
    std::size_t CountQuads() const noexcept { return Quads.size(); }
    std::size_t CountTriangles() const noexcept { return Indices.size() / 3; }
    float ComputeSurfaceArea() const noexcept;
};

struct ManifoldReport
{
    bool IsWatertight = false;
    std::size_t BoundaryEdges = 0;
    std::size_t NonManifoldEdges = 0;
    std::size_t MatchedEdgePairs = 0;
};

RemeshMesh RemeshSdf(const SdfGrid& sdf,
                     bool useQef = true,
                     float qefRegularization = 0.05f);
ManifoldReport VerifyWatertightManifold(const RemeshMesh& mesh);

// --- 3. Clean-Room Uncompressed Sparse 8x8x8 Volume File Exchange (LSV8) ---

constexpr int kSparseLeafDim = 8;
constexpr int kSparseLeafVolume = kSparseLeafDim * kSparseLeafDim * kSparseLeafDim;
constexpr int kSparseInternalDim = 4;
constexpr int kSparseInternalChildCount = kSparseInternalDim * kSparseInternalDim * kSparseInternalDim;

struct SparseVolumeBounds
{
    bool Valid = false;
    std::int32_t MinX = 0, MinY = 0, MinZ = 0;
    std::int32_t MaxX = 0, MaxY = 0, MaxZ = 0;
};

class SparseVolume8
{
public:
    explicit SparseVolume8(float backgroundValue = 0.0f);

    void Clear();
    float GetBackgroundValue() const noexcept { return m_BackgroundValue; }
    void SetBackgroundValue(float value) noexcept { m_BackgroundValue = value; }

    void SetVoxel(std::int32_t x, std::int32_t y, std::int32_t z, float value);
    float GetVoxel(std::int32_t x, std::int32_t y, std::int32_t z) const noexcept;
    bool IsActive(std::int32_t x, std::int32_t y, std::int32_t z) const noexcept;

    void BuildFromChunk(const VoxelChunk& chunk);
    void BuildFromSdf(const SdfGrid& sdf, float activeThreshold = 1e9f);

    std::size_t CountActiveVoxels() const noexcept;
    std::size_t CountLeafBlocks() const noexcept { return m_Leaves.size(); }
    std::size_t CountInternalNodes() const noexcept { return m_InternalNodes.size(); }
    SparseVolumeBounds ComputeActiveBounds() const noexcept;

    bool WriteToBytes(std::vector<std::uint8_t>& outBytes) const;
    bool ReadFromBytes(std::span<const std::uint8_t> bytes);
    bool WriteToFile(const std::string& path) const;
    bool ReadFromFile(const std::string& path);

    std::size_t SerializedByteSize() const noexcept;

private:
    struct BlockCoord
    {
        std::int32_t X = 0;
        std::int32_t Y = 0;
        std::int32_t Z = 0;

        bool operator==(const BlockCoord&) const = default;
    };

    struct BlockCoordHash
    {
        std::size_t operator()(const BlockCoord& c) const noexcept
        {
            const std::uint64_t hx = static_cast<std::uint64_t>(static_cast<std::uint32_t>(c.X)) * 0x9E3779B97F4A7C15ULL;
            const std::uint64_t hy = static_cast<std::uint64_t>(static_cast<std::uint32_t>(c.Y)) * 0xBF58476D1CE4E5B9ULL;
            const std::uint64_t hz = static_cast<std::uint64_t>(static_cast<std::uint32_t>(c.Z)) * 0x94D049BB133111EBULL;
            std::uint64_t h = hx ^ hy ^ hz;
            h ^= h >> 30;
            h *= 0xBF58476D1CE4E5B9ULL;
            return static_cast<std::size_t>(h ^ (h >> 31));
        }
    };

    struct LeafBlock
    {
        std::array<std::uint64_t, 8> ActiveMask{};
        std::array<float, kSparseLeafVolume> Values{};
    };

    struct InternalNode
    {
        std::uint64_t ChildMask = 0;
    };

    static std::int32_t FloorDiv(std::int32_t value, std::int32_t divisor) noexcept;
    static BlockCoord VoxelToLeafCoord(std::int32_t x, std::int32_t y, std::int32_t z) noexcept;
    static BlockCoord LeafToInternalCoord(const BlockCoord& leafCoord) noexcept;

    float m_BackgroundValue = 0.0f;
    std::unordered_map<BlockCoord, LeafBlock, BlockCoordHash> m_Leaves;
    std::unordered_map<BlockCoord, InternalNode, BlockCoordHash> m_InternalNodes;
};

} // namespace GameEngine::VoxelWorld
