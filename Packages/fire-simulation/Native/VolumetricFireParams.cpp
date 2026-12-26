#include "VolumetricFireParams.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GameEngine::FireSimulation
{
namespace
{

float ClampFinite(float value, float minValue, float maxValue)
{
    if (!std::isfinite(value))
        return minValue;
    return std::clamp(value, minValue, maxValue);
}

float SmoothStep(float edge0, float edge1, float x)
{
    if (edge0 == edge1)
        return 0.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float Hash31(int ix, int iy, int iz)
{
    std::uint32_t h = static_cast<std::uint32_t>(ix) * 374761393u +
                      static_cast<std::uint32_t>(iy) * 668265263u +
                      static_cast<std::uint32_t>(iz) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0x00ffffffu) / 16777216.0f;
}

float ValueNoise3(const Mathematics::Vector3& p)
{
    const float fx = std::floor(p.x);
    const float fy = std::floor(p.y);
    const float fz = std::floor(p.z);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const int iz = static_cast<int>(fz);

    const float tx = p.x - fx;
    const float ty = p.y - fy;
    const float tz = p.z - fz;
    const float ux = tx * tx * (3.0f - 2.0f * tx);
    const float uy = ty * ty * (3.0f - 2.0f * ty);
    const float uz = tz * tz * (3.0f - 2.0f * tz);

    const float n000 = Hash31(ix,     iy,     iz);
    const float n100 = Hash31(ix + 1, iy,     iz);
    const float n010 = Hash31(ix,     iy + 1, iz);
    const float n110 = Hash31(ix + 1, iy + 1, iz);
    const float n001 = Hash31(ix,     iy,     iz + 1);
    const float n101 = Hash31(ix + 1, iy,     iz + 1);
    const float n011 = Hash31(ix,     iy + 1, iz + 1);
    const float n111 = Hash31(ix + 1, iy + 1, iz + 1);

    const float nx00 = n000 + (n100 - n000) * ux;
    const float nx10 = n010 + (n110 - n010) * ux;
    const float nx01 = n001 + (n101 - n001) * ux;
    const float nx11 = n011 + (n111 - n011) * ux;
    const float nxy0 = nx00 + (nx10 - nx00) * uy;
    const float nxy1 = nx01 + (nx11 - nx01) * uy;
    return nxy0 + (nxy1 - nxy0) * uz;
}

float SrgbChannelToLinear(float c)
{
    const float v = std::clamp(c, 0.0f, 1.0f);
    if (v <= 0.04045f)
        return v / 12.92f;
    return std::pow((v + 0.055f) / 1.055f, 2.4f);
}

bool IntersectAxisSlab(float origin, float dir, float halfExtent, float& tMin, float& tMax)
{
    if (std::abs(dir) < 1.0e-6f)
        return origin >= -halfExtent && origin <= halfExtent;
    const float invDir = 1.0f / dir;
    float t0 = (-halfExtent - origin) * invDir;
    float t1 = (halfExtent - origin) * invDir;
    if (t0 > t1)
        std::swap(t0, t1);
    tMin = std::max(tMin, t0);
    tMax = std::min(tMax, t1);
    return tMin <= tMax;
}

} // namespace

ColorLinear EvaluateBlackbodyColor(float kelvin)
{
    const float clampedK = ClampFinite(kelvin, 500.0f, 12000.0f);
    const float temp = clampedK * 0.01f;

    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;

    if (temp <= 66.0f)
    {
        r = 1.0f;
        const float gVal = 99.4708025861f * std::log(std::max(temp, 1.0f)) - 161.1195681661f;
        g = gVal / 255.0f;
        if (temp <= 19.0f)
        {
            b = 0.0f;
        }
        else
        {
            const float bVal = 138.5177312231f * std::log(std::max(temp - 10.0f, 1.0f)) - 305.0447927307f;
            b = bVal / 255.0f;
        }
    }
    else
    {
        const float rVal = 329.698727446f * std::pow(temp - 60.0f, -0.1332047592f);
        const float gVal = 288.1221695283f * std::pow(temp - 60.0f, -0.0755148492f);
        r = rVal / 255.0f;
        g = gVal / 255.0f;
        b = 1.0f;
    }

    // Smooth dim ember roll-off below ~1300 K so cool tails fade naturally to deep red-black.
    const float dimFade = SmoothStep(550.0f, 1450.0f, clampedK);
    return ColorLinear(SrgbChannelToLinear(r) * dimFade,
                       SrgbChannelToLinear(g) * dimFade,
                       SrgbChannelToLinear(b) * dimFade,
                       1.0f);
}

float EvaluateFlameNoise3D(const Mathematics::Vector3& point)
{
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
        return 0.0f;

    float sum = 0.0f;
    float amplitude = 0.5f;
    float frequency = 1.0f;
    float norm = 0.0f;
    for (int octave = 0; octave < 3; ++octave)
    {
        sum += ValueNoise3(Mathematics::Vector3(point.x * frequency,
                                                point.y * frequency,
                                                point.z * frequency)) *
               amplitude;
        norm += amplitude;
        frequency *= 2.03f;
        amplitude *= 0.5f;
    }
    return norm > 0.0f ? (sum / norm) : 0.0f;
}

bool IntersectShearedBox(const Mathematics::Vector3& rayOrigin,
                         const Mathematics::Vector3& rayDir,
                         const VolumetricFireParams& params,
                         float& outTMin,
                         float& outTMax)
{
    outTMin = 0.0f;
    outTMax = 0.0f;

    const float hx = std::max(ClampFinite(params.BoxHalfExtents.x, 0.01f, 100.0f), 0.01f);
    const float hy = std::max(ClampFinite(params.BoxHalfExtents.y, 0.01f, 100.0f), 0.01f);
    const float hz = std::max(ClampFinite(params.BoxHalfExtents.z, 0.01f, 100.0f), 0.01f);
    const float invBoxHeight = 1.0f / (2.0f * hy);
    const float shearX = ClampFinite(params.WindShear.x, -4.0f, 4.0f);
    const float shearZ = ClampFinite(params.WindShear.y, -4.0f, 4.0f);

    // Transform the ray into un-sheared box space:
    //   x' = x - shearX * (y + hy) / (2 * hy)
    //   z' = z - shearZ * (y + hy) / (2 * hy)
    const float originU = (rayOrigin.y + hy) * invBoxHeight;
    const float dirU = rayDir.y * invBoxHeight;
    const Mathematics::Vector3 unshearedOrigin(rayOrigin.x - shearX * originU,
                                               rayOrigin.y,
                                               rayOrigin.z - shearZ * originU);
    const Mathematics::Vector3 unshearedDir(rayDir.x - shearX * dirU,
                                            rayDir.y,
                                            rayDir.z - shearZ * dirU);

    float tMin = -1.0e30f;
    float tMax = 1.0e30f;
    if (!IntersectAxisSlab(unshearedOrigin.x, unshearedDir.x, hx, tMin, tMax))
        return false;
    if (!IntersectAxisSlab(unshearedOrigin.y, unshearedDir.y, hy, tMin, tMax))
        return false;
    if (!IntersectAxisSlab(unshearedOrigin.z, unshearedDir.z, hz, tMin, tMax))
        return false;
    if (tMax <= 0.0f)
        return false;

    outTMin = std::max(tMin, 0.0f);
    outTMax = tMax;
    return outTMax > outTMin;
}

void EvaluateFlamePoint(const Mathematics::Vector3& localPos,
                        const VolumetricFireParams& params,
                        float& outDensity,
                        float& outTemperatureKelvin)
{
    outDensity = 0.0f;
    outTemperatureKelvin = 0.0f;

    const float hx = std::max(ClampFinite(params.BoxHalfExtents.x, 0.01f, 100.0f), 0.01f);
    const float hy = std::max(ClampFinite(params.BoxHalfExtents.y, 0.01f, 100.0f), 0.01f);
    const float hz = std::max(ClampFinite(params.BoxHalfExtents.z, 0.01f, 100.0f), 0.01f);
    const float intensity = ClampFinite(params.FlameIntensity, 0.0f, 4.0f);
    if (intensity <= 0.0f)
        return;

    const float u = (localPos.y + hy) / (2.0f * hy);
    if (u < 0.0f || u > 1.0f)
        return;

    const float shearX = ClampFinite(params.WindShear.x, -4.0f, 4.0f);
    const float shearZ = ClampFinite(params.WindShear.y, -4.0f, 4.0f);
    const float px = (localPos.x - shearX * u) / hx;
    const float pz = (localPos.z - shearZ * u) / hz;

    const float noiseScale = std::max(ClampFinite(params.NoiseScale, 0.05f, 32.0f), 0.05f);
    const float rise = ClampFinite(params.RiseSpeed, 0.0f, 20.0f) * ClampFinite(params.TimeSeconds, -1.0e5f, 1.0e5f);
    const float seedOffset = ClampFinite(params.Seed, -1.0e4f, 1.0e4f) * 13.7f;

    const Mathematics::Vector3 warpCoord(px * noiseScale + seedOffset,
                                         u * noiseScale * 1.4f - rise,
                                         pz * noiseScale - seedOffset * 0.5f);
    const float warpX = EvaluateFlameNoise3D(warpCoord) - 0.5f;
    const float warpZ = EvaluateFlameNoise3D(Mathematics::Vector3(warpCoord.x + 7.1f,
                                                                  warpCoord.y + 3.4f,
                                                                  warpCoord.z - 5.2f)) - 0.5f;

    const float warpAmount = ClampFinite(params.WarpStrength, 0.0f, 4.0f) * (0.25f + 0.95f * u);
    const float warpedX = px + warpX * warpAmount;
    const float warpedZ = pz + warpZ * warpAmount;
    const float radial = std::sqrt(warpedX * warpedX + warpedZ * warpedZ);

    const float taperPower = std::max(ClampFinite(params.CoreTaperPower, 0.25f, 6.0f), 0.25f);
    const float envelopeRadius = std::pow(std::max(1.0f - u, 0.0f), taperPower * 0.55f);
    const float baseFade = SmoothStep(0.0f, 0.08f, u);
    const float tipFade = 1.0f - SmoothStep(0.75f, 1.0f, u);
    const float shell = 1.0f - SmoothStep(envelopeRadius * 0.25f, std::max(envelopeRadius, 0.02f), radial);

    const float detailNoise = EvaluateFlameNoise3D(Mathematics::Vector3(warpedX * noiseScale * 1.6f,
                                                                        u * noiseScale * 2.2f - rise * 1.35f,
                                                                        warpedZ * noiseScale * 1.6f));
    const float eroded = std::max(0.0f, shell * (0.45f + 0.85f * detailNoise) - 0.14f * u);
    const float density = eroded * baseFade * tipFade *
                          ClampFinite(params.DensityScale, 0.0f, 32.0f) * intensity;

    if (density <= 0.0f)
        return;

    const float minK = ClampFinite(params.MinKelvin, 500.0f, 12000.0f);
    const float maxK = std::max(minK, ClampFinite(params.MaxKelvin, 500.0f, 12000.0f));
    const float heatFactor = std::clamp((1.0f - u * 0.65f) * (0.65f + 0.55f * shell) *
                                            (0.75f + 0.45f * detailNoise),
                                        0.0f,
                                        1.0f);

    outDensity = std::max(0.0f, density);
    outTemperatureKelvin = minK + (maxK - minK) * heatFactor;
}

VolumetricFireSample IntegrateVolumetricFireRay(const Mathematics::Vector3& rayOrigin,
                                                const Mathematics::Vector3& rayDir,
                                                const VolumetricFireParams& params)
{
    VolumetricFireSample result{};
    const float dirLen = rayDir.Length();
    if (!std::isfinite(dirLen) || dirLen < 1.0e-6f)
        return result;

    const Mathematics::Vector3 dir(rayDir.x / dirLen, rayDir.y / dirLen, rayDir.z / dirLen);
    float tMin = 0.0f;
    float tMax = 0.0f;
    if (!IntersectShearedBox(rayOrigin, dir, params, tMin, tMax))
        return result;

    result.HitBox = true;
    const std::uint32_t steps = std::clamp(params.RaySteps, 1u, 128u);
    const float stepSize = (tMax - tMin) / static_cast<float>(steps);
    const float absorption = std::max(ClampFinite(params.AbsorptionCoeff, 0.0f, 20.0f), 0.0f);
    const float emission = std::max(ClampFinite(params.EmissionIntensity, 0.0f, 50.0f), 0.0f);

    float transmittance = 1.0f;
    float accumR = 0.0f;
    float accumG = 0.0f;
    float accumB = 0.0f;
    float peakTemp = 0.0f;

    for (std::uint32_t i = 0u; i < steps; ++i)
    {
        if (transmittance < 0.005f)
            break;

        const float t = tMin + (static_cast<float>(i) + 0.5f) * stepSize;
        const Mathematics::Vector3 samplePos(rayOrigin.x + dir.x * t,
                                             rayOrigin.y + dir.y * t,
                                             rayOrigin.z + dir.z * t);

        float density = 0.0f;
        float temperatureK = 0.0f;
        EvaluateFlamePoint(samplePos, params, density, temperatureK);
        if (density <= 0.0f)
            continue;

        peakTemp = std::max(peakTemp, temperatureK);
        const ColorLinear blackbody = EvaluateBlackbodyColor(temperatureK);
        const float weight = transmittance * density * emission * stepSize;
        accumR += blackbody.r * weight;
        accumG += blackbody.g * weight;
        accumB += blackbody.b * weight;
        transmittance *= std::exp(-density * absorption * stepSize);
    }

    transmittance = std::clamp(transmittance, 0.0f, 1.0f);
    result.Transmittance = transmittance;
    result.PeakTemperatureKelvin = peakTemp;
    result.Color = ColorLinear(std::max(0.0f, accumR),
                               std::max(0.0f, accumG),
                               std::max(0.0f, accumB),
                               std::clamp(1.0f - transmittance, 0.0f, 1.0f));
    return result;
}

} // namespace GameEngine::FireSimulation
