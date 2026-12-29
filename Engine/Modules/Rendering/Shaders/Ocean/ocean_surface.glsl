// The sea's EvaluateSurface: it cuts the clip holes, resolves the water-body materials, gathers the
// sea's inputs and defines the hooks over its own textures, then shades through Water/water_shading.glsl.

#include "Ocean/ocean_common.glsl"
// The upper hemisphere uses the same azimuth and elevation as the cloud panorama producer.
// Wrap longitude and clamp latitude to texel centers so the zenith cannot bleed into the horizon.
layout(set = 2, binding = 32) uniform texture2D uOceanCloudPanoramaTex;
vec4 OceanCloudReflection(vec3 direction, out bool captured)
{
    captured = GE_OCEAN_CLOUD_REFLECTION && uCloudPanoramaMode == 2u;
    if (!GE_OCEAN_CLOUD_REFLECTION || uCloudPanoramaMode == 0u || direction.y <= 0.0)
        return vec4(0.0, 0.0, 0.0, 1.0);
    float z = abs(direction.x) + abs(direction.z) > 1e-6 ? direction.z : 1e-6;
    float u = atan(direction.x, z) / 6.28318530718 + 0.5;
    float v = 1.0 - asin(clamp(direction.y, 0.0, 1.0)) / 1.57079632679;
    float halfRow = 0.5 / float(textureSize(sampler2D(uOceanCloudPanoramaTex, uOceanRepeatSampler), 0).y);
    return textureLod(sampler2D(uOceanCloudPanoramaTex, uOceanRepeatSampler),
                      vec2(u, clamp(v, halfRow, 1.0 - halfRow)), 0.0);
}

#define GE_WATER_CLOUD_REFLECTION OceanCloudReflection
#include "Water/water_shading.glsl"
#include "Ocean/ocean_surface_material.glsl"
#include "Includes/masked_bilinear.glsl"
#include "Includes/ocean_surface_detail.glsl"

// Requires: Includes/surface_io.glsl (included by the adapter)

// Keep refraction's color footprint on the same depth surface. Ordinary bilinear
// filtering pulls bright sky across an object edge even when the depth lookup
// selects that object, leaving a pale contour after shallow-water extinction.
// Used when the scene-color grab matches the view depth (multisampled resolve or single-sample copy).
vec3 OceanRefractionColor(vec2 uv, float referenceDepth)
{
#if defined(GE_COMPAT_PROFILE)
    // The compatibility profile has no scene-color grab.
    return vec3(0.0);
#else
    ivec2 extent = textureSize(uOceanSceneColor, 0);
    vec2 at = uv * vec2(extent) - 0.5;
    ivec2 base = ivec2(floor(at));
    vec2 blend = fract(at);
    float tolerance = max(referenceDepth * 0.005, 1e-6);
    vec4 keep = vec4(0.0);
    for (int tap = 0; tap < 4; ++tap)
    {
        ivec2 texel = clamp(base + ivec2(tap & 1, tap >> 1), ivec2(0), extent - 1);
        float depth = texelFetch(ge_sceneDepth, GE_ScreenTexel((vec2(texel) + 0.5) / vec2(extent)), 0).r;
        keep[tap] = step(abs(depth - referenceDepth), tolerance);
    }
    if (dot(keep, vec4(1.0)) <= 0.0)
        return texelFetch(uOceanSceneColor, clamp(ivec2(floor(uv * vec2(extent))), ivec2(0), extent - 1), 0).rgb;
    vec4 weights = GE_MaskedBilinearWeights(blend, keep);
    vec3 color = vec3(0.0);
    for (int tap = 0; tap < 4; ++tap)
        color += texelFetch(uOceanSceneColor, clamp(base + ivec2(tap & 1, tap >> 1), ivec2(0), extent - 1), 0).rgb *
                 weights[tap];
    return color;
#endif
}

