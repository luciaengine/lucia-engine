#pragma once

#include "Mathematics/Vector3.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <list>
#include <unordered_map>
#include <vector>

namespace GameEngine::VoxelWorld
{

constexpr int kChunkSize = 16;
constexpr int kChunkVolume = kChunkSize * kChunkSize * kChunkSize;

using VoxelMaterialId = std::uint16_t;

constexpr VoxelMaterialId kMaterialAir = 0;
constexpr VoxelMaterialId kMaterialStone = 1;
constexpr VoxelMaterialId kMaterialSoil = 2;
constexpr VoxelMaterialId kMaterialTurf = 3;
constexpr VoxelMaterialId kMaterialSand = 4;
constexpr VoxelMaterialId kMaterialSnow = 5;
constexpr VoxelMaterialId kMaterialEmissive = 6;

struct VoxelChunkCoord
{
    std::int32_t X = 0;
    std::int32_t Y = 0;
    std::int32_t Z = 0;

    bool operator==(const VoxelChunkCoord&) const = default;
    auto operator<=>(const VoxelChunkCoord&) const = default;
};

struct VoxelChunkCoordHash
{
    std::size_t operator()(const VoxelChunkCoord& coord) const noexcept
    {
        const std::uint64_t hx = static_cast<std::uint64_t>(static_cast<std::uint32_t>(coord.X)) * 0x9E3779B97F4A7C15ULL;
        const std::uint64_t hy = static_cast<std::uint64_t>(static_cast<std::uint32_t>(coord.Y)) * 0xBF58476D1CE4E5B9ULL;
        const std::uint64_t hz = static_cast<std::uint64_t>(static_cast<std::uint32_t>(coord.Z)) * 0x94D049BB133111EBULL;
        std::uint64_t h = hx ^ hy ^ hz;
        h ^= h >> 30;
        h *= 0xBF58476D1CE4E5B9ULL;
        h ^= h >> 27;
        h *= 0x94D049BB133111EBULL;
        h ^= h >> 31;
        return static_cast<std::size_t>(h);
    }
};

class VoxelChunk
{
public:
    VoxelChunk() = default;
    explicit VoxelChunk(VoxelChunkCoord coord);

    static bool IsInBounds(int x, int y, int z) noexcept
    {
        return x >= 0 && x < kChunkSize &&
               y >= 0 && y < kChunkSize &&
               z >= 0 && z < kChunkSize;
    }

    static std::size_t ToIndex(int x, int y, int z) noexcept
    {
        return static_cast<std::size_t>(x + y * kChunkSize + z * kChunkSize * kChunkSize);
    }

    VoxelChunkCoord GetCoord() const noexcept { return m_Coord; }
    void SetCoord(VoxelChunkCoord coord) noexcept { m_Coord = coord; }

    VoxelMaterialId Get(int x, int y, int z) const noexcept;
    void Set(int x, int y, int z, VoxelMaterialId material) noexcept;
    void Clear() noexcept;
    void Fill(VoxelMaterialId material) noexcept;
    std::size_t CountSolid() const noexcept;

    const std::array<VoxelMaterialId, kChunkVolume>& Data() const noexcept { return m_Voxels; }
    std::array<VoxelMaterialId, kChunkVolume>& Data() noexcept { return m_Voxels; }

private:
    VoxelChunkCoord m_Coord{};
    std::array<VoxelMaterialId, kChunkVolume> m_Voxels{};
};

struct VoxelChunkNeighbors
{
    const VoxelChunk* NegX = nullptr;
    const VoxelChunk* PosX = nullptr;
    const VoxelChunk* NegY = nullptr;
    const VoxelChunk* PosY = nullptr;
    const VoxelChunk* NegZ = nullptr;
    const VoxelChunk* PosZ = nullptr;
};

struct VoxelVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{};
    float U = 0.0f;
    float V = 0.0f;
    VoxelMaterialId Material = kMaterialAir;
    std::uint8_t AmbientOcclusion = 3;
};

