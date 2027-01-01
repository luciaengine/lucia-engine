#version 450
#define OCEAN_MATERIAL_SET 0
#define OCEAN_MATERIAL_BINDING 18
#include "Ocean/ocean_material_profiles.glsl"

#include "Includes/quad_any.glsl"
#include "Includes/screen_position.glsl"
#include "Includes/reverse_z.glsl"
#include "Includes/shadow_cascade_blend.glsl"
#include "Ocean/ocean_cascade_common.glsl"

// Underwater fullscreen composite. Runs at the post/composite phase when the
// camera is below (or straddling) the displaced ocean surface — the render node
// CPU-gates it. Per pixel it tests which side of the surface this view ray looks
// at, against the REAL FFT surface height (so the waterline conforms to the actual
// waves, not an analytic approximation): above the waterline it leaves the original
// frame untouched, below it applies the underwater look —
//   * per-channel Beer-Lambert fog that fades distant geometry into the deep body,
//   * single-scatter sun inscattering (Henyey-Greenstein), refracted into water,
//   * procedural god-ray shafts modulating the inscatter,
//   * lens-barrel + waterline-intersection screen distortion,
//   * a thin constant-width meniscus seam on the line.
//
// The shafts and the waterline distortion follow the approach of Wicked Engine's
// underwater effect; the volumetric fog integration, exponential importance-sampled
// god rays, caustic-focused shafts, ellipsoid bubble optics, and capillary meniscus
// are adapted from Ravine (MIT License; Packages/ravine/Licenses/Ravine-MIT.txt).
// Engine/Modules/Ocean/NOTICE carries the licenses.
//
// OceanUnderwater.cpp binds the scene, wave fields, volume/material tables and
// optional shadows. OceanSurface fields control extinction, caustics and scattering.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uScene;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
// The view's exposure state (ExposureHistory). uScene is stored at the frame's pre-exposure P while
// the water body, in-scatter, god rays and meniscus are absolute: the scene is read back to absolute
// units (SceneAbsolute) and the result is stored at P again.
#define GE_EXPOSURE_HISTORY_BINDING 19
#include "Includes/exposure_history.glsl"

vec3 SceneAbsolute(vec2 uv)
{
    return textureLod(uScene, uv, 0.0).rgb / GE_PreExposure();
}

layout(std140, set = 0, binding = 2) uniform OceanUnderwaterParams
{
    mat4 uInvViewProj;   // clip -> the view's ocean frame (X and Z relative to the view's sector, world Y)
    mat4 uView;          // the view's ocean frame -> view (shadow cascade selection)
    vec4 uCameraPos;     // xyz the eye in the view's ocean frame
    vec4 uFogDensity;    // rgb = per-channel extinction; w = max fog distance (m)
    vec4 uFogFalloff;    // x = start distance, y = end distance, z = power, w = mode
    vec4 uDeepTint;      // rgb = deep underwater body colour; a unused
    vec4 uShallowTint;   // rgb = near-surface scatter colour; a = meniscus brightness
    vec4 uMisc;          // x = seaLevel, y = meniscusWidth, z = submergedDepth (m), w = time
    vec4 uSunDirection;  // xyz = toward the sun (world)
    vec4 uSunColor;      // rgb = light colour * intensity
    vec4 uFFTParams;     // x = legacy waveMode, y = fftCascadeCount, z = shapeWeight, w = maxVertical
    vec4 uLocalFFT;      // x stream mask, y horizontal clamp, z cells per tile, w patch extent
    vec4 uLocalFFTMaskCascadeOriginScale[7];
    vec4 uLocalFFTMaskCascadeMeta; // x = lod count
    vec4 uShape;         // x = causticsEnable, y = iorWater, z = probe reach (m), w = waterline edge softness (m)
    vec4 uInscatter;     // x = enable, y = strength, z = HG phase g, w = camera-depth falloff
    vec4 uDistortion;    // x = enable, y = lens K1, z = lens K2, w = intersection strength
    vec4 uGodRays;       // x = mode (0 off,1 procedural), y = strength, z = density, w = secondary density
    vec4 uReflectedCaustics; // x = strength, y = max height above surface (m), z = falloff, w = pad
    vec4 uCaustics;      // scale, average, strength, focal depth
    vec4 uCausticsFocus; // depth of field, distortion strength/scale, pad
    vec4 uGerstner;      // x = wave count, y = choppy scale
    vec4 uPortal;        // x = enabled, y = box count, z = exclusion count, w = polygon count
    vec4 uPortalExtra;   // x = portal occluder count, y = ribbon count, z = 1 when the camera is dry (portal-only)
    vec4 uPortalVolumeBoxes[16];    // 8 boxes: min.xyz, max.xyz pairs
    vec4 uPortalExclusionBoxes[8];  // 4 boxes: min.xyz, max.xyz pairs
    vec4 uPortalOccluderBoxes[16];  // 8 boxes: min.xyz, max.xyz pairs
    vec4 uPortalPolygons[36];       // 4 polygons: meta(surfaceY,depth,count,pad) + 8 xz points
    vec4 uWaves[32];     // two vec4 a wave: direction xy, amplitude, wavelength; steepness, speed, pad
    // The terms of the view's sector, each added last to a value of the view's frame; +0 in sector (0,0).
    vec4 uPatternOffset;          // xy FFT pattern offset, zw ring snap phase
    vec4 uWavePhases[4];          // wave i's phase at the sector origin in [i / 4][i % 4]
    vec4 uCausticsOffset;         // the sector origin in the first caustics layer (xy) and the 1.37 layer (zw)
    vec4 uCausticsDistortionPhase; // the sector origin's caustics distortion phase: x of Z (sin), y of X (cos)
    vec4 uGodRayCells[3];         // per god-ray noise octave: the sector origin's whole cells xy, fraction zw
    vec4 uGodRayBandPhase;        // x = the god-ray band's phase at the sector origin
    uint  uCombineAvailable;
    uint  uCombinePad0;
    uint  uCombinePad1;
    uint  uCombinePad2;
    vec4  uCombineCascadeOriginScale[GE_OCEAN_LOD_CASCADES];
    uvec4 uCombineCascadeMeta;
};

// FFT displacement cascades (height in .y). Tileable: layer c is a 0.5*2^c m patch,
// sampled Repeat. Bound descriptor-direct by OceanUnderwater.cpp (feature-owned).
layout(set = 0, binding = 3) uniform sampler2DArray uOceanDisplacement;

// Procedural caustics web (set0 b4): tileable, B = caustic intensity. Bound
// descriptor-direct from the feature; uShape.x gates use (a dummy 2D texture is
// bound when caustics are unavailable, so the static reference is always valid).
layout(set = 0, binding = 4) uniform sampler2D uOceanCaustics;

// Optional local spectrum displacement streams + per-stream local-FFT masks. When
// available, the RGBA mask pages blend waterline/god-ray surface sampling from
// the global FFT stream to the matching local FFT stream, mirroring the visible
// surface. Bindings 8/9 are reserved for the shadowed variant.
layout(set = 0, binding = 5) uniform sampler2DArray uOceanLocalDisplacement0;
layout(set = 0, binding = 6) uniform sampler2DArray uOceanLocalDisplacement1;
layout(set = 0, binding = 7) uniform sampler2DArray uOceanLocalDisplacement2;
layout(set = 0, binding = 10) uniform sampler2DArray uOceanLocalDisplacement3;
layout(set = 0, binding = 11) uniform sampler2DArray uOceanLocalFFTMask0;
layout(set = 0, binding = 12) uniform sampler2DArray uOceanLocalDisplacement4;
layout(set = 0, binding = 13) uniform sampler2DArray uOceanLocalDisplacement5;
layout(set = 0, binding = 14) uniform sampler2DArray uOceanLocalDisplacement6;
layout(set = 0, binding = 15) uniform sampler2DArray uOceanLocalDisplacement7;
layout(set = 0, binding = 16) uniform sampler2DArray uOceanLocalFFTMask1;
layout(set = 0, binding = 21) uniform sampler2DArray uOceanCombinedDisplacement;

#ifdef OCEAN_UNDERWATER_SHADOWS
#define GE_VIEW_PARAMS_BINDING 20
#include "Includes/view_params.glsl"
#include "Ocean/ocean_god_ray_shadow.glsl"
#endif

const float PI = 3.14159265;
const int OCEAN_UNDERWATER_PORTAL_MAX_VOLUMES = 8;
const int OCEAN_UNDERWATER_PORTAL_MAX_EXCLUSIONS = 4;
const int OCEAN_UNDERWATER_PORTAL_MAX_OCCLUDERS = 8;
const int OCEAN_UNDERWATER_PORTAL_MAX_POLYGONS = 4;
const int OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS = 8;
const int OCEAN_UNDERWATER_PORTAL_POLYGON_STRIDE = 9;
const int OCEAN_UNDERWATER_LOCALFFT_MASK_LODS = 7;

// ViewportUV <-> Y-up NDC via the canonical screen_position.glsl helpers — one source
// of truth for the engine's fullscreen convention. The backend reconciles Y-up
// (Vulkan negative viewport == Metal native NDC), so these are correct on BOTH with
// no per-backend flip; do not reintroduce a local Y-flip here.
vec2 UvToNdc(vec2 uv) { return GE_ViewportUVToYUpNdc(uv); }
vec2 NdcToUv(vec2 ndc) { return GE_YUpNdcToViewportUV(ndc); }

// World position from a reverse-Z raw depth (near->1, far->0) via the true inverse.
vec3 WorldFromDepth(vec2 uv, float rawDepth)
{
    vec4 clip = vec4(UvToNdc(uv), rawDepth, 1.0);
    vec4 world = uInvViewProj * clip;
    return world.xyz / max(abs(world.w), 1e-5);
}

// The UV of FFT tile `worldSize` at a point of the view's frame: the sector's pattern offset is added last.
vec2 FFTPatternUV(vec2 worldXZ, float worldSize)
{
    return worldXZ / worldSize + fract(uPatternOffset.xy / worldSize);
}

vec3 OceanSampleFFTBand(vec2 pointXZ, uint cascade)
{
    vec2 uv = FFTPatternUV(pointXZ, 0.5 * float(1u << cascade));
    return textureLod(uOceanDisplacement, vec3(uv, float(cascade)), 0.0).xyz;
}

#include "Ocean/ocean_geometry_waves.glsl"

vec3 OceanWaterlineDisplacement(vec2 source, vec2 minWaveSize)
{
    vec3 d = OceanFilteredFFT(source, uint(min(uFFTParams.y, 16.0)), minWaveSize);
    vec3 limit = vec3(uLocalFFT.y, uFFTParams.w, uLocalFFT.y);
    return clamp(d * uFFTParams.z, -limit, limit);
}

#include "Ocean/ocean_waterline.glsl"

