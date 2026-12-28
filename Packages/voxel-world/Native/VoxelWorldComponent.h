#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class VoxelTerrainPreset : std::uint8_t
{
    Hills = 0,
    Caves = 1,
    Terrace = 2,
    Islands = 3,
};

struct VoxelWorldVolume
{
    std::int32_t Seed = 1337;
    std::int32_t Width = 32;
    std::int32_t Height = 24;
    std::int32_t Depth = 32;
    float VoxelScale = 0.5f;
    float SurfaceThreshold = 0.45f;
    VoxelTerrainPreset TerrainPreset = VoxelTerrainPreset::Hills;
    bool GreedyMeshing = true;
    bool GenerateCollider = false;
    std::uint8_t Reserved = 0;

    bool operator==(const VoxelWorldVolume&) const = default;
};

static_assert(std::is_trivially_copyable_v<VoxelWorldVolume>,
              "VoxelWorldVolume must remain trivially copyable for ECS and undo snapshots.");
static_assert(sizeof(VoxelWorldVolume) <= 256u,
              "VoxelWorldVolume must remain compact POD (<= 256 bytes).");

inline const char* VoxelTerrainPresetLabel(VoxelTerrainPreset preset) noexcept
{
    switch (preset)
    {
    case VoxelTerrainPreset::Hills:
        return "Hills";
    case VoxelTerrainPreset::Caves:
        return "Caves";
    case VoxelTerrainPreset::Terrace:
        return "Terrace";
    case VoxelTerrainPreset::Islands:
        return "Islands";
    }
    return "Hills";
}

inline void SanitizeVoxelWorldVolume(VoxelWorldVolume& volume) noexcept
{
    volume.Width = std::clamp(volume.Width, 16, 64);
    volume.Height = std::clamp(volume.Height, 16, 64);
    volume.Depth = std::clamp(volume.Depth, 16, 64);

    if (!std::isfinite(volume.VoxelScale))
        volume.VoxelScale = 0.5f;
    volume.VoxelScale = std::clamp(volume.VoxelScale, 0.1f, 4.0f);

    if (!std::isfinite(volume.SurfaceThreshold))
        volume.SurfaceThreshold = 0.45f;
    volume.SurfaceThreshold = std::clamp(volume.SurfaceThreshold, 0.05f, 0.95f);

    if (static_cast<std::uint8_t>(volume.TerrainPreset) >
        static_cast<std::uint8_t>(VoxelTerrainPreset::Islands))
    {
        volume.TerrainPreset = VoxelTerrainPreset::Hills;
    }

    volume.Reserved = 0u;
}

} // namespace GameEngine::Components

namespace GameEngine::VoxelWorld
{

inline constexpr const char* kVoxelWorldProviderId = "VoxelWorld";

} // namespace GameEngine::VoxelWorld