#if !defined(GE_COMPAT_PROFILE)
// 1 when the main view sees water at all four screen pixels around `screenUV` (a capture texel's center in the
// jittered raster), else 0. The gather is sized by the depth target, as the ge_sceneDepth binding requires.
float OceanCaptureTexelOverWater(vec2 screenUV, vec2 depthSize, OceanRayTerms terms, float waterHeightOverEye)
{
    vec4 rawDepth = textureGather(ge_sceneDepth, OceanDepthGatherUV(screenUV, depthSize), 0);
    return OceanScreenPixelsOverWater(screenUV, depthSize, rawDepth, terms, waterHeightOverEye);
}

// The planar capture at a capture UV, without the capture texels that cover land: they hold the scene behind the
// shore. The plain bilinear sample where all four lie over water; vec4(0) where none does. `jitterUV` is this
// frame's TAA jitter in screen UV: the scene depth has it, the capture does not.
vec4 OceanSamplePlanarReflection(vec2 reflUV, float waterHeightOverEye, vec2 jitterUV)
{
    ivec2 extent = textureSize(uOceanReflection, 0);
    vec2 at = reflUV * vec2(extent) - 0.5;
    ivec2 base = ivec2(floor(at));
    // The capture clears to (0, 0, 0, 0) and opaque draws write alpha 1. When all four
    // bilinear texels have alpha 0 (pure sky), any masked blend is vec4(0) identically,
    // skipping all four scene-depth gathers and 16 inverse-projection ray-plane tests.
    vec2 gatherUV = (vec2(base) + 1.0) / vec2(extent);
    if (dot(textureGather(uOceanReflection, gatherUV, 3), vec4(1.0)) <= 0.0)
        return vec4(0.0);
    vec2 depthSize = vec2(textureSize(ge_sceneDepth, 0));
    OceanRayTerms terms = OceanMakeRayTerms(ge_invProj, (ge_viewRel * vec4(0.0, 1.0, 0.0, 0.0)).xyz);
    vec4 keep = vec4(0.0);
    for (int tap = 0; tap < 4; ++tap)
    {
        vec2 captureUV = (vec2(clamp(base + ivec2(tap & 1, tap >> 1), ivec2(0), extent - 1)) + 0.5) / vec2(extent);
        // The capture renders with a flipped viewport: its V is the screen's 1 - V.
        keep[tap] = OceanCaptureTexelOverWater(vec2(captureUV.x, 1.0 - captureUV.y) + jitterUV, depthSize, terms,
                                               waterHeightOverEye);
    }
    if (all(greaterThan(keep, vec4(0.0))))
        return texture(uOceanReflection, reflUV);
    vec4 weights = GE_MaskedBilinearWeights(at - vec2(base), keep);
    vec4 planar = vec4(0.0);
    for (int tap = 0; tap < 4; ++tap)
        planar += texelFetch(uOceanReflection, clamp(base + ivec2(tap & 1, tap >> 1), ivec2(0), extent - 1), 0) *
                  weights[tap];
    return planar;
}
#endif // GE_COMPAT_PROFILE

#if !defined(GE_COMPAT_PROFILE)
layout(set = 2, binding = 28) uniform texture2DArray uOceanShadowsTex;
#define uOceanShadows sampler2DArray(uOceanShadowsTex, ge_linearClampSampler)
layout(std430, set = 2, binding = 29) readonly buffer OceanShadowInfo
{
    vec4 oceanShadowTiles[7];
    uvec4 oceanShadowMeta;
    vec4 oceanShadowChannels;
};
#endif
bool OceanAccumulatedShadowAvailable()
{
#if defined(GE_COMPAT_PROFILE)
    return false;
#else
    return oceanShadowChannels.z >= 0.5;
#endif
}
vec2 OceanAccumulatedShadow(vec2 xz, float fallback)
{
#if !defined(GE_COMPAT_PROFILE)
    if (!OceanAccumulatedShadowAvailable())
        return vec2(fallback);
    uint lodCount = min(oceanShadowMeta.x, 7u);
    float shadowRes = float(textureSize(uOceanShadows, 0).x);
    for (uint lod = 0u; lod < lodCount; ++lod)
    {
        vec4 tile = oceanShadowTiles[lod];
        vec2 uv = (xz - tile.xy) / (tile.z * shadowRes);
        if (all(greaterThan(uv, vec2(0.01))) && all(lessThan(uv, vec2(0.99))))
        {
            vec2 lit = texture(uOceanShadows, vec3(uv, lod)).rg;
            if (lod + 1u < oceanShadowMeta.x)
            {
                vec4 coarseTile = oceanShadowTiles[lod + 1u];
                vec2 coarseUV = (xz - coarseTile.xy) / (coarseTile.z * shadowRes);
                vec2 coarse = texture(uOceanShadows, vec3(coarseUV, lod + 1u)).rg;
                float edge = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y));
                lit = mix(coarse, lit, smoothstep(0.01, 0.1, edge));
            }
            return clamp(1.0 - (1.0 - lit) * oceanShadowChannels.xy, 0.0, 1.0);
        }
    }
