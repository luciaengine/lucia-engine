#pragma once

#include <cstdint>

namespace GameEngine::Components
{
struct WaterRipplePool;
}

namespace GameEngine
{

enum class WaterRipplePreset : uint8_t
{
    Custom = 0,
    CourtyardPuddle,
    FountainBasin,
    PondShallow,
};

/// Applies a curated size, resolution, and wave preset to a WaterRipplePool.
void ApplyWaterRipplePreset(Components::WaterRipplePool& pool, WaterRipplePreset preset);

/// Registers Editor traits and custom inspectors for WaterRipplePool and WaterRippleSplasher.
void RegisterWaterRippleInspectors();

} // namespace GameEngine
