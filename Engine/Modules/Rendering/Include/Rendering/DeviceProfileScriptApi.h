#pragma once

// The DeviceProfile script API: inspect the detected and active hardware capability tier, set or
// clear a manual tier override, select a performance preference, query active subsystem quality
// budgets, and apply the active profile. Every marked declaration generates into the C#
// DeviceProfile binding; a native script calls the same functions.

#include <cstdint>

namespace GameEngine::Settings::Script
{

/// Generic hardware capability tier matching Components::UpdateDeviceTier values 0..4.
// @ge-script
enum class DeviceTier : std::uint8_t
{
    Mobile = 0,
    HandheldLow = 1,
    Handheld = 2,
    CompactDesktop = 3,
    Desktop = 4,
};

/// Runtime tuning preference layered over the active device tier preset.
// @ge-script
enum class PerformancePreference : std::uint8_t
{
    Auto = 0,
    Performance = 1,
    Balanced = 2,
    Quality = 3,
};

/// Target shader complexity tier selected for the active device profile.
// @ge-script
enum class ShaderQualityTier : std::uint8_t
{
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3,
};

/// Preferred texture block-compression family selected for the active device profile.
// @ge-script
enum class TextureCompressionFamily : std::uint8_t
{
    Auto = 0,
    BCn = 1,
    ASTC = 2,
    Uncompressed = 3,
};

/// Active ray tracing and global illumination budget values for the current device profile.
// @ge-script
struct RayTracingBudgetSettings
{
    /// Master enable for ray-traced features on this profile.
    bool Enabled = false;
    /// Whether ray-traced directional shadows are permitted.
    bool ShadowsAllowed = false;
    /// Ray-traced shadow quality (0 = Performance, 1 = Quality).
    std::uint32_t ShadowQuality = 0u;
    /// Whether ray-traced ambient occlusion is permitted.
    bool AmbientOcclusionAllowed = false;
    /// Maximum ray-traced ambient occlusion samples per pixel.
    std::uint32_t AoSamplesPerPixel = 1u;
    /// Whether ray-traced or hybrid reflections are permitted.
    bool ReflectionsAllowed = false;
    /// Reflection path (0 = ScreenSpace, 1 = RayTraced, 2 = Hybrid).
    std::uint8_t ReflectionMode = 0u;
    /// Maximum ray-traced reflection samples per pixel.
    std::uint32_t ReflectionSamplesPerPixel = 1u;
    /// Whether path tracing is permitted on this profile.
    bool PathTracingAllowed = false;
    /// Maximum path-tracing bounce count.
    std::uint32_t PathTracingMaxBounces = 2u;
    /// Maximum path-tracing samples per pixel.
    std::uint32_t PathTracingSamplesPerPixel = 1u;
    /// Maximum path-tracing denoise iterations.
    std::uint32_t PathTracingMaxDenoisePasses = 2u;
    /// Rays traced per global illumination probe update.
    std::uint32_t GiRaysPerProbe = 64u;
    /// Global illumination probes updated per frame.
    std::uint32_t GiProbesUpdatedPerFrame = 128u;
    /// Maximum ray trace distance in meters.
    float MaxTraceDistanceMeters = 64.0f;
    /// Maximum acceleration structure bottom-level updates per frame.
    std::uint32_t MaxBlasUpdatesPerFrame = 8u;
};

/// Active volumetric fog quality values for the current device profile.
// @ge-script
struct VolumetricFogQualitySettings
{
    /// Whether volumetric fog is permitted.
    bool Enabled = true;
    /// Horizontal/vertical froxel cell size in pixels.
    std::uint32_t XyCellSizePixels = 8u;
    /// Number of depth slices in the froxel grid.
    std::uint32_t ZSliceCount = 128u;
    /// Scale factor applied to the authored fog max distance.
    float MaxDistanceScale = 1.0f;
    /// Whether temporal reprojection of fog froxels is permitted.
    bool TemporalEnabled = true;
    /// Whether spatial filtering of fog froxels is permitted.
    bool FilterEnabled = true;
    /// Froxel lighting mode (0 = Off, 1 = Unified).
    std::uint8_t FroxelLighting = 1u;
};

/// Active ocean quality values for the current device profile.
// @ge-script
struct OceanQualitySettings
{
    /// Ocean simulation quality (0 = Low, 1 = Medium, 2 = High).
    std::uint32_t Quality = 2u;
    /// Geometry downsample factor for ocean ring tiles.
    std::uint32_t GeometryDownSampleFactor = 1u;
    /// Whether planar ocean reflections are permitted.
    bool PlanarReflectionsAllowed = true;
    /// Whether underwater refraction is permitted.
    bool RefractionAllowed = true;
    /// Whether underwater caustics are permitted.
    bool UnderwaterCausticsAllowed = true;
};

/// Active grass quality values for the current device profile.
// @ge-script
struct GrassQualitySettings
{
    /// Scale factor applied to grass density.
    float DensityScale = 1.0f;
    /// Scale factor applied to grass draw distance.
    float DistanceScale = 1.0f;
    /// Whether grass blades cast shadows.
    bool CastShadows = true;
    /// Scale factor applied to wind sway distance.
    float SwayDistanceScale = 1.0f;
};

/// Active asset quality values for the current device profile.
// @ge-script
struct AssetQualitySettings
{
    /// Target shader complexity tier.
    ShaderQualityTier ShaderTier = ShaderQualityTier::High;
    /// Bias added to mesh LOD selection (higher values select coarser meshes).
    float MeshLodBias = 0.0f;
    /// Maximum texture extent in pixels for this profile.
    std::uint32_t MaxTextureSize = 4096u;
    /// Preferred texture compression family.
    TextureCompressionFamily CompressionFamily = TextureCompressionFamily::BCn;
};

/// Returns the auto-detected hardware capability tier for the current device.
// @ge-script
DeviceTier GetDetectedTier();

/// Returns the active device tier (manual override when set, otherwise detected tier).
// @ge-script
DeviceTier GetActiveTier();

/// True when a manual device tier override is currently active.
// @ge-script
bool HasManualTierOverride();

/// Forces the active device tier until ClearManualTierOverride is called.
// @ge-script
void SetManualTierOverride(DeviceTier tier);

/// Removes any manual device tier override so detection controls the active tier again.
// @ge-script
void ClearManualTierOverride();

/// Returns the active performance preference applied over the current tier preset.
// @ge-script
PerformancePreference GetPerformancePreference();

/// Sets the performance preference applied over the current tier preset.
// @ge-script
void SetPerformancePreference(PerformancePreference preference);

/// Returns the target frame rate in frames per second for the active device profile.
// @ge-script
float GetActiveTargetFps();

/// Returns the ray tracing budget values for the active device profile.
// @ge-script
RayTracingBudgetSettings GetActiveRayTracingBudget();

/// Returns the volumetric fog quality values for the active device profile.
// @ge-script
VolumetricFogQualitySettings GetActiveVolumetricFogSettings();

/// Returns the ocean quality values for the active device profile.
// @ge-script
OceanQualitySettings GetActiveOceanSettings();

/// Returns the grass quality values for the active device profile.
// @ge-script
GrassQualitySettings GetActiveGrassSettings();

/// Returns the asset quality values for the active device profile.
// @ge-script
AssetQualitySettings GetActiveAssetQuality();

/// Applies the active device profile to PlayerSettings, the primary ECS world, and RenderServices.
// @ge-script
void ApplyActiveProfile();

} // namespace GameEngine::Settings::Script
