#version 450

// Pass 2 of the two-pass ComicOutline post-process.
// Consumes precomputed edge channels from comic_outline_edges.frag (silhouette, crease,
// color/luma, axisCode) to perform stroke dilation, world-/object-anchored ink modulation,
// surface- and distance-tinted ink colors, flat-ground-suppressed contour hatching, and
// optional paper grain.

#include "Includes/compat_profile.glsl"
#include "Includes/reverse_z.glsl"
#include "Includes/screen_position.glsl"
#include "Includes/octahedral_normal.glsl"
#include "Includes/view_origin.glsl"
#include "Includes/comic_outline.glsl"

#define GE_EXPOSURE_HISTORY_BINDING 7
#define GE_EXPOSURE_HISTORY_NAME ExposureHistory
#include "Includes/exposure_history.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 8) uniform sampler2D uSceneDepth;
layout(set = 0, binding = 2) uniform sampler2D uNormalRoughness;
layout(set = 0, binding = 3) uniform sampler2D uObjectAnchor;
layout(set = 0, binding = 4) uniform usampler2D uLayerMask;
layout(set = 0, binding = 9) uniform sampler2D uEdges;

layout(set = 0, binding = 5, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;

layout(set = 0, binding = 6, std140) uniform ComicOutlineParams
{
    vec4 Color;                  // rgba linear
    float Intensity;
    float MinWidth;
    float MaxWidth;
    float WidthVariation;
    float DepthSensitivity;
    float NormalSensitivity;
    float LumaSensitivity;
    float GapAmount;
    float GapScale;
    float GapSoftness;
    float GapSpacingRandomness;
    float GapWidthRandomness;
    int GapPattern;
    int GapCustomPattern;
    float Irregularity;
    float DistanceFadeStart;
    float DistanceFadeEnd;
    float SilhouettePriority;
    float ShadowWeight;
    float PencilGrain;
    float HatchIntensity;
    float HatchDensity;
    float HatchShadowThreshold;
    float HatchCrossThreshold;
    float HatchAngle;
    float HatchBreakup;
    float PaperGrain;
    int BlendMode;
    int AnchorSpace;             // 0 = Object (sticky), 1 = World
    uint OutlineLayers;
    uint HatchLayers;
    float LineSmoothing;
    int DistanceFadeEnabled;
    float DistanceMinOpacity;
    float DistanceThinning;
    int HdrInput;                // 1 = pre-exposed HDR (pre-TAA), 0 = LDR
    int HasAnchor;               // 1 = uObjectAnchor & uLayerMask populated
    int CompareSceneDepth;
    float ObjectIdSensitivity;
    float ColorSensitivity;
    float CreaseOpacity;
    float SurfaceTint;
    float DistanceColorR;
    float DistanceColorG;
    float DistanceColorB;
    float DistanceColorBlend;
    float HatchFlatSuppress;
    int Pad0;
} pc;

float LumaRec709(vec3 rgb)
{
    return dot(max(rgb, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
}

vec3 ToDisplayRgb(vec3 rgb, float toDisplay)
{
    vec3 c = max(rgb, vec3(0.0));
    if (pc.HdrInput != 0)
    {
        c *= max(toDisplay, 1.0e-6);
        c = c / (vec3(1.0) + c);
    }
    return clamp(c, vec3(0.0), vec3(1.0));
}

vec3 ViewPosFromDepth(vec2 uv, float rawDepth)
{
    vec2 ndc = GE_ViewportUVToYUpNdc(uv);
    vec4 h = ViewParams.ge_invProj * vec4(ndc, rawDepth, 1.0);
    float invW = abs(h.w) > 1e-6 ? (1.0 / h.w) : 1.0;
    return h.xyz * invW;
}

vec3 ReconstructViewNormalFromDepth(vec2 uv, vec2 texel, vec3 centerViewPos)
{
    vec2 uvR = clamp(uv + vec2(texel.x, 0.0), vec2(0.0), vec2(1.0));
    vec2 uvL = clamp(uv - vec2(texel.x, 0.0), vec2(0.0), vec2(1.0));
    vec2 uvD = clamp(uv + vec2(0.0, texel.y), vec2(0.0), vec2(1.0));
    vec2 uvU = clamp(uv - vec2(0.0, texel.y), vec2(0.0), vec2(1.0));

    float dR = textureLod(uDepth, uvR, 0.0).r;
    float dL = textureLod(uDepth, uvL, 0.0).r;
    float dD = textureLod(uDepth, uvD, 0.0).r;
    float dU = textureLod(uDepth, uvU, 0.0).r;

    vec3 posR = IsBackgroundDepth(dR) ? centerViewPos : ViewPosFromDepth(uvR, dR);
    vec3 posL = IsBackgroundDepth(dL) ? centerViewPos : ViewPosFromDepth(uvL, dL);
    vec3 posD = IsBackgroundDepth(dD) ? centerViewPos : ViewPosFromDepth(uvD, dD);
    vec3 posU = IsBackgroundDepth(dU) ? centerViewPos : ViewPosFromDepth(uvU, dU);

    vec3 ddx = vec3(1.0, 0.0, 0.0);
    if (!IsBackgroundDepth(dR) && !IsBackgroundDepth(dL))
        ddx = (length(posR - centerViewPos) < length(centerViewPos - posL)) ? (posR - centerViewPos) : (centerViewPos - posL);
    else if (!IsBackgroundDepth(dR))
        ddx = posR - centerViewPos;
    else if (!IsBackgroundDepth(dL))
        ddx = centerViewPos - posL;

    vec3 ddy = vec3(0.0, 1.0, 0.0);
    if (!IsBackgroundDepth(dD) && !IsBackgroundDepth(dU))
        ddy = (length(posD - centerViewPos) < length(centerViewPos - posU)) ? (posD - centerViewPos) : (centerViewPos - posU);
    else if (!IsBackgroundDepth(dD))
        ddy = posD - centerViewPos;
    else if (!IsBackgroundDepth(dU))
        ddy = centerViewPos - posU;

    vec3 n = cross(ddy, ddx);
    float lenSq = dot(n, n);
    if (lenSq <= 1e-10)
        return vec3(0.0, 0.0, -1.0);
    n *= inversesqrt(lenSq);
    if (dot(n, -centerViewPos) < 0.0)
        n = -n;
    return n;
}

// Reverse Z. The ocean can cover a mesh whose normal and object anchor are still in the scene buffers.
bool CoversScene(vec2 uv, float rawDepth)
{
    return pc.CompareSceneDepth != 0 && rawDepth > textureLod(uSceneDepth, uv, 0.0).r;
}

vec3 SampleViewNormal(vec2 uv, vec2 texel, vec3 centerViewPos, float rawDepth, bool hasNormalBuffer)
{
    if (hasNormalBuffer && !IsBackgroundDepth(rawDepth) && !CoversScene(uv, rawDepth))
    {
        vec4 nr = textureLod(uNormalRoughness, uv, 0.0);
        if (dot(nr.rgb, vec3(1.0)) > 1e-4)
            return GE_OctDecode(clamp(vec2(nr.r, nr.g), vec2(0.0), vec2(1.0)));
    }
    return ReconstructViewNormalFromDepth(uv, texel, centerViewPos);
}

uint SampleLayerMask(vec2 uv, float rawDepth)
{
    if (CoversScene(uv, rawDepth))
        return 1u; // Procedural ocean uses the default render layer.
    if (pc.HasAnchor == 0)
        return 0xFFFFFFFFu;
    ivec2 dims = max(textureSize(uLayerMask, 0), ivec2(1));
    ivec2 px = clamp(ivec2(floor(uv * vec2(dims))), ivec2(0), dims - ivec2(1));
    return texelFetch(uLayerMask, px, 0).r;
}

vec3 DecodeAxisDir(float axisCode)
{
    if (axisCode < 0.25)
        return vec3(1.0, 0.0, 0.0);
    if (axisCode < 0.75)
        return vec3(0.0, 1.0, 0.0);
    return vec3(0.0, 0.0, 1.0);
}

void ResolveAnchorAndNormal(vec2 uv, float rawDepth,
                            vec3 posRel,
                            vec3 sectorOrigin,
                            vec3 worldNormal,
                            out vec3 outAnchorPos,
                            out vec3 outAnchorOrigin,
                            out vec3 outTriplanarNormal)
{
    vec4 objA = textureLod(uObjectAnchor, clamp(uv, vec2(0.0), vec2(1.0)), 0.0);
    vec3 dxObj = dFdx(objA.xyz);
    vec3 dyObj = dFdy(objA.xyz);

    outAnchorPos = posRel;
    outAnchorOrigin = sectorOrigin;
    outTriplanarNormal = worldNormal;
    if (pc.AnchorSpace != 0 || pc.HasAnchor == 0 || CoversScene(uv, rawDepth))
        return;

    if (objA.w > 0.5)
    {
        outAnchorPos = objA.xyz;
        outAnchorOrigin = vec3(0.0);
        vec3 objN = cross(dxObj, dyObj);
        float lenSq = dot(objN, objN);
        if (lenSq > 1.0e-10)
            outTriplanarNormal = objN * inversesqrt(lenSq);
    }
}

void main()
{
    vec4 sceneColor = textureLod(uSceneColor, vUV, 0.0);
    if (pc.Intensity <= 0.0005 || pc.Color.a <= 0.0005)
    {
        oColor = sceneColor;
        return;
    }

    float preExp = max(GE_PreExposure(), 1.0e-6);
    float viewExp = max(GE_ResolveExposureScale(ViewParams.ge_exposureParams.x,
                                                  int(ViewParams.ge_exposureParams.y),
                                                  ExposureHistory.exposureScale), 1.0e-6);
    float toDisplay = pc.HdrInput != 0 ? (viewExp / preExp) : 1.0;
    float fromDisplay = pc.HdrInput != 0 ? (preExp / viewExp) : 1.0;

    vec2 screenSize = max(vec2(textureSize(uDepth, 0)), vec2(1.0));
    vec2 texel = vec2(1.0) / screenSize;
    bool hasNormalBuffer = dot(textureLod(uNormalRoughness, vUV, 0.0).rgb, vec3(1.0)) > 1e-4;
    bool hasLayers = pc.HasAnchor != 0 || pc.CompareSceneDepth != 0;
    bool filterHatchLayers = hasLayers && (pc.HatchLayers != 0xFFFFFFFFu);

    float creaseOpacity = clamp(pc.CreaseOpacity, 0.0, 1.0);
    float cRawDepth = textureLod(uDepth, clamp(vUV, vec2(0.0), vec2(1.0)), 0.0).r;
    float cLinearZ = IsBackgroundDepth(cRawDepth)
        ? ViewParams.ge_viewRanges.y
        : max(LinearizeReverseZ(cRawDepth, ViewParams.ge_depthTerms), 0.01);
    vec3 cDisplayRgb = ToDisplayRgb(sceneColor.rgb, toDisplay);
    float cLumaVal = GE_ComicDisplayLightness(LumaRec709(sceneColor.rgb), toDisplay, pc.HdrInput);

    // Precompute object-space anchor derivatives in uniform control flow for Metal/WGSL safety.
    vec3 cSectorOrigin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 cPosRel = vec3(0.0);
    vec3 cWorldNormal = vec3(0.0, 1.0, 0.0);
    vec3 cHatchPos = vec3(0.0);
    vec3 cHatchOrigin = cSectorOrigin;
    vec3 cHatchNormal = vec3(0.0, 1.0, 0.0);
    if (!IsBackgroundDepth(cRawDepth))
    {
        vec3 cViewPos = ViewPosFromDepth(vUV, cRawDepth);
        cPosRel = (ViewParams.ge_invViewRel * vec4(cViewPos, 1.0)).xyz;
        vec3 cNormalVS = SampleViewNormal(vUV, texel, cViewPos, cRawDepth, hasNormalBuffer);
        cWorldNormal = (ViewParams.ge_invViewRel * vec4(cNormalVS, 0.0)).xyz;
        float cNLenSq = dot(cWorldNormal, cWorldNormal);
        cWorldNormal = cNLenSq > 1e-6 ? cWorldNormal * inversesqrt(cNLenSq) : vec3(0.0, 1.0, 0.0);
    }
    ResolveAnchorAndNormal(vUV, cRawDepth, cPosRel, cSectorOrigin, cWorldNormal,
                           cHatchPos, cHatchOrigin, cHatchNormal);

    vec4 cEdge = textureLod(uEdges, clamp(vUV, vec2(0.0), vec2(1.0)), 0.0);
    float cSil = cEdge.r;
    float cCombined = max(cSil, max(cEdge.g, cEdge.b) * creaseOpacity);

    float bestSilhouette = 0.0;
    float bestCombined = 0.0;
    float minEdgeDistPx = 100.0;
    vec2 anchorUv = vUV;
    float anchorRawDepth = 0.0;
    float anchorLinearZ = ViewParams.ge_viewRanges.y;
    vec3 anchorAbsEdgeDir = vec3(1.0, 0.0, 0.0);

    if (cCombined > 0.02)
    {
        bestSilhouette = cSil;
        bestCombined = cCombined;
        minEdgeDistPx = 0.0;
        anchorUv = vUV;
        anchorRawDepth = cRawDepth;
        anchorLinearZ = cLinearZ;
        anchorAbsEdgeDir = DecodeAxisDir(cEdge.a);
    }

    float maxW = max(max(pc.MinWidth, pc.MaxWidth), 0.25);
    float cardEdgeSum = 0.0;
    float diagEdgeSum = 0.0;
    {
        float halfMaxW = 0.5 * maxW;
        int searchRadius = maxW > 1.05 ? clamp(int(ceil(halfMaxW)), 1, 3) : 1;
        vec2 dirs[8] = vec2[8](
            vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0),
            vec2(1.0, 1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(-1.0, -1.0));

        for (int r = 1; r <= searchRadius; ++r)
        {
            for (int d = 0; d < 8; ++d)
            {
                vec2 stepPx = dirs[d] * float(r);
                float distPx = length(stepPx);
                if (r > 1 && distPx > halfMaxW + 0.85)
                    continue;

                vec2 sUv = clamp(vUV + stepPx * texel, vec2(0.0), vec2(1.0));
                vec4 sEdge = textureLod(uEdges, sUv, 0.0);
                float sSil = sEdge.r;
                float sCombined = max(sSil, max(sEdge.g, sEdge.b) * creaseOpacity);
                if (r == 1)
                {
                    if (d < 4)
                        cardEdgeSum += sCombined;
                    else
                        diagEdgeSum += sCombined;
                }
                if (sCombined <= 0.05)
                    continue;

                if (r > 1 || distPx <= halfMaxW + 0.95)
                {
                    float sRawDepth = textureLod(uDepth, sUv, 0.0).r;
                    float sLinearZ = IsBackgroundDepth(sRawDepth)
                        ? ViewParams.ge_viewRanges.y
                        : max(LinearizeReverseZ(sRawDepth, ViewParams.ge_depthTerms), 0.01);
                    bool closer = distPx < minEdgeDistPx - 0.05;
                    bool sameDistNearer = abs(distPx - minEdgeDistPx) <= 0.05 &&
                                          (sLinearZ < anchorLinearZ || (abs(sLinearZ - anchorLinearZ) < 0.01 && sCombined > bestCombined));
                    if (closer || sameDistNearer)
                    {
                        minEdgeDistPx = distPx;
                        bestSilhouette = sSil;
                        bestCombined = sCombined;
                        anchorUv = sUv;
                        anchorRawDepth = sRawDepth;
                        anchorLinearZ = sLinearZ;
                        anchorAbsEdgeDir = DecodeAxisDir(sEdge.a);
                    }
                }
            }
        }
    }

    vec3 distTintDisplay = vec3(pc.DistanceColorR, pc.DistanceColorG, pc.DistanceColorB);
    vec3 outRgb = sceneColor.rgb;

    bool allowHatchPixel = !IsBackgroundDepth(cRawDepth) &&
                           (!filterHatchLayers || GE_ComicLayerAllowed(SampleLayerMask(vUV, cRawDepth), pc.HatchLayers));
    if (pc.HatchIntensity > 0.0005 && allowHatchPixel)
    {
        float cPixelWorldSize = cLinearZ * (2.0 * abs(ViewParams.ge_invProj[1][1]) / max(screenSize.y, 1.0));
        float cDistFade = GE_ComicDistanceFade(cLinearZ, pc.DistanceFadeStart, pc.DistanceFadeEnd);
        float cDistOpacity = GE_ComicDistanceOpacity(cLinearZ, pc.DistanceFadeStart, pc.DistanceFadeEnd,
                                                     pc.DistanceFadeEnabled, pc.DistanceMinOpacity);
        float hatch = GE_ComicTriplanarHatch(cHatchPos, cHatchOrigin, cWorldNormal, cPixelWorldSize, cLumaVal,
                                             pc.HatchDensity, pc.HatchShadowThreshold,
                                             pc.HatchCrossThreshold, pc.HatchAngle,
                                             pc.HatchBreakup, pc.PencilGrain,
                                             pc.HatchFlatSuppress);
        float hatchAlpha = clamp(hatch * cDistOpacity * pc.HatchIntensity * pc.Color.a * pc.Intensity, 0.0, 1.0);
        if (hatchAlpha > 0.0005)
        {
            vec3 hatchInk = GE_ComicResolveInkColor(pc.Color.rgb, cDisplayRgb, pc.SurfaceTint,
                                                    distTintDisplay, pc.DistanceColorBlend, cDistFade) * fromDisplay;
            outRgb = GE_ComicInkBlend(outRgb, hatchInk, hatchAlpha, pc.BlendMode);
        }
    }

    if (bestCombined > 0.02 && !IsBackgroundDepth(anchorRawDepth))
    {
        vec3 anchorViewPos = ViewPosFromDepth(anchorUv, anchorRawDepth);
        vec3 anchorPosRel = (ViewParams.ge_invViewRel * vec4(anchorViewPos, 1.0)).xyz;
        vec3 strokePos = anchorPosRel;
        vec3 strokeOrigin = cSectorOrigin;
        if (pc.AnchorSpace == 0 && pc.HasAnchor != 0 && !CoversScene(anchorUv, anchorRawDepth))
        {
            vec4 objAnchor = textureLod(uObjectAnchor, clamp(anchorUv, vec2(0.0), vec2(1.0)), 0.0);
            if (objAnchor.w > 0.5)
            {
                strokePos = objAnchor.xyz;
                strokeOrigin = vec3(0.0);
            }
        }

        vec3 anchorRawRgb = (minEdgeDistPx <= 0.01) ? sceneColor.rgb : textureLod(uSceneColor, anchorUv, 0.0).rgb;
        vec3 anchorDisplayRgb = (minEdgeDistPx <= 0.01) ? cDisplayRgb : ToDisplayRgb(anchorRawRgb, toDisplay);
        float anchorLuma = (minEdgeDistPx <= 0.01)
            ? cLumaVal
            : GE_ComicDisplayLightness(LumaRec709(anchorRawRgb), toDisplay, pc.HdrInput);

        float pixelWorldSize = anchorLinearZ * (2.0 * abs(ViewParams.ge_invProj[1][1]) / max(screenSize.y, 1.0));
        vec3 warpedPos = GE_ComicWarpPosition(strokePos, strokeOrigin, pc.GapScale,
                                              pc.GapSpacingRandomness, pixelWorldSize);

        float dashNoise = GE_ComicOctaveNoise3D(warpedPos, strokeOrigin, pc.GapScale, pixelWorldSize);
        float toothNoise = GE_ComicOctaveNoise3D(warpedPos + vec3(3.17, 7.31, 1.93), strokeOrigin,
                                                 pc.GapScale * 2.6, pixelWorldSize);
        float clusterNoise = GE_ComicOctaveNoise3D(strokePos + vec3(23.7, 5.3, 13.9), strokeOrigin,
                                                   max(pc.GapScale * 0.23, 0.02), pixelWorldSize);
        float widthNoise = GE_ComicOctaveNoise3D(warpedPos + vec3(17.9, 29.3, 8.7), strokeOrigin,
                                                 max(pc.GapScale * 0.51, 0.02), pixelWorldSize);
        float nibPressure = GE_ComicOctaveNoise3D(strokePos + vec3(11.3, 4.7, 19.1), strokeOrigin,
                                                  pc.GapScale * 0.42, pixelWorldSize);

        float distFade = GE_ComicDistanceFade(anchorLinearZ, pc.DistanceFadeStart, pc.DistanceFadeEnd);
        float distOpacity = GE_ComicDistanceOpacity(anchorLinearZ, pc.DistanceFadeStart, pc.DistanceFadeEnd,
                                                    pc.DistanceFadeEnabled, pc.DistanceMinOpacity);
        float localWidth = GE_ComicStrokeWidth(pc.MinWidth,
                                               pc.MaxWidth,
                                               pc.WidthVariation,
                                               bestSilhouette,
                                               pc.SilhouettePriority,
                                               pc.ShadowWeight,
                                               anchorLuma,
                                               nibPressure,
                                               distFade,
                                               pc.DistanceThinning);

        float wobbleNoise = GE_ComicOctaveNoise3D(warpedPos + vec3(6.41, 12.19, 2.73), strokeOrigin,
                                                  max(pc.GapScale * 0.85, 0.02), pixelWorldSize);
        float neighborDensity = clamp((cardEdgeSum * 0.35 + diagEdgeSum * 0.14) / 1.5, 0.0, 1.0);
        float aaEdgeDist = cCombined > 0.02 ? 0.0 : max(0.0, minEdgeDistPx - 0.22 * neighborDensity * pc.LineSmoothing);
        float coverage = GE_ComicThinEdgeCoverage(bestCombined, localWidth, aaEdgeDist,
                                                  pc.Irregularity, wobbleNoise);
        if (cCombined <= 0.02)
        {
            float cornerPocket = smoothstep(0.90, 1.80, cardEdgeSum) * (localWidth < 1.0 ? 0.52 * localWidth : 0.65);
            coverage = max(coverage, bestCombined * cornerPocket);
        }

        float gapMask = 1.0;
        if (pc.GapPattern == 0)
        {
            gapMask = GE_ComicGapMask(pc.GapAmount,
                                      pc.GapSoftness,
                                      pc.GapSpacingRandomness,
                                      pc.GapWidthRandomness,
                                      bestSilhouette,
                                      pc.SilhouettePriority,
                                      dashNoise,
                                      toothNoise,
                                      clusterNoise,
                                      widthNoise);
        }
        else
        {
            gapMask = GE_ComicPatternGapMask(strokePos,
                                             strokeOrigin,
                                             anchorAbsEdgeDir,
                                             pc.GapScale,
                                             pixelWorldSize,
                                             pc.GapAmount,
                                             pc.GapSoftness,
                                             pc.GapSpacingRandomness,
                                             pc.GapWidthRandomness,
                                             bestSilhouette,
                                             pc.SilhouettePriority,
                                             pc.GapPattern,
                                             pc.GapCustomPattern);
        }

        float pencilTooth = GE_ComicPencilTooth(strokePos, strokeOrigin, pc.GapScale,
                                                pixelWorldSize, pc.PencilGrain,
                                                anchorLuma, bestSilhouette);
        float finalAlpha = clamp(coverage * gapMask * pencilTooth * distOpacity * pc.Color.a * pc.Intensity, 0.0, 1.0);
        vec3 inkColor = GE_ComicResolveInkColor(pc.Color.rgb, anchorDisplayRgb, pc.SurfaceTint,
                                                distTintDisplay, pc.DistanceColorBlend, distFade) * fromDisplay;
        outRgb = GE_ComicInkBlend(outRgb, inkColor, finalAlpha, pc.BlendMode);
    }

    if (pc.HdrInput != 0)
        outRgb = GE_ComicPaperGrainHDR(outRgb, gl_FragCoord.x, gl_FragCoord.y, pc.PaperGrain * pc.Intensity, fromDisplay);
    else
        outRgb = GE_ComicPaperGrain(outRgb, gl_FragCoord.x, gl_FragCoord.y, pc.PaperGrain * pc.Intensity);
    oColor = vec4(outRgb, sceneColor.a);
}
