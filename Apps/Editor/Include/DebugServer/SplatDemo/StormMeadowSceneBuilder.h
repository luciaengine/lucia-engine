#pragma once

#include "ECS/Entity.h"
#include "Types/Types.h"

#include <string_view>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Editor
{

struct StormMeadowConfig
{
    uint32 SplatCount = 3000000u;
    uint32 Seed = 1337u;
    float32 WindStrength = 1.0f;
    float32 AnimationSpeed = 1.0f;
    float32 AtmosphericFogStrength = 1.0f;
    float32 SunRimStrength = 1.0f;
    float32 DuneHeightScale = 1.0f;
    float32 DustIntensity = 1.0f;
};

struct StormMeadowSpawnResult
{
    ECS::EntityHandle RootEntity{};
    ECS::EntityHandle SplatsEntity{};
    ECS::EntityHandle OceanEntity{};
    ECS::EntityHandle SunEntity{};
    ECS::EntityHandle SkyEntity{};
    ECS::EntityHandle AtmosphereEntity{};
    ECS::EntityHandle WindEntity{};
    uint32 SplatCount = 0u;
};

inline constexpr std::string_view kStormMeadowRootName = "StormMeadow";
inline constexpr std::string_view kStormMeadowSplatsName = "StormMeadow_Splats";
inline constexpr std::string_view kStormMeadowGeneratorShader = "Shaders/splat_gen_storm_meadow.shaderpkg";
inline constexpr std::string_view kStormMeadowModifierShader = "Shaders/splat_mod_storm_meadow.shaderpkg";

/// Removes any previously spawned Storm Meadow entities from the world.
bool ClearStormMeadowScene(ECS::World& world);

/// Spawns the hybrid Storm Meadow coastal scene: 3M procedural GPU splats (dunes, grass, dust, seeds)
/// composed over Lucia's native Ocean, SkyEnvironment, VolumetricClouds, HeightFog, and WindVolume.
StormMeadowSpawnResult SpawnStormMeadowScene(ECS::World& world, const StormMeadowConfig& config = {});

/// Updates live Storm Meadow parameters (wind strength, speed, fog, sun rim, dune scale, dust, splat count).
bool UpdateStormMeadowParams(ECS::World& world, const StormMeadowConfig& config);

/// Finds the active StormMeadow_Splats entity if present.
ECS::EntityHandle FindStormMeadowSplatsEntity(ECS::World& world);

} // namespace GameEngine::Editor