#endif
    return vec2(fallback);
}

// Foam bubble value at a pre-scaled UV: the water-body material's foam texture (red
// channel), else the ocean's, else the procedural foam of the shared shading. Every
// foam read of the shading (dissolve, tint, bubble underlayer) takes it.
float OceanFoamBubble(vec2 p, WaterFoamOffset offset, float time)
{
#if !defined(GE_COMPAT_PROFILE)
    if (GE_OCEAN_WATER_MATERIALS && oceanHasMaterial)
    {
        if (oceanFoamTexture != 0xffffffffu)
            return texture(GE_BTEX(oceanFoamTexture, GE_TS_REPEAT), p + offset.Texture).r;
        return WaterProceduralFoam(p, offset, time);
    }
    if (uFoamTextureAvailable != 0u)
        return texture(uOceanFoamBubble, p + offset.Texture).r;
#endif
    return WaterProceduralFoam(p, offset, time);
}

// True when this fragment's foam comes from an assigned texture: the water-body
// material's, else the ocean's. The textured foam path (flow-advected pattern,
// lace tone, relief, submerged bubbles) is tuned for a texture; without one the
// procedural foam keeps its own path whatever the detail normal does.
bool OceanFoamTextureAssigned()
{
#if !defined(GE_COMPAT_PROFILE)
    if (GE_OCEAN_WATER_MATERIALS && oceanHasMaterial)
        return oceanFoamTexture != 0xffffffffu;
    return uFoamTextureAvailable != 0u;
#else
    return false;
#endif
}

// --- The sea's hooks of the water shading ---

vec3 WaterSampleRefraction(vec2 screenUV, float referenceDepth)
{
#if defined(GE_COMPAT_PROFILE)
    return vec3(0.0);
#else
    return uRefractionFlags.y != 0u ? OceanRefractionColor(screenUV, referenceDepth)
                                    : texture(uOceanSceneColor, screenUV).rgb;
#endif
}

float WaterFoamPattern(vec2 p, WaterFoamOffset offset, float time)
{
    return OceanFoamBubble(p, offset, time);
}

// The pattern frame hooks: the view's frame reads the view's parameters; another frame is the index of a water
// material with scales of its own, which reads the pattern frame of its record.
WaterFoamOffset WaterFoamPatternOffset(uint read)
{
    // A textured read (4, 5) takes the cells of the untextured read of its layer (2, 3).
    uint cellRead = read < kWaterFoamCoverageTextured ? read : read - 2u;
    WaterFoamOffset offset;
#if !defined(GE_COMPAT_PROFILE)
    if (GE_OCEAN_WATER_MATERIALS && waterPatternFrame != kWaterViewPatternFrame)
    {
        offset.Texture = oceanMaterials[waterPatternFrame].patternFrame.foamTextureOffset[read];
        offset.Macro = oceanMaterials[waterPatternFrame].patternFrame.foamCellOffset[2u * cellRead];
        offset.Micro = oceanMaterials[waterPatternFrame].patternFrame.foamCellOffset[2u * cellRead + 1u];
        return offset;
    }
#endif
    offset.Texture = uFoamTextureOffset[read];
    offset.Macro = uFoamCellOffset[2u * cellRead];
    offset.Micro = uFoamCellOffset[2u * cellRead + 1u];
    return offset;
}