float GerstnerHeight(vec2 worldXZ)
{
    float y = uMisc.x;
    int count = int(min(uGerstner.x, 16.0));
    for (int i = 0; i < count; ++i)
    {
        vec4 a = uWaves[i * 2];
        vec4 b = uWaves[i * 2 + 1];
        vec2 dir = a.xy;
        dir /= max(length(dir), 1.0e-4);
        float wl = max(a.w, 1e-3);
        float k = 6.2831853 / wl;
        float c = sqrt(9.81 / k) * b.y;
        float phase = (k * dot(dir, worldXZ) + uMisc.w * (k * c)) + uWavePhases[i / 4][i % 4];
        y += a.z * sin(phase);
    }
    return y;
}

uint UnderwaterLocalFFTMaskBits()
{
    return uint(max(uLocalFFT.x, 0.0) + 0.5);
}

vec4 UnderwaterSampleLocalFFTMaskTex(uint page, vec3 uvw)
{
    if (page == 0u)
        return textureLod(uOceanLocalFFTMask0, uvw, 0.0);
    return textureLod(uOceanLocalFFTMask1, uvw, 0.0);
}

vec4 UnderwaterSampleLocalFFTMask(vec2 worldXZ, uint page)
{
    if (UnderwaterLocalFFTMaskBits() == 0u)
        return vec4(0.0);
    int lodCount = min(int(uLocalFFTMaskCascadeMeta.x + 0.5), OCEAN_UNDERWATER_LOCALFFT_MASK_LODS);
    if (lodCount <= 0)
        return vec4(0.0);

    float res = float(textureSize(uOceanLocalFFTMask0, 0).x);
    for (int lod = 0; lod < OCEAN_UNDERWATER_LOCALFFT_MASK_LODS; ++lod)
    {
        if (lod >= lodCount)
            break;
        vec4 layer = uLocalFFTMaskCascadeOriginScale[lod];
        vec2 uv = OceanCascadeUV(worldXZ, layer.xy, layer.z, res);
        if (all(greaterThanEqual(uv, vec2(0.04))) && all(lessThanEqual(uv, vec2(0.96))))
        {
            return clamp(UnderwaterSampleLocalFFTMaskTex(page, vec3(uv, float(lod))), 0.0, 1.0);
        }
    }

    vec4 coarse = uLocalFFTMaskCascadeOriginScale[lodCount - 1];
    vec2 uv = OceanCascadeUV(worldXZ, coarse.xy, coarse.z, res);
    return clamp(UnderwaterSampleLocalFFTMaskTex(
                     page, vec3(clamp(uv, 0.0, 1.0), float(lodCount - 1))),
                 0.0, 1.0);
}

float OceanFFTHeightAt(sampler2DArray displacementTex, vec2 worldXZ, float viewDist)
{
    int count = int(min(uFFTParams.y, 16.0));
    float h = 0.0;
    for (int c = 0; c < count; ++c)
    {
        float worldSize = 0.5 * float(1 << c);
        float fadeFar = worldSize * 60.0;
        float fade = 1.0 - smoothstep(fadeFar * 0.5, fadeFar, viewDist);
        if (fade <= 0.0)
            continue;
        vec2 uv = FFTPatternUV(worldXZ, worldSize);
        h += textureLod(displacementTex, vec3(uv, float(c)), 0.0).y * fade;
    }
    return h;
}

float OceanLocalFFTHeightAt(vec2 worldXZ, float viewDist, uint stream)
{
    int count = int(min(uFFTParams.y, 16.0));
    float h = 0.0;
    for (int c = 0; c < count; ++c)
    {
        float worldSize = 0.5 * float(1 << c);
        float fadeFar = worldSize * 60.0;
        float fade = 1.0 - smoothstep(fadeFar * 0.5, fadeFar, viewDist);
        if (fade <= 0.0)
            continue;
        vec2 uv = FFTPatternUV(worldXZ, worldSize);
        float localH = 0.0;
        if (stream == 0u)
            localH = textureLod(uOceanLocalDisplacement0, vec3(uv, float(c)), 0.0).y;
        else if (stream == 1u)
            localH = textureLod(uOceanLocalDisplacement1, vec3(uv, float(c)), 0.0).y;
        else if (stream == 2u)
            localH = textureLod(uOceanLocalDisplacement2, vec3(uv, float(c)), 0.0).y;
        else if (stream == 3u)
            localH = textureLod(uOceanLocalDisplacement3, vec3(uv, float(c)), 0.0).y;
        else if (stream == 4u)
            localH = textureLod(uOceanLocalDisplacement4, vec3(uv, float(c)), 0.0).y;
        else if (stream == 5u)
            localH = textureLod(uOceanLocalDisplacement5, vec3(uv, float(c)), 0.0).y;
        else if (stream == 6u)
            localH = textureLod(uOceanLocalDisplacement6, vec3(uv, float(c)), 0.0).y;
        else
            localH = textureLod(uOceanLocalDisplacement7, vec3(uv, float(c)), 0.0).y;
        h += localH * fade;
    }
    return h;
}

float OceanHeightAt(vec2 worldXZ, float viewDist)
{
    float seaLevel = uMisc.x;
    if (uFFTParams.x < 0.5 || uFFTParams.y < 0.5)
        return GerstnerHeight(worldXZ);

    uint localMask = UnderwaterLocalFFTMaskBits();
    if (uCombineAvailable != 0u && localMask == 0u)
    {
        uint combineLodCount = min(uCombineCascadeMeta.x, uint(GE_OCEAN_LOD_CASCADES));
        if (combineLodCount > 0u)
        {
            float combineRes = float(textureSize(uOceanCombinedDisplacement, 0).x);
            float desiredTexel = viewDist / 120.0;
            uint chosen = 0u;
            bool found = false;
            for (uint lod = 0u; lod < combineLodCount; ++lod)
            {
                vec4 layer = uCombineCascadeOriginScale[lod];
                vec2 uv = OceanCascadeUV(worldXZ, layer.xy, layer.z, combineRes);
                if (!all(greaterThanEqual(uv, vec2(0.04))) ||
                    !all(lessThanEqual(uv, vec2(0.96))))
                    continue;
                chosen = lod;
                found = true;
                if (layer.z >= desiredTexel)
                    break;
            }
            if (found)
            {
                vec4 layer = uCombineCascadeOriginScale[chosen];
                vec2 uv = OceanCascadeUV(worldXZ, layer.xy, layer.z, combineRes);
                float hComb = textureLod(uOceanCombinedDisplacement,
                                         vec3(clamp(uv, 0.0, 1.0), float(chosen)), 0.0).y;
                float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
                float fineW = smoothstep(0.04, 0.20, edge);
                if (fineW < 0.999)
                {
                    if (chosen + 1u < combineLodCount)
                    {
                        vec4 cLayer = uCombineCascadeOriginScale[chosen + 1u];
                        vec2 cUV = OceanCascadeUV(worldXZ, cLayer.xy, cLayer.z, combineRes);
                        if (all(greaterThanEqual(cUV, vec2(0.0))) &&
                            all(lessThanEqual(cUV, vec2(1.0))))
                        {
                            float hCoarse = textureLod(uOceanCombinedDisplacement,
                                                       vec3(clamp(cUV, 0.0, 1.0), float(chosen + 1u)),
                                                       0.0).y;
                            hComb = mix(hCoarse, hComb, fineW);
                        }
                    }
                    else
                    {
                        float hFFT = OceanFFTHeightAt(uOceanDisplacement, worldXZ, viewDist);
                        hComb = mix(hFFT, hComb, fineW);
                    }
                }
                hComb *= uFFTParams.z;
                hComb = clamp(hComb, -uFFTParams.w, uFFTParams.w);
                return seaLevel + hComb;
            }
        }
    }

    float h = OceanFFTHeightAt(uOceanDisplacement, worldXZ, viewDist);
    if (localMask != 0u)
    {
        vec4 localWeights0 = UnderwaterSampleLocalFFTMask(worldXZ, 0u);
        if ((localMask & 1u) != 0u && localWeights0.x > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 0u), localWeights0.x);
        if ((localMask & 2u) != 0u && localWeights0.y > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 1u), localWeights0.y);
        if ((localMask & 4u) != 0u && localWeights0.z > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 2u), localWeights0.z);
        if ((localMask & 8u) != 0u && localWeights0.w > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 3u), localWeights0.w);

        vec4 localWeights1 = UnderwaterSampleLocalFFTMask(worldXZ, 1u);
        if ((localMask & 16u) != 0u && localWeights1.x > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 4u), localWeights1.x);
        if ((localMask & 32u) != 0u && localWeights1.y > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 5u), localWeights1.y);
        if ((localMask & 64u) != 0u && localWeights1.z > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 6u), localWeights1.z);
        if ((localMask & 128u) != 0u && localWeights1.w > 1.0e-4)
            h = mix(h, OceanLocalFFTHeightAt(worldXZ, viewDist, 7u), localWeights1.w);
    }
    h *= uFFTParams.z;                                       // shape weight
    h = clamp(h, -uFFTParams.w, uFFTParams.w);               // max vertical clamp
    return seaLevel + h;
}

// Near the eye, use the same triangle for the mask and the first ray crossing.
// Fade to the continuous surface over the outer half of one grid cell.
float OceanSegmentHeight(vec4 plane, vec2 pointXZ, float distance)
{
    float local = OceanWaterlineHeight(plane, pointXZ - uCameraPos.xz);
    if (distance < 0.5 * plane.w)
        return local;
    float height = OceanHeightAt(pointXZ, distance);
    return distance >= plane.w ? height : mix(local, height, smoothstep(0.5 * plane.w, plane.w, distance));
}

// Integrate only the contiguous water segment containing the near plane.
// Upward rays stop at the displaced surface instead of fogging the sky behind it.
// The wave envelope bounds the search; a quadratic scan favours nearby crossings.
vec2 OceanWaterSegment(vec3 direction, float nearDistance, float sceneDistance, vec4 plane)
{
    float cameraDepth = OceanSegmentHeight(plane, uCameraPos.xz, 0.0) - uCameraPos.y;
    float start = cameraDepth >= 0.0 ? 0.0 : min(nearDistance, sceneDistance);
    if (plane.w > 0.0 && cameraDepth >= 0.0)
    {
        float rise = direction.y - dot(plane.xy, direction.xz);
        if (rise > 0.0 && cameraDepth < 0.5 * plane.w * rise)
            return vec2(0.0, min(cameraDepth / rise, sceneDistance));
    }
    float end = sceneDistance;
    if (direction.y > 0.001)
        end = min(end, max((uMisc.x + uFFTParams.w - uCameraPos.y) / direction.y, start));
    vec3 endPoint = uCameraPos.xyz + direction * end;
    float endDepth = OceanSegmentHeight(plane, endPoint.xz, end) - endPoint.y;
    if (endDepth >= 0.0 || end <= start)
        return vec2(start, max(end - start, 0.0));

    float low = start, high = end;
    for (int i = 1; i <= 8; ++i)
    {
        float fraction = float(i) / 8.0;
        float distance = mix(start, end, fraction * fraction);
        vec3 p = uCameraPos.xyz + direction * distance;
        if (OceanSegmentHeight(plane, p.xz, distance) <= p.y)
        {
            high = distance;
            break;
        }
        low = distance;
    }
    for (int i = 0; i < 5; ++i)
    {
        float distance = (low + high) * 0.5;
        vec3 p = uCameraPos.xyz + direction * distance;
        if (OceanSegmentHeight(plane, p.xz, distance) > p.y)
            low = distance;
        else
            high = distance;
    }
    return vec2(start, max((low + high) * 0.5 - start, 0.0));
}

