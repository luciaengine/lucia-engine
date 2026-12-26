#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Color.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SpecialtyShowcase
{

// 1. /black-hole-lensing: Schwarzschild null-geodesic ray deflection & accretion disk blackbody color.
struct BlackHoleLensingParams
{
    float SchwarzschildRadius = 1.0f;
    float ImpactParameter = 3.2f;
    float DiskInnerRadius = 3.0f;
    float DiskOuterRadius = 12.0f;
    float InnerDiskTemperatureKelvin = 9500.0f;
    float ObserverBetaDotDir = 0.25f; // relativistic beaming projection [-0.9, 0.9]
    int IntegrationSteps = 256;
};

struct BlackHoleLensingResult
{
    bool Captured = false;
    bool HitDisk = false;
    float DeflectionRadians = 0.0f;
    float ClosestApproachRadius = 0.0f;
    float DiskHitRadius = 0.0f;
    float DiskTemperatureKelvin = 0.0f;
    float DopplerFactor = 1.0f;
    ColorLinear DiskColor;
};

ColorLinear EvaluateBlackbodyLinearRgb(float temperatureKelvin);
BlackHoleLensingResult EvaluateBlackHoleLensing(const BlackHoleLensingParams& params);

// 2. /procedural-nebula-skies: Layered fBM volumetric emission nebula + starfield radiance.
struct NebulaSkyParams
{
    Mathematics::Vector3 RayDirection{0.35f, 0.45f, 0.82f};
    std::uint32_t Seed = 1337u;
    int Octaves = 4;
    int VolumeSteps = 16;
    float DensityScale = 1.4f;
    float StarDensity = 0.85f;
};

struct NebulaSkyResult
{
    ColorLinear Radiance;
    float IntegratedDensity = 0.0f;
    float Transmittance = 1.0f;
    float StarContribution = 0.0f;
};

NebulaSkyResult EvaluateNebulaSky(const NebulaSkyParams& params);

// 3. /iridescent-gemstone-shading: Snell refraction, Cauchy RGB dispersion, thin-film Fresnel interference.
struct GemstoneShadingParams
{
    Mathematics::Vector3 IncidentDirection{0.4f, -0.9165f, 0.0f};
    Mathematics::Vector3 SurfaceNormal{0.0f, 1.0f, 0.0f};
    float BaseIor = 1.62f;
    float DispersionB = 0.018f;      // Cauchy coefficient (um^2)
    float FilmThicknessNm = 420.0f;
    float FilmIor = 1.38f;
};

struct GemstoneShadingResult
{
    Mathematics::Vector3 RefractedRed;
    Mathematics::Vector3 RefractedGreen;
    Mathematics::Vector3 RefractedBlue;
    float IorRed = 1.0f;
    float IorGreen = 1.0f;
    float IorBlue = 1.0f;
    bool TotalInternalReflection = false;
    ColorLinear ThinFilmReflectance;
    float DispersionSpreadDegrees = 0.0f;
};

GemstoneShadingResult EvaluateGemstoneShading(const GemstoneShadingParams& params);

// 4. /procedural-feather-rendering: Barb/rachis directional anisotropic glint & barbule alpha profile.
struct FeatherShadingParams
{
    float U = 0.35f;                 // normalized position across vane [0, 1] (0.5 = rachis)
    float V = 0.55f;                 // normalized position along shaft [0, 1]
    Mathematics::Vector3 LightDir{0.4f, 0.7f, 0.59f};
    Mathematics::Vector3 ViewDir{0.1f, 0.5f, 0.86f};
    float BarbFrequency = 28.0f;
    float IridescenceStrength = 0.6f;
    float RoughnessPrimary = 0.22f;
    float RoughnessSecondary = 0.42f;
};

struct FeatherShadingResult
{
    ColorLinear Radiance;
    float Alpha = 1.0f;
    float PrimaryGlint = 0.0f;
    float SecondaryGlint = 0.0f;
    float RachisMask = 0.0f;
};

FeatherShadingResult EvaluateFeatherShading(const FeatherShadingParams& params);

// 5. /analytic-sphere-soft-shadows: Solid-angle sphere-occluder soft shadow visibility factor.
struct SphereSoftShadowParams
{
    Mathematics::Vector3 ShadingPoint{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 LightCenter{0.0f, 10.0f, 0.0f};
    float LightRadius = 1.5f;
    Mathematics::Vector3 OccluderCenter{0.4f, 5.0f, 0.0f};
    float OccluderRadius = 0.9f;
};

struct SphereSoftShadowResult
{
    float Visibility = 1.0f;         // [0, 1]
    float OccludedFraction = 0.0f;   // [0, 1]
    float LightSolidAngle = 0.0f;
    float OccluderSolidAngle = 0.0f;
    float OverlapSolidAngle = 0.0f;
};

SphereSoftShadowResult EvaluateSphereSoftShadow(const SphereSoftShadowParams& params);

// 6. /spectral-light-transport: Hero-wavelength sampling transmittance & CIE XYZ integration.
struct SpectralTransportParams
{
    float HeroWavelengthNm = 530.0f;
    float PathDistance = 4.0f;
    float ScatteringScale = 0.18f;
    float AbsorptionScale = 0.06f;
    float AsymmetryG = 0.35f;
    float CosTheta = 0.7f;
};

struct SpectralTransportResult
{
    float WavelengthsNm[4]{};
    float Transmittances[4]{};
    Mathematics::Vector3 CieXyz;
    ColorLinear LinearRgb;
    float MeanTransmittance = 1.0f;
};

Mathematics::Vector3 EvaluateCie1931Xyz(float wavelengthNm);
ColorLinear CieXyzToLinearSrgb(const Mathematics::Vector3& xyz);
SpectralTransportResult EvaluateSpectralTransport(const SpectralTransportParams& params);

// 7. /spectral-sky-color-conversion: Rayleigh/Mie spectral radiance to linear sRGB via CIE matching.
struct SpectralSkyParams
{
    Mathematics::Vector3 ViewDirection{0.0f, 0.55f, 0.835f};
    Mathematics::Vector3 SunDirection{0.0f, 0.32f, 0.947f};
    float RayleighStrength = 1.0f;
    float MieStrength = 0.15f;
    float MieG = 0.76f;
    int WavelengthSamples = 17;
};

struct SpectralSkyResult
{
    ColorLinear LinearRgb;
    Mathematics::Vector3 CieXyz;
    float ChromaticityX = 0.3127f;
    float ChromaticityY = 0.3290f;
    float RelativeLuminance = 0.0f;
};

SpectralSkyResult EvaluateSpectralSky(const SpectralSkyParams& params);

// 8. /caustic-photon-mapping: Refractive ray caustic splat accumulation & density normalization.
struct CausticPhotonParams
{
    int GridResolution = 32;
    int PhotonGridSide = 24;
    float RefractiveIndex = 1.333f;
    float WaterDepth = 1.8f;
    float WaveAmplitude = 0.18f;
    float WaveFrequency = 2.0f;
    float PhaseRadians = 0.4f;
};

struct CausticPhotonResult
{
    std::vector<float> Irradiance;
    int GridResolution = 0;
    float MeanIrradiance = 0.0f;
    float PeakIrradiance = 0.0f;
    float TotalEnergy = 0.0f;
    float ContrastRatio = 1.0f;
    int DepositedPhotons = 0;
};

CausticPhotonResult EvaluateCausticPhotonMap(const CausticPhotonParams& params);

// 9. /baked-palette-ramp-lighting: N·L + shadow quantized palette ramp lookup with ordered dithering.
struct PaletteRampParams
{
    Mathematics::Vector3 Normal{0.0f, 0.7f, 0.714f};
    Mathematics::Vector3 LightDir{0.5f, 0.8f, 0.33f};
    float ShadowAttenuation = 1.0f;
    float DitherStrength = 0.15f;
    int PixelX = 1;
    int PixelY = 2;
    std::vector<ColorLinear> RampPalette;
};

struct PaletteRampResult
{
    ColorLinear Color;
    int SelectedBand = 0;
    float RawTone = 0.0f;
    float DitheredTone = 0.0f;
};

PaletteRampResult EvaluatePaletteRampLighting(const PaletteRampParams& params);

// 10. /room-daylight-estimation: Solid-angle window sky-factor irradiance estimator.
struct RoomDaylightParams
{
    float WindowWidth = 2.2f;
    float WindowHeight = 1.6f;
    float WindowSillHeight = 0.9f;
    float PointDistanceFromWall = 2.4f;
    float PointLateralOffset = 0.0f;
    float PointWorkplaneHeight = 0.75f;
    float OutdoorSkyIrradianceLux = 10000.0f;
    int SamplesX = 12;
    int SamplesY = 10;
};

struct RoomDaylightResult
{
    float SkySolidAngleSr = 0.0f;
    float SkyFactorPercent = 0.0f;
    float DaylightFactorPercent = 0.0f;
    float InteriorIrradianceLux = 0.0f;
};

RoomDaylightResult EvaluateRoomDaylight(const RoomDaylightParams& params);

} // namespace GameEngine::SpecialtyShowcase