vec2 WaterDetailNormalOffset(int level)
{
    int tileLevel = clamp(level, 0, GE_OCEAN_DETAIL_NORMAL_LEVELS - 1);
#if !defined(GE_COMPAT_PROFILE)
    if (GE_OCEAN_WATER_MATERIALS && waterPatternFrame != kWaterViewPatternFrame)
        return oceanMaterials[waterPatternFrame].patternFrame.detailNormalOffset[tileLevel];
#endif
    return uDetailNormalOffset[tileLevel];
}

vec3 WaterRipplePatternPhase(vec3 viewPhase)
{
#if !defined(GE_COMPAT_PROFILE)
    if (GE_OCEAN_WATER_MATERIALS && waterPatternFrame != kWaterViewPatternFrame)
        return oceanMaterials[waterPatternFrame].patternFrame.ripplePhase.xyz;
#endif
    return viewPhase;
}

vec2 WaterDetailNormalSample(vec2 uv, vec2 dx, vec2 dy)
{
    return OceanMaterialNormalSample(uv, dx, dy);
}

vec3 WaterPlanarReflection(vec2 screenUV, vec3 macroNormal, float waterHeightOverEye, out float weight)
{
    weight = 0.0;
#if defined(GE_COMPAT_PROFILE)
    return vec3(0.0);
#else
    if (uPlanarReflectionAvailable == 0u)
        return vec3(0.0);
    // The capture has no TAA jitter and a flipped viewport: this fragment's ray is at its screen UV less the
    // jitter, with V flipped. The normal's horizontal part bends the lookup, so ripples bend the reflection.
    vec2 jitterUV = OceanJitterScreenOffset(ge_taaJitter.xy);
    vec2 rayUV = OceanUnjitteredScreenUV(screenUV, ge_taaJitter.xy);
    vec2 reflBase = vec2(rayUV.x, 1.0 - rayUV.y);
    vec2 reflUV = clamp(reflBase + macroNormal.xz * 0.035, vec2(0.0), vec2(1.0));
    vec4 planar = OceanSamplePlanarReflection(reflUV, waterHeightOverEye, jitterUV);
    // Strength <= 1 blends the reflected environment toward the capture by its coverage.
    // Strength > 1 brightens the captured objects (up to 3 times), and the environment does
    // not show through them.
    return OceanPlanarReflectionRadiance(planar, uPlanarReflectionStrength, weight);
#endif
}

vec3 WaterCaustics(vec2 worldXZ, float pathLength, vec3 sunDirection)
{
    return OceanCaustics(worldXZ, pathLength, sunDirection);
}

// Upwind coarse-swell self-shadow factor (Storm Passage, MIT); reset per fragment in EvaluateSurface.
float oceanSwellLight = 1.0;

float WaterAccumulatedShadow(vec2 worldXZ, float engineShadow)
{
    return OceanAccumulatedShadow(worldXZ, engineShadow).y * oceanSwellLight;
}

#if !defined(GE_COMPAT_PROFILE)
bool OceanUsesDirectFFT()
{
    return (uCombineWavesAvailable == 0u || uCombineCascadeMeta.x == 0u) &&
           (!GE_OCEAN_LOCAL_FFT || uLocalFFTAvailable == 0u);
}

