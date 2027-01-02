#include "WateryJsSimulation.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <string>
#include <utility>

namespace GameEngine::WateryJs
{
namespace
{

constexpr float kTwoPi = 6.28318530718f;
constexpr float kPi = 3.14159265359f;
constexpr float kSteepestSunBend = 0.38f;
constexpr float kIceLatentHeat = 917.0f * 334000.0f;
constexpr float kWaterHeatCapacity = 4186000.0f;
constexpr float kSnowLatentHeat = 280.0f * 334000.0f;

float Fract(float x)
{
    return x - std::floor(x);
}

float Hash21(float x, float y)
{
    float px = Fract(x * 123.34f);
    float py = Fract(y * 456.21f);
    const float d = px * (px + 45.32f) + py * (py + 45.32f);
    px += d;
    py += d;
    return Fract(px * py);
}

float ValueNoise(float x, float y)
{
    const float ix = std::floor(x);
    const float iy = std::floor(y);
    const float fx = x - ix;
    const float fy = y - iy;
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float a = Hash21(ix, iy);
    const float b = Hash21(ix + 1.0f, iy);
    const float c = Hash21(ix, iy + 1.0f);
    const float d = Hash21(ix + 1.0f, iy + 1.0f);
    const float ab = a + (b - a) * ux;
    const float cd = c + (d - c) * ux;
    return ab + (cd - ab) * uy;
}

float RapidsHash(float x, float z)
{
    const float u = x - 127.0f * std::floor(x / 127.0f);
    const float v = z - 113.0f * std::floor(z / 113.0f);
    const float k = 17.0f * u + 43.0f * v + 7.0f * u * v;
    const float p = k - 251.0f * std::floor(k / 251.0f);
    const float q = p * (p + 31.0f);
    return (q - 257.0f * std::floor(q / 257.0f)) / 128.0f - 1.0f;
}

float RapidsBand(float x, float z)
{
    const float i = std::floor(x);
    const float j = std::floor(z);
    const float u = Ramp(0.0f, 1.0f, x - i);
    const float v = Ramp(0.0f, 1.0f, z - j);
    const float a = RapidsHash(i, j);
    const float b = RapidsHash(i + 1.0f, j);
    const float c = RapidsHash(i, j + 1.0f);
    const float d = RapidsHash(i + 1.0f, j + 1.0f);
    const float ab = a + (b - a) * u;
    const float cd = c + (d - c) * u;
    return ab + (cd - ab) * v;
}

float RapidsFroth(float x, float z, float calm)
{
    const float k = 1.0f - 0.36f * calm;
    const float fine = 0.33f - 0.23f * calm;
    x *= k;
    z *= k;
    return (1.0f - fine) * RapidsBand(x * 3.86f + z * 0.91f, z * 3.86f - x * 0.91f) +
           fine * RapidsBand(x * 8.34f - z * 3.32f, z * 8.34f + x * 3.32f);
}

void AccumulateGerstnerWave(float sx, float sz,
                            float dirX, float dirZ,
                            float steepness, float wavelength, float speed, float time,
                            float& tx, float& ty, float& tz,
                            float& bx, float& by, float& bz,
                            float& dispX, float& dispY, float& dispZ)
{
    const float len = std::hypot(dirX, dirZ);
    const float dx = len > 1e-6f ? dirX / len : 1.0f;
    const float dz = len > 1e-6f ? dirZ / len : 0.0f;
    const float k = kTwoPi / std::max(wavelength, 0.001f);
    const float c = std::sqrt(kGravityMps2 / k) * speed;
    const float f = k * (dx * sx + dz * sz - c * time);
    const float a = steepness / k;
    const float cosF = std::cos(f);
    const float sinF = std::sin(f);
    const float sSin = steepness * sinF;
    const float sCos = steepness * cosF;

    tx += -dx * dx * sSin;
    ty += dx * sCos;
    tz += -dx * dz * sSin;
    bx += -dx * dz * sSin;
    by += dz * sCos;
    bz += -dz * dz * sSin;
    dispX += dx * (a * cosF);
    dispY += a * sinF;
    dispZ += dz * (a * cosF);
}

std::uint32_t NextLcg(std::uint32_t& state)
{
    state = state * 1664525u + 1013904223u;
    return state;
}

float Rand01(std::uint32_t& state)
{
    return static_cast<float>(NextLcg(state)) / 4294967296.0f;
}

IceShardMotion LookupShardMotion(const std::string& key)
{
    if (key == "heel") return {0.04f, 0.001f, 0.0f, 0.0f, 0.0f, true};
    if (key == "ball") return {0.015f, 0.002f, -0.002f, 0.0f, 0.03f, true};
    if (key == "toe") return {0.0f, 0.015f, -0.004f, 0.0f, 0.06f, true};
    if (key == "back") return {0.09f, 0.009f, -0.016f, -0.14f, 0.043f, true};
    if (key == "wedge") return {0.01f, 0.026f, -0.019f, -0.27f, 0.23f, true};
    if (key == "lip") return {0.016f, 0.018f, -0.012f, -0.12f, 0.54f, true};
    if (key == "tip") return {0.15f, 0.016f, -0.007f, 0.06f, 0.12f, true};
    if (key == "chip") return {0.035f, 0.034f, 0.006f, 0.42f, 0.15f, true};
    if (key == "blade") return {0.075f, 0.026f, 0.004f, -0.08f, 0.24f, true};
    if (key == "sail") return {0.069f, 0.012f, 0.009f, 0.05f, 0.139f, true};
    if (key == "heelChip") return {0.076f, 0.002f, 0.001f, -0.025f, -0.03f, true};
    if (key == "wing") return {0.114f, 0.01f, 0.004f, -0.04f, 0.07f, true};
    if (key == "keel") return {0.17f, -0.004f, 0.003f, 0.017f, -0.008f, true};
    if (key == "spur") return {0.25f, -0.001f, 0.002f, 0.01f, 0.0f, true};
    if (key == "shiver") return {0.21f, 0.0f, 0.0f, 0.017f, 0.024f, true};
    return {};
}

} // namespace

float Ramp(float edge0, float edge1, float x)
{
    if (std::fabs(edge1 - edge0) < 1e-8f)
        return x >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float SampleSurfaceFbm(float x, float z, int octaves)
{
    float value = 0.0f;
    float amp = 0.5f;
    for (int i = 0; i < octaves; ++i)
    {
        value += amp * ValueNoise(x, z);
        x = x * 2.03f + 17.1f;
        z = z * 2.03f + 31.7f;
        amp *= 0.5f;
    }
    return value;
}

WaveSample SampleWaveHeight(float x, float z, float time, const WaveSampleParams& params)
{
    const float iceFactor = Ramp(0.0f, -4.0f, params.TemperatureC);
    const float liquidFactor = 1.0f - iceFactor * 0.92f;
    const float windAmp = std::clamp(0.15f + std::max(0.0f, params.WindSpeed) * 0.08f, 0.12f, 1.4f) * liquidFactor;

    const float wLen = std::hypot(params.WindDirX, params.WindDirZ);
    const float wx = wLen > 1e-4f ? params.WindDirX / wLen : 1.0f;
    const float wz = wLen > 1e-4f ? params.WindDirZ / wLen : 0.0f;
    const float px = -wz;
    const float pz = wx;

    const float flowX = params.FlowDirX * params.FlowSpeed * time;
    const float flowZ = params.FlowDirZ * params.FlowSpeed * time;

    float tx = 1.0f, ty = 0.0f, tz = 0.0f;
    float bx = 0.0f, by = 0.0f, bz = 1.0f;
    float dispX = 0.0f, dispY = 0.0f, dispZ = 0.0f;

    auto evalGerstner = [&](float sx, float sz) {
        tx = 1.0f; ty = 0.0f; tz = 0.0f;
        bx = 0.0f; by = 0.0f; bz = 1.0f;
        dispX = 0.0f; dispY = 0.0f; dispZ = 0.0f;
        AccumulateGerstnerWave(sx, sz, wx, wz, 0.16f * windAmp, 14.0f, 1.00f, time, tx, ty, tz, bx, by, bz, dispX, dispY, dispZ);
        AccumulateGerstnerWave(sx, sz, wx * 0.85f + px * 0.52f, wz * 0.85f + pz * 0.52f, 0.12f * windAmp, 8.5f, 1.15f, time, tx, ty, tz, bx, by, bz, dispX, dispY, dispZ);
        AccumulateGerstnerWave(sx, sz, wx * 0.72f - px * 0.69f, wz * 0.72f - pz * 0.69f, 0.09f * windAmp, 4.8f, 1.30f, time, tx, ty, tz, bx, by, bz, dispX, dispY, dispZ);
        AccumulateGerstnerWave(sx, sz, -wx * 0.35f + px * 0.93f, -wz * 0.35f + pz * 0.93f, 0.06f * windAmp, 2.6f, 1.45f, time, tx, ty, tz, bx, by, bz, dispX, dispY, dispZ);
    };

    // Invert horizontal Gerstner displacement so height and normal are evaluated at
    // the rest-plane point that ends up above (x, z), matching src/buoyancy.js.
    float sourceX = x;
    float sourceZ = z;
    for (int i = 0; i < 4; ++i)
    {
        evalGerstner(sourceX - flowX, sourceZ - flowZ);
        sourceX = x - dispX;
        sourceZ = z - dispZ;
    }
    evalGerstner(sourceX - flowX, sourceZ - flowZ);

    const float cx = by * tz - bz * ty;
    const float cy = bz * tx - bx * tz;
    const float cz = bx * ty - by * tx;
    const float nLen = std::sqrt(cx * cx + cy * cy + cz * cz);

    WaveSample out{};
    out.Height = params.WaterLevel + dispY;
    if (nLen > 1e-6f)
    {
        out.Nx = cx / nLen;
        out.Ny = cy / nLen;
        out.Nz = cz / nLen;
    }
    return out;
}

void StepBuoyancy(BuoyancyBody& body, float dt, float time, const WaveSampleParams& params)
{
    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? std::min(dt, 0.1f) : 0.0f;

    float targetY = params.WaterLevel;
    float nx = 0.0f;
    float ny = 1.0f;
    float nz = 0.0f;

    if (!body.Points.empty())
    {
        float sumH = 0.0f;
        float sumNx = 0.0f;
        float sumNy = 0.0f;
        float sumNz = 0.0f;
        for (const BuoyancyPoint2D& pt : body.Points)
        {
            const WaveSample s = SampleWaveHeight(body.X + pt.X, body.Z + pt.Z, time, params);
            sumH += s.Height;
            sumNx += s.Nx;
            sumNy += s.Ny;
            sumNz += s.Nz;
        }
        const float invN = 1.0f / static_cast<float>(body.Points.size());
        targetY = sumH * invN - body.Draft;
        const float nLen = std::sqrt(sumNx * sumNx + sumNy * sumNy + sumNz * sumNz);
        if (nLen > 1e-6f)
        {
            nx = sumNx / nLen;
            ny = sumNy / nLen;
            nz = sumNz / nLen;
        }
    }
    else
    {
        const WaveSample s = SampleWaveHeight(body.X, body.Z, time, params);
        targetY = s.Height - body.Draft;
        nx = s.Nx;
        ny = s.Ny;
        nz = s.Nz;
    }

    if (safeDt > 0.0f)
    {
        const float accel = (targetY - body.Y) * body.Stiffness;
        const float dampFactor = std::pow(std::clamp(body.Damping, 0.01f, 0.9999f), safeDt * 60.0f);
        body.Vy = (body.Vy + accel * safeDt) * dampFactor;
        body.Y += body.Vy * safeDt;

        const float targetPitch = std::atan2(nz, ny);
        const float targetRoll = std::atan2(-nx, ny);
        const float alignRate = std::min(1.0f, safeDt * 8.0f);
        body.Pitch += (targetPitch - body.Pitch) * alignRate;
        body.Roll += (targetRoll - body.Roll) * alignRate;
    }
}

ShoalingResult SolveShoaling(float depth, float deepK)
{
    ShoalingResult out{};
    if (!std::isfinite(depth) || depth <= 0.0f || !std::isfinite(deepK) || deepK <= 0.0f)
        return out;

    const double target = static_cast<double>(depth) * static_cast<double>(deepK);
    double y = target < 1.0 ? std::sqrt(target) : target;
    for (int i = 0; i < 24; ++i)
    {
        const double tanhY = std::tanh(y);
        const double deriv = tanhY + y * (1.0 - tanhY * tanhY);
        if (!(deriv > 0.0) || !std::isfinite(deriv))
            break;
        const double next = y - (y * tanhY - target) / deriv;
        if (!(next > 0.0) || !std::isfinite(next))
            break;
        if (std::fabs(next - y) <= 2e-15 * std::max(1.0, y))
        {
            y = next;
            break;
        }
        y = next;
    }

    const double tanhY = std::tanh(y);
    const double groupFactor = tanhY + y * (1.0 - tanhY * tanhY);
    if (groupFactor > 0.0 && std::isfinite(groupFactor))
    {
        out.WaveNumber = static_cast<float>(y / static_cast<double>(depth));
        out.Gain = static_cast<float>(1.0 / std::sqrt(groupFactor));
    }
    return out;
}

float WaterReflectance(float cosine, float n1, float n2)
{
    const float c = std::min(1.0f, std::fabs(cosine));
    const float eta = n1 / n2;
    const float s2 = eta * eta * (1.0f - c * c);
    if (s2 >= 1.0f)
        return 1.0f;
    const float t = std::sqrt(1.0f - s2);
    const float rs = (n1 * c - n2 * t) / (n1 * c + n2 * t);
    const float rp = (n2 * c - n1 * t) / (n2 * c + n1 * t);
    return 0.5f * (rs * rs + rp * rp);
}

bool WaterRefract(const Mathematics::Vector3& incident,
                  const Mathematics::Vector3& normal,
                  float eta,
                  Mathematics::Vector3& outRefracted)
{
    const float d = normal.x * incident.x + normal.y * incident.y + normal.z * incident.z;
    const float k = 1.0f - eta * eta * (1.0f - d * d);
    if (k < 0.0f)
    {
        outRefracted = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        return false;
    }
    const float s = eta * d + std::sqrt(k);
    outRefracted.x = eta * incident.x - s * normal.x;
    outRefracted.y = eta * incident.y - s * normal.y;
    outRefracted.z = eta * incident.z - s * normal.z;
    return true;
}

Mathematics::Vector3 WaterExtinction(float turbidity)
{
    const float d = std::max(0.0f, turbidity);
    return Mathematics::Vector3(0.32f + 0.82f * d,
                                0.107f + 0.50f * d,
                                0.079f + 0.49f * d);
}

SunBendResult ComputeSunBend(const Mathematics::Vector3& sunDir,
                             const Mathematics::Vector3& normal)
{
    const float len = std::sqrt(sunDir.x * sunDir.x + sunDir.y * sunDir.y + sunDir.z * sunDir.z);
    if (len < 1e-6f)
        return {};
    const Mathematics::Vector3 incoming(-sunDir.x / len, -sunDir.y / len, -sunDir.z / len);
    Mathematics::Vector3 refracted(0.0f, -1.0f, 0.0f);
    if (!WaterRefract(incoming, normal, kAirToWaterEta, refracted))
        refracted = Mathematics::Vector3(0.0f, -1.0f, 0.0f);
    const float down = std::max(kSteepestSunBend, -refracted.y);
    return {refracted.x / down, refracted.z / down};
}

SunEntryResult SolveSunEntry(float rx,
                             float ry,
                             float rz,
                             float level,
                             const std::function<SunBendResult(float, float)>& bendFn,
                             int iterations,
                             float tolerance,
                             float step)
{
    SunEntryResult out{};
    if (!bendFn)
        return out;

    const float d = std::max(0.0f, level - ry);
    SunBendResult b = bendFn(rx, rz);
    float ex = rx - b.Bx * d;
    float ez = rz - b.Bz * d;
    bool converged = (d == 0.0f);
    bool conditioned = true;
    float det = 1.0f;
    float residual = 0.0f;
    int used = 0;

    for (int i = 0; i < iterations && d > 0.0f; ++i)
    {
        b = bendFn(ex, ez);
        const float fx = ex + d * b.Bx - rx;
        const float fz = ez + d * b.Bz - rz;
        residual = std::hypot(fx, fz);

        const SunBendResult bpx = bendFn(ex + step, ez);
        const SunBendResult bmx = bendFn(ex - step, ez);
        const SunBendResult bpz = bendFn(ex, ez + step);
        const SunBendResult bmz = bendFn(ex, ez - step);

        const float inv2s = 1.0f / (2.0f * step);
        const float j11 = 1.0f + d * (bpx.Bx - bmx.Bx) * inv2s;
        const float j21 = d * (bpx.Bz - bmx.Bz) * inv2s;
        const float j12 = d * (bpz.Bx - bmz.Bx) * inv2s;
        const float j22 = 1.0f + d * (bpz.Bz - bmz.Bz) * inv2s;

        det = j11 * j22 - j12 * j21;
        used = i + 1;
        if (residual < tolerance)
        {
            converged = true;
            break;
        }
        if (std::fabs(det) < 0.05f)
        {
            conditioned = false;
            break;
        }
        ex -= (j22 * fx - j12 * fz) / det;
        ez -= (j11 * fz - j21 * fx) / det;
    }

    b = bendFn(ex, ez);
    residual = d > 0.0f ? std::hypot(ex + d * b.Bx - rx, ez + d * b.Bz - rz) : 0.0f;
    converged = converged || residual < tolerance;

    out.X = ex;
    out.Z = ez;
    out.Depth = d;
    out.Leg = std::sqrt((rx - ex) * (rx - ex) + d * d + (rz - ez) * (rz - ez));
    out.Det = det;
    out.Iterations = used;
    out.Residual = residual;
    out.Conditioned = conditioned;
    out.Converged = converged;
    return out;
}

float ComputeSunFocus(float det, float softness)
{
    return std::min(4.5f, 1.0f / std::sqrt(det * det + softness));
}

OpticalSample EvaluateWaterOptics(float incidentCosine,
                                  float depth,
                                  float turbidity,
                                  const Mathematics::Vector3& sunDir,
                                  const Mathematics::Vector3& normal)
{
    OpticalSample out{};
    out.Fresnel = WaterReflectance(incidentCosine, 1.0f, kWaterIndexOfRefraction);
    out.Extinction = WaterExtinction(turbidity);
    const float d = std::max(0.0f, depth);
    out.Transmission = Mathematics::Vector3(std::exp(-out.Extinction.x * d),
                                            std::exp(-out.Extinction.y * d),
                                            std::exp(-out.Extinction.z * d));
    out.Bend = ComputeSunBend(sunDir, normal);
    return out;
}

Mathematics::Vector3 ComputeWaterColumnLight(const Mathematics::Vector3& bed,
                                             const Mathematics::Vector3& body,
                                             const Mathematics::Vector3& particles,
                                             float path,
                                             float incoming,
                                             float drop)
{
    const Mathematics::Vector3 lakeAbsorption(0.32f, 0.064f, 0.035f);
    const Mathematics::Vector3 lakeExtinction(0.48f, 0.244f, 0.245f);
    const float sx = std::max(0.0f, particles.x);
    const float sy = std::max(0.0f, particles.y);
    const float sz = std::max(0.0f, particles.z);
    const float p = std::max(0.0f, path);
    const float inc = std::max(0.0f, incoming);
    const float down = inc + (std::max(0.0f, drop) - inc) * 0.24f;

    const float trX = std::exp(-(lakeExtinction.x + sx) * p);
    const float trY = std::exp(-(lakeExtinction.y + sy) * p);
    const float trZ = std::exp(-(lakeExtinction.z + sz) * p);

    const float slX = std::exp(-(lakeAbsorption.x * down + sx * inc));
    const float slY = std::exp(-(lakeAbsorption.y * down + sy * inc));
    const float slZ = std::exp(-(lakeAbsorption.z * down + sz * inc));

    return Mathematics::Vector3(body.x + (bed.x * slX - body.x) * trX,
                                body.y + (bed.y * slY - body.y) * trY,
                                body.z + (bed.z * slZ - body.z) * trZ);
}

float ComputeWaterBedFocus(float irradA, float irradB, float columnDepth, float energy)
{
    const float nearWeight = Ramp(0.012f, 0.19f, columnDepth);
    const float swell = Ramp(0.13f, 1.67f, columnDepth);
    const float blur = std::max(0.0f, columnDepth - 0.61f);
    const float respA = 0.26f + 0.82f * swell;
    const float respB = 1.83f / (1.0f + 1.78f * blur * blur);
    const float fluxA = 1.0f + (irradA - 1.0f) * respA * nearWeight;
    const float fluxB = 1.0f + (irradB - 1.0f) * respB * nearWeight;
    return std::clamp(fluxA * fluxB - 1.0f, -0.86f, 2.4f) * std::clamp(energy, 0.0f, 1.0f);
}

KelvinWakeSample SampleKelvinWake(float wx,
                                  float wz,
                                  float craftX,
                                  float craftZ,
                                  float vx,
                                  float vz,
                                  float hullWidth)
{
    KelvinWakeSample out{};
    const float speed = std::hypot(vx, vz);
    if (speed < 0.15f)
        return out;

    const float fwdX = vx / speed;
    const float fwdZ = vz / speed;
    const float rightX = -fwdZ;
    const float rightZ = fwdX;

    const float dx = wx - craftX;
    const float dz = wz - craftZ;
    const float behind = -(dx * fwdX + dz * fwdZ);
    if (behind <= 0.0f)
        return out;

    const float lateral = std::fabs(dx * rightX + dz * rightZ);
    const float halfWidth = std::max(hullWidth, 0.25f) * 0.5f;
    const float coneRadius = behind * kKelvinTanAngle + halfWidth;
    if (lateral > coneRadius * 1.25f)
        return out;

    const float coneMask = 1.0f - Ramp(coneRadius * 0.85f, coneRadius * 1.25f, lateral);
    const float distDecay = 1.0f / std::sqrt(1.0f + behind * 0.18f);
    const float speedGain = std::clamp(speed / 6.0f, 0.0f, 1.5f);
    const float k = std::clamp(kGravityMps2 / std::max(speed * speed, 1.0f), 0.35f, 3.5f);

    const float cuspDist = std::fabs(lateral - behind * kKelvinTanAngle);
    const float cuspBand = std::exp(-(cuspDist * cuspDist) / std::max(0.35f + behind * 0.06f, 0.1f));
    const float divergent = std::cos(k * (behind * 0.72f - lateral * 2.05f)) * cuspBand;

    const float transverseMask = 1.0f - Ramp(0.0f, coneRadius, lateral);
    const float transverse = std::cos(k * behind + (lateral * lateral) / std::max(behind + 1.0f, 1.0f)) *
                             transverseMask * 0.45f;

    out.Height = (divergent + transverse) * coneMask * distDecay * speedGain * 0.35f;
    out.Foam = std::clamp((cuspBand * 0.85f + std::max(0.0f, divergent) * 0.4f) * coneMask * distDecay * speedGain,
                          0.0f, 1.0f);
    return out;
}

float ComputeShoreWetness(float worldY, float waterLevel, float waveHeight, float bandHeight)
{
    const float span = std::max(waveHeight + bandHeight, 1e-6f);
    const float t = std::clamp((worldY - waterLevel) / span, 0.0f, 1.0f);
    return 1.0f - (t * t * (3.0f - 2.0f * t));
}

ImpactRing::ImpactRing(float decaySeconds)
    : m_DecaySeconds(std::max(0.1f, decaySeconds))
{
}

void ImpactRing::AddImpact(float x, float z, float time, float strength)
{
    const std::size_t offset = m_Cursor * 4u;
    m_Buffer[offset + 0u] = std::isfinite(x) ? x : 0.0f;
    m_Buffer[offset + 1u] = std::isfinite(z) ? z : 0.0f;
    m_Buffer[offset + 2u] = std::isfinite(time) ? time : 0.0f;
    m_Buffer[offset + 3u] = std::isfinite(strength) ? std::max(0.0f, strength) : 0.0f;
    m_Cursor = (m_Cursor + 1u) % kMaxImpacts;
    if (m_Count < kMaxImpacts)
        ++m_Count;
}

void ImpactRing::AddWake(float x, float z, float speed, float time)
{
    const float safeSpeed = std::isfinite(speed) ? std::max(0.0f, speed) : 0.0f;
    const float strength = std::min(1.5f, safeSpeed * 0.25f);
    if (strength <= 0.001f)
        return;
    AddImpact(x, z, time, strength);
}

void ImpactRing::Clear()
{
    m_Buffer.fill(0.0f);
    m_Cursor = 0u;
    m_Count = 0u;
}

std::vector<double> ComputeDepressionStorage(const std::vector<double>& elevations, std::size_t columns)
{
    const std::size_t n = elevations.size();
    if (columns < 2u || n < columns * 2u || (n % columns) != 0u)
        return {};

    const double kInf = std::numeric_limits<double>::infinity();
    std::vector<double> spill(n, kInf);

    using Entry = std::pair<double, std::size_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> heap;

    auto push = [&](std::size_t i, double water) {
        if (spill[i] != kInf)
            return;
        const double h = std::max(water, elevations[i]);
        if (!std::isfinite(h))
            return;
        spill[i] = h;
        heap.emplace(h, i);
    };

    for (std::size_t i = 0u; i < columns; ++i)
    {
        push(i, -kInf);
        push(n - 1u - i, -kInf);
    }
    for (std::size_t i = columns; i < n - columns; i += columns)
    {
        push(i, -kInf);
        push(i + columns - 1u, -kInf);
    }

    while (!heap.empty())
    {
        const auto [water, i] = heap.top();
        heap.pop();
        const std::size_t x = i % columns;
        if (x > 0u) push(i - 1u, water);
        if (x + 1u < columns) push(i + 1u, water);
        if (i >= columns)
        {
            push(i - columns, water);
            if (x + 1u < columns) push(i - columns + 1u, water);
        }
        if (i + columns < n)
        {
            push(i + columns, water);
            if (x > 0u) push(i + columns - 1u, water);
        }
    }

    for (std::size_t i = 0u; i < n; ++i)
        spill[i] = (spill[i] == kInf) ? 0.0 : (spill[i] - elevations[i]);
    return spill;
}

double TriangleStorage(double a, double b, double c,
                       double ha, double hb, double hc,
                       double bx, double by, double bz)
{
    if (!(a > 0.0 || b > 0.0 || c > 0.0))
        return 0.0;
    const double u = a > 0.0 ? bx : 0.0;
    const double v = b > 0.0 ? by : 0.0;
    const double w = c > 0.0 ? bz : 0.0;
    const double denom = u + v + w;
    if (denom <= 1e-6)
        return 0.0;
    const double plane = (u * (ha + a) + v * (hb + b) + w * (hc + c)) / denom;
    return std::max(0.0, plane - (bx * ha + by * hb + bz * hc));
}

float FilledDepth(float depth, float wetness, bool sealed)
{
    const float floorRetention = sealed ? 0.00064f : 0.0028f;
    const float rain = Ramp(0.19f, 0.89f, wetness);
    return rain * std::max(0.0f, depth - floorRetention * (1.0f + 5.0f * (1.0f - rain)));
}

WaterBodyPatch MakeWaterBodyPatch(std::uint32_t id,
                                  float minX, float minZ, float maxX, float maxZ,
                                  float offset,
                                  float slopeX,
                                  float slopeZ,
                                  bool ellipse,
                                  float yaw,
                                  float flowX,
                                  float flowZ)
{
    WaterBodyPatch p{};
    p.Id = id;
    const float spanX = std::max(1e-4f, maxX - minX);
    const float spanZ = std::max(1e-4f, maxZ - minZ);
    p.CenterX = minX + spanX * 0.5f;
    p.CenterZ = minZ + spanZ * 0.5f;
    p.InvHalfWidth = 2.0f / spanX;
    p.InvHalfDepth = 2.0f / spanZ;
    p.Offset = offset;
    p.SlopeX = slopeX;
    p.SlopeZ = slopeZ;
    p.Ellipse = ellipse;
    p.CosYaw = std::cos(yaw);
    p.SinYaw = std::sin(yaw);
    p.FlowX = flowX;
    p.FlowZ = flowZ;
    return p;
}

float PatchHeight(const WaterBodyPatch& patch, float x, float z, float level)
{
    const float dx = x - patch.CenterX;
    const float dz = z - patch.CenterZ;
    const float u = (patch.CosYaw * dx + patch.SinYaw * dz) * patch.InvHalfWidth;
    const float v = (patch.CosYaw * dz - patch.SinYaw * dx) * patch.InvHalfDepth;
    const bool inside = patch.Ellipse ? (u * u + v * v <= 1.0f) : (std::max(std::fabs(u), std::fabs(v)) <= 1.0f);
    if (!inside)
        return -std::numeric_limits<float>::infinity();
    return level + patch.Offset + dx * patch.SlopeX + dz * patch.SlopeZ;
}

float BodyAt(const std::vector<WaterBodyPatch>& patches, float x, float z, float level)
{
    if (patches.empty())
        return level;
    float height = -std::numeric_limits<float>::infinity();
    for (const WaterBodyPatch& p : patches)
        height = std::max(height, PatchHeight(p, x, z, level));
    return height;
}

float SampleRapidsParcel(float x, float z, float vx, float vz, float time, float calm)
{
    const float s = vx * vx + vz * vz;
    const float fresh = 0.9f * (1.0f - std::exp(-8.0f * s));
    float sum = 0.0f;
    for (int i = 0; i < 3; ++i)
    {
        const float at = time / 0.81f + static_cast<float>(i) / 3.0f;
        const float a = Fract(at);
        const float d = (a - 0.5f) * 0.81f;
        const float floorAt = std::floor(at);
        const float id = 3.0f * (floorAt - 128.0f * std::floor(floorAt / 128.0f)) + static_cast<float>(i);
        sum += RapidsFroth(x - vx * d + fresh * (Fract(id * 0.7548777f) - 0.5f),
                           z - vz * d + fresh * (Fract(id * 0.5698403f) - 0.5f),
                           calm) *
               (1.0f - std::cos(kTwoPi * a));
    }
    return sum / 3.0f / std::sqrt(0.5f + 0.5f * std::exp(-10.5f * s));
}

IceColumnState MakeIceColumn(float depth, float current)
{
    IceColumnState s{};
    s.Depth = std::max(0.06f, depth);
    s.Current = std::max(0.0f, current);
    return s;
}

void StepThermalColumn(IceColumnState& cell, const IceThermalWeather& weather, float days)
{
    const float seconds = 86400.0f * days;
    const float inflow = 2.0f + cell.Current * (94.0f + std::max(0.0f, weather.AirC) * 4.0f);
    const bool open = !cell.Covered;
    const float rAir = 0.084f;
    const float rSnow = cell.Snow / 0.23f;
    const float rIce = cell.Ice / 2.16f;
    const float resist = rAir + rSnow + rIce;
    const float reflected = cell.Snow > 0.002f ? 0.77f : (cell.Ice > 0.004f ? 0.39f : 0.13f);
    const float cooling = ((open ? cell.Water : 0.0f) - weather.AirC) / resist - weather.SunWm2 * (1.0f - reflected) - inflow;
    float energy = cooling * seconds;

    if (open && cell.Water > 0.0f && energy > 0.0f)
    {
        const float heat = cell.Water * kWaterHeatCapacity * cell.Depth;
        cell.Water = std::clamp((heat - energy) / (kWaterHeatCapacity * cell.Depth), 0.0f, 9.0f);
        energy = std::max(0.0f, energy - heat);
    }
    if (open && weather.AirC > -0.39f && energy > 0.0f)
        energy = 0.0f;

    if (energy < 0.0f)
    {
        const float slush = std::min(cell.Snow, -energy / kSnowLatentHeat);
        cell.Snow -= slush;
        energy += slush * kSnowLatentHeat;
        cell.Film += slush * 0.28f + std::min(cell.Ice, -energy / kIceLatentHeat);
    }
    else
    {
        const float refreeze = std::min(cell.Film, energy / kIceLatentHeat);
        cell.Film -= refreeze;
    }

    cell.Ice = std::max(0.0f, cell.Ice + energy / kIceLatentHeat);
    cell.Covered = cell.Ice > (cell.Covered ? 0.00035f : 0.0022f);
    cell.Film = cell.Covered ? std::min(0.009f, cell.Film * std::exp(-days * 0.96f)) : 0.0f;
    if (cell.Covered)
    {
        cell.Snow += std::max(0.0f, weather.Snowfall) * days;
    }
    else
    {
        cell.Snow = 0.0f;
        cell.Water = std::min(9.0f, cell.Water + std::max(0.0f, -energy) / (kWaterHeatCapacity * cell.Depth));
    }
}

IceThermalWeather SampleWinterWeather(float day)
{
    const float warm = Ramp(8.65f, 11.38f, day);
    IceThermalWeather w{};
    w.AirC = -3.35f - 6.58f * Ramp(0.55f, 3.54f, day) + 17.5f * warm;
    w.SunWm2 = 5.0f + 52.0f * warm;
    w.Snowfall = 0.018f * Ramp(5.1f, 5.7f, day) * (1.0f - Ramp(7.5f, 8.5f, day));
    return w;
}

IceEdgeState EvaluateIceEdgeResponse(float t, float force, float thickness, float heel, float toe, float detach)
{
    const float kInf = std::numeric_limits<float>::infinity();
    const float thick = std::max(0.004f, thickness);
    const float ratio = std::max(0.0f, force) * (0.016f / thick) * (0.016f / thick);
    const float support = Ramp(heel, heel + 0.19f, t) * 0.125f + Ramp(toe - 0.085f, toe + 0.31f, t) * 0.875f;
    const float unload = std::isinf(detach) ? 0.0f : Ramp(detach, detach + 0.46f, t);
    const float stress = support * ratio * (1.0f - unload);

    auto crossing = [&](float threshold) -> float {
        if (ratio < threshold)
            return kInf;
        if (threshold / ratio <= 0.125f)
        {
            const float k = std::clamp(threshold / ratio / 0.125f, 0.0f, 1.0f);
            return heel + 0.19f * (0.5f - std::sin(std::asin(1.0f - 2.0f * k) / 3.0f));
        }
        const float f = std::clamp((threshold / ratio - 0.125f) / 0.875f, 0.0f, 1.0f);
        return toe - 0.085f + 0.395f * (0.5f - std::sin(std::asin(1.0f - 2.0f * f) / 3.0f));
    };

    const float cut = crossing(0.35f);
    const float fail = crossing(0.71f);
    const float split = cut <= detach ? cut : kInf;
    const float release = fail <= detach ? fail + 0.106f : kInf;
    const float age = std::isfinite(split) ? (t - split) : -kInf;
    const float free = std::isfinite(release) ? (t - release) : -kInf;
    const float bend = std::clamp(stress, 0.0f, 1.0f) * std::min(thick * 0.121f, 0.0022f);
    const float plunge = Ramp(-0.02f, 0.52f, free);
    const float drop = (0.067f * plunge +
                        0.009f * Ramp(0.28f, 0.65f, free) *
                            std::exp(-std::max(0.0f, free - 0.5f) * 4.0f) *
                            std::sin(15.0f * (std::max(-1.0f, free) - 0.37f))) *
                       (1.0f - unload);
    constexpr float hinge = 0.275f;

    IceEdgeState out{};
    out.Time = t;
    out.Stress = stress;
    out.Age = age;
    out.Free = free;
    out.SplitTime = split;
    out.ReleaseTime = release;
    out.Drop = drop;
    out.Bend = bend;
    out.Unload = unload;
    out.Hinge = hinge;
    out.Detach = detach;
    out.Pitch = -std::atan((bend + drop) / hinge);
    out.Pressure = Ramp(-0.065f, 0.13f, age);
    out.Opened = Ramp(0.0f, 0.29f, free);
    out.Rise = 0.016f * std::clamp(stress, 0.0f, 1.0f) * Ramp(0.0f, 0.26f, free);
    return out;
}

IceFractureGraph BuildIceFractureGraph(std::uint32_t seed)
{
    struct AnchorDef { char Key; float X; float Z; };
    static constexpr std::array<AnchorDef, 41u> kAnchors{{
        {'a', -0.295f, -0.415f}, {'b', -0.173f, -0.267f}, {'c', -0.094f, -0.182f}, {'d', -0.062f, -0.143f},
        {'e', -0.023f, -0.082f}, {'f', 0.001f, -0.043f},  {'g', 0.034f, -0.012f},  {'h', 0.132f, 0.013f},
        {'i', 0.196f, 0.047f},   {'j', 0.286f, 0.073f},   {'k', 0.454f, 0.103f},   {'l', 0.97f, 0.145f},
        {'m', 2.1f, 0.19f},      {'n', 2.1f, 1.45f},      {'o', -1.6f, 1.45f},     {'p', -1.6f, -1.45f},
        {'q', -0.62f, -1.45f},   {'r', -0.434f, -0.805f},
        {'A', -0.111f, -0.103f}, {'B', -0.186f, -0.087f}, {'C', -0.279f, -0.094f},
        {'D', -0.287f, 0.061f},  {'E', -0.143f, 0.069f},  {'F', -0.079f, 0.058f},  {'G', -0.022f, 0.04f},
        {'H', 0.018f, 0.027f},   {'I', 0.116f, 0.056f},   {'J', 0.087f, 0.098f},   {'K', -0.014f, 0.113f},
        {'L', -0.09f, 0.206f},   {'M', -0.134f, 0.312f},  {'N', -0.219f, 0.399f},  {'O', -0.305f, 0.467f},
        {'P', -0.295f, 0.251f},  {'Q', -0.207f, 0.177f},  {'R', -0.193f, 0.118f},  {'S', -0.234f, 0.141f},
        {'T', -0.043f, -0.043f}, {'U', -0.009f, 0.016f},  {'V', 0.035f, 0.058f},   {'W', -0.101f, 0.002f},
    }};

    struct OutlineDef { const char* Key; const char* Path; };
    static constexpr std::array<OutlineDef, 16u> kOutlines{{
        {"plate", "qrabcdeABCDERSQPONMLKJIijklmnop"},
        {"heel", "BCDEW"},
        {"ball", "ABW"},
        {"toe", "ATUGFW"},
        {"back", "eATf"},
        {"wedge", "fTUHg"},
        {"lip", "gHIh"},
        {"tip", "hIi"},
        {"chip", "UHVG"},
        {"blade", "HVI"},
        {"sail", "GVIJK"},
        {"heelChip", "WEF"},
        {"wing", "FGKL"},
        {"keel", "EFLMQR"},
        {"spur", "QMNOP"},
        {"shiver", "QRS"},
    }};

    std::uint32_t rng = seed;
    FlatMap<char, std::array<float, 2>> points;
    for (const AnchorDef& a : kAnchors)
    {
        const float jitter = std::min(0.009f, 0.001f + std::hypot(a.X, a.Z) * 0.029f);
        points.InsertOrAssign(
            a.Key,
            std::array<float, 2>{a.X + jitter * (Rand01(rng) - 0.5f),
                                 a.Z + jitter * (Rand01(rng) - 0.5f)});
    }

    struct EdgeRecord
    {
        std::vector<std::array<float, 2>> Path;
        std::uint8_t Uses = 0u;
    };
    FlatMap<std::string, EdgeRecord> edges;

    auto sampleEdge = [&](char a, char b) -> std::pair<std::vector<std::array<float, 2>>, std::string> {
        std::string id;
        id.reserve(2);
        if (a < b) { id.push_back(a); id.push_back(b); }
        else { id.push_back(b); id.push_back(a); }

        EdgeRecord* rec = edges.Find(id);
        if (!rec)
        {
            const auto* p0 = points.Find(id[0]);
            const auto* p1 = points.Find(id[1]);
            EdgeRecord created{};
            if (p0 && p1)
            {
                const float x = (*p0)[0], z = (*p0)[1];
                const float X = (*p1)[0], Z = (*p1)[1];
                const float len = std::max(1e-5f, std::hypot(X - x, Z - z));
                const int steps = std::clamp(static_cast<int>(std::ceil(len / 0.012f)), 2, 24);
                const float amp = std::min(0.01f, 0.043f * len);
                const float phase = Rand01(rng) * 6.28f;
                const float phi = Rand01(rng) * 6.28f;
                created.Path.reserve(static_cast<std::size_t>(steps + 1));
                created.Path.push_back({x, z});
                for (int j = 1; j < steps; ++j)
                {
                    const float s = static_cast<float>(j) / static_cast<float>(steps);
                    const float env = std::pow(std::max(0.0f, std::sin(s * kPi)), 0.45f);
                    const float w = env * (amp * (0.58f * std::sin(6.7f * s + phase) + 0.35f * std::sin(16.0f * s + phi)) +
                                           std::min(0.0024f, len * 0.025f) * (Rand01(rng) - 0.5f));
                    created.Path.push_back({x + (X - x) * s + (z - Z) / len * w,
                                            z + (Z - z) * s + (X - x) / len * w});
                }
                created.Path.push_back({X, Z});
            }
            edges.InsertOrAssign(id, std::move(created));
            rec = edges.Find(id);
        }

        rec->Uses = static_cast<std::uint8_t>(std::min(255, static_cast<int>(rec->Uses) + 1));
        if (a < b)
            return {rec->Path, id};
        std::vector<std::array<float, 2>> rev(rec->Path.rbegin(), rec->Path.rend());
        return {std::move(rev), id};
    };

    IceFractureGraph graph{};
    graph.Pieces.reserve(kOutlines.size());
    std::vector<std::vector<std::string>> pieceEdgeIds;
    pieceEdgeIds.reserve(kOutlines.size());

    for (const OutlineDef& def : kOutlines)
    {
        IceFracturePiece piece{};
        piece.Key = def.Key;
        piece.Motion = LookupShardMotion(piece.Key);
        const std::string pathStr = def.Path;
        std::vector<std::string> ids;
        for (std::size_t i = 0u; i < pathStr.size(); ++i)
        {
            const char a = pathStr[i];
            const char b = pathStr[(i + 1u) % pathStr.size()];
            auto [pts, id] = sampleEdge(a, b);
            for (std::size_t j = 1u; j < pts.size(); ++j)
            {
                piece.Polygon.push_back(pts[j - 1u]);
                ids.push_back(id);
            }
        }
        float sumX = 0.0f, sumZ = 0.0f;
        if (!piece.Polygon.empty())
        {
            for (const auto& pt : piece.Polygon)
            {
                sumX += pt[0];
                sumZ += pt[1];
            }
            piece.CenterX = sumX / static_cast<float>(piece.Polygon.size());
            piece.CenterZ = sumZ / static_cast<float>(piece.Polygon.size());
        }
        graph.Pieces.push_back(std::move(piece));
        pieceEdgeIds.push_back(std::move(ids));
    }

    for (std::size_t i = 0u; i < graph.Pieces.size(); ++i)
    {
        graph.Pieces[i].BoundaryUses.reserve(pieceEdgeIds[i].size());
        for (const std::string& id : pieceEdgeIds[i])
        {
            const EdgeRecord* rec = edges.Find(id);
            graph.Pieces[i].BoundaryUses.push_back(rec ? rec->Uses : 1u);
        }
    }

    edges.ForEach([&](const std::string&, const EdgeRecord& rec) {
        if (rec.Uses == 2u)
            graph.Cracks.push_back(rec.Path);
    });

    struct BranchDef { char Root; float Dx; float Dz; };
    static constexpr std::array<BranchDef, 8u> kBranches{{
        {'L', -0.18f, 0.13f}, {'K', 0.034f, 0.23f}, {'D', -0.38f, 0.14f}, {'R', -0.24f, 0.34f},
        {'A', -0.22f, -0.18f}, {'C', -0.36f, -0.16f}, {'J', 0.43f, 0.2f}, {'E', -0.07f, 0.19f},
    }};
    for (const BranchDef& br : kBranches)
    {
        const auto* root = points.Find(br.Root);
        if (!root)
            continue;
        std::vector<std::array<float, 2>> path;
        path.reserve(25u);
        float x = (*root)[0], z = (*root)[1];
        path.push_back({x, z});
        for (int i = 0; i < 24; ++i)
        {
            x += br.Dx / 24.0f + 0.0022f * (Rand01(rng) - 0.5f) + 0.0015f * std::sin(static_cast<float>(i) * 0.55f);
            z += br.Dz / 24.0f + 0.0022f * (Rand01(rng) - 0.5f) + 0.0013f * std::cos(static_cast<float>(i) * 0.6f);
            path.push_back({x, z});
        }
        graph.Cracks.push_back(std::move(path));
    }

    return graph;
}

IceShardPose EvaluateIceShardPose(const IceFracturePiece& piece, const IceEdgeState& state)
{
    IceShardPose out{};
    if (!piece.Motion.HasMotion)
        return out;

    const float distance = (state.HasPoint && piece.Key != state.PointPiece)
                               ? std::hypot((piece.CenterX - state.PointX) * 0.84f,
                                            (piece.CenterZ - state.PointZ) * 1.23f)
                               : 0.0f;
    const float age = std::isfinite(state.Free)
                          ? std::max(0.0f, state.Free - (state.HasPoint ? (0.64f * distance + 0.26f * piece.Motion.Lag) : piece.Motion.Lag))
                          : 0.0f;
    const float split = Ramp(0.0f, 0.36f, age);
    const float drift = 0.65f * split + 0.35f * (1.0f - std::exp(-age * 1.65f));
    const float recoil = std::exp(-std::max(0.0f, age - 0.19f) * 2.65f) * std::sin((age - 0.19f) * 13.0f);
    const float lifted = Ramp(0.0f, 0.175f, age) * (1.0f + 0.19f * recoil) * (1.0f - 0.97f * Ramp(0.22f, 0.85f, age));

    const bool defaultSupported = (piece.Key == "heel" || piece.Key == "ball" || piece.Key == "toe" || piece.Key == "heelChip");
    const float supported = state.HasPoint ? (1.0f - Ramp(0.021f, 0.116f, distance)) : (defaultSupported ? 1.0f : 0.0f);
    const float pinned = supported * (std::isinf(state.Detach) ? 1.0f : (1.0f - Ramp(state.Detach + 0.11f, state.Detach + 0.78f, state.Time)));
    const float travel = drift * (1.0f - 0.82f * pinned);

    float impulse = 0.0f;
    if (piece.Key == "lip") impulse = 0.013f;
    else if (piece.Key == "sail") impulse = 0.006f;
    else if (piece.Key == "wedge") impulse = -0.009f;

    const float bounce = impulse * lifted * (1.0f - Ramp(0.221f, 0.337f, age)) +
                         std::min(0.0027f, std::fabs(piece.Motion.Dx) * 0.108f) * recoil * split;
    const float swing = lifted * (1.0f - 0.79f * pinned);

    out.X = piece.Motion.Dx * travel;
    out.Z = piece.Motion.Dz * travel;
    out.Y = bounce * (1.0f - pinned);
    out.Rx = piece.Motion.Tilt * swing;
    out.Ry = piece.Motion.Dx * travel * 3.0f;
    out.Rz = piece.Motion.Roll * swing;
    out.Pinned = pinned;
    return out;
}

} // namespace GameEngine::WateryJs
