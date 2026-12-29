#pragma once

#include "WateryJsTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::WateryJs
{

// Shared smoothstep ramp helper matching WateryJS.
float Ramp(float edge0, float edge1, float x);

// 4-wave Gerstner displacement and analytical normal stack (port of src/buoyancy.js).
WaveSample SampleWaveHeight(float x, float z, float time, const WaveSampleParams& params);

// Subtle FBM micro-displacement matching src/water-surface.js.
float SampleSurfaceFbm(float x, float z, int octaves = 3);

// Multi-point buoyancy hull step (port of src/buoyancy.js).
void StepBuoyancy(BuoyancyBody& body, float dt, float time, const WaveSampleParams& params);

// Finite-depth linear-wave dispersion solver (port of src/shoaling.js).
ShoalingResult SolveShoaling(float depth, float deepK);

// Unpolarised dielectric Fresnel reflectance (port of src/transit.js).
float WaterReflectance(float cosine, float n1 = 1.0f, float n2 = kWaterIndexOfRefraction);

// Snell refraction; returns false on total internal reflection (port of src/transit.js).
bool WaterRefract(const Mathematics::Vector3& incident,
                  const Mathematics::Vector3& normal,
                  float eta,
                  Mathematics::Vector3& outRefracted);

// Per-channel RGB extinction coefficient in 1/m (port of src/transit.js).
Mathematics::Vector3 WaterExtinction(float turbidity);

// Horizontal travel per meter of depth of the refracted sun ray (port of src/transit.js).
SunBendResult ComputeSunBend(const Mathematics::Vector3& sunDir,
                             const Mathematics::Vector3& normal);

// Newton solver for sun entry above a submerged receiver (port of src/transit.js).
SunEntryResult SolveSunEntry(float rx,
                             float ry,
                             float rz,
                             float level,
                             const std::function<SunBendResult(float, float)>& bendFn,
                             int iterations = 6,
                             float tolerance = 1e-5f,
                             float step = 0.004f);

// Regularized caustic focus gain from areal magnification determinant (port of src/transit.js).
float ComputeSunFocus(float det, float softness = 0.09f);

// Combined optical summary for a water column.
OpticalSample EvaluateWaterOptics(float incidentCosine,
                                  float depth,
                                  float turbidity,
                                  const Mathematics::Vector3& sunDir,
                                  const Mathematics::Vector3& normal = Mathematics::Vector3(0.0f, 1.0f, 0.0f));

// Lake optical depth and column light attenuation (port of src/column.js).
Mathematics::Vector3 ComputeWaterColumnLight(const Mathematics::Vector3& bed,
                                             const Mathematics::Vector3& body,
                                             const Mathematics::Vector3& particles,
                                             float path,
                                             float incoming,
                                             float drop);

// Signed irradiance caustic focus response (port of src/optics.js).
float ComputeWaterBedFocus(float irradA, float irradB, float columnDepth, float energy);

// Analytic 19.47-degree Kelvin V-wake (port of src/sota-water.js).
KelvinWakeSample SampleKelvinWake(float wx,
                                  float wz,
                                  float craftX,
                                  float craftZ,
                                  float vx,
                                  float vz,
                                  float hullWidth = 1.5f);

// Shoreline wetness in [0, 1] (port of src/impacts.js).
float ComputeShoreWetness(float worldY,
                          float waterLevel,
                          float waveHeight = 0.25f,
                          float bandHeight = 0.6f);

// Compact ring buffer of expanding impact ripples (port of src/impacts.js).
class ImpactRing
{
public:
    explicit ImpactRing(float decaySeconds = 3.5f);

    void AddImpact(float x, float z, float time, float strength = 1.0f);
    void AddWake(float x, float z, float speed, float time);
    void Clear();

    std::size_t Count() const { return m_Count; }
    float DecaySeconds() const { return m_DecaySeconds; }
    const std::array<float, kMaxImpacts * 4u>& Data() const { return m_Buffer; }

private:
    std::array<float, kMaxImpacts * 4u> m_Buffer{};
    std::size_t m_Cursor = 0u;
    std::size_t m_Count = 0u;
    float m_DecaySeconds = 3.5f;
};

// Priority-flood depression storage in meters (port of src/drainage.js).
std::vector<double> ComputeDepressionStorage(const std::vector<double>& elevations, std::size_t columns);

// Water depth on a sloped triangle whose wet corners share one outlet level (port of src/drainage.js).
double TriangleStorage(double a, double b, double c,
                       double ha, double hb, double hc,
                       double bx, double by, double bz);

// Retained film after surface absorption (port of src/drainage.js).
float FilledDepth(float depth, float wetness, bool sealed);

// Multi-body patch height lookup (port of src/bodies.js).
WaterBodyPatch MakeWaterBodyPatch(std::uint32_t id,
                                  float minX, float minZ, float maxX, float maxZ,
                                  float offset = 0.0f,
                                  float slopeX = 0.0f,
                                  float slopeZ = 0.0f,
                                  bool ellipse = false,
                                  float yaw = 0.0f,
                                  float flowX = 0.0f,
                                  float flowZ = 0.0f);
float PatchHeight(const WaterBodyPatch& patch, float x, float z, float level = 0.0f);
float BodyAt(const std::vector<WaterBodyPatch>& patches, float x, float z, float level = 0.0f);

// Rapids parcel froth relief (port of src/rapids.js).
float SampleRapidsParcel(float x, float z, float vx, float vz, float time, float calm);

// Seasonal ice thermal column balance (port of src/ice/thermal.js).
IceColumnState MakeIceColumn(float depth = 1.0f, float current = 0.0f);
void StepThermalColumn(IceColumnState& cell, const IceThermalWeather& weather, float days);
IceThermalWeather SampleWinterWeather(float day);

// Connected-edge ice fracture mechanics (port of src/ice/fracture.js).
IceEdgeState EvaluateIceEdgeResponse(float t,
                                     float force = 1.0f,
                                     float thickness = 0.016f,
                                     float heel = 0.72f,
                                     float toe = 1.19f,
                                     float detach = 3.08f);
IceFractureGraph BuildIceFractureGraph(std::uint32_t seed = 6138u);
IceShardPose EvaluateIceShardPose(const IceFracturePiece& piece, const IceEdgeState& state);

} // namespace GameEngine::WateryJs