// Normal and swell taps within each group share a footprint. Walk the direct FFT bands once per
// group, retaining each tap's accumulation order, wave mask, seabed attenuation and displacement limits.
void OceanSampleDirectTaps(vec2 p0, vec2 p1, vec2 p2, vec2 p3, float minWaveSize, bool fourthTap,
                           out vec3 d0, out vec3 d1, out vec3 d2, out vec3 d3)
{
    d0 = d1 = d2 = d3 = vec3(0.0);
    uint count = min(uFFTCascadeCount, uint(GE_OCEAN_FFT_CASCADES));
    for (uint c = 0u; c < count; ++c)
    {
        float band = OceanDisplacementBandWeight(OceanFFTMaxWavelength(c, count), minWaveSize);
        if (band <= 1e-4)
            continue;
        d0 += OceanSampleFFTBand(p0, c) * band;
        d1 += OceanSampleFFTBand(p1, c) * band;
        d2 += OceanSampleFFTBand(p2, c) * band;
        if (fourthTap)
            d3 += OceanSampleFFTBand(p3, c) * band;
    }
    d0 = OceanApplyWaveShape(p0, minWaveSize, OceanSampleWaveMask(p0), d0);
    d1 = OceanApplyWaveShape(p1, minWaveSize, OceanSampleWaveMask(p1), d1);
    d2 = OceanApplyWaveShape(p2, minWaveSize, OceanSampleWaveMask(p2), d2);
    if (fourthTap)
        d3 = OceanApplyWaveShape(p3, minWaveSize, OceanSampleWaveMask(p3), d3);
}
#endif

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    oceanSwellLight = 1.0;
    OceanResolveSurfaceMaterial(sIn.uv0, uMaterialEdgePhase);
    float surfaceFootprint = WaterSurfaceFootprint(sIn);

    // Clip surface (Phase 10): cut holes in the water (harbors, boat interiors).
    // The clip cascade stores a per-texel clip state baked from the tagged clip
    // sources; where it exceeds 0.5 the fragment is discarded so nothing renders
    // (no colour, no depth) — leaving whatever is behind the water visible. Done
    // first so a clipped fragment costs no further shading. Inert (returns the
    // default state) when the cascade is inactive, so the surface stays solid.
    if (OceanSampleClip(sIn.uv0) > 0.5)
        discard;

    // macroN = the wave normal that drives foam, depth tint, screen-space lookups,
    // shadows, and depth lookups.
    vec3 macroN;
    float macroNormalLength = 1.0;
    float fftFoam = 0.0;
    if (uFFTCascadeCount > 0u)
    {
        // Per-pixel macro normal from the FFT HEIGHT gradient, so shading stays
        // smooth no matter how coarse the camera-following grid is (the grid only
        // carries the silhouette; the normal carries the detail). Height is
        // single-valued, so its slope normal is always well-defined — unlike a
        // full-displacement cross product, which degenerates where the choppy
        // horizontal displacement folds the surface (those folds become foam).
        vec2 worldXZ = sIn.uv0;
        // Avoid using dFdx/dFdy(worldXZ) for FFT band selection here. On the
        // camera-following ocean mesh those derivatives are constant per triangle,
        // so the selected bands change in visible diagonal steps. Use a
        // continuous view-space footprint instead, similar in spirit to Crest's
        // smooth LOD alpha: distance and grazing angle decide which wavelengths a
        // pixel can resolve, independent of the triangle edge layout.
        float minWaveSize = max(0.20, surfaceFootprint * 4.5);
        float e = clamp(minWaveSize * 0.5, 0.14, 32.0);
        vec3 dL;
        vec3 dR;
        vec3 dD;
        vec3 dU;
        bool sampledFast = false;
#if !defined(GE_COMPAT_PROFILE)
        uint combineLodCount = min(uCombineCascadeMeta.x, uint(GE_OCEAN_LOD_CASCADES));
        if (OceanUsesDirectFFT())
        {
            OceanSampleDirectTaps(worldXZ - vec2(e, 0.0), worldXZ + vec2(e, 0.0),
                                  worldXZ - vec2(0.0, e), worldXZ + vec2(0.0, e), minWaveSize, true, dL, dR, dD, dU);
            sampledFast = true;
        }
        else if (uCombineWavesAvailable != 0u && combineLodCount > 0u &&
            (!GE_OCEAN_LOCAL_FFT || uLocalFFTAvailable == 0u) && uWaveMaskAvailable == 0u)
        {
            float seabedCenter = uRespectShallowAttenuation > 0.0
                ? OceanSampleSeabedDepthAtScale(worldXZ, 0.5 * minWaveSize)
                : 1.0e6;
            if (uRespectShallowAttenuation <= 0.0 || seabedCenter >= max(uSubSurfaceDepthMax, 1.0) + 4.0 * e)
            {
                dL = OceanSampleCombinedDisplacementFilteredAniso(worldXZ - vec2(e, 0.0), minWaveSize, minWaveSize);
                dR = OceanSampleCombinedDisplacementFilteredAniso(worldXZ + vec2(e, 0.0), minWaveSize, minWaveSize);
                dD = OceanSampleCombinedDisplacementFilteredAniso(worldXZ - vec2(0.0, e), minWaveSize, minWaveSize);
                dU = OceanSampleCombinedDisplacementFilteredAniso(worldXZ + vec2(0.0, e), minWaveSize, minWaveSize);
                dL *= uWeight;
                dL.xz = clamp(dL.xz, vec2(-uMaxHorizontalDisplacement), vec2(uMaxHorizontalDisplacement));
                dL.y  = clamp(dL.y, -uMaxVerticalDisplacement, uMaxVerticalDisplacement);
                dR *= uWeight;
                dR.xz = clamp(dR.xz, vec2(-uMaxHorizontalDisplacement), vec2(uMaxHorizontalDisplacement));
                dR.y  = clamp(dR.y, -uMaxVerticalDisplacement, uMaxVerticalDisplacement);
                dD *= uWeight;
                dD.xz = clamp(dD.xz, vec2(-uMaxHorizontalDisplacement), vec2(uMaxHorizontalDisplacement));
                dD.y  = clamp(dD.y, -uMaxVerticalDisplacement, uMaxVerticalDisplacement);
                dU *= uWeight;
                dU.xz = clamp(dU.xz, vec2(-uMaxHorizontalDisplacement), vec2(uMaxHorizontalDisplacement));
                dU.y  = clamp(dU.y, -uMaxVerticalDisplacement, uMaxVerticalDisplacement);
                sampledFast = true;
            }
        }
#endif
        if (!sampledFast)
        {
            dL = OceanShapeDisplacementFiltered(worldXZ - vec2(e, 0.0), minWaveSize);
            dR = OceanShapeDisplacementFiltered(worldXZ + vec2(e, 0.0), minWaveSize);
            dD = OceanShapeDisplacementFiltered(worldXZ - vec2(0.0, e), minWaveSize);
            dU = OceanShapeDisplacementFiltered(worldXZ + vec2(0.0, e), minWaveSize);
        }
        macroN = normalize(vec3(dL.y - dR.y, 2.0 * e, dD.y - dU.y));
        float viewDist = length(sIn.viewVectorWS);
        float farNormalDamp = smoothstep(140.0, 750.0, viewDist) * 0.72;
        vec3 dampedMacroN = mix(macroN, vec3(0.0, 1.0, 0.0), farNormalDamp);
        macroNormalLength = length(dampedMacroN);
        macroN = macroNormalLength > 1e-5 ? (dampedMacroN / macroNormalLength) : vec3(0.0, 1.0, 0.0);

        // Foam from the horizontal-displacement Jacobian (the reference). Where the
        // choppy displacement folds the surface (J < ~0), waves are pinching /
        // breaking — that is where whitecaps form. Threshold kept conservative so
        // foam accents breaking crests rather than blanketing the surface.
        float inv2e = 1.0 / (2.0 * e);
        float dDxdx = (dR.x - dL.x) * inv2e;
        float dDzdz = (dU.z - dD.z) * inv2e;
        float dDxdz = (dU.x - dD.x) * inv2e;
        float dDzdx = (dR.z - dL.z) * inv2e;
        float jacobian = (1.0 + dDxdx) * (1.0 + dDzdz) - dDxdz * dDzdx;
        fftFoam = smoothstep(uWaveFoamCoverage, -0.15, jacobian);
        fftFoam *= fftFoam;

        // Per-wave upwind swell self-shadowing adapted from heldeneye/storm-passage
        // (MIT; see Engine/Modules/Ocean/NOTICE): taller swells shade adjacent troughs
        // along the low-angle sun ray.
        vec2 sunXZ = uSunDirection.xz;
        float sunXZLen = length(sunXZ);
        if (sunXZLen > 1e-3 && uSunDirection.y > 0.02)
        {
            vec2 sunRay = sunXZ / sunXZLen;
            float sunSlope = clamp(uSunDirection.y / max(sunXZLen, 0.15), 0.12, 2.5);
            vec2 nearTap = worldXZ + sunRay * 4.2;
            vec2 midTap = worldXZ + sunRay * 10.5;
            vec2 farTap = worldXZ + sunRay * 21.0;
            float h1, h2, h3;
#if !defined(GE_COMPAT_PROFILE)
            if (OceanUsesDirectFFT())
            {
                // Only three heights contribute to swell shading. Leave the fourth result unused.
                vec3 a, b, c, unused;
                OceanSampleDirectTaps(nearTap, midTap, farTap, vec2(0.0), 14.0, false, a, b, c, unused);
                h1 = a.y;
                h2 = b.y;
                h3 = c.y;
            }
            else
#endif
            {
                h1 = OceanShapeDisplacementFiltered(nearTap, 14.0).y;
                h2 = OceanShapeDisplacementFiltered(midTap, 14.0).y;
                h3 = OceanShapeDisplacementFiltered(farTap, 14.0).y;
            }
            float occluder = max(max(h1 - 4.2 * sunSlope, h2 - 10.5 * sunSlope), h3 - 21.0 * sunSlope);
            float waveY = sIn.positionWS.y - uSeaLevel;
            oceanSwellLight = mix(0.32, 1.0, smoothstep(-1.6, 0.8, waveY - occluder));
        }
    }
    else
    {
        macroN = normalize(sIn.normalWS);
    }

    // Dynamic (interactive) wave normal fold: tilt the macro normal by the slope
    // of the simulated ripple height so the interactive ripples shade correctly
    // (the vertex stage already added their displacement). Central difference of
    // the height field; inert when the sim is inactive (returns 0 height).
    if (GE_OCEAN_DYN_WAVES && uDynamicWavesAvailable != 0u &&
        (uCombineWavesAvailable == 0u || uFFTCascadeCount == 0u))
    {
        vec2 wXZ = sIn.uv0;
        float de = 0.5;
        float dynScale = OceanSampleWaveMask(wXZ).x;
        float hL = OceanSampleDynWaveHeight(wXZ - vec2(de, 0.0)) * uDynWavesAmplitude * dynScale;
        float hR = OceanSampleDynWaveHeight(wXZ + vec2(de, 0.0)) * uDynWavesAmplitude * dynScale;
        float hD = OceanSampleDynWaveHeight(wXZ - vec2(0.0, de)) * uDynWavesAmplitude * dynScale;
        float hU = OceanSampleDynWaveHeight(wXZ + vec2(0.0, de)) * uDynWavesAmplitude * dynScale;
        vec3 dynN = normalize(vec3(hL - hR, 2.0 * de, hD - hU));
        macroN = normalize(macroN + vec3(dynN.x, 0.0, dynN.z));
    }

    // Foam comes from the persistent foam simulation when it runs (foam accumulates
    // on breaking crests and trails behind waves over seconds); without it the wave
    // foam is the per-pixel FFT displacement Jacobian.
    vec4 foamData = OceanSampleFoamData(sIn.uv0);
    bool foamSimulated = uOceanCascades[GE_OCEAN_CASCADE_FOAM].Meta.x > 0u;

    WaterInputs inputs;
    inputs.Look = oceanLook;
    float extraSlopeVariance = GE_OceanNormalVariance(macroNormalLength, 0.35);
    if (uCombineWavesAvailable != 0u && (!GE_OCEAN_LOCAL_FFT || uLocalFFTAvailable == 0u) &&
        uWaveMaskAvailable == 0u)
    {
        float combineVar = OceanSampleCombinedSlopeVariance(sIn.uv0, surfaceFootprint);
        float distVarScale = smoothstep(0.05, 0.5, surfaceFootprint);
        if (combineVar > 0.0 && distVarScale > 0.0)
            extraSlopeVariance += combineVar * distVarScale * 0.08;
    }
    if (extraSlopeVariance > 0.0)
    {
        inputs.Look.Surface.z = GE_OceanApplyVarianceToRoughness(
            inputs.Look.Surface.z, extraSlopeVariance, 0.95);
    }
    inputs.WorldXZ = sIn.uv0;
    inputs.SurfaceFootprint = surfaceFootprint;
    inputs.MacroNormal = macroN;
    inputs.WaveHeight = sIn.positionWS.y - uSeaLevel;
    inputs.WaveFoam = foamSimulated ? clamp(foamData.r, 0.0, 1.0) : fftFoam;
    inputs.SimShoreFoam = foamSimulated ? clamp(foamData.g, 0.0, 1.0) : 0.0;
    inputs.FoamFreshness = foamSimulated ? clamp(foamData.b, 0.0, 1.0) : 1.0;
    inputs.FoamDeposit = foamSimulated ? clamp(foamData.a, 0.0, 1.0) : fftFoam;
    // The seabed depth cascade: the sea-level-to-floor distance, a huge depth when it is inactive.
    inputs.BedDepth = OceanSampleSeabedDepth(sIn.uv0);
    inputs.BedDepthAvailable = uSeabedDepthAvailable != 0u;
    // The flow cascade: world-space velocity (m/s), zero when it is inactive.
    inputs.Flow = OceanSampleFlow(sIn.uv0);
    inputs.FlowAvailable = uFlowAvailable != 0u;
    inputs.Paint = OceanSampleAlbedo(sIn.uv0);
    inputs.SunDirection = uSunDirection.xyz;
    inputs.SunColor = uSunColor.rgb;
    inputs.SkyBase = uSkyBase.rgb;
    inputs.SkyTowardsSun = uSkyTowardsSun.rgb;
    inputs.SkyAwayFromSun = uSkyAwayFromSun.rgb;
    inputs.SkyDirectionality = uSkyDirectionality;
    inputs.FallbackAmbient = OceanSkyAmbient();
    inputs.Underwater = uUnderwater != 0u;
    inputs.RipplePhase = uDetailRipplePhase;
    inputs.PatternFrames = oceanPatternFrames;
    inputs.PatternShare = oceanPatternShare;
    inputs.PatternScales = oceanPatternScales;
    inputs.Time = uTime;
    inputs.DetailedSurface = OceanMaterialNormalAvailable() != 0u;
    inputs.FoamTextureAssigned = OceanFoamTextureAssigned();
