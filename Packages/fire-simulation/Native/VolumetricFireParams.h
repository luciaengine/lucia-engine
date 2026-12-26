#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"

#include <cstdint>

namespace GameEngine::FireSimulation
{

struct VolumetricFireParams
{
    Mathematics::Vector3 BoxHalfExtents{0.6f, 1.4f, 0.6f};
    Mathematics::Vector2 WindShear{0.25f, 0.0f};
    float NoiseScale = 2.6f;
    float WarpStrength = 0.55f;
    float RiseSpeed = 1.9f;
    float DensityScale = 2.4f;
    float AbsorptionCoeff = 1.15f;
    float EmissionIntensity = 3.2f;
    float MinKelvin = 900.0f;
    float MaxKelvin = 3800.0f;
    float CoreTaperPower = 1.65f;
    std::uint32_t RaySteps = 32u;
    float TimeSeconds = 0.0f;
    float Seed = 0.0f;
    float FlameIntensity = 1.0f;
};

struct VolumetricFireSample
{
    ColorLinear Color{0.0f, 0.0f, 0.0f, 0.0f};
    float Transmittance = 1.0f;
    float PeakTemperatureKelvin = 0.0f;
    bool HitBox = false;
};

// Physically motivated Planckian blackbody ramp returning finite non-negative linear RGB.
ColorLinear EvaluateBlackbodyColor(float kelvin);

// Deterministic smooth 3D FBM matching Shaders/volumetric_fire.frag.
float EvaluateFlameNoise3D(const Mathematics::Vector3& point);

// Intersects a ray in local flame space against a wind-sheared bounding box anchored at -BoxHalfExtents.y.
bool IntersectShearedBox(const Mathematics::Vector3& rayOrigin,
                         const Mathematics::Vector3& rayDir,
                         const VolumetricFireParams& params,
                         float& outTMin,
                         float& outTMax);

// Evaluates procedural noise-warped flame density and temperature at a local-space point.
void EvaluateFlamePoint(const Mathematics::Vector3& localPos,
                        const VolumetricFireParams& params,
                        float& outDensity,
                        float& outTemperatureKelvin);

// CPU reference ray integrator matching Shaders/volumetric_fire.frag Beer-Lambert accumulation.
VolumetricFireSample IntegrateVolumetricFireRay(const Mathematics::Vector3& rayOrigin,
                                                const Mathematics::Vector3& rayDir,
                                                const VolumetricFireParams& params);

} // namespace GameEngine::FireSimulation
