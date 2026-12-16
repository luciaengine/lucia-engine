// Sheared-height lawn / mid-range grass impostor atlas marcher (16 azimuths x 12 cot(elevation) slopes).
// Adapted from SamG-Coder/SmartImposter (MIT License; see THIRD_PARTY_NOTICES.md).

#ifndef GE_TERRAIN_LAWN_IMPOSTOR_GLSL
#define GE_TERRAIN_LAWN_IMPOSTOR_GLSL

const float kLawnAzimuthCount = 16.0;
const float kLawnSlopeCount = 12.0;
const float kLawnMinCot = 0.19438;
const float kLawnMaxCot = 23.8593;
const float kLawnTileWorldMeters = 1.5;
const float kLawnSlabAspect = 0.30;
const float kLawnMaxMip = 4.0;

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

// Evaluates the 16x12 sheared-height lawn atlas at world XZ using pre-hoisted derivatives `tileDdx`/`tileDdy`.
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

    vec2 grid = LawnViewToGrid(viewDirLocal);
    float azIdx = mod(floor(grid.x + 0.5), kLawnAzimuthCount);
    float slIdx = clamp(floor(grid.y + 0.5), 0.0, kLawnSlopeCount - 1.0);

    float rayCot = LawnSlopeToCot(slIdx);
    float azRad = (azIdx / kLawnAzimuthCount) * 6.28318530718;
    vec2 viewHoriz = vec2(cos(azRad), sin(azRad));
    vec2 trueHoriz = viewDirLocal.xz / max(viewDirLocal.y, 0.04);
    vec2 topUv = worldXZ / kLawnTileWorldMeters + trueHoriz * kLawnSlabAspect;
    // Residual shear offset between exact view ray and quantized atlas direction across the blade slab.
    vec2 shearDelta = (trueHoriz - viewHoriz * rayCot) * kLawnSlabAspect;

    const int kMarchSteps = 4;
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
            vec2 refinedUv = LawnTileAtlasUV(azIdx, slIdx, topUv - shearDelta * refinedFrac, mipTileTexels);
            bestAtlasUv = refinedUv;
            bestMap1 = textureLod(GE_BTEX_UNIFORM(map1Bindless, GE_TS_CLAMP), bestAtlasUv, mipLevel);
            break;
        }
        prevRayH = rayH;
        prevHeight = m1.b;
        bestAtlasUv = atlasUv;
        bestMap1 = m1;
    }

    vec4 bestMap0 = textureLod(GE_BTEX_UNIFORM(map0Bindless, GE_TS_CLAMP), bestAtlasUv, mipLevel);
    result.Map0 = bestMap0;
    result.Map1 = bestMap1;
    result.HitHeight = bestMap1.b;
    result.Coverage = bestMap0.a;
    return result;
}

#endif // GE_TEXTURE_ARRAYS_DECLARED && !GE_COMPAT_PROFILE

#endif // GE_TERRAIN_LAWN_IMPOSTOR_GLSL