#if defined(GE_COMPAT_PROFILE)
    inputs.RefractionAvailable = false; // the compatibility profile has no scene-color grab
#else
    inputs.RefractionAvailable = uRefractionFlags.x != 0u;
#endif
    inputs.AccumulatedShadowAvailable = OceanAccumulatedShadowAvailable();
    inputs.DepthFogFalloff = uDepthFogFalloff;
    inputs.ShallowClarity = vec2(uShallowClarityDistance, uShallowClarityFloor);
    inputs.ShorelineFoam = vec2(uShorelineFoamMaxDepth, uShorelineFoamStrength);
    inputs.SubsurfaceDepth = vec2(uSubSurfaceDepthMax, uSubSurfaceDepthPower);
    inputs.SubsurfaceLobe = vec3(uSubSurfaceBase, uSubSurfaceSun, uSubSurfaceSunFallOff);
    inputs.IntersectionFoam = vec2(uIntersectionFoamDepth, uIntersectionFoamStrength);
    inputs.FlowDetailScale = uFlowDetailScale;
    inputs.ShallowReflectionSuppression = uShallowRefractionReflectionSuppression;
    inputs.FoamDebugMode = uFoamDebugMode;
    // A step that moves sIn.positionWS and sIn.positionRelWS (a planet's sea placement) runs before
    // WaterSurfaceFootprint and this call.
    return WaterShade(sIn, inputs);
}
