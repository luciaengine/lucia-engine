#pragma once

#include <cstdint>

namespace GameEngine::Rendering::Passes
{

/// Process-wide Variable Rate Shading mode (overridable via GE_VRS_MODE=adaptive|foveated).
enum class VrsMode : uint8_t
{
    Off = 0,
    Adaptive = 1,
    Foveated = 2,
};

VrsMode GetVrsMode();
void SetVrsMode(VrsMode mode);

float GetVrsFoveationRadius();
void SetVrsFoveationRadius(float radius);

/// Process-wide transparency rendering path (overridable via GE_OIT_MODE=avboit).
enum class TransparencyMode : uint8_t
{
    Sorted = 0,
    AdaptiveVoxelOit = 1,
};

TransparencyMode GetTransparencyMode();
void SetTransparencyMode(TransparencyMode mode);

/// Process-wide direct lighting path (overridable via GE_DIRECT_LIGHTING_MODE=restir).
enum class DirectLightingMode : uint8_t
{
    Clustered = 0,
    RestirDI = 1,
};

DirectLightingMode GetDirectLightingMode();
void SetDirectLightingMode(DirectLightingMode mode);

/// Process-wide global illumination path (overridable via GE_GI_MODE=wrc|gi1).
enum class GiMode : uint8_t
{
    DDGI = 0,
    WorldRadianceCache = 1,
};

GiMode GetGiMode();
void SetGiMode(GiMode mode);

/// Process-wide specular indirect lighting path (overridable via GE_SPECULAR_GI_MODE=restir).
enum class SpecularGiMode : uint8_t
{
    SSSR = 0,
    RestirSpecularGI = 1,
};

SpecularGiMode GetSpecularGiMode();
void SetSpecularGiMode(SpecularGiMode mode);

/// Process-wide spatiotemporal denoiser gate (overridable via GE_DENOISER_MODE=svgf).
enum class DenoiserMode : uint8_t
{
    Off = 0,
    SpatiotemporalSVGF = 1,
};

DenoiserMode GetDenoiserMode();
void SetDenoiserMode(DenoiserMode mode);

/// Process-wide MetalFX denoised temporal upscaling mode (overridable via GE_DENOISED_UPSCALE_MODE=auto|force).
enum class DenoisedUpscaleMode : uint8_t
{
    Off = 0,
    Auto = 1,
    Force = 2,
};

DenoisedUpscaleMode GetDenoisedUpscaleMode();
void SetDenoisedUpscaleMode(DenoisedUpscaleMode mode);

/// Process-wide optical frame interpolation mode (overridable via GE_FRAME_GEN_MODE=metalfx).
enum class FrameGenerationMode : uint8_t
{
    Off = 0,
    MetalFX = 1,
};

FrameGenerationMode GetFrameGenerationMode();
void SetFrameGenerationMode(FrameGenerationMode mode);

/// Process-wide ClusterLOD visibility-buffer execution mode (overridable via GE_CLUSTER_LOD_MODE=compute|mesh).
enum class ClusterLodMode : uint8_t
{
    Off = 0,
    Compute = 1,
    MeshShader = 2,
};

ClusterLodMode GetClusterLodMode();
void SetClusterLodMode(ClusterLodMode mode);

/// Process-wide viewport debug heatmap overlay (overridable via GE_NEXTGEN_DEBUG_VIEW=vrs|restir|gi|reactive|clusterlod).
enum class NextGenDebugView : uint8_t
{
    Off = 0,
    VrsRate = 1,
    RestirConfidence = 2,
    GiCacheCells = 3,
    ReactiveMask = 4,
    ClusterLodId = 5,
};

NextGenDebugView GetNextGenDebugView();
void SetNextGenDebugView(NextGenDebugView view);

/// Process-wide split-screen wipe position [0, 1] for NextGenDebugView overlays (GE_NEXTGEN_DEBUG_SPLIT).
float GetNextGenDebugSplitPosition();
void SetNextGenDebugSplitPosition(float splitPosition);

/// Optional ClusterLOD instance index to isolate in ClusterLodId overlay; UINT32_MAX shows all (GE_NEXTGEN_DEBUG_INSTANCE).
uint32_t GetNextGenDebugIsolatedInstance();
void SetNextGenDebugIsolatedInstance(uint32_t instanceIndex);

/// Process-wide unified froxel volumetric lighting mode (overridable via GE_VOLUMETRIC_FROXEL_MODE=unified).
enum class VolumetricFroxelLightingMode : uint8_t
{
    Off = 0,
    Unified = 1,
};

VolumetricFroxelLightingMode GetVolumetricFroxelLightingMode();
void SetVolumetricFroxelLightingMode(VolumetricFroxelLightingMode mode);

/// Process-wide Virtual Shadow Maps override (overridable via GE_VSM_MODE=auto|on|off).
enum class VirtualShadowsMode : uint8_t
{
    Auto = 0,
    On = 1,
    Off = 2,
};

VirtualShadowsMode GetVirtualShadowsMode();
void SetVirtualShadowsMode(VirtualShadowsMode mode);

/// True when any active next-gen pass requires the reconstructed world G-buffer slices.
bool IsAnyNextGenGBufferConsumerActive();

} // namespace GameEngine::Rendering::Passes
