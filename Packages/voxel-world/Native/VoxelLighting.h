#pragma once

#include "Mathematics/Vector3.h"
#include "Mathematics/Vector3Int.h"
#include "VoxelChunk.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::VoxelWorld
{

constexpr std::uint8_t kMaxLightLevel = 15;

struct LightColor
{
    std::uint8_t Red = 0;
    std::uint8_t Green = 0;
    std::uint8_t Blue = 0;

    bool IsZero() const noexcept { return Red == 0 && Green == 0 && Blue == 0; }
    bool operator==(const LightColor&) const = default;
};

inline constexpr LightColor kDefaultEmissiveLight{15, 13, 9};

struct LightSample
{
    std::uint8_t Red = 0;
    std::uint8_t Green = 0;
    std::uint8_t Blue = 0;
    std::uint8_t Sky = 0;

    bool IsIlluminated() const noexcept { return Red > 0 || Green > 0 || Blue > 0 || Sky > 0; }
    bool operator==(const LightSample&) const = default;

    std::uint8_t Channel(int index) const noexcept
    {
        if (index == 0) return Red;
        if (index == 1) return Green;
        if (index == 2) return Blue;
        return Sky;
    }

    void SetChannel(int index, std::uint8_t value) noexcept
    {
        if (index == 0) Red = value;
        else if (index == 1) Green = value;
        else if (index == 2) Blue = value;
        else Sky = value;
    }
};

struct LightSampleFloat
{
    float Red = 0.0f;
    float Green = 0.0f;
    float Blue = 0.0f;
    float Sky = 0.0f;
};

// Clean-room per-channel RGB + sky BFS flood-fill light propagator with exact
// two-phase destructive removal and neighbor reseeding plus trilinear sampling.
class VoxelLightVolume
{
public:
    explicit VoxelLightVolume(int sizeX = kChunkSize, int sizeY = kChunkSize, int sizeZ = kChunkSize);

    void LoadFromChunk(const VoxelChunk& chunk, bool seedEmissiveVoxels = true);
    void Clear(bool opaque = false);

    int SizeX() const noexcept { return m_SizeX; }
    int SizeY() const noexcept { return m_SizeY; }
    int SizeZ() const noexcept { return m_SizeZ; }
    bool IsInBounds(int x, int y, int z) const noexcept;

    bool IsOpaque(int x, int y, int z) const noexcept;
    void SetOpaque(int x, int y, int z, bool opaque);

    LightColor GetEmitter(int x, int y, int z) const noexcept;
    void SetEmitter(int x, int y, int z, LightColor emission);
    void RemoveEmitter(int x, int y, int z);
    void InjectEmissiveVoxel(int x, int y, int z, LightColor emission = kDefaultEmissiveLight);
    void RemoveEmissiveVoxel(int x, int y, int z, bool replaceWithOpaque = false);
    void InjectEmissiveCluster(std::span<const Mathematics::Vector3Int> positions,
                               LightColor emission = kDefaultEmissiveLight);

    LightSample GetLight(int x, int y, int z) const noexcept;
    LightSampleFloat SampleTrilinear(const Mathematics::Vector3& position) const noexcept;

    void RecomputeAll();

    std::size_t CountIlluminatedVoxels() const noexcept;
    std::size_t CountBlockLitVoxels() const noexcept;
    std::size_t CountSkyLitVoxels() const noexcept;

private:
    struct Coord
    {
        int X = 0;
        int Y = 0;
        int Z = 0;
    };

    struct RemovalNode
    {
        int X = 0;
        int Y = 0;
        int Z = 0;
        std::uint8_t OldLevel = 0;
    };

    std::size_t ToIndex(int x, int y, int z) const noexcept
    {
        return static_cast<std::size_t>(x + y * m_SizeX + z * m_SizeX * m_SizeY);
    }

    int TopOpaqueY(int x, int z) const noexcept;
    void RebuildHeightMap();
    void PropagateChannel(int channel, std::vector<Coord>& queue);
    void RemoveAndReseedChannel(int channel, int startX, int startY, int startZ, std::uint8_t oldLevel);
    void RecomputeSkyLight();

    int m_SizeX = kChunkSize;
    int m_SizeY = kChunkSize;
    int m_SizeZ = kChunkSize;
    std::vector<std::uint8_t> m_Opaque;
    std::vector<LightColor> m_Emitters;
    std::vector<LightSample> m_Light;
    std::vector<int> m_TopOpaqueY;
};

} // namespace GameEngine::VoxelWorld
