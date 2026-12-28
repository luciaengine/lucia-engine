#pragma once

#include "ProcgenWorlds.h"
#include "ProcgenWorldsSceneBuilder.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural world/planet spawner component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct ProcgenWorld
{
    uint8_t Mode = static_cast<uint8_t>(ProcgenWorlds::WorldSpawnKind::WorldMapTerrain);
    bool SolveSeaLevelForOceanFraction = true;
    bool CastsShadows = true;
    uint8_t Padding0 = 0u;

    uint32_t Seed = 1337u;
    uint32_t Width = 64u;
    uint32_t Height = 40u;
    int32_t Octaves = 5;
    float NoiseFrequency = 2.4f;
    float RadialFalloff = 0.72f;
    float SeaLevel = 0.44f;
    float MoistureFrequency = 2.8f;

    float WorldSizeMeters = 120.0f;
    float ElevationScaleMeters = 24.0f;

    int32_t PlanetSubdivisions = 3;
    float PlanetRadiusMeters = 20.0f;
    float PlanetReliefMeters = 2.5f;
    float PolarIceLatitude = 0.78f;
    float TargetOceanFraction = 0.65f;

    uint32_t Revision = 1u;

    bool operator==(const ProcgenWorld&) const = default;
};

static_assert(std::is_trivially_copyable_v<ProcgenWorld>,
              "ProcgenWorld must remain trivially copyable.");
static_assert(sizeof(ProcgenWorld) <= 256u,
              "ProcgenWorld must stay compact (<= 256 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::ProcgenWorlds
{

inline WorldMapParams ToWorldMapParams(const Components::ProcgenWorld& comp)
{
    WorldMapParams p{};
    p.Seed = comp.Seed;
    p.Width = comp.Width;
    p.Height = comp.Height;
    p.Octaves = comp.Octaves;
    p.NoiseFrequency = comp.NoiseFrequency;
    p.RadialFalloff = comp.RadialFalloff;
    p.SeaLevel = comp.SeaLevel;
    p.MoistureFrequency = comp.MoistureFrequency;
    p.Sanitize();
    return p;
}

inline PlanetParams ToPlanetParams(const Components::ProcgenWorld& comp)
{
    PlanetParams p{};
    p.Seed = comp.Seed;
    p.Subdivisions = comp.PlanetSubdivisions;
    p.Octaves = comp.Octaves;
    p.NoiseFrequency = comp.NoiseFrequency;
    p.SeaLevel = comp.SeaLevel;
    p.PolarIceLatitude = comp.PolarIceLatitude;
    p.SolveSeaLevelForOceanFraction = comp.SolveSeaLevelForOceanFraction;
    p.TargetOceanFraction = comp.TargetOceanFraction;
    p.Sanitize();
    return p;
}

inline Components::ProcgenWorld MakeWorldComponent(const ProcgenWorldsSettings& settings,
                                                   WorldSpawnKind kind,
                                                   const WorldSceneOverrides& overrides)
{
    ProcgenWorldsSettings clean = settings;
    clean.Sanitize();
    WorldSceneOverrides cleanOv = overrides;
    cleanOv.Sanitize();

    Components::ProcgenWorld comp{};
    comp.Mode = static_cast<uint8_t>(kind);
    comp.SolveSeaLevelForOceanFraction = clean.Planet.SolveSeaLevelForOceanFraction;
    comp.CastsShadows = true;
    comp.Seed = (kind == WorldSpawnKind::SphericalPlanet) ? clean.Planet.Seed : clean.WorldMap.Seed;
    comp.Width = clean.WorldMap.Width;
    comp.Height = clean.WorldMap.Height;
    comp.Octaves = (kind == WorldSpawnKind::SphericalPlanet) ? clean.Planet.Octaves : clean.WorldMap.Octaves;
    comp.NoiseFrequency = (kind == WorldSpawnKind::SphericalPlanet)
                              ? clean.Planet.NoiseFrequency
                              : clean.WorldMap.NoiseFrequency;
    comp.RadialFalloff = clean.WorldMap.RadialFalloff;
    comp.SeaLevel = (kind == WorldSpawnKind::SphericalPlanet) ? clean.Planet.SeaLevel : clean.WorldMap.SeaLevel;
    comp.MoistureFrequency = clean.WorldMap.MoistureFrequency;
    comp.WorldSizeMeters = cleanOv.WorldSizeMeters;
    comp.ElevationScaleMeters = cleanOv.ElevationScaleMeters;
    comp.PlanetSubdivisions = clean.Planet.Subdivisions;
    comp.PlanetRadiusMeters = cleanOv.PlanetRadiusMeters;
    comp.PlanetReliefMeters = cleanOv.PlanetReliefMeters;
    comp.PolarIceLatitude = clean.Planet.PolarIceLatitude;
    comp.TargetOceanFraction = clean.Planet.TargetOceanFraction;
    comp.Revision = 1u;
    return comp;
}

inline void SanitizeWorldComponent(Components::ProcgenWorld& comp)
{
    if (comp.Mode > static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet))
        comp.Mode = static_cast<uint8_t>(WorldSpawnKind::WorldMapTerrain);
    const WorldMapParams wm = ToWorldMapParams(comp);
    const PlanetParams pl = ToPlanetParams(comp);
    comp.Width = wm.Width;
    comp.Height = wm.Height;
    comp.Octaves = wm.Octaves;
    comp.NoiseFrequency = wm.NoiseFrequency;
    comp.RadialFalloff = wm.RadialFalloff;
    comp.SeaLevel = wm.SeaLevel;
    comp.MoistureFrequency = wm.MoistureFrequency;
    comp.PlanetSubdivisions = pl.Subdivisions;
    comp.PolarIceLatitude = pl.PolarIceLatitude;
    comp.TargetOceanFraction = pl.TargetOceanFraction;
    if (comp.WorldSizeMeters < 10.0f) comp.WorldSizeMeters = 10.0f;
    if (comp.WorldSizeMeters > 1000.0f) comp.WorldSizeMeters = 1000.0f;
    if (comp.ElevationScaleMeters < 1.0f) comp.ElevationScaleMeters = 1.0f;
    if (comp.ElevationScaleMeters > 200.0f) comp.ElevationScaleMeters = 200.0f;
    if (comp.PlanetRadiusMeters < 2.0f) comp.PlanetRadiusMeters = 2.0f;
    if (comp.PlanetRadiusMeters > 250.0f) comp.PlanetRadiusMeters = 250.0f;
    if (comp.PlanetReliefMeters < 0.0f) comp.PlanetReliefMeters = 0.0f;
    if (comp.PlanetReliefMeters > 40.0f) comp.PlanetReliefMeters = 40.0f;
}

} // namespace GameEngine::ProcgenWorlds
