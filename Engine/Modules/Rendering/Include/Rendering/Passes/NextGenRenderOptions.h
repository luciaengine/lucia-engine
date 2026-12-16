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

} // namespace GameEngine::Rendering::Passes
