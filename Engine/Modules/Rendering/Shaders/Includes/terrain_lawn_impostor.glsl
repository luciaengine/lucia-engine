// Sheared-height lawn / mid-range grass impostor atlas marcher (16 azimuths x 12 cot(elevation) slopes).
// Adapted from SamG-Coder/SmartImposter (MIT License; see THIRD_PARTY_NOTICES.md).

#ifndef GE_TERRAIN_LAWN_IMPOSTOR_GLSL
#define GE_TERRAIN_LAWN_IMPOSTOR_GLSL

#include "Includes/integer_hash.glsl"

const float kLawnAzimuthCount = 16.0;
const float kLawnSlopeCount = 12.0;
const float kLawnMinCot = 0.19438;
const float kLawnMaxCot = 23.8593;
const float kLawnTileWorldMeters = 1.5;
const float kLawnHexCellMeters = kLawnTileWorldMeters * 2.4;
const float kLawnSlabAspect = 0.30;
const float kLawnMaxMip = 4.0;

// Exact 90-degree increments preserve tile mip footprint and map cleanly onto the 16-azimuth atlas.
vec2 LawnRot90(vec2 v, uint rot90)
{
    if (rot90 == 1u) return vec2(-v.y, v.x);
    if (rot90 == 2u) return vec2(-v.x, -v.y);
    if (rot90 == 3u) return vec2(v.y, -v.x);
    return v;
}

vec2 LawnInvRot90(vec2 v, uint rot90)
{
    if (rot90 == 1u) return vec2(v.y, -v.x);
    if (rot90 == 2u) return vec2(-v.x, -v.y);
    if (rot90 == 3u) return vec2(-v.y, v.x);
    return v;
}

float LawnSlopeToCot(float slopeCoord)
{
    float t = clamp(slopeCoord, 0.0, kLawnSlopeCount - 1.0) / (kLawnSlopeCount - 1.0);
    return kLawnMinCot * pow(kLawnMaxCot / kLawnMinCot, t);
}

// Maps tangent-space view vector (+Y along terrain normal) to continuous (azimuth [0, 16), slope [0, 11]) grid coords.
vec2 LawnViewToGrid(vec3 viewDirLocal)
{
    float azAngle = atan(viewDirLocal.z, viewDirLocal.x);
    float azUnit = fract(azAngle * 0.15915494309);
    float azCoord = azUnit * kLawnAzimuthCount;

    float horiz = length(viewDirLocal.xz);
    float cotElev = horiz / max(viewDirLocal.y, 0.025);
    float slopeUnit = clamp(log(max(cotElev, kLawnMinCot) / kLawnMinCot) / log(kLawnMaxCot / kLawnMinCot), 0.0, 1.0);
    float slopeCoord = slopeUnit * (kLawnSlopeCount - 1.0);
    return vec2(azCoord, slopeCoord);
}

// Maps wrapped tile UV onto tile (azIdx, slIdx) in the 16 x 12 atlas with half-texel inset at the active mip.
vec2 LawnTileAtlasUV(float azIdx, float slIdx, vec2 wrappedUv, float mipTileTexels)
{
    float margin = 0.5 / max(mipTileTexels, 4.0);
    vec2 local = mix(vec2(margin), vec2(1.0 - margin), fract(wrappedUv));
    return (vec2(azIdx, slIdx) + local) / vec2(kLawnAzimuthCount, kLawnSlopeCount);
}

// Blade-by-blade near handoff band aligned to real grass mesh fadeout plus far range roll-off.
float LawnHandoffWeight(float distanceToCamera, float grassRange, float bladeHeight, float bladeHash)
{
    float h = clamp(bladeHeight, 0.1, 2.0);
    float handoffStart = clamp(max(10.0, 18.0 * h), 8.0, max(grassRange * 0.25, 8.0));
    float handoffEnd = clamp(handoffStart * 2.0, handoffStart + 6.0, max(grassRange * 0.55, handoffStart + 6.0));
    float bladeThreshold = mix(handoffStart, handoffEnd, clamp(bladeHash, 0.0, 1.0));
    float nearIn = smoothstep(bladeThreshold - 3.0, bladeThreshold + 3.0, distanceToCamera);
    float farOut = 1.0 - smoothstep(max(grassRange * 0.80, handoffEnd + 4.0), max(grassRange, handoffEnd + 8.0),
                                    distanceToCamera);
    return nearIn * farOut;
}

float LawnMinHandoffDistance(float grassRange, float bladeHeight)
{
    float h = clamp(bladeHeight, 0.1, 2.0);
    return clamp(max(10.0, 18.0 * h), 8.0, max(grassRange * 0.25, 8.0)) - 3.0;
}