float HgPhase(float g, float c)
{
    float g2 = g * g;
    float d = 1.0 + g2 - 2.0 * g * c;
    return (1.0 - g2) / (4.0 * PI * pow(max(d, 1e-4), 1.5));
}

float UnderwaterFogAutoRange(vec3 density)
{
    float maxDensity = max(max(density.r, density.g), max(density.b, 1.0e-3));
    return 8.0 / maxDensity;
}

float UnderwaterFogRange(vec3 density)
{
    float startDist = max(uFogFalloff.x, 0.0);
    return uFogFalloff.y > startDist
        ? max(uFogFalloff.y - startDist, 1.0e-3)
        : UnderwaterFogAutoRange(density);
}

float UnderwaterFogShapedDistance(float waterDist, vec3 density)
{
    float startDist = max(uFogFalloff.x, 0.0);
    float clearDist = max(waterDist - startDist, 0.0);
    float power = max(uFogFalloff.z, 0.01);
    float mode = uFogFalloff.w;
    if (mode < 0.5)
        return pow(clearDist, power);

    float range = UnderwaterFogRange(density);
    float t = clamp(clearDist / range, 0.0, 1.0);
    if (mode > 1.5)
        t = t * t * (3.0 - 2.0 * t);
    t = pow(t, power);
    return t * range;
}

vec3 UnderwaterFogAlpha(vec3 density, float waterDist)
{
    float shapedDist = UnderwaterFogShapedDistance(waterDist, density);
    return vec3(1.0) - exp(-density * shapedDist);
}

float UnderwaterFogBodyMix(vec3 density, float waterDist)
{
    float range = UnderwaterFogRange(density);
    return clamp(UnderwaterFogShapedDistance(waterDist, density) / range, 0.0, 1.0);
}

float OceanHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 OceanHash33(vec3 p)
{
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}

// Exact unpolarized dielectric reflectance (adapted from Ravine river.wgsl).
// Returns 1.0 at and beyond total internal reflection (k <= 0).
float RavineDielectric(float cosI, float eta)
{
    float ci = clamp(cosI, 0.0, 1.0);
    float k = 1.0 - eta * eta * (1.0 - ci * ci);
    if (k <= 0.0)
        return 1.0;
    float cosT = sqrt(k);
    float rs = (eta * ci - cosT) / max(1.0e-5, eta * ci + cosT);
    float rp = (ci - eta * cosT) / max(1.0e-5, ci + eta * cosT);
    return 0.5 * (rs * rs + rp * rp);
}

// Soft-saturated wave-caustic focusing factor along refracted sun rays
// (adapted from Ravine compose.wgsl). Samples the existing scrolling caustics
// texture at the surface entry point, broadening with depth.
float GodRayCausticFocus(vec2 entryXZ, float depthBelow, float t)
{
    if (uShape.x < 0.5)
        return 1.0;
    float invScale = 1.0 / max(uCaustics.x, 0.01);
    vec2 base = entryXZ * invScale;
    float lod = clamp(1.35 + depthBelow * 0.22, 1.35, 4.5);
    float a = textureLod(uOceanCaustics, (base + vec2(0.044 * t + 17.16, -0.169 * t)) + uCausticsOffset.xy, lod).b;
    float b = textureLod(uOceanCaustics, (1.37 * base + vec2(0.248 * t, 0.117 * t)) + uCausticsOffset.zw, lod + 0.45).b;
    float bundle = max((a * b) / max(uCaustics.y, 0.02), 0.0);
    return 0.08 + 1.35 * bundle / (1.0 + 0.16 * bundle);
}

