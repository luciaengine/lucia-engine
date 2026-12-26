#version 450

// Clean-room volumetric fire fragment shader matching Native/VolumetricFireParams.cpp.
// Integrates procedural noise-warped flame density along a ray through a wind-sheared
// bounding box anchored at y = -BoxHalfExtents.y using a Planckian blackbody ramp.

layout(location = 0) in vec3 inLocalRayOrigin;
layout(location = 1) in vec3 inLocalPosition;

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform VolumetricFireUniforms
{
    vec4 BoxHalfExtentsAndTime;     // xyz = half extents, w = timeSeconds
    vec4 WindShearAndNoise;         // xy = windShear (x, z), z = noiseScale, w = warpStrength
    vec4 DynamicsAndOptical;        // x = riseSpeed, y = densityScale, z = absorptionCoeff, w = emissionIntensity
    vec4 TemperatureAndShape;       // x = minKelvin, y = maxKelvin, z = coreTaperPower, w = flameIntensity
    vec4 SeedAndSteps;              // x = seed, y = raySteps, zw = reserved
} uFire;

float Hash31(ivec3 p)
{
    uint h = uint(p.x) * 374761393u +
             uint(p.y) * 668265263u +
             uint(p.z) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return float(h & 0x00ffffffu) / 16777216.0;
}

float ValueNoise3(vec3 p)
{
    vec3 f = floor(p);
    ivec3 i = ivec3(f);
    vec3 t = p - f;
    vec3 u = t * t * (3.0 - 2.0 * t);

    float n000 = Hash31(i + ivec3(0, 0, 0));
    float n100 = Hash31(i + ivec3(1, 0, 0));
    float n010 = Hash31(i + ivec3(0, 1, 0));
    float n110 = Hash31(i + ivec3(1, 1, 0));
    float n001 = Hash31(i + ivec3(0, 0, 1));
    float n101 = Hash31(i + ivec3(1, 0, 1));
    float n011 = Hash31(i + ivec3(0, 1, 1));
    float n111 = Hash31(i + ivec3(1, 1, 1));

    float nx00 = mix(n000, n100, u.x);
    float nx10 = mix(n010, n110, u.x);
    float nx01 = mix(n001, n101, u.x);
    float nx11 = mix(n011, n111, u.x);
    float nxy0 = mix(nx00, nx10, u.y);
    float nxy1 = mix(nx01, nx11, u.y);
    return mix(nxy0, nxy1, u.z);
}

float FlameFbm(vec3 p)
{
    float sum = 0.0;
    float amplitude = 0.5;
    float frequency = 1.0;
    float norm = 0.0;
    for (int octave = 0; octave < 3; ++octave)
    {
        sum += ValueNoise3(p * frequency) * amplitude;
        norm += amplitude;
        frequency *= 2.03;
        amplitude *= 0.5;
    }
    return norm > 0.0 ? (sum / norm) : 0.0;
}

float SrgbChannelToLinear(float c)
{
    float v = clamp(c, 0.0, 1.0);
    return v <= 0.04045 ? (v / 12.92) : pow((v + 0.055) / 1.055, 2.4);
}

vec3 EvaluateBlackbodyLinear(float kelvin)
{
    float clampedK = clamp(kelvin, 500.0, 12000.0);
    float temp = clampedK * 0.01;
    vec3 srgb = vec3(1.0);

    if (temp <= 66.0)
    {
        srgb.r = 1.0;
        srgb.g = (99.4708025861 * log(max(temp, 1.0)) - 161.1195681661) / 255.0;
        srgb.b = temp <= 19.0
                     ? 0.0
                     : (138.5177312231 * log(max(temp - 10.0, 1.0)) - 305.0447927307) / 255.0;
    }
    else
    {
        srgb.r = (329.698727446 * pow(temp - 60.0, -0.1332047592)) / 255.0;
        srgb.g = (288.1221695283 * pow(temp - 60.0, -0.0755148492)) / 255.0;
        srgb.b = 1.0;
    }

    float dimFade = smoothstep(550.0, 1450.0, clampedK);
    return vec3(SrgbChannelToLinear(srgb.r),
                SrgbChannelToLinear(srgb.g),
                SrgbChannelToLinear(srgb.b)) * dimFade;
}

bool IntersectAxisSlab(float origin, float dir, float halfExtent, inout float tMin, inout float tMax)
{
    if (abs(dir) < 1.0e-6)
        return origin >= -halfExtent && origin <= halfExtent;
    float invDir = 1.0 / dir;
    float t0 = (-halfExtent - origin) * invDir;
    float t1 = (halfExtent - origin) * invDir;
    if (t0 > t1)
    {
        float tmp = t0;
        t0 = t1;
        t1 = tmp;
    }
    tMin = max(tMin, t0);
    tMax = min(tMax, t1);
    return tMin <= tMax;
}

bool IntersectShearedBox(vec3 rayOrigin, vec3 rayDir, out float outTMin, out float outTMax)
{
    vec3 halfExtents = max(uFire.BoxHalfExtentsAndTime.xyz, vec3(0.01));
    vec2 shear = clamp(uFire.WindShearAndNoise.xy, vec2(-4.0), vec2(4.0));
    float invBoxHeight = 1.0 / (2.0 * halfExtents.y);

    float originU = (rayOrigin.y + halfExtents.y) * invBoxHeight;
    float dirU = rayDir.y * invBoxHeight;
    vec3 unshearedOrigin = vec3(rayOrigin.x - shear.x * originU,
                                rayOrigin.y,
                                rayOrigin.z - shear.y * originU);
    vec3 unshearedDir = vec3(rayDir.x - shear.x * dirU,
                             rayDir.y,
                             rayDir.z - shear.y * dirU);

    float tMin = -1.0e30;
    float tMax = 1.0e30;
    if (!IntersectAxisSlab(unshearedOrigin.x, unshearedDir.x, halfExtents.x, tMin, tMax))
        return false;
    if (!IntersectAxisSlab(unshearedOrigin.y, unshearedDir.y, halfExtents.y, tMin, tMax))
        return false;
    if (!IntersectAxisSlab(unshearedOrigin.z, unshearedDir.z, halfExtents.z, tMin, tMax))
        return false;
    if (tMax <= 0.0)
        return false;

    outTMin = max(tMin, 0.0);
    outTMax = tMax;
    return outTMax > outTMin;
}