#if defined(GE_TEXTURE_ARRAYS_DECLARED) && !defined(GE_COMPAT_PROFILE)

struct LawnMarchSample
{
    vec4 Map0; // R = blade t, G = sky AO, B = blade hash, A = coverage
    vec4 Map1; // RG = tangent normal XZ, B = sheared hit height, A = tip weight
    float HitHeight;
    float Coverage;
};

// Marches one hash-rotated, hash-offset tile vertex in the 16x12 sheared-height lawn atlas.
void LawnMarchTileVertex(uint map0Bindless, uint map1Bindless, vec2 worldXZ, vec2 hexCenterWS,
                         ivec2 vertexId, vec3 viewDirLocal, float mipLevel, float mipTileTexels,
                         out vec4 outMap0, out vec4 outMap1)
{
    uint h = GE_HashU32(uint(vertexId.x) ^ (uint(vertexId.y) * 0x9E3779B9u) ^ 0x85EBCA6Bu);
    uint rot90 = h & 3u;
    vec2 hashOffset = vec2(GE_HashUnit(h ^ 0x27D4EB2Du), GE_HashUnit(h ^ 0x165667B1u));

    vec2 rotViewXZ = LawnRot90(viewDirLocal.xz, rot90);
    vec3 rotViewLocal = vec3(rotViewXZ.x, viewDirLocal.y, rotViewXZ.y);
    vec2 grid = LawnViewToGrid(rotViewLocal);
    float azIdx = mod(floor(grid.x + 0.5), kLawnAzimuthCount);
    float slIdx = clamp(floor(grid.y + 0.5), 0.0, kLawnSlopeCount - 1.0);

    float rayCot = LawnSlopeToCot(slIdx);
    float azRad = (azIdx / kLawnAzimuthCount) * 6.28318530718;
    vec2 viewHoriz = vec2(cos(azRad), sin(azRad));
    vec2 trueHoriz = rotViewXZ / max(viewDirLocal.y, 0.04);
    vec2 localTileUv = LawnRot90((worldXZ - hexCenterWS) / kLawnTileWorldMeters, rot90) + hashOffset;
    vec2 topUv = localTileUv + trueHoriz * kLawnSlabAspect;
    // Residual shear offset between exact view ray and quantized atlas direction across the blade slab.
    vec2 shearDelta = (trueHoriz - viewHoriz * rayCot) * kLawnSlabAspect;

    const int kMarchSteps = 3;
    vec2 bestAtlasUv = LawnTileAtlasUV(azIdx, slIdx, topUv - shearDelta, mipTileTexels);
    vec4 bestMap1 = textureLod(GE_BTEX_UNIFORM(map1Bindless, GE_TS_CLAMP), bestAtlasUv, mipLevel);
    float prevRayH = 1.0;
    float prevHeight = 0.0;

    for (int stepIdx = 0; stepIdx < kMarchSteps; ++stepIdx)
    {
        float frac = (float(stepIdx) + 0.5) / float(kMarchSteps);
        float rayH = 1.0 - frac;
        vec2 sampleUv = topUv - shearDelta * frac;
        vec2 atlasUv = LawnTileAtlasUV(azIdx, slIdx, sampleUv, mipTileTexels);
        vec4 m1 = textureLod(GE_BTEX_UNIFORM(map1Bindless, GE_TS_CLAMP), atlasUv, mipLevel);
        if (m1.b >= rayH)
        {
            // Single linear refinement between previous and current step on first front-crossing hit.
            float gapBefore = max(prevRayH - prevHeight, 1e-4);
            float gapAfter = max(m1.b - rayH, 0.0);
            float refine = clamp(gapBefore / (gapBefore + gapAfter), 0.0, 1.0);
            float refinedFrac = mix(float(stepIdx) / float(kMarchSteps), frac, refine);
            bestAtlasUv = LawnTileAtlasUV(azIdx, slIdx, topUv - shearDelta * refinedFrac, mipTileTexels);
            bestMap1 = textureLod(GE_BTEX_UNIFORM(map1Bindless, GE_TS_CLAMP), bestAtlasUv, mipLevel);
            break;
        }
        prevRayH = rayH;
        prevHeight = m1.b;
        bestAtlasUv = atlasUv;
        bestMap1 = m1;
    }

    outMap0 = textureLod(GE_BTEX_UNIFORM(map0Bindless, GE_TS_CLAMP), bestAtlasUv, mipLevel);
    vec2 nXZ = bestMap1.rg * 2.0 - 1.0;
    vec2 worldNXZ = LawnInvRot90(nXZ, rot90);
    outMap1 = vec4(worldNXZ * 0.5 + 0.5, bestMap1.b, bestMap1.a);
}