// Value noise at `p` of a lattice whose whole cells are offset by `cells`: the hash reads the cell floor(p) +
// cells, so a point of the view's frame reads the cell of its world point.
float OceanValueNoise(vec2 p, vec2 cells)
{
    vec2 i = floor(p) + cells;
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = OceanHash12(i);
    float b = OceanHash12(i + vec2(1.0, 0.0));
    float c = OceanHash12(i + vec2(0.0, 1.0));
    float d = OceanHash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// World-anchored surface mask for underwater shafts. This replaces the old
// screen-angle stripe overlay: each volumetric sample projects back to the water
// surface along the sun direction, then samples slow-moving cloud/caustic-like
// bands there. Bright gaps become sun beams; darker bands become occluded water.
float GodRaySurfaceMask(vec2 entryXZ, float t, float density)
{
    float scale = max(density, 1.0) * 0.0125;
    vec2 wind = normalize(vec2(0.82, 0.57));
    vec2 uv = entryXZ * scale + wind * t * 0.045;

    // Each octave adds the fraction of the sector's cell offset to its lattice point and the whole cells in the hash.
    float broad = OceanValueNoise(uv + uGodRayCells[0].zw, uGodRayCells[0].xy);
    broad += 0.5 * OceanValueNoise((uv * 2.13 + vec2(9.7, -3.1) - wind.yx * t * 0.035) + uGodRayCells[1].zw, uGodRayCells[1].xy);
    broad += 0.25 * OceanValueNoise((uv * 4.31 + vec2(-2.4, 6.8) + wind * t * 0.025) + uGodRayCells[2].zw, uGodRayCells[2].xy);
    broad /= 1.75;

    float bands = sin((dot(entryXZ, normalize(vec2(0.62, -0.78))) * scale * 9.0 + t * 0.8) + uGodRayBandPhase.x);
    bands = bands * 0.5 + 0.5;
    float sharpBands = bands * bands;
    float shafts = mix(broad * 0.85, broad * sharpBands * 1.45, 0.72);
    float mask = smoothstep(0.26, 0.72, shafts);
    return mask * mask;
}

#ifndef OCEAN_UNDERWATER_SHADOWS
float SampleGodRayShadow(vec3 posWS, float linearDepth)
{
    return 1.0;
}
#endif

float GodRayViewDepth(vec3 posWS)
{
    return (uView * vec4(posWS, 1.0)).z;
}

float GodRayExtinction(vec3 density)
{
    vec3 e = max(density, vec3(0.001));
    return dot(e, vec3(0.2126, 0.7152, 0.0722));
}

bool RayBoxIntersect(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax, out float tEnter, out float tExit)
{
    vec3 rdSafe = vec3(
        abs(rd.x) < 1.0e-6 ? (rd.x < 0.0 ? -1.0e-6 : 1.0e-6) : rd.x,
        abs(rd.y) < 1.0e-6 ? (rd.y < 0.0 ? -1.0e-6 : 1.0e-6) : rd.y,
        abs(rd.z) < 1.0e-6 ? (rd.z < 0.0 ? -1.0e-6 : 1.0e-6) : rd.z);
    vec3 invRd = 1.0 / rdSafe;
    vec3 t0 = (bmin - ro) * invRd;
    vec3 t1 = (bmax - ro) * invRd;
    vec3 tMin = min(t0, t1);
    vec3 tMax = max(t0, t1);
    tEnter = max(max(tMin.x, tMin.y), tMin.z);
    tExit = min(min(tMax.x, tMax.y), tMax.z);
    return tExit >= max(tEnter, 0.0);
}

float PortalCross2(vec2 a, vec2 b)
{
    return a.x * b.y - a.y * b.x;
}

vec2 PortalPolygonPoint(int base, int index)
{
    return uPortalPolygons[base + 1 + index].xy;
}

bool PortalPointInPolygon(vec2 p, int base, int count)
{
    bool inside = false;
    int j = count - 1;
    for (int i = 0; i < OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS; ++i)
    {
        if (i >= count)
            break;
        vec2 a = PortalPolygonPoint(base, i);
        vec2 b = PortalPolygonPoint(base, j);
        float denom = b.y - a.y;
        bool crosses = ((a.y > p.y) != (b.y > p.y)) &&
                       (p.x < (b.x - a.x) * (p.y - a.y) / denom + a.x);
        if (crosses)
            inside = !inside;
        j = i;
    }
    return inside;
}

bool RayPortalPolygonPrismIntersect(vec3 ro, vec3 rd, int polygonIndex, float sceneDist,
                                    out float tEnter, out float tExit, out float surfaceY)
{
    int base = polygonIndex * OCEAN_UNDERWATER_PORTAL_POLYGON_STRIDE;
    vec4 meta = uPortalPolygons[base];
    surfaceY = meta.x;
    float depth = max(meta.y, 0.0);
    int count = int(clamp(floor(meta.z + 0.5), 0.0, float(OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS)));
    if (count < 3 || depth <= 1.0e-4)
        return false;

    float topY = surfaceY;
    float bottomY = surfaceY - depth;
    float tMin = 0.0;
    float tMax = sceneDist;
    if (abs(rd.y) < 1.0e-6)
    {
        if (ro.y < bottomY || ro.y > topY)
            return false;
    }
    else
    {
        float ty0 = (bottomY - ro.y) / rd.y;
        float ty1 = (topY - ro.y) / rd.y;
        tMin = max(tMin, min(ty0, ty1));
        tMax = min(tMax, max(ty0, ty1));
    }
    if (tMax <= tMin)
        return false;

    vec2 ro2 = ro.xz;
    vec2 rd2 = rd.xz;
    if (dot(rd2, rd2) < 1.0e-10)
    {
        if (!PortalPointInPolygon(ro2, base, count))
            return false;
        tEnter = tMin;
        tExit = tMax;
        return true;
    }

    float crossings[OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS];
    int crossingCount = 0;
    for (int i = 0; i < OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS; ++i)
    {
        if (i >= count)
            break;
        int j = i + 1;
        if (j >= count)
            j = 0;

        vec2 a = PortalPolygonPoint(base, i);
        vec2 b = PortalPolygonPoint(base, j);
        vec2 edge = b - a;
        float denom = PortalCross2(rd2, edge);
        if (abs(denom) < 1.0e-7)
            continue;

        vec2 rel = a - ro2;
        float t = PortalCross2(rel, edge) / denom;
        float u = PortalCross2(rel, rd2) / denom;
        if (u < -1.0e-4 || u > 1.0 + 1.0e-4 || t <= tMin + 1.0e-4 || t >= tMax - 1.0e-4)
            continue;

        bool duplicate = false;
        for (int k = 0; k < OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS; ++k)
        {
            if (k >= crossingCount)
                break;
            if (abs(crossings[k] - t) < 1.0e-3)
            {
                duplicate = true;
                break;
            }
        }
        if (!duplicate && crossingCount < OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS)
            crossings[crossingCount++] = t;
    }

    for (int i = 1; i < OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS; ++i)
    {
        if (i >= crossingCount)
            break;
        float value = crossings[i];
        int j = i - 1;
        while (j >= 0 && crossings[j] > value)
        {
            crossings[j + 1] = crossings[j];
            --j;
        }
        crossings[j + 1] = value;
    }

    float prev = tMin;
    for (int i = 0; i <= OCEAN_UNDERWATER_PORTAL_MAX_POLYGON_POINTS; ++i)
    {
        float curr = (i < crossingCount) ? crossings[i] : tMax;
        if (curr > prev + 1.0e-4)
        {
            float mid = (prev + curr) * 0.5;
            if (PortalPointInPolygon(ro2 + rd2 * mid, base, count))
            {
                tEnter = prev;
                tExit = curr;
                return true;
            }
        }
        if (i >= crossingCount)
            break;
        prev = curr;
    }

    return false;
}

void TrimPortalSegmentByExclusions(vec3 ro, vec3 rd, inout float waterStart, inout float waterEnd)
{
    int count = int(min(uPortal.z, float(OCEAN_UNDERWATER_PORTAL_MAX_EXCLUSIONS)));
    for (int i = 0; i < OCEAN_UNDERWATER_PORTAL_MAX_EXCLUSIONS; ++i)
    {
        if (i >= count)
            break;
        vec3 bmin = uPortalExclusionBoxes[i * 2].xyz;
        vec3 bmax = uPortalExclusionBoxes[i * 2 + 1].xyz;
        float exStart;
        float exEnd;
        if (!RayBoxIntersect(ro, rd, bmin, bmax, exStart, exEnd))
            continue;

        exStart = max(exStart, waterStart);
        exEnd = min(exEnd, waterEnd);
        if (exEnd <= exStart)
            continue;

        if (exStart <= waterStart + 1.0e-3)
            waterStart = max(waterStart, exEnd);
        else
            waterEnd = min(waterEnd, exStart);
    }
}

void TrimPortalSegmentByOccluders(vec3 ro, vec3 rd, inout float waterStart, inout float waterEnd)
{
    int count = int(min(uPortalExtra.x, float(OCEAN_UNDERWATER_PORTAL_MAX_OCCLUDERS)));
    for (int i = 0; i < OCEAN_UNDERWATER_PORTAL_MAX_OCCLUDERS; ++i)
    {
        if (i >= count)
            break;
        vec3 bmin = uPortalOccluderBoxes[i * 2].xyz;
        vec3 bmax = uPortalOccluderBoxes[i * 2 + 1].xyz;
        float occStart;
        float occEnd;
        if (!RayBoxIntersect(ro, rd, bmin, bmax, occStart, occEnd))
            continue;

        occStart = max(occStart, 0.0);
        occEnd = max(occEnd, 0.0);
        if (occEnd <= occStart || occStart >= waterEnd)
            continue;

        if (occEnd <= waterStart + 1.0e-3)
            waterEnd = min(waterEnd, occStart);
        else if (occStart <= waterStart + 1.0e-3)
            waterStart = max(waterStart, occEnd);
        else
            waterEnd = min(waterEnd, occStart);
    }
}

struct RibbonTriangle
{
    vec4 a;
    vec4 b;
    vec4 c;
    vec4 flowA;
    vec4 flowB;
    vec4 flowC;
    vec4 color;
    vec4 values;
    uvec4 meta;
};
layout(std430, set = 0, binding = 17) readonly buffer OceanUnderwaterRibbons
{
    RibbonTriangle ribbons[];
};
bool RibbonClipPlane(float value, float rate, inout float start, inout float end)
{
    if (abs(rate) < 1e-7)
        return value >= 0;
    float t = -value / rate;
    if (rate > 0)
        start = max(start, t);
    else
        end = min(end, t);
    return end > start;
}
bool RayRibbonPrism(vec3 ro, vec3 rd, RibbonTriangle t, float sceneDist, out float start, out float end,
                    out float surface)
{
    vec2 b = t.b.xy - t.a.xy, c = t.c.xy - t.a.xy, p = ro.xz - t.a.xy;
    float det = b.x * c.y - b.y * c.x;
    if (abs(det) < 1e-8)
        return false;
    vec3 w, d;
    w.y = (p.x * c.y - p.y * c.x) / det;
    w.z = (b.x * p.y - b.y * p.x) / det;
    w.x = 1 - w.y - w.z;
    d.y = (rd.x * c.y - rd.z * c.x) / det;
    d.z = (b.x * rd.z - b.y * rd.x) / det;
    d.x = -d.y - d.z;
    start = 0;
    end = sceneDist;
    for (int i = 0; i < 3; ++i)
        if (!RibbonClipPlane(w[i], d[i], start, end))
            return false;
    // The triangle reaches past the true edge by an apron; the cross-ribbon
    // coordinate is linear across it and within [-1, 1] inside the true edge.
    vec3 crossCoordinates = vec3(t.a.z, t.b.z, t.c.z);
    float crossAt = dot(w, crossCoordinates), crossRate = dot(d, crossCoordinates);
    if (!RibbonClipPlane(1 - crossAt, -crossRate, start, end) || !RibbonClipPlane(1 + crossAt, crossRate, start, end))
        return false;
    vec3 heights = vec3(t.a.w, t.b.w, t.c.w);
    float height = dot(w, heights), slope = dot(d, heights);
    if (!RibbonClipPlane(height - ro.y, slope - rd.y, start, end))
        return false;
    if (!RibbonClipPlane(ro.y - height + t.values.w, rd.y - slope, start, end))
        return false;
    surface = height + slope * start;
    return end > start;
}

vec4 UnderwaterPortalHit(vec3 viewDir, float sceneDist)
{
    if (uPortal.x < 0.5)
        return vec4(0.0);

    vec3 ro = uCameraPos.xyz;
    int count = int(min(uPortal.y, float(OCEAN_UNDERWATER_PORTAL_MAX_VOLUMES)));
    float bestStart = 1.0e20;
    float bestEnd = 0.0;
    float bestSurfaceY = uMisc.x;

    for (int i = 0; i < OCEAN_UNDERWATER_PORTAL_MAX_VOLUMES; ++i)
    {
        if (i >= count)
            break;
        vec3 bmin = uPortalVolumeBoxes[i * 2].xyz;
        vec3 bmax = uPortalVolumeBoxes[i * 2 + 1].xyz;
        float tStart;
        float tEnd;
        if (!RayBoxIntersect(ro, viewDir, bmin, bmax, tStart, tEnd))
            continue;

        tStart = max(tStart, 0.0);
        tEnd = min(tEnd, sceneDist);
        TrimPortalSegmentByExclusions(ro, viewDir, tStart, tEnd);
        TrimPortalSegmentByOccluders(ro, viewDir, tStart, tEnd);
        if (tEnd <= tStart || tStart >= bestStart)
            continue;

        bestStart = tStart;
        bestEnd = tEnd;
        bestSurfaceY = bmax.y;
    }

    int polygonCount = int(min(uPortal.w, float(OCEAN_UNDERWATER_PORTAL_MAX_POLYGONS)));
    for (int i = 0; i < OCEAN_UNDERWATER_PORTAL_MAX_POLYGONS; ++i)
    {
        if (i >= polygonCount)
            break;

        float tStart;
        float tEnd;
        float surfaceY;
        if (!RayPortalPolygonPrismIntersect(ro, viewDir, i, sceneDist, tStart, tEnd, surfaceY))
            continue;

        TrimPortalSegmentByExclusions(ro, viewDir, tStart, tEnd);
        TrimPortalSegmentByOccluders(ro, viewDir, tStart, tEnd);
        if (tEnd <= tStart || tStart >= bestStart)
            continue;

        bestStart = tStart;
        bestEnd = tEnd;
        bestSurfaceY = surfaceY;
    }

    // Find the first ribbon interval through a stackless bounding-volume tree.
    // Branch records share the triangle buffer and carry an absolute escape index.
    uint ribbonCount = uint(uPortalExtra.y);
    float ribbonStart = 1e20, ribbonEnd = 0, ribbonSurface = uMisc.x;
    for (uint i = 0u; i < ribbonCount;)
    {
        RibbonTriangle t = ribbons[i];
        if ((t.meta.x & 0x80000000u) != 0u)
        {
            float nearT, farT;
            bool hit = RayBoxIntersect(ro, viewDir, t.a.xyz, t.b.xyz, nearT, farT);
            i = (!hit || farT < 0 || nearT > min(ribbonStart, sceneDist)) ? t.meta.y : i + 1u;
            continue;
        }
        ++i;
        float begin, end, surface;
        if (!RayRibbonPrism(ro, viewDir, t, sceneDist, begin, end, surface))
            continue;
        TrimPortalSegmentByExclusions(ro, viewDir, begin, end);
        TrimPortalSegmentByOccluders(ro, viewDir, begin, end);
        if (end <= begin || begin >= ribbonStart)
            continue;
        ribbonStart = begin;
        ribbonEnd = end;
        ribbonSurface = surface;
    }
    // Union touching intervals instead of summing triangle thickness. This avoids
    // doubled fog at joints and does not count air gaps between river crossings.
    // BVH pruning limits follow-up visits to the growing contiguous segment.
    if (ribbonEnd > ribbonStart)
        for (uint iteration = 0u; iteration < ribbonCount; ++iteration)
        {
            float previousEnd = ribbonEnd;
            for (uint i = 0u; i < ribbonCount;)
            {
                RibbonTriangle t = ribbons[i];
                if ((t.meta.x & 0x80000000u) != 0u)
                {
                    float nearT, farT;
                    bool hit = RayBoxIntersect(ro, viewDir, t.a.xyz, t.b.xyz, nearT, farT);
                    i = (!hit || farT < ribbonStart || nearT > ribbonEnd + 0.001) ? t.meta.y : i + 1u;
                    continue;
                }
                ++i;
                float begin, end, surface;
                if (!RayRibbonPrism(ro, viewDir, t, sceneDist, begin, end, surface))
                    continue;
                TrimPortalSegmentByExclusions(ro, viewDir, begin, end);
                TrimPortalSegmentByOccluders(ro, viewDir, begin, end);
                if (end > begin && begin <= ribbonEnd + 0.001 && end >= ribbonStart)
                    ribbonEnd = max(ribbonEnd, end);
            }
            if (ribbonEnd <= previousEnd + 1e-5)
                break;
        }
    if (ribbonEnd > ribbonStart && ribbonStart < bestStart)
    {
        bestStart = ribbonStart;
        bestEnd = ribbonEnd;
        bestSurfaceY = ribbonSurface;
    }
    float waterDist = max(bestEnd - bestStart, 0.0);
    float mask = smoothstep(0.0, 0.25, waterDist);
    return vec4(mask, bestStart, waterDist, bestSurfaceY);
}

// Volumetric underwater fog (adapted from Ravine poolLight / submergedPath /
// waterPath in compose.wgsl and environment.wgsl). Uses quadratic near-field
// step spacing with front-to-back Beer-Lambert transmittance, depth-dependent
// spectral overhead attenuation, and CSM shadow volumes while respecting the
// authored uFogFalloff curve.
void IntegrateUnderwaterFog(vec3 viewDir, float waterStart, float waterDist,
                            float activeSurfaceH, float usePortalSurface, bool extendToInfinity,
                            vec3 opticalFog, vec3 opticalShallow, vec3 opticalDeep,
                            vec3 inscatterTerm, float sunAbove,
                            out vec3 outTransmittance, out vec3 outInscatter)
{
    float shapedDist = UnderwaterFogShapedDistance(waterDist, opticalFog);
    float nearClarity = smoothstep(0.0, max(uShape.w * 3.0, 0.15), waterDist);
    float opticalScale = (waterDist > 1.0e-4) ? (shapedDist / waterDist) * nearClarity : 0.0;
    vec3 sigma = max(opticalFog, vec3(0.004));
    // Preserve Ravine's spectral depth-attenuation ratios (0.422/0.424, 0.246/0.194, 0.159/0.229)
    // scaled by the authored extinction so red dims fastest and blue-green carries deepest.
    vec3 depthAtten = max(opticalFog, vec3(0.008)) * vec3(0.995, 1.268, 0.694);
    float fogRange = max(UnderwaterFogRange(opticalFog), 1.0e-3);

    const int fogSteps = 16;
    float marchDist = min(waterDist, 32.0);
    vec3 remaining = vec3(1.0);
    vec3 accumLight = vec3(0.0);
    float segStart = 0.0;
    float eyeY = uCameraPos.y;
    for (int i = 1; i <= fogSteps; ++i)
    {
        float u = float(i) / float(fogSteps);
        float segEnd = marchDist * u * (0.446 + 0.554 * u);
        float segLen = segEnd - segStart;
        float midLocal = 0.5 * (segStart + segEnd);
        vec3 x = uCameraPos.xyz + viewDir * (waterStart + midLocal);
        float surfH = activeSurfaceH;
        if (usePortalSurface < 0.5)
            surfH = max(activeSurfaceH, uMisc.x);
        float depthY = max(surfH - x.y, 0.0);
        // Smooth transition from shallow illuminated body to deep ambient body with both depth and reach.
        float depthMix = clamp(depthY / max(fogRange * 0.45, 2.5), 0.0, 1.0);
        float distMix = clamp(midLocal / fogRange, 0.0, 1.0);
        vec3 localBody = mix(opticalShallow, opticalDeep, max(depthMix, distMix));
        float shadow = SampleGodRayShadow(x, GodRayViewDepth(x));
        float shadowLight = mix(0.28, 1.0, smoothstep(0.04, 0.90, shadow));
        vec3 depthLight = mix(vec3(0.28, 0.36, 0.42), vec3(1.0), exp(-depthY * depthAtten));
        // Sun inscattering tracks shadow visibility, local water body hue, and overhead column.
        vec3 bodyHue = localBody / max(max(localBody.r, localBody.g), max(localBody.b, 0.01));
        vec3 localInscatter = inscatterTerm * bodyHue * shadowLight * exp(-depthY * sigma * 0.55);
        vec3 localSource = localBody * mix(0.55, 1.0, shadowLight) * depthLight + localInscatter;

        float segOpticalLen = segLen * opticalScale;
        vec3 nextTrans = remaining * exp(-sigma * segOpticalLen);
        accumLight += (remaining - nextTrans) * localSource;
        remaining = nextTrans;
        segStart = segEnd;
    }

    vec3 deepHue = opticalDeep / max(max(opticalDeep.r, opticalDeep.g), max(opticalDeep.b, 0.01));
    float tailDist = max(waterDist - marchDist, 0.0);
    if (tailDist > 1.0e-4)
    {
        float tailOpticalLen = tailDist * opticalScale;
        float avgDepth = max(activeSurfaceH - (eyeY + viewDir.y * (waterStart + marchDist + 0.5 * tailDist)), 0.0);
        vec3 tailDepthLight = mix(vec3(0.24, 0.32, 0.38), vec3(1.0), exp(-avgDepth * depthAtten));
        vec3 tailSource = opticalDeep * tailDepthLight + inscatterTerm * deepHue * (0.78 * sunAbove * exp(-avgDepth * sigma * 0.55));
        vec3 nextTrans = remaining * exp(-sigma * tailOpticalLen);
        accumLight += (remaining - nextTrans) * tailSource;
        remaining = nextTrans;
    }

    if (extendToInfinity)
    {
        float farDepth = max(activeSurfaceH - (eyeY + viewDir.y * (waterStart + max(waterDist, marchDist))), 0.0);
        vec3 farDepthLight = mix(vec3(0.24, 0.32, 0.38), vec3(1.0), exp(-farDepth * depthAtten));
        vec3 farSource = opticalDeep * farDepthLight + inscatterTerm * deepHue * (0.78 * sunAbove * exp(-farDepth * sigma * 0.55));
        accumLight += remaining * farSource;
        remaining = vec3(0.0);
    }

    outTransmittance = clamp(remaining, vec3(0.0), vec3(1.0));
    outInscatter = max(accumLight, vec3(0.0));
}

// Exponential importance-sampled volumetric god rays with interleaved gradient
// noise jitter and wave-caustic focusing (adapted from Ravine compose.wgsl).
vec3 IntegrateUnderwaterGodRays(vec3 viewDir, float waterStart, float waterDist,
                                float belowMask, float surfaceY, float usePortalSurface, vec3 opticalFog,
                                vec3 opticalShallow)
{
    vec3 sunDirW = normalize(uSunDirection.xyz);
    float sunAbove = smoothstep(0.02, 0.30, sunDirW.y);
    if (belowMask <= 0.001 || sunAbove <= 0.001 || uGodRays.y <= 0.0)
        return vec3(0.0);

    const int sampleCount = 32;
    float maxDist = min(waterDist, 64.0);
    if (maxDist <= 1.0e-3)
        return vec3(0.0);

    // Interleaved gradient noise jitter (Ravine compose.wgsl:26-27) eliminates
    // step banding along thin caustic shafts without high-frequency temporal shimmer.
    float ign = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float jitter = 0.5 + 0.12 * (ign - 0.5);

    vec3 lightDir = -refract(-sunDirW, vec3(0.0, 1.0, 0.0), 1.0 / max(uShape.y, 1.0));
    float viewTowardSun = clamp(dot(viewDir, lightDir), -1.0, 1.0);
    float ravinePhase = 0.075 / pow(max(1.171 - 0.826 * viewTowardSun, 1.0e-3), 1.5) + 0.016;
    float hgPhase = HgPhase(clamp(max(uInscatter.z, 0.35), -0.8, 0.85), viewTowardSun);
    float phase = mix(hgPhase, ravinePhase, 0.55);

    vec3 fogSigma = max(opticalFog, vec3(0.008));
    float extinction = GodRayExtinction(fogSigma);
    vec3 lightExtinction = max(fogSigma * 1.05, vec3(0.018));

    // Exponential importance sampling along the view ray: its inverse PDF cancels
    // the camera-to-sample extinction term while concentrating taps close to the eye.
    float k = max(extinction * 0.72 - 0.31 * viewDir.y, 0.045);
    float mass = 1.0 - exp(-k * maxDist);
    float invPdfStep = mass / (float(sampleCount) * k);

    vec3 sum = vec3(0.0);
    for (int i = 0; i < sampleCount; ++i)
    {
        float sampleU = (float(i) + jitter) / float(sampleCount);
        float localS = -log(max(1.0 - mass * sampleU, 1.0e-5)) / k;
        float s = waterStart + localS;
        vec3 p = uCameraPos.xyz + viewDir * s;
        float surfaceH = surfaceY;
        if (usePortalSurface < 0.5)
            surfaceH = OceanHeightAt(p.xz, s);
        float depthBelow = max(surfaceH - p.y, 0.0);
        float toSurface = depthBelow / max(lightDir.y, 0.08);
        vec2 entryXZ = p.xz + lightDir.xz * toSurface;

        float mask = GodRaySurfaceMask(entryXZ, uMisc.w, max(uGodRays.z, 1.0));
        float focus = GodRayCausticFocus(entryXZ, depthBelow, uMisc.w);
        float depthBuild = 1.0 - exp(-depthBelow * 0.85);
        float verticalMod = exp(clamp(localS * viewDir.y * 0.10, -2.0, 1.0));
        vec3 lightTransmittance = exp(-toSurface * lightExtinction);
        float shadow = SampleGodRayShadow(p, GodRayViewDepth(p));
        float surfaceModulation = mix(0.04, 1.0, mask) * focus;
        float shadowVisibility = mix(0.03, 1.0, smoothstep(0.04, 0.90, shadow));
        float marchWindow = smoothstep(0.00, 0.03, sampleU) * (1.0 - smoothstep(0.90, 1.00, sampleU));
        vec3 local = (surfaceModulation * shadowVisibility * depthBuild * verticalMod * marchWindow)
                   * lightTransmittance;
        sum += local;
    }

    vec3 shaftTint = mix(vec3(0.29, 0.81, 0.71), max(opticalShallow * 2.4, vec3(0.29, 0.81, 0.71)), 0.35);
    float eyeDepthDecay = exp(-max(uMisc.z, 0.0) * 0.18);
    float forwardBoost = mix(0.55, 1.35, smoothstep(-0.15, 0.85, viewTowardSun));
    float waterClarity = exp(-extinction * min(maxDist, 30.0) * 0.14);
    float energy = mix(0.80, 1.25, waterClarity);
    return uSunColor.rgb * shaftTint * sum * (phase * uGodRays.y * sunAbove * belowMask * invPdfStep * 0.58 * eyeDepthDecay * forwardBoost * energy);
}

// Physically shaded oblate underwater bubble (adapted from Ravine bubbleSample
// in drops.wgsl): exact quadratic ellipsoid metric M = I + h h^T, water-air-water
// dielectric Fresnel series, silver TIR ring, sky-window core, and crisp sun glint.
vec4 RavineBubbleShade(vec3 center, float radius, float ratio, float hitDist,
                       vec3 ro, vec3 viewDir, vec3 lightDir, float pixelWorld,
                       vec3 sunColor, vec3 shallowTint, vec3 waterBackdrop,
                       vec3 waterEnvRadiance, float shadowVis, float causticFocus)
{
    vec3 oc = ro - center;
    float proj = dot(-oc, viewDir);
    if (proj <= 0.0)
        return vec4(0.0);

    // Local tangent basis with viewDir as +Z so the bubble projects orthographically
    // across its small angular footprint, matching Ravine's bubbleSample frame.
    vec3 upRef = abs(viewDir.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 right = normalize(cross(upRef, viewDir));
    vec3 up = cross(viewDir, right);

    vec3 rel = -oc - viewDir * proj;
    vec2 b = vec2(dot(rel, right), dot(rel, up)) / max(radius, 1.0e-5);
    float aaWidth = clamp(pixelWorld / max(radius, 1.0e-5), 0.06, 0.45);
    float invQ = sqrt(max(1.0 / max(ratio * ratio, 0.25) - 1.0, 0.0));
    vec3 poleLocal = vec3(dot(vec3(0.0, 1.0, 0.0), right), dot(vec3(0.0, 1.0, 0.0), up), dot(vec3(0.0, 1.0, 0.0), viewDir));
    vec3 hVec = poleLocal * invQ;

    vec3 origin = vec3(b, 0.0);
    vec3 u = origin + hVec * dot(hVec, origin);
    float invZZ = 1.0 / (1.0 + hVec.z * hVec.z);
    float r2 = max(0.0, dot(origin, u) - u.z * u.z * invZZ);
    if (r2 > (1.0 + aaWidth) * (1.0 + aaWidth))
        return vec4(0.0);

    float ir = sqrt(r2);
    vec3 entry = origin - vec3(0.0, 0.0, u.z * invZZ + sqrt(max(0.0, (1.0 - r2) * invZZ)));
    vec3 grad = entry + hVec * dot(hVec, entry);
    vec3 nrm = normalize(grad);
    vec3 d = vec3(0.0, 0.0, 1.0);
    float ci = clamp(-nrm.z, 0.0, 1.0);
    float sinI = sqrt(max(1.0 - ci * ci, 0.0));
    float eta = max(uShape.y, 1.0);
    float invEta = 1.0 / eta;
    float sinJ = min(1.0, sinI * eta);
    float cosJ = sqrt(max(1.0 - sinJ * sinJ, 0.0));

    vec3 reflectedRay = reflect(d, nrm);
    vec3 inside = normalize(eta * d + (eta * ci - cosJ) * nrm);
    vec3 insideM = inside + hVec * dot(hVec, inside);
    float chord = max(0.0, -2.0 * dot(inside, grad) / max(dot(inside, insideM), 1.0e-5));
    vec3 exitNrm = normalize((entry + inside * chord) + hVec * dot(hVec, entry + inside * chord));
    vec3 transmittedRay = refract(inside, -exitNrm, invEta);

    vec3 sourceLocal = normalize(vec3(dot(lightDir, right), dot(lightDir, up), dot(lightDir, viewDir)));
    float reflCos = dot(reflectedRay, sourceLocal);
    float thruCos = dot(transmittedRay, sourceLocal);
    float tirEdge = clamp(0.69 * aaWidth, 0.041, 0.31);
    float tir = smoothstep(invEta - tirEdge, invEta + tirEdge, sinI);
    float cap = 1.0 - smoothstep(0.97 - 0.85 * aaWidth, 1.02 + 0.55 * aaWidth, ir);

    float front = RavineDielectric(ci, eta);
    float rear = RavineDielectric(clamp(dot(inside, exitNrm), 0.0, 1.0), invEta);
    float transmit = (1.0 - front) * (1.0 - rear) / max(1.0e-4, 1.0 - front * rear);
    float reflected = mix(1.0 - transmit, 1.0, tir);

    float peak = pow(max(reflCos, 0.0), 52.0) * (0.35 + 0.85 * causticFocus);
    float halo = pow(max(reflCos, 0.0), 6.0);
    float sky = smoothstep(0.23, 0.73, thruCos);
    float window = smoothstep(0.67, 1.0, thruCos);
    float beam = pow(max(thruCos, 0.0), 24.0);
    float tirLine = exp(-((sinI - 0.736) * (sinI - 0.736)) / max(tirEdge * tirEdge, 1.0e-4)) * (0.45 + 0.65 * causticFocus);

    float litVisibility = mix(0.22, 1.0, shadowVis);
    vec3 bubbleTint = mix(vec3(0.68, 0.96, 1.0), max(shallowTint * 2.5, vec3(0.35, 0.75, 0.82)), 0.30);
    vec3 coreColor = waterBackdrop * (1.0 + 0.14 * sky) + waterEnvRadiance * (0.24 * sky + 0.42 * window + 0.34 * beam) * litVisibility;
    vec3 rimColor = max(waterBackdrop * 1.15, bubbleTint * (waterEnvRadiance * (1.35 + 1.45 * halo + 1.75 * pow(max(reflCos, 0.0), 14.0)) * litVisibility));
    vec3 sparkle = bubbleTint * waterEnvRadiance * (1.55 * tirLine * (0.35 + 0.65 * causticFocus) * litVisibility) + sunColor * (0.11 * peak * litVisibility * causticFocus);
    vec3 color = mix(coreColor, rimColor, reflected) + sparkle;
    float alphaBase = clamp(0.14 + 0.56 * reflected + 0.36 * tirLine + 0.72 * peak, 0.0, 0.92);
    return vec4(color, cap * alphaBase);
}

// World-anchored 3D DDA traversal for rising oblate bubbles (hero layer) and
// fine micro-bubbles + sunlit organic marine snow (adapted from Ravine drops.wgsl).
vec4 TraceUnderwaterBubbleLayer(vec3 ro, vec3 viewDir, float tStart, float tEnd,
                                float activeSurfaceH, float usePortalSurface,
                                float cellSize, float riseSpeed, int maxSteps,
                                float minRadius, float maxRadius, bool isMicroLayer,
                                vec3 lightDir, float pixelAngular,
                                vec3 opticalFog, vec3 shallowTint,
                                vec3 waterBackdrop, vec3 waterEnvRadiance, float t)
{
    if (tEnd <= tStart + 0.02)
        return vec4(0.0);

    vec2 sectorShift = fract(uPatternOffset.xy / cellSize);
    vec3 gridRo = ro + vec3(sectorShift.x * cellSize, 0.0, sectorShift.y * cellSize);
    vec3 startPos = gridRo + viewDir * tStart;
    vec3 cell = floor(startPos / cellSize);
    vec3 invDir = vec3(
        abs(viewDir.x) > 1.0e-5 ? 1.0 / viewDir.x : 1.0e5,
        abs(viewDir.y) > 1.0e-5 ? 1.0 / viewDir.y : 1.0e5,
        abs(viewDir.z) > 1.0e-5 ? 1.0 / viewDir.z : 1.0e5);
    vec3 stepSign = vec3(viewDir.x >= 0.0 ? 1.0 : -1.0,
                         viewDir.y >= 0.0 ? 1.0 : -1.0,
                         viewDir.z >= 0.0 ? 1.0 : -1.0);
    vec3 nextBound = (cell + max(stepSign, vec3(0.0))) * cellSize;
    vec3 tMax = tStart + (nextBound - startPos) * invDir;
    vec3 tDelta = abs(cellSize * invDir);

    vec3 accum = vec3(0.0);
    float trans = 1.0;
    vec3 sunDirW = normalize(uSunDirection.xyz);
    float sunAbove = smoothstep(0.02, 0.25, sunDirW.y);
    float snowFlare = pow(max(dot(viewDir, sunDirW), 0.0), 6.0);

    for (int i = 0; i < maxSteps; ++i)
    {
        float tExit = min(min(tMax.x, tMax.y), tMax.z);
        float cellCenterT = min(tExit, tEnd);
        vec3 cellMin = cell * cellSize;
        if (cellMin.y < activeSurfaceH + 0.05)
        {
            vec3 h = OceanHash33(cell + (isMicroLayer ? vec3(19.3, 47.1, 7.7) : vec3(0.0)));
            // Higher bubble density in the upper aerated column, gentler stream deeper down.
            float approxDepth = max(activeSurfaceH - (cellMin.y + 0.5 * cellSize), 0.0);
            float spawnProb = isMicroLayer
                ? (approxDepth < 3.0 ? 0.62 : 0.42)
                : (approxDepth < 2.5 ? 0.62 : 0.34);
            if (h.x < spawnProb)
            {
                float cycle = fract(h.y + t * riseSpeed / max(cellSize * 4.0, 0.4));
                vec3 wobble = vec3(
                    sin(t * (1.8 + 1.4 * h.z) + h.y * 6.28318),
                    0.0,
                    cos(t * (1.5 + 1.2 * h.x) + h.z * 6.28318)) * (0.06 * cellSize);
                vec3 localCenter = vec3(
                    mix(0.20, 0.80, h.y),
                    mix(0.18, 0.82, cycle),
                    mix(0.20, 0.80, h.z)) * cellSize;
                vec3 center = cellMin + localCenter + wobble;
                center.xz -= sectorShift * cellSize;

                float hitT = dot(center - ro, viewDir);
                if (hitT > tStart + 0.04 && hitT < tEnd - 0.02)
                {
                    float surfH = activeSurfaceH;
                    if (usePortalSurface < 0.5)
                        surfH = OceanHeightAt(center.xz, hitT);
                    float depthBelow = max(surfH - center.y, 0.0);
                    if (depthBelow > 0.03)
                    {
                        float pixelWorld = max(pixelAngular * hitT, 0.0005);
                        float pressureScale = pow(1.0 + 0.097 * depthBelow, -1.0 / 3.0);
                        float radius = mix(minRadius, maxRadius, h.z * h.z) * pressureScale;
                        float edgeFade = smoothstep(0.03, 0.14, depthBelow)
                                       * smoothstep(0.0, 0.12, cycle) * (1.0 - smoothstep(0.88, 1.0, cycle))
                                       * (1.0 - smoothstep(tEnd * 0.72, tEnd, hitT));
                        vec3 perp = (ro + viewDir * hitT) - center;
                        float distToCenter = length(perp);
                        float boundR = radius + pixelWorld * 1.6;
                        if (distToCenter < boundR && edgeFade > 0.005)
                        {
                            float shadowVis = SampleGodRayShadow(center, GodRayViewDepth(center));
                            float toSurf = depthBelow / max(lightDir.y, 0.08);
                            vec2 entryXZ = center.xz + lightDir.xz * toSurf;
                            float focus = GodRayCausticFocus(entryXZ, depthBelow, t);
                            float rayMask = GodRaySurfaceMask(entryXZ, t, max(uGodRays.z, 1.0));
                            vec4 sampleCol = vec4(0.0);
                            if (isMicroLayer && h.y > 0.52)
                            {
                                // Sunlit organic marine snow fleck (Ravine drops.wgsl:388-396)
                                float soft = 1.0 - smoothstep(radius * 0.25, boundR, distToCenter);
                                float spin = 0.66 + 0.44 * sin(t * (0.67 + 2.99 * h.z) + h.x * 12.0);
                                float beamPow = sunAbove * mix(0.10, 1.0, shadowVis) * mix(0.15, 1.0, rayMask) * focus * spin * (0.61 + 2.2 * snowFlare);
                                vec3 snowCol = max(waterBackdrop * (0.98 + 0.10 * beamPow),
                                                   waterEnvRadiance * (0.55 + 0.95 * beamPow) + uSunColor.rgb * vec3(0.03, 0.028, 0.022) * beamPow);
                                sampleCol = vec4(snowCol, soft * (0.28 + 0.36 * h.x) * min(1.0, (radius / pixelWorld) * 1.5 + 0.25));
                            }
                            else
                            {
                                float ratio = isMicroLayer ? 0.94 : (1.0 - 0.27 * smoothstep(0.003, 0.013, radius));
                                sampleCol = RavineBubbleShade(center, radius, ratio, hitT, ro, viewDir, lightDir,
                                                              pixelWorld, uSunColor.rgb, shallowTint,
                                                              waterBackdrop, waterEnvRadiance,
                                                              mix(0.15, 1.0, shadowVis), focus);
                                // Energy-conserving coverage clamp for sub-pixel micro-bubbles.
                                float subPx = clamp(radius / max(pixelWorld * 0.85, 1.0e-4), 0.15, 1.0);
                                sampleCol.a *= subPx * subPx;
                            }
                            float distFade = exp(-(hitT - tStart) * dot(max(opticalFog, vec3(0.004)), vec3(0.25, 0.45, 0.30)) * 0.45);
                            float a = clamp(sampleCol.a * edgeFade * distFade, 0.0, 0.95);
                            if (a > 0.001)
                            {
                                accum += trans * a * sampleCol.rgb;
                                trans *= (1.0 - a);
                                if (trans < 0.04)
                                    break;
                            }
                        }
                    }
                }
            }
        }

        if (tExit >= tEnd || cellCenterT >= tEnd)
            break;
        if (tMax.x < tMax.y)
        {
            if (tMax.x < tMax.z) { cell.x += stepSign.x; tMax.x += tDelta.x; }
            else { cell.z += stepSign.z; tMax.z += tDelta.z; }
        }
        else
        {
            if (tMax.y < tMax.z) { cell.y += stepSign.y; tMax.y += tDelta.y; }
            else { cell.z += stepSign.z; tMax.z += tDelta.z; }
        }
    }

    return vec4(accum, 1.0 - trans);
}

vec4 IntegrateUnderwaterBubbles(vec3 viewDir, float waterStart, float waterDist,
                                float activeSurfaceH, float usePortalSurface,
                                float pixelAngular, vec3 opticalFog, vec3 shallowTint,
                                vec3 waterBackdrop, vec3 waterEnvRadiance)
{
    if (waterDist <= 0.05)
        return vec4(0.0);

    vec3 sunDirW = normalize(uSunDirection.xyz);
    vec3 lightDir = -refract(-sunDirW, vec3(0.0, 1.0, 0.0), 1.0 / max(uShape.y, 1.0));
    float t = uMisc.w;

    float heroEnd = waterStart + min(waterDist, 6.5);
    vec4 hero = TraceUnderwaterBubbleLayer(uCameraPos.xyz, viewDir, waterStart, heroEnd,
                                           activeSurfaceH, usePortalSurface,
                                           0.50, 0.26, 16, 0.0030, 0.0092, false,
                                           lightDir, pixelAngular, opticalFog, shallowTint,
                                           waterBackdrop, waterEnvRadiance, t);

    float microEnd = waterStart + min(waterDist, 4.2);
    vec4 micro = TraceUnderwaterBubbleLayer(uCameraPos.xyz, viewDir, waterStart, microEnd,
                                            activeSurfaceH, usePortalSurface,
                                            0.26, 0.09, 18, 0.0009, 0.0024, true,
                                            lightDir, pixelAngular, opticalFog, shallowTint,
                                            waterBackdrop, waterEnvRadiance, t);

    vec3 rgb = hero.rgb + (1.0 - hero.a) * micro.rgb;
    float alpha = clamp(hero.a + (1.0 - hero.a) * micro.a, 0.0, 1.0);
    return vec4(rgb, alpha);
}

void main()
{
    vec2 uv = clamp(vUV, vec2(0.0), vec2(1.0));
    // uScene (the scene copy) and uDepth (the resolved depth) have one mip, so the
    // explicit-LOD fetches below read exactly what texture() would, and stay legal
    // inside the per-quad branches.
    vec3 sceneAtPixel = SceneAbsolute(uv);

    // A dry camera sees water only through a portal volume, and its lens is off
    // (FillUnderwaterParams), so this ray is the one the full path shades. A pixel
    // whose ray crosses no volume before its scene depth keeps the scene.
    bool dryCamera = uPortalExtra.z > 0.5;
    vec4 dryPortalHit = vec4(0.0);
    if (dryCamera)
    {
        vec3 dryViewDir = normalize(WorldFromDepth(uv, 1.0e-4) - uCameraPos.xyz);
        float dryDepth = textureLod(uDepth, uv, 0.0).r;
        float drySceneDist = uFogDensity.w;
        if (!IsBackgroundDepth(dryDepth))
            drySceneDist = length(WorldFromDepth(uv, dryDepth) - uCameraPos.xyz);
        dryPortalHit = UnderwaterPortalHit(dryViewDir, drySceneDist);
    }
    bool pixelSeesWater = !dryCamera || dryPortalHit.x > 0.001;

    // The shading takes screen-space derivatives, which need every lane of the 2x2
    // quad, so it is skipped only where no pixel of the quad sees water. The work
    // runs in three branches on that quad decision; the decision sits between them,
    // in uniform control flow, and a skipped quad pays only for it.
    bool shadeQuad = GE_QuadAny(pixelSeesWater);

    // --- Phase 1: the per-pixel waterline against the REAL displaced surface ---
    vec3 viewDir = vec3(0.0, 0.0, 1.0);
    float reach = 0.01;
    float oceanH = 0.0;
    float signedDepth = -1.0;                                 // > 0 => underwater
    vec4 lensPlane = vec4(0.0);
    vec2 uvUW = uv;
    if (shadeQuad)
    {
        // Classify at the real near plane so shallow submersion keeps the upward
        // view underwater until the lens itself crosses the surface.
        vec3 probe = WorldFromDepth(uv, 1.0);
        reach = max(length(probe - uCameraPos.xyz), 0.01);
        oceanH = OceanHeightAt(probe.xz, reach);
        // Only a shallow, open FFT ocean needs a mesh lookup at the lens.
        // Local spectra and combined cascades keep their own surface samplers.
        const float waterlineBand = 0.5; // meters above and below the continuous wave field
        if (!dryCamera && uPortal.x == 0.0 && uPortalExtra.y == 0.0 && uFFTParams.x > 0.5 &&
            uFFTParams.y > 0.5 && uFFTParams.z > 0.0 && uCombineAvailable == 0u &&
            UnderwaterLocalFFTMaskBits() == 0u && abs(oceanH - probe.y) < waterlineBand)
        {
            lensPlane = OceanWaterlinePlane(uCameraPos.xyz, uMisc.x, uPatternOffset.zw, uLocalFFT.w, uLocalFFT.z);
            if (reach < lensPlane.w)
                oceanH = mix(OceanWaterlineHeight(lensPlane, probe.xz - uCameraPos.xz), oceanH,
                             smoothstep(0.5 * lensPlane.w, lensPlane.w, reach));
        }
        signedDepth = oceanH - probe.y;                       // pre-distort

        // --- Screen distortion: an intersection refraction pinch, then a Brown-Conrady barrel.
        // The pinch follows the approach of Wicked Engine's underwater effect. After the pinch,
        // RECOMPUTE the probe from the bent ray so the waterline mask + fog track the boundary. ---
        if (uDistortion.x > 0.5)
        {
            vec2 ndc = UvToNdc(uv);
            float blend = exp(-abs(signedDepth) / max(reach, 0.01) * 50.0); // 50: how tightly the pinch hugs the contact
            ndc *= mix(1.0, mix(1.0, 0.92, clamp(uDistortion.w, 0.0, 1.0)), blend); // pinch toward centre
            float r2 = dot(ndc, ndc) * 0.9;
            ndc *= 1.0 + uDistortion.y * r2 + uDistortion.z * r2 * r2;             // barrel lens
            uvUW = clamp(NdcToUv(ndc), 0.0, 1.0);
            probe = WorldFromDepth(uvUW, 1.0);
            reach = max(length(probe - uCameraPos.xyz), 0.01);
            oceanH = OceanSegmentHeight(lensPlane, probe.xz, reach);
            signedDepth = oceanH - probe.y;                                        // recomputed for the mask
        }
    }

    float signedDepthWidth = fwidth(signedDepth);
    vec2 edgeGrad = vec2(dFdx(signedDepth), dFdy(signedDepth));

    // --- Phase 2: the waterline mask, the refracted scene sample and the water segment ---
    vec3 originalColor = sceneAtPixel;                        // above-water: untouched away from the seam
    vec3 scene = sceneAtPixel;
    float rawDepth = 0.0;
    float sceneDist = uFogDensity.w;
    vec3 worldPos = uCameraPos.xyz;
    float belowMask = 0.0;
    float seamProximity = 0.0;
    float ripple = 0.0;
    vec4 portalHit = dryPortalHit;
    vec3 opticalFog = uFogDensity.rgb, opticalShallow = uShallowTint.rgb, opticalDeep = uDeepTint.rgb;
    float waterStart = 0.0;
    float waterDist = 0.0;
    float activeSurfaceH = oceanH;
    float portalSurface = 0.0;
    vec3 underwaterSun = vec3(0.0, 1.0, 0.0);
    float depthBelow = 0.0;
    float heightAbove = 0.0;
    vec2 causticUV = vec2(0.0);
    if (shadeQuad)
    {
        // Waterline mask + refraction. The transition should feel like a lensing
        // boundary, not a painted solid stripe: soften over a small world-space band and
        // bend both sides of the scene sample along the screen-space waterline normal.
        // Retain the authored transition width at a one-meter reference reach.
        // A short near plane must not spread its default feather over the whole frame.
        float edgeSoftness = max(uShape.w * reach, 0.00005);
        float edgeAa = max(signedDepthWidth * 1.5, 1.0e-4);
        belowMask = smoothstep(-edgeSoftness - edgeAa, edgeSoftness + edgeAa, signedDepth);
        seamProximity = 1.0 - smoothstep(0.0, edgeSoftness * 2.5 + edgeAa, abs(signedDepth));
        vec2 edgeNormal = dot(edgeGrad, edgeGrad) > 1.0e-8 ? normalize(edgeGrad) : vec2(0.0, 1.0);
        vec2 edgeTangent = vec2(-edgeNormal.y, edgeNormal.x);
        ripple = 0.55 * sin(dot(gl_FragCoord.xy, vec2(0.071, 0.033)) + uMisc.w * 2.1)
               + 0.45 * sin(dot(gl_FragCoord.xy, vec2(-0.041, 0.097)) - uMisc.w * 1.4);
        float refractStrength = seamProximity * clamp(uDistortion.w, 0.0, 2.0) * step(0.5, uDistortion.x);
        vec2 seamOffset = (edgeNormal * (0.45 + 0.35 * ripple) + edgeTangent * ripple * 0.55)
                        * refractStrength * 3.0 / vec2(textureSize(uScene, 0));
        vec2 sceneUV = clamp(mix(uvUW, uvUW + seamOffset, seamProximity), vec2(0.0), vec2(1.0));
        originalColor = mix(originalColor, SceneAbsolute(sceneUV), seamProximity * 0.65);

        viewDir = normalize(WorldFromDepth(sceneUV, 1.0e-4) - uCameraPos.xyz);
        scene = SceneAbsolute(sceneUV);
        rawDepth = textureLod(uDepth, sceneUV, 0.0).r;
        worldPos = uCameraPos.xyz + viewDir * uFogDensity.w;
        if (!IsBackgroundDepth(rawDepth))
        {
            worldPos = WorldFromDepth(sceneUV, rawDepth);
            // Extinction is measured through water, not through the air before a
            // river. Clamping the whole ray at the fog range cuts distant caustics
            // and bounded volumes off along a visible camera-centered arc.
            sceneDist = length(worldPos - uCameraPos.xyz);
        }

        vec2 waterSegment = vec2(0.0, sceneDist);
        if (uPortalExtra.y == 0.0 && belowMask > 0.0)
            waterSegment = OceanWaterSegment(viewDir, reach, sceneDist, lensPlane);
        if (!dryCamera)
            portalHit = UnderwaterPortalHit(viewDir, sceneDist);
        waterStart = waterSegment.x;
        waterDist = waterSegment.y;
        if (uPortalExtra.y > 0.0)
        {
            belowMask = portalHit.x;
            originalColor = mix(sceneAtPixel, originalColor, portalHit.x);
        }
        if (portalHit.x > 0.001)
        {
            belowMask = max(belowMask, portalHit.x);
            waterStart = portalHit.y;
            waterDist = portalHit.z;
            activeSurfaceH = portalHit.w;
            portalSurface = 1.0;
        }

        // The compat profile carries no water-body materials: ocean_material_profiles.glsl
        // compiles their buffer out there and OceanFindMaterial finds none.
#if !defined(GE_COMPAT_PROFILE)
        int waterMaterial = OceanFindMaterial((uCameraPos.xyz + viewDir * (waterStart + 0.1)).xz);
        if (waterMaterial >= 0)
        {
            opticalFog = oceanMaterials[waterMaterial].material.fog.rgb;
            opticalShallow = oceanMaterials[waterMaterial].material.shallow.rgb;
            opticalDeep = oceanMaterials[waterMaterial].material.deep.rgb;
        }
#endif

        vec3 sunDir = normalize(uSunDirection.xyz);
        underwaterSun = -refract(-sunDir, vec3(0, 1, 0), 1.0 / max(uShape.y, 1.0));
        float receiverSurface = activeSurfaceH;
        if (portalSurface < 0.5)
            receiverSurface = OceanHeightAt(worldPos.xz, sceneDist);
        depthBelow = max(receiverSurface - worldPos.y, 0.0);
        heightAbove = max(worldPos.y - receiverSurface, 0.0);
        vec2 basePos = worldPos.xz + underwaterSun.xz * (depthBelow - heightAbove) / max(underwaterSun.y, 0.1);
        float invScale = 1.0 / max(uCaustics.x, 0.01);
        float t = uMisc.w;
        vec2 distortion = vec2(sin((basePos.y / uCausticsFocus.z + t * 0.23) + uCausticsDistortionPhase.x),
                               cos((basePos.x / uCausticsFocus.z - t * 0.19) + uCausticsDistortionPhase.y)) * uCausticsFocus.y;
        causticUV = basePos * invScale + distortion;
    }

    // Reconstruct a receiver normal before divergent flow. Orient it toward the
    // camera, which rejects downward-facing ceilings while keeping the seabed lit.
    vec3 worldDx = dFdx(worldPos), worldDy = dFdy(worldPos);
    vec2 causticDx = dFdx(causticUV), causticDy = dFdy(causticUV);
    float pixelAngular = max(length(fwidth(viewDir)), 1.0e-4);

    // --- Phase 3: caustics, fog, in-scatter, god rays and the meniscus ---
    vec3 result = sceneAtPixel;
    if (shadeQuad)
    {
        vec3 receiverNormal = cross(worldDx, worldDy);
        receiverNormal /= max(length(receiverNormal), 1e-6);
        if (dot(receiverNormal, -viewDir) < 0.0)
            receiverNormal = -receiverNormal;
        vec3 sunDir = normalize(uSunDirection.xyz);
        float t = uMisc.w;
        vec2 textureExtent = vec2(textureSize(uOceanCaustics, 0));
        vec2 footprintX = causticDx * textureExtent;
        vec2 footprintY = causticDy * textureExtent;
        float footprintLod = 0.5 * log2(max(max(dot(footprintX, footprintX), dot(footprintY, footprintY)), 1.0));
        float focalLod = abs(depthBelow - uCaustics.w) / max(uCausticsFocus.x, 0.001);
        float causticLod = max(footprintLod, focalLod);
        if (uShape.x > 0.5 && !IsBackgroundDepth(rawDepth) && belowMask > 0.01 && sunDir.y > 0.0)
        {
            float a = textureLod(uOceanCaustics, (causticUV + vec2(0.044 * t + 17.16, -0.169 * t)) + uCausticsOffset.xy,
                                 causticLod).b;
            float b = textureLod(uOceanCaustics, (1.37 * causticUV + vec2(0.248 * t, 0.117 * t)) + uCausticsOffset.zw,
                                 causticLod + 0.45).b;
            float contrast = (a * b - uCaustics.y) * uCaustics.z;
            float belowWeight = exp(-depthBelow * max(dot(opticalFog, vec3(0.333)), 0.01)) * step(0.001, depthBelow);
            // A ray can cross a river and reach dry ground beyond its bank. Light
            // only receivers still inside the intersected water interval.
            if (portalSurface > 0.5)
                belowWeight *= step(length(worldPos - uCameraPos.xyz), waterStart + waterDist + 0.03);
            float reflectedWeight = exp(-heightAbove * max(uReflectedCaustics.z, 0.01))
                * (1.0 - smoothstep(0.0, max(uReflectedCaustics.y, 0.001), heightAbove)) * step(0.001, heightAbove);
            float receiverFacing = max(dot(receiverNormal, underwaterSun), 0.0);
            float reflectedFacing = max(dot(receiverNormal, -underwaterSun), 0.0);
            float illumination = smoothstep(0.0, 0.15, sunDir.y)
                * SampleGodRayShadow(worldPos + receiverNormal * 0.03, GodRayViewDepth(worldPos));
            float weight = belowWeight * receiverFacing + reflectedWeight * reflectedFacing * uReflectedCaustics.x;
            scene *= max(1.0 + contrast * weight * illumination * belowMask, 0.0);
        }

        // --- Volumetric underwater fog (Ravine front-to-back quadratic march + CSM shadows) ---
        vec3 sunDirW = normalize(uSunDirection.xyz);
        float sunAbove = smoothstep(0.02, 0.15, sunDirW.y);
        vec3 inscatterTerm = vec3(0.0);
        if (uInscatter.x > 0.5)
        {
            // Refract the sun into the water (Snell) for the in-scatter phase term.
            vec3 Ldir = refract(-sunDirW, vec3(0.0, 1.0, 0.0), 1.0 / max(uShape.y, 1.0));
            float cosT = dot(viewDir, -Ldir);
            float camDepth = max(uMisc.z, 0.0);
            vec3 insc = uSunColor.rgb * HgPhase(uInscatter.z, cosT) * (vec3(1.0) - clamp(opticalFog, 0.0, 1.0)) *
                        exp(-camDepth * max(uInscatter.w, 0.0)) * sunAbove;
            inscatterTerm = max(insc, vec3(0.0)) * uInscatter.y;
        }

        vec3 fogTrans = vec3(1.0);
        vec3 fogInscatter = vec3(0.0);
        bool extendToInfinity = !dryCamera && portalSurface < 0.5 && IsBackgroundDepth(rawDepth) && waterDist >= sceneDist - 0.5;
        IntegrateUnderwaterFog(viewDir, waterStart, waterDist, activeSurfaceH, portalSurface, extendToInfinity,
                               opticalFog, opticalShallow, opticalDeep, inscatterTerm, sunAbove,
                               fogTrans, fogInscatter);
        vec3 fogged = scene * fogTrans + fogInscatter;

        // Above the wavy line keep the untouched frame; below, the underwater look.
        result = mix(originalColor, fogged, belowMask);

        // --- God rays (additive, underwater) ---
        // Exponential importance-sampled volumetric integration with wave-caustic focusing
        // and IGN jitter (adapted from Ravine compose.wgsl).
        if (uGodRays.x > 0.5)
        {
            result += IntegrateUnderwaterGodRays(viewDir, waterStart, waterDist, belowMask,
                                                 activeSurfaceH, portalSurface, opticalFog, opticalShallow);
        }

        // --- Rising oblate bubbles & sunlit marine snow (adapted from Ravine drops.wgsl) ---
        if (belowMask > 0.01 && waterDist > 0.05)
        {
            vec3 waterEnvRadiance = max(fogInscatter, uSunColor.rgb * 0.03 * max(opticalShallow, vec3(0.06, 0.18, 0.22)));
            vec4 bubbles = IntegrateUnderwaterBubbles(viewDir, waterStart, waterDist,
                                                      activeSurfaceH, portalSurface, pixelAngular,
                                                      opticalFog, opticalShallow,
                                                      result, waterEnvRadiance);
            float bubbleMask = bubbles.a * belowMask;
            result = result * (1.0 - bubbleMask) + bubbles.rgb * belowMask;
        }

        // --- Capillary waterline meniscus (adapted from Ravine post.wgsl:551-569, 683-695) ---
        // Asymmetric fillet curve (wider submerged lip, tighter air crest) with a subtle
        // dark TIR trough on the underwater side and a sky-tinted glint crest on the air side.
        float menis = max(uMisc.y, 0.0);
        if (menis > 1e-4)
        {
            float aa = max(signedDepthWidth, 1e-5);
            float menis01 = clamp(menis / 0.5, 0.0, 1.0);
            float bandW = max((0.75 + menis * 10.0) * aa, 1e-5);
            float curveScale = signedDepth > 0.0 ? 0.794 : 0.439;
            float normD = signedDepth / (bandW * curveScale);
            float wet = exp(-normD * normD);
            float troughArg = (signedDepth - 0.19 * bandW) / max(bandW * 0.28, 1e-5);
            float meniscusTrough = exp(-troughArg * troughArg);
            float glintArg = (signedDepth + 0.283 * bandW) / max(bandW * 0.153, 1e-5);
            float meniscusGlint = exp(-glintArg * glintArg);

            float breakup = mix(0.42, 1.0, smoothstep(-0.65, 0.55, ripple));
            float portalGate = uPortalExtra.y > 0.0 ? portalHit.x : 1.0;
            float seamWeight = seamProximity * breakup * portalGate;
            float seamStrength = clamp(uShallowTint.a * mix(0.28, 0.55, menis01) * seamWeight, 0.0, 1.0);

            result *= 1.0 - meniscusTrough * 0.318 * seamStrength;
            vec3 sheenTint = mix(opticalShallow, vec3(0.69, 0.76, 0.71), 0.55);
            result = mix(result, mix(result, sheenTint, 0.30) + vec3(0.03), wet * seamStrength * 0.38);
            result += sheenTint * (meniscusGlint * seamStrength * (0.14 + 0.18 * menis01));
        }
    }

    outColor = vec4((pixelSeesWater ? result : sceneAtPixel) *
                    GE_PreExposure(), 1.0);
}
