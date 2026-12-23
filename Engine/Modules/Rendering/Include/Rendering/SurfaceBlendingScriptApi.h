#pragma once

// The SurfaceBlend script API: controls screen-space arbitrary mesh-to-mesh and
// mesh-to-terrain blending settings, presets, Auto-Blend Placed Assets on Terrain,
// organic noise breakup, quality tier, and debug visualization at runtime from
// C++ or managed C# scripts.

#include "ECS/ECS.h"

#include <cstdint>
#include <string_view>

namespace GameEngine::ECS
{
class World;
} // namespace GameEngine::ECS

namespace GameEngine::Rendering::Script
{

/// Enables or disables screen-space surface blending globally.
// @ge-script @ge-engine-thread
void SetSurfaceBlendEnabled(bool enabled);

/// Returns true when screen-space surface blending is globally enabled.
// @ge-script @ge-engine-thread
bool IsSurfaceBlendEnabled();

/// Enables or disables Auto-Blend Placed Assets on Terrain globally.
// @ge-script @ge-engine-thread
void SetAutoBlendPlacedAssetsOnTerrain(bool enabled);

/// Returns true when Auto-Blend Placed Assets on Terrain is enabled.
// @ge-script @ge-engine-thread
bool IsAutoBlendPlacedAssetsOnTerrainEnabled();

/// Enables or disables blending all opaque meshes by default.
// @ge-script @ge-engine-thread
void SetBlendAllMeshesByDefault(bool enabled);

/// Sets the hardware quality tier (0=Low, 1=Medium, 2=High, 3=Ultra).
// @ge-script @ge-engine-thread
void SetSurfaceBlendQuality(int32_t quality);

/// Returns the active hardware quality tier (0=Low, 1=Medium, 2=High, 3=Ultra).
// @ge-script @ge-engine-thread
int32_t GetSurfaceBlendQuality();

/// Sets the debug visualization mode (0=Off, 1=PresetAndSeamMap, 2=SeamWeightHeatmap, 3=SplitCompare).
// @ge-script @ge-engine-thread
void SetSurfaceBlendDebugMode(int32_t debugMode);

/// Sets the split-screen comparison divider position in [0, 1].
// @ge-script @ge-engine-thread
void SetSurfaceBlendSplitPosition(float splitPosition);

/// Tunes the world-space blend radius (meters) and softness [0, 1] for one preset (1=Small..4=ExtraLarge).
// @ge-script @ge-engine-thread
void SetSurfaceBlendPresetParams(int32_t preset, float radiusMeters, float softness);

/// Configures organic seam noise breakup (amplitude [0, 1], scale cycles/m, world-space flag, dither toggle).
// @ge-script @ge-engine-thread
void SetSurfaceBlendNoiseParams(float amplitude, float scale, bool worldSpace, bool dithered);

/// Configures automatic terrain blending defaults (terrainPreset, largeAssetPreset, smallPropPreset, thresholdMeters).
// @ge-script @ge-engine-thread
void SetAutoBlendTerrainPresets(int32_t terrainPreset, int32_t largeAssetPreset, int32_t smallPropPreset,
                                float largeAssetThresholdMeters);

/// Assigns a SurfaceBlend preset (0=None..4=ExtraLarge) and optional custom radius (meters, 0=preset) to an entity.
// @ge-script @ge-context @ge-engine-thread
void AssignEntitySurfaceBlend(ECS::World& world, ECS::EntityHandle entity, int32_t preset, float customRadiusMeters,
                              uint32_t groupMask, uint32_t excludeMask);

/// Enables procedural blend-zone transition geometry on an entity (profile: 0=ConcaveFillet, 1=SoilMound, 2=RootCollar, 3=RubbleSkirt).
// @ge-script @ge-context @ge-engine-thread
void EnableEntityBlendBridge(ECS::World& world, ECS::EntityHandle entity, int32_t profile, float widthMeters,
                             float riseMeters, float filletCurve);

/// Disables procedural blend-zone transition geometry on an entity.
// @ge-script @ge-context @ge-engine-thread
void DisableEntityBlendBridge(ECS::World& world, ECS::EntityHandle entity);

/// Returns true when procedural blend-zone transition geometry is enabled on an entity.
// @ge-script @ge-context @ge-engine-thread
bool HasEntityBlendBridge(ECS::World& world, ECS::EntityHandle entity);

/// Configures angular and cross-sectional subdivision density on an entity's procedural blend bridge.
// @ge-script @ge-context @ge-engine-thread
void SetEntityBlendBridgeSubdivision(ECS::World& world, ECS::EntityHandle entity, int32_t radialSegments,
                                     int32_t profileRings);

/// Configures organic noise amplitude, frequency scale, and radial lobe count on an entity's procedural blend bridge.
// @ge-script @ge-context @ge-engine-thread
void SetEntityBlendBridgeNoise(ECS::World& world, ECS::EntityHandle entity, float noiseAmplitude, float noiseScale,
                               int32_t clumpLobes);

/// Requests an immediate non-destructive rebuild of all active procedural blend-zone bridges.
// @ge-script @ge-engine-thread
void RebuildBlendBridges();

/// Bakes and exports an entity's procedural blend-zone bridge geometry to a binary glTF 2.0 (.glb) file.
// @ge-script @ge-context @ge-engine-thread
bool BakeEntityBlendBridgeToGlb(ECS::World& world, ECS::EntityHandle entity, std::string_view outputPath);

} // namespace GameEngine::Rendering::Script