// Evaluates the 16x12 sheared-height lawn atlas using hex-lattice stochastic tiling (random
// offset + 90-degree rotation per hex vertex) and pre-hoisted derivatives `tileDdx`/`tileDdy`
// so mid-range grass shows zero periodic grid stripes.
LawnMarchSample LawnMarchAtlas(uint map0Bindless, uint map1Bindless, vec2 worldXZ, vec3 viewDirLocal,
                               vec2 tileDdx, vec2 tileDdy)
{
    LawnMarchSample result;
    result.Map0 = vec4(0.0);
    result.Map1 = vec4(0.5, 0.5, 0.0, 0.0);
    result.HitHeight = 0.0;
    result.Coverage = 0.0;

    ivec2 atlasSize = textureSize(GE_BTEX_UNIFORM(map0Bindless, GE_TS_CLAMP), 0);
    float baseTileTexels = max(float(atlasSize.x) / kLawnAzimuthCount, 4.0);
    vec2 dxTex = tileDdx * baseTileTexels;
    vec2 dyTex = tileDdy * baseTileTexels;
    float mipLevel = clamp(0.5 * log2(max(1.0, max(dot(dxTex, dxTex), dot(dyTex, dyTex)))), 0.0, kLawnMaxMip);
    float mipTileTexels = max(baseTileTexels * exp2(-mipLevel), 4.0);

    // Dual simplex triangle lattice covering the plane with ~3.6 m hex cells.
    vec2 st = worldXZ / kLawnHexCellMeters;
    vec2 skew = vec2(st.x - st.y * 0.57735026919, st.y * 1.15470053838);
    ivec2 base = ivec2(floor(skew));
    vec2 f = fract(skew);

    ivec2 v0 = base;
    ivec2 v1;
    ivec2 v2 = base + ivec2(1, 1);
    float bw0, bw1, bw2;
    if (f.x >= f.y)
    {
        v1 = base + ivec2(1, 0);
        bw0 = 1.0 - f.x;
        bw1 = f.x - f.y;
        bw2 = f.y;
    }
    else
    {
        v1 = base + ivec2(0, 1);
        bw0 = 1.0 - f.y;
        bw1 = f.y - f.x;
        bw2 = f.x;
    }

    float w0 = pow(max(bw0, 0.0), 2.2);
    float w1 = pow(max(bw1, 0.0), 2.2);
    float w2 = pow(max(bw2, 0.0), 2.2);
    float wNorm = max(w0 + w1 + w2, 1e-5);
    w0 /= wNorm;
    w1 /= wNorm;
    w2 /= wNorm;

    ivec2 verts[3] = ivec2[3](v0, v1, v2);
    float weights[3] = float[3](w0, w1, w2);

    vec4 accMap0 = vec4(0.0);
    vec4 accMap1 = vec4(0.0);
    vec4 plainMap0 = vec4(0.0);
    vec4 plainMap1 = vec4(0.0);
    float hWeightSum = 0.0;
    float pWeightSum = 0.0;

    for (int i = 0; i < 3; ++i)
    {
        float wk = weights[i];
        if (wk < 0.02)
            continue;
        ivec2 vid = verts[i];
        vec2 centerWS = vec2(float(vid.x) + float(vid.y) * 0.5, float(vid.y) * 0.86602540378) * kLawnHexCellMeters;
        vec4 m0;
        vec4 m1;
        LawnMarchTileVertex(map0Bindless, map1Bindless, worldXZ, centerWS, vid, viewDirLocal,
                            mipLevel, mipTileTexels, m0, m1);
        float hw = wk * (0.35 + m0.a * (0.4 + 0.6 * m0.r));
        accMap0 += m0 * hw;
        accMap1 += m1 * hw;
        hWeightSum += hw;
        plainMap0 += m0 * wk;
        plainMap1 += m1 * wk;
        pWeightSum += wk;
    }

    if (hWeightSum > 1e-4)
    {
        result.Map0 = accMap0 / hWeightSum;
        result.Map1 = accMap1 / hWeightSum;
    }
    else if (pWeightSum > 1e-4)
    {
        result.Map0 = plainMap0 / pWeightSum;
        result.Map1 = plainMap1 / pWeightSum;
    }
    result.HitHeight = result.Map1.b;
    result.Coverage = result.Map0.a;
    return result;
}

#endif // GE_TEXTURE_ARRAYS_DECLARED && !GE_COMPAT_PROFILE

#endif // GE_TERRAIN_LAWN_IMPOSTOR_GLSL