void EvaluateFlamePoint(vec3 localPos, out float outDensity, out float outTemperatureK)
{
    outDensity = 0.0;
    outTemperatureK = 0.0;

    float intensity = clamp(uFire.TemperatureAndShape.w, 0.0, 4.0);
    if (intensity <= 0.0)
        return;

    vec3 halfExtents = max(uFire.BoxHalfExtentsAndTime.xyz, vec3(0.01));
    float u = (localPos.y + halfExtents.y) / (2.0 * halfExtents.y);
    if (u < 0.0 || u > 1.0)
        return;

    vec2 shear = clamp(uFire.WindShearAndNoise.xy, vec2(-4.0), vec2(4.0));
    float px = (localPos.x - shear.x * u) / halfExtents.x;
    float pz = (localPos.z - shear.y * u) / halfExtents.z;

    float noiseScale = max(uFire.WindShearAndNoise.z, 0.05);
    float warpStrength = clamp(uFire.WindShearAndNoise.w, 0.0, 4.0);
    float rise = uFire.DynamicsAndOptical.x * uFire.BoxHalfExtentsAndTime.w;
    float seedOffset = uFire.SeedAndSteps.x * 13.7;

    vec3 warpCoord = vec3(px * noiseScale + seedOffset,
                          u * noiseScale * 1.4 - rise,
                          pz * noiseScale - seedOffset * 0.5);
    float warpX = FlameFbm(warpCoord) - 0.5;
    float warpZ = FlameFbm(warpCoord + vec3(7.1, 3.4, -5.2)) - 0.5;
    float warpAmount = warpStrength * (0.25 + 0.95 * u);

    float warpedX = px + warpX * warpAmount;
    float warpedZ = pz + warpZ * warpAmount;
    float radial = length(vec2(warpedX, warpedZ));

    float taperPower = max(uFire.TemperatureAndShape.z, 0.25);
    float envelopeRadius = pow(max(1.0 - u, 0.0), taperPower * 0.55);
    float baseFade = smoothstep(0.0, 0.08, u);
    float tipFade = 1.0 - smoothstep(0.75, 1.0, u);
    float shell = 1.0 - smoothstep(envelopeRadius * 0.25, max(envelopeRadius, 0.02), radial);

    float detailNoise = FlameFbm(vec3(warpedX * noiseScale * 1.6,
                                      u * noiseScale * 2.2 - rise * 1.35,
                                      warpedZ * noiseScale * 1.6));
    float eroded = max(0.0, shell * (0.45 + 0.85 * detailNoise) - 0.14 * u);
    float density = eroded * baseFade * tipFade * max(uFire.DynamicsAndOptical.y, 0.0) * intensity;
    if (density <= 0.0)
        return;

    float minK = clamp(uFire.TemperatureAndShape.x, 500.0, 12000.0);
    float maxK = max(minK, clamp(uFire.TemperatureAndShape.y, 500.0, 12000.0));
    float heatFactor = clamp((1.0 - u * 0.65) * (0.65 + 0.55 * shell) * (0.75 + 0.45 * detailNoise), 0.0, 1.0);

    outDensity = density;
    outTemperatureK = mix(minK, maxK, heatFactor);
}

void main()
{
    vec3 rayVec = inLocalPosition - inLocalRayOrigin;
    float rayLen = length(rayVec);
    if (rayLen < 1.0e-6)
    {
        outColor = vec4(0.0);
        return;
    }

    vec3 rayDir = rayVec / rayLen;
    float tMin = 0.0;
    float tMax = 0.0;
    if (!IntersectShearedBox(inLocalRayOrigin, rayDir, tMin, tMax))
    {
        outColor = vec4(0.0);
        return;
    }

    int steps = clamp(int(uFire.SeedAndSteps.y + 0.5), 1, 128);
    float stepSize = (tMax - tMin) / float(steps);
    float absorption = max(uFire.DynamicsAndOptical.z, 0.0);
    float emission = max(uFire.DynamicsAndOptical.w, 0.0);

    float transmittance = 1.0;
    vec3 radiance = vec3(0.0);

    for (int i = 0; i < steps; ++i)
    {
        if (transmittance < 0.005)
            break;

        float t = tMin + (float(i) + 0.5) * stepSize;
        vec3 samplePos = inLocalRayOrigin + rayDir * t;

        float density = 0.0;
        float temperatureK = 0.0;
        EvaluateFlamePoint(samplePos, density, temperatureK);
        if (density <= 0.0)
            continue;

        vec3 color = EvaluateBlackbodyLinear(temperatureK);
        radiance += color * (transmittance * density * emission * stepSize);
        transmittance *= exp(-density * absorption * stepSize);
    }

    transmittance = clamp(transmittance, 0.0, 1.0);
    outColor = vec4(max(radiance, vec3(0.0)), clamp(1.0 - transmittance, 0.0, 1.0));
}
