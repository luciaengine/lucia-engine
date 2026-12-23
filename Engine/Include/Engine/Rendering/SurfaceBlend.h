#pragma once

#include "Components/Rendering/SurfaceBlend.h"
#include "Types/Types.h"

#include <array>
#include <cstdint>
#include <filesystem>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Bit-packing constants for the R32_UINT View.SurfaceBlendId attachment.
/// Mirrored in Shaders/Includes/surface_blend_common.glsl.
inline constexpr uint32_t kSurfaceBlendIdMask = 0xFFFFu;
inline constexpr uint32_t kSurfaceBlendPresetShift = 16u;
inline constexpr uint32_t kSurfaceBlendPresetMask = 0x7u;
inline constexpr uint32_t kSurfaceBlendGroupShift = 19u;
inline constexpr uint32_t kSurfaceBlendGroupMask = 0xFFu;
inline constexpr uint32_t kSurfaceBlendCustomRadiusShift = 27u;
inline constexpr uint32_t kSurfaceBlendCustomRadiusMask = 0x1Fu;

inline constexpr float kSurfaceBlendCustomRadiusMinMeters = 0.02f;
inline constexpr float kSurfaceBlendCustomRadiusMaxMeters = 4.0f;

/// Runtime configuration for screen-space arbitrary mesh-to-mesh and mesh-to-terrain blending.
struct SurfaceBlendSettings
{
    bool Enabled = true;
    float BlendStrength = 1.0f;

    /// Project-wide opt-in to blend all opaque meshes without per-entity SurfaceBlend components.
    bool BlendAllMeshesByDefault = false;
    Components::SurfaceBlendPreset DefaultPreset = Components::SurfaceBlendPreset::Medium;
    uint8_t DefaultGroupMask = Components::SurfaceBlend::kDefaultGroupMask;

    /// Auto-Blend Placed Assets on Terrain (enabled by default).
    bool AutoBlendPlacedAssetsOnTerrain = true;
    bool AutoBlendTerrain = true;
    bool AutoBlendTreesAndFoliage = true;
    bool AutoBlendRocksAndStaticProps = true;
    bool ExcludeCharactersAndDynamicActors = true;
    Components::SurfaceBlendPreset AutoTerrainPreset = Components::SurfaceBlendPreset::Large;
    Components::SurfaceBlendPreset AutoLargeAssetPreset = Components::SurfaceBlendPreset::Medium;
    Components::SurfaceBlendPreset AutoSmallPropPreset = Components::SurfaceBlendPreset::Small;
    float AutoLargeAssetThresholdMeters = 0.75f;

    /// World-space blend radius (meters) indexed by preset [None, Small, Medium, Large, ExtraLarge].
    std::array<float, 5> PresetRadiusMeters{0.0f, 0.12f, 0.28f, 0.55f, 1.00f};

    /// Falloff softness [0, 1] indexed by preset [None, Small, Medium, Large, ExtraLarge].
    std::array<float, 5> PresetSoftness{0.0f, 0.45f, 0.55f, 0.65f, 0.75f};

    /// Organic seam breakup and blending mode controls.
    float NoiseAmplitude = 0.35f;
    float NoiseScale = 4.0f;
    bool UseWorldSpaceNoise = true;
    bool DitheredBlend = false;

    /// Hardware quality tier and diagnostic visualization controls.
    Components::SurfaceBlendQuality Quality = Components::SurfaceBlendQuality::Medium;
    Components::SurfaceBlendDebugMode DebugMode = Components::SurfaceBlendDebugMode::Off;
    float SplitPosition = 0.5f;

    /// True when the pass can visibly modify scene pixels or emit a diagnostic view.
    bool IsEffectivelyActive() const
    {
        return Enabled && (BlendStrength > 1e-4f || DebugMode != Components::SurfaceBlendDebugMode::Off);
    }
};

/// Per-quality-tier kernel tuning derived from SurfaceBlendQuality.
struct SurfaceBlendQualityProfile
{
    uint32_t SampleCount = 16u;
    float MaxScreenRadiusPx = 32.0f;
    bool MidpointAntiHalo = true;
    uint32_t NoiseOctaves = 1u;
    float BilateralNormalWeight = 0.25f;
};

/// Returns the sample budget, search radius cap, and filtering knobs for a quality tier.
SurfaceBlendQualityProfile ResolveSurfaceBlendQualityProfile(Components::SurfaceBlendQuality quality);

