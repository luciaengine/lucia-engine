#pragma once

#include "Mathematics/Vector3Int.h"
#include "Types/Color.h"
#include "Types/Types.h"
#include "VoxelChunk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::VoxelWorld
{

inline constexpr std::size_t kVoxPaletteSize = 256;
inline constexpr std::uint32_t kMaxVoxDimension = 4096;

struct VoxVoxel
{
    Mathematics::Vector3Int Position{};
    std::uint8_t ColorIndex = 0;
};

struct VoxModel
{
    Mathematics::Vector3Int Size{};
    std::vector<VoxVoxel> Voxels;
    std::array<ColorSRGB, kVoxPaletteSize> Palette{};
    bool HasCustomPalette = false;
    std::uint32_t Version = 0;
    std::size_t SkippedChunkCount = 0;
};

struct VoxImportResult
{
    bool Success = false;
    VoxModel Model;
    std::string Error;
};

struct VoxChunkImportOptions
{
    std::vector<std::uint8_t> EmissivePaletteIndices;
    bool MapColorIndexToMaterial = true;
    bool ConvertZUpToYUp = false;
};

struct VoxChunkBuildResult
{
    FastHashMap<VoxelChunkCoord, VoxelChunk, VoxelChunkCoordHash> Chunks;
    std::vector<Mathematics::Vector3Int> EmissivePositions;
};

/// Returns the deterministic clean-room default 256-entry sRGB palette used when a .vox file omits RGBA.
std::array<ColorSRGB, kVoxPaletteSize> GetDefaultVoxPalette();

/// Parses a binary MagicaVoxel .vox stream with strict bounds and overflow checks.
VoxImportResult ImportVoxFromBytes(std::span<const std::uint8_t> bytes);

/// Reads and parses a binary MagicaVoxel .vox file from disk.
VoxImportResult ImportVoxFromFile(const std::filesystem::path& path);

/// Converts a parsed .vox model into chunk storage and records emissive voxel coordinates.
VoxChunkBuildResult BuildChunksFromVoxModel(const VoxModel& model,
                                            const VoxChunkImportOptions& options = {});

} // namespace GameEngine::VoxelWorld
