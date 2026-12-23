#pragma once

#include "Components/Rendering/SurfaceAging.h"

#include <span>
#include <string_view>

namespace GameEngine::SurfaceAging
{

struct SurfaceAgingPresetInfo
{
    Components::SurfaceAgingPreset Preset = Components::SurfaceAgingPreset::Custom;
    std::string_view Key;
    std::string_view DisplayName;
    std::string_view Description;
};

/// Returns all built-in surface aging presets in canonical UI order.
std::span<const SurfaceAgingPresetInfo> ListSurfaceAgingPresets();

/// Parses preset key or display name case-insensitively.
bool TryParseSurfaceAgingPreset(std::string_view keyOrName, Components::SurfaceAgingPreset& outPreset);

/// Applies a curated preset to `config` while preserving `Enabled`, `Seed`, and `DebugView`.
void ApplySurfaceAgingPreset(Components::SurfaceAging& config, Components::SurfaceAgingPreset preset);

/// Returns a human-readable display name for a debug view mode.
std::string_view DebugViewDisplayName(Components::SurfaceAgingDebugView view);

/// Returns the bundled Lucia moss model asset path relative to Assets/ for the requested species.
std::string_view MossSpeciesModelRelativePath(Components::SurfaceMossSpecies species, uint32 variantIndex = 0u);

/// Returns the bundled Lucia moss brush texture path relative to Assets/ for the requested species.
std::string_view MossSpeciesTextureRelativePath(Components::SurfaceMossSpecies species);

} // namespace GameEngine::SurfaceAging