/// Quantizes a positive custom world-space radius (meters) into 5 bits [1..31]; <= 0 returns 0.
uint8_t EncodeSurfaceBlendCustomRadius(float radiusMeters);

/// Decodes a 5-bit quantized custom radius (0 returns 0.0, meaning use preset radius).
float DecodeSurfaceBlendCustomRadius(uint8_t quantized);

/// Derives a deterministic non-zero 16-bit SurfaceId in [1..65535] from an entity or draw key.
uint16_t DeterministicSurfaceBlendId(uint64_t seed);

/// Packs SurfaceId, preset, effective group mask, and optional custom radius into one R32_UINT word.
uint32_t PackSurfaceBlendId(uint16_t surfaceId, Components::SurfaceBlendPreset preset,
                            uint8_t effectiveGroupMask, float customRadiusMeters = 0.0f);

/// Unpacks fields from a packed R32_UINT SurfaceBlendId word.
uint16_t UnpackSurfaceBlendId(uint32_t packed);
Components::SurfaceBlendPreset UnpackSurfaceBlendPreset(uint32_t packed);
uint8_t UnpackSurfaceBlendGroupMask(uint32_t packed);
float UnpackSurfaceBlendCustomRadius(uint32_t packed);

/// Resolves the effective blend group mask for a component (`BlendGroupMask & ~ExcludeGroupMask`).
uint8_t EffectiveSurfaceBlendGroupMask(const Components::SurfaceBlend& component);

/// True when two surfaces belong to compatible blend groups and neither has Preset::None.
bool CanSurfaceBlendPairInteract(uint32_t packedA, uint32_t packedB);

/// Resolves the world-space blend radius (meters) for one packed surface pixel.
float ResolveSurfaceBlendRadiusMeters(uint32_t packed, const SurfaceBlendSettings& settings);

/// Resolves the falloff softness [0, 1] for one packed surface pixel.
float ResolveSurfaceBlendSoftness(uint32_t packed, const SurfaceBlendSettings& settings);

/// Symmetric overlap precedence rule: when two surfaces with different blend sizes intersect,
/// the smaller blend radius wins symmetrically on both sides of the seam.
float ResolvePairBlendRadiusMeters(uint32_t packedA, uint32_t packedB, const SurfaceBlendSettings& settings);

/// Returns the effective preset for an entity without an explicit SurfaceBlend component under
/// Auto-Blend Placed Assets on Terrain or BlendAllMeshesByDefault.
struct AutoBlendEntityHints
{
    bool IsTerrain = false;
    bool IsTreeOrFoliage = false;
    bool IsSkinnedOrCharacter = false;
    bool IsDynamicActor = false;
    float WorldBoundingRadiusMeters = 0.0f;
};

struct ResolvedEntitySurfaceBlend
{
    Components::SurfaceBlendPreset Preset = Components::SurfaceBlendPreset::None;
    uint8_t EffectiveGroupMask = 0u;
    float CustomRadiusMeters = 0.0f;
};

/// Resolves the final preset, group mask, and custom radius for an entity, applying explicit
/// SurfaceBlend overrides first, then Auto-Blend Placed Assets on Terrain, then BlendAllMeshesByDefault.
ResolvedEntitySurfaceBlend ResolveEntitySurfaceBlend(const Components::SurfaceBlend* explicitComponent,
                                                     const AutoBlendEntityHints& hints,
                                                     const SurfaceBlendSettings& settings,
                                                     bool worldHasTerrain);

/// Project-level persistence for SurfaceBlendSettings under `.Editor/ProjectSettings.json` ("rendering.surfaceBlend").
struct SurfaceBlendProjectSettings
{
    SurfaceBlendSettings Settings{};

    static SurfaceBlendProjectSettings ReadFrom(const nlohmann::json& rendering);
    void WriteTo(nlohmann::json& rendering) const;
    static SurfaceBlendProjectSettings Load(const std::filesystem::path& workspaceRoot);
    /// Returns a copy with editor-only diagnostic views (DebugMode, SplitPosition) reset to Off
    /// so diagnostic heatmaps or split overlays never leak into saved settings or shipped builds.
    SurfaceBlendProjectSettings SanitizedForShipping() const;
    void ApplyTo(RenderServices& services) const;
    /// Applies sanitized settings to a standalone Player/runtime RenderServices (forces DebugMode=Off).
    void ApplyToRuntime(RenderServices& services) const;
};

} // namespace GameEngine::Engine::Renderer
