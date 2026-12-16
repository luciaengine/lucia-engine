#pragma once

#include "ProceduralMaterial/MaterialGraphTypes.h"

#include <span>
#include <string>
#include <string_view>

namespace GameEngine::ProceduralMaterial
{

/// Built-in seamless PBR procedural material presets ready for graph authoring or direct `.vmat` bake.
enum class ProceduralMaterialPreset : uint8
{
    BrickWall = 0,
    Cobblestone,
    BrushedMetal,
    WoodPlanks,
    MossyStone,
};

struct ProceduralMaterialPresetInfo
{
    ProceduralMaterialPreset Preset = ProceduralMaterialPreset::BrickWall;
    std::string_view Key;
    std::string_view DisplayName;
    std::string_view Description;
};

/// Returns all built-in procedural material presets in canonical UI order.
std::span<const ProceduralMaterialPresetInfo> ListProceduralMaterialPresets();

/// Parses either preset key (`"brick_wall"`) or display name (`"Brick Wall"`), case-insensitively.
bool TryParseProceduralMaterialPreset(std::string_view keyOrName,
                                      ProceduralMaterialPreset& outPreset);

/// Builds a seamless tileable `MaterialGraphDocument` for the requested preset.
MaterialGraphDocument BuildProceduralMaterialPreset(ProceduralMaterialPreset preset,
                                                    uint32 size = 1024u, uint32 seed = 1u);

/// Serializes a `MaterialGraphDocument` to JSON compatible with `ParseMaterialGraphJson`.
std::string SerializeMaterialGraphJson(const MaterialGraphDocument& doc);

} // namespace GameEngine::ProceduralMaterial