struct VoxelQuad
{
    std::array<std::uint32_t, 4> VertexIndices{};
    std::uint8_t Axis = 0;
    bool PositiveFace = true;
    VoxelMaterialId Material = kMaterialAir;
    std::uint8_t AoMask = 0xFF;
};

struct VoxelMesh
{
    std::vector<VoxelVertex> Vertices;
    std::vector<std::uint32_t> Indices;
    std::vector<VoxelQuad> Quads;

    std::size_t CountQuads() const noexcept { return Quads.size(); }
    std::size_t CountTriangles() const noexcept { return Indices.size() / 3; }
    float ComputeSurfaceArea() const noexcept;
    bool VerifyOutwardNormals() const noexcept;
};

struct MeshComparisonStats
{
    std::size_t NaiveQuads = 0;
    std::size_t GreedyQuads = 0;
    float ReductionPercent = 0.0f;
    float NaiveSurfaceArea = 0.0f;
    float GreedySurfaceArea = 0.0f;
};

VoxelMesh MeshChunkNaive(const VoxelChunk& chunk, const VoxelChunkNeighbors* neighbors = nullptr);
VoxelMesh MeshChunkGreedy(const VoxelChunk& chunk, const VoxelChunkNeighbors* neighbors = nullptr);
MeshComparisonStats CompareChunkMeshing(const VoxelChunk& chunk, const VoxelChunkNeighbors* neighbors = nullptr);

// Deterministic seeded terrain chunk generator (clean-room integer hash + value noise fBM).
VoxelChunk GenerateTerrainChunk(VoxelChunkCoord coord, std::uint32_t seed);

struct ChunkStreamingConfig
{
    int LoadRadius = 2;
    int UnloadHysteresis = 1;
    std::size_t MaxChunksPerFrame = 4;
    std::size_t MaxCachedChunks = 128;
    std::uint32_t Seed = 1337;

    bool operator==(const ChunkStreamingConfig&) const = default;
    void Sanitize();
};

class ChunkStreamer
{
public:
    explicit ChunkStreamer(ChunkStreamingConfig config = {});

    void SetConfig(const ChunkStreamingConfig& config);
    const ChunkStreamingConfig& GetConfig() const noexcept { return m_Config; }

    void Reset(std::uint32_t seed);
    void Clear();
    void Update(const Mathematics::Vector3& cameraWorldPos);

    const VoxelChunk* GetChunk(VoxelChunkCoord coord) const;
    std::vector<VoxelChunkCoord> GetLoadedCoords() const;
    std::size_t LoadedCount() const noexcept { return m_Chunks.size(); }
    std::size_t PendingCount() const noexcept { return m_PendingQueue.size(); }
    std::size_t BuiltLastFrame() const noexcept { return m_BuiltLastFrame; }
    std::size_t UnloadedLastFrame() const noexcept { return m_UnloadedLastFrame; }
    VoxelChunkCoord LastCenterChunk() const noexcept { return m_LastCenterChunk; }

    static VoxelChunkCoord WorldToChunkCoord(const Mathematics::Vector3& worldPos) noexcept;

private:
    struct Entry
    {
        VoxelChunk Chunk;
        std::list<VoxelChunkCoord>::iterator LruIterator;
    };

    void TouchLru(Entry& entry);
    void EnforceCacheCap();

    ChunkStreamingConfig m_Config{};
    std::unordered_map<VoxelChunkCoord, Entry, VoxelChunkCoordHash> m_Chunks;
    std::list<VoxelChunkCoord> m_LruOrder;
    std::vector<VoxelChunkCoord> m_PendingQueue;
    VoxelChunkCoord m_LastCenterChunk{};
    std::size_t m_BuiltLastFrame = 0;
    std::size_t m_UnloadedLastFrame = 0;
};

} // namespace GameEngine::VoxelWorld
