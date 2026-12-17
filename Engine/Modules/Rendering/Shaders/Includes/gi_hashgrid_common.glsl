// Common hash-grid radiance cache and L1 SH screen-probe helpers for Lucia GI-1.0.
// Included by gi_hashgrid_{inject,resolve}.comp and gi_screen_probes_{trace,interpolate}.comp.

const float kGiPi = 3.14159265359;
const float kGiRadianceScale = 1024.0;
const float kGiLodHysteresisBand = 0.15;
const uint kGiMaxProbes = 16u;

struct HashGridCellGPU
{
    uint keyHashLo;
    uint keyHashHi;
    float radianceR;
    float radianceG;
    float radianceB;
    uint sampleCount;
    uint accumR;
    uint accumG;
    uint accumB;
    uint accumCount;
    uint lastUsedFrame;
    float confidence;
    float shortMeanR;
    float shortMeanG;
    float shortMeanB;
    float variance;
    float inconsistency;
    float vbbr;
    float pad0;
    float pad1;
};

struct ScreenProbeGPU
{
    vec4 positionAndDepth;   // xyz = world position, w = linear depth (> 0 valid)
    vec4 normalAndValidity;  // xyz = world normal, w = valid flag (1.0 valid, 0.0 empty)
    vec4 shR;                // L1 SH (c0, c1_y, c2_z, c3_x) for Red channel
    vec4 shG;                // L1 SH (c0, c1_y, c2_z, c3_x) for Green channel
    vec4 shB;                // L1 SH (c0, c1_y, c2_z, c3_x) for Blue channel
};

uint GE_GiHashMix32(uint v)
{
    v ^= v >> 16u;
    v *= 0x7feb352du;
    v ^= v >> 15u;
    v *= 0x846ca68bu;
    v ^= v >> 16u;
    return v;
}

void GE_GiComputeLodBand(
    vec3 worldPos,
    vec3 cameraPos,
    float baseCellSize,
    out uint lodPrimary,
    out uint lodSecondary,
    out float blendToSecondary)
{
    float safeBase = max(baseCellSize, 1e-4);
    float dist = length(worldPos - cameraPos);
    float ratio = max(dist / (safeBase * 32.0), 1.0);
    float fLod = clamp(log2(ratio), 0.0, 7.0);
    lodPrimary = uint(floor(fLod));
    float frac = fLod - float(lodPrimary);
    if (lodPrimary < 7u && frac > (1.0 - kGiLodHysteresisBand))
    {
        lodSecondary = lodPrimary + 1u;
        blendToSecondary = clamp((frac - (1.0 - kGiLodHysteresisBand)) / kGiLodHysteresisBand, 0.0, 1.0);
    }
    else
    {
        lodSecondary = lodPrimary;
        blendToSecondary = 0.0;
    }
}

uint GE_GiComputeLod(vec3 worldPos, vec3 cameraPos, float baseCellSize)
{
    float safeBase = max(baseCellSize, 1e-4);
    float dist = length(worldPos - cameraPos);
    float ratio = max(dist / (safeBase * 32.0), 1.0);
    int rawLod = int(floor(log2(ratio)));
    return uint(clamp(rawLod, 0, 7));
}

uvec2 GE_GiComputeKeyForLod(vec3 worldPos, vec3 worldNormal, uint lod, float baseCellSize)
{
    float safeBase = max(baseCellSize, 1e-4);
    float cellSize = safeBase * float(1u << lod);
    float nLenSq = dot(worldNormal, worldNormal);
    vec3 biasNormal = (nLenSq > 1e-6) ? (worldNormal * inversesqrt(nLenSq)) : vec3(0.0);
    vec3 biasedPos = worldPos + biasNormal * (0.05 * cellSize);
    ivec3 cellCoord = ivec3(floor(biasedPos / cellSize));

    float ax = abs(worldNormal.x);
    float ay = abs(worldNormal.y);
    float az = abs(worldNormal.z);
    uint normalOctant = 0u;
    if (ax >= ay && ax >= az)
    {
        normalOctant = (worldNormal.x >= 0.0) ? 0u : 1u;
    }
    else if (ay >= ax && ay >= az)
    {
        normalOctant = (worldNormal.y >= 0.0) ? 2u : 3u;
    }
    else
    {
        normalOctant = (worldNormal.z >= 0.0) ? 4u : 5u;
    }

    uint ux = uint(cellCoord.x);
    uint uy = uint(cellCoord.y);
    uint uz = uint(cellCoord.z);
    uint meta = (lod << 4u) | normalOctant;

    uint hLo = GE_GiHashMix32(ux ^ 0x9e3779b9u);
    hLo = GE_GiHashMix32(hLo ^ (uy * 0x85ebca6bu));
    hLo = GE_GiHashMix32(hLo ^ (uz * 0xc2b2ae35u));
    hLo = GE_GiHashMix32(hLo ^ meta);
    hLo |= 1u;

    uint hHi = GE_GiHashMix32((ux * 0x27d4eb2du) ^ 0x165667b1u);
    hHi = GE_GiHashMix32(hHi ^ (uy * 0x9e3779b1u));
    hHi = GE_GiHashMix32(hHi ^ (uz * 0x85ebca77u));
    hHi = GE_GiHashMix32(hHi ^ (meta * 0x45d9f3bu));

    return uvec2(hLo, hHi);
}

// Matches Lucia::Engine::Rendering::ComputeHashGridKey bit-for-bit.
uvec2 GE_GiComputeKey(vec3 worldPos, vec3 worldNormal, vec3 cameraPos, float baseCellSize)
{
    uint lod = GE_GiComputeLod(worldPos, cameraPos, baseCellSize);
    return GE_GiComputeKeyForLod(worldPos, worldNormal, lod, baseCellSize);
}

vec4 GE_GiEvalShBasis(vec3 dir)
{
    return vec4(
        0.28209479,
        0.48860251 * dir.y,
        0.48860251 * dir.z,
        0.48860251 * dir.x);
}

// Ramamoorthi 2001 L1 SH diffuse irradiance convolution (A0 = pi, A1 = 2*pi/3).
vec3 GE_GiEvalShIrradiance(vec4 shR, vec4 shG, vec4 shB, vec3 normal)
{
    vec4 basis = GE_GiEvalShBasis(normal);
    vec4 conv = vec4(kGiPi, (2.0 * kGiPi) / 3.0, (2.0 * kGiPi) / 3.0, (2.0 * kGiPi) / 3.0) * basis;
    return max(vec3(dot(shR, conv), dot(shG, conv), dot(shB, conv)), vec3(0.0));
}

// Uniform hemisphere direction around worldNormal from R2/Fibonacci sequence sample u in [0,1)^2.
vec3 GE_GiSampleUniformHemisphere(vec2 u, vec3 worldNormal)
{
    float cosTheta = clamp(1.0 - u.x, 0.0, 1.0);
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    float phi = 2.0 * kGiPi * u.y;
    vec3 localDir = vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);

    vec3 up = (abs(worldNormal.z) < 0.999) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, worldNormal));
    vec3 bitangent = cross(worldNormal, tangent);
    return normalize(tangent * localDir.x + bitangent * localDir.y + worldNormal * localDir.z);
}
