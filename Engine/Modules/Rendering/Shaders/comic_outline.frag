#version 450

// Full-scene hand-inked comic outline post-process pass.
// Detects grazing-angle-safe foreground depth silhouettes, normal creases, and optional luminance
// breaks, then modulates stroke width, edge wobble, and configurable ink gaps with floating-origin-safe
// 3D world-space noise so lines stay locked to geometry without screen-space drift.

#include "Includes/compat_profile.glsl"
#include "Includes/reverse_z.glsl"
#include "Includes/screen_position.glsl"
#include "Includes/octahedral_normal.glsl"
#include "Includes/view_origin.glsl"
#include "Includes/comic_outline.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 2) uniform sampler2D uNormalRoughness;

layout(set = 0, binding = 3, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;

layout(push_constant) uniform ComicOutlinePC
{
    float comicOutlineIntensity;
    float comicOutlineColorR;
    float comicOutlineColorG;
    float comicOutlineColorB;
    float comicOutlineColorA;
    float comicOutlineMinWidth;
    float comicOutlineMaxWidth;
    float comicOutlineWidthVariation;
    float comicOutlineDepthSensitivity;
    float comicOutlineNormalSensitivity;
    float comicOutlineLumaSensitivity;
    float comicOutlineGapAmount;
    float comicOutlineGapScale;
    float comicOutlineGapSoftness;
    float comicOutlineGapSpacingRandomness;
    float comicOutlineGapWidthRandomness;
    int comicOutlineGapPattern;
    int comicOutlineGapCustomPattern;
    float comicOutlineIrregularity;
    float comicOutlineDistanceFadeStart;
    float comicOutlineDistanceFadeEnd;
    float comicOutlineSilhouettePriority;
    float comicOutlineShadowWeight;
    float comicOutlinePencilGrain;
    float comicOutlineHatchIntensity;
    float comicOutlineHatchDensity;
    float comicOutlineHatchShadowThreshold;
    float comicOutlineHatchCrossThreshold;
    float comicOutlineHatchAngle;
    float comicOutlineHatchBreakup;
    float comicOutlinePaperGrain;
    int comicOutlineBlendMode;
} pc;

float LumaRec709(vec3 rgb)
{
    return dot(max(rgb, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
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

vec3 SampleViewNormal(vec2 uv, vec2 texel, vec3 centerViewPos, float rawDepth, bool hasNormalBuffer)
{
    if (hasNormalBuffer && !IsBackgroundDepth(rawDepth))
    {
        vec4 nr = textureLod(uNormalRoughness, uv, 0.0);
        if (dot(nr.rgb, vec3(1.0)) > 1e-4)
            return GE_OctDecode(clamp(vec2(nr.r, nr.g), vec2(0.0), vec2(1.0)));
    }
    return ReconstructViewNormalFromDepth(uv, texel, centerViewPos);
}

void EvaluateLocalEdgeAt(vec2 uv,
                         vec2 texel,
                         bool hasNormalBuffer,
                         out float silhouetteEdge,
                         out float creaseEdge,
                         out float lumaEdge,
                         out float centerRawDepth,
                         out float centerLinearZ,
                         out float centerLuma,
                         out vec3 edgeDirWS)
{
    silhouetteEdge = 0.0;
    creaseEdge = 0.0;
    lumaEdge = 0.0;
    edgeDirWS = vec3(1.0, 0.0, 0.0);

    vec2 clampedUv = clamp(uv, vec2(0.0), vec2(1.0));
    centerRawDepth = textureLod(uDepth, clampedUv, 0.0).r;
    centerLuma = LumaRec709(textureLod(uSceneColor, clampedUv, 0.0).rgb);

    if (IsBackgroundDepth(centerRawDepth))
    {
        centerLinearZ = ViewParams.ge_viewRanges.y;
        return;
    }

    centerLinearZ = max(LinearizeReverseZ(centerRawDepth, ViewParams.ge_depthTerms), 0.01);
    vec3 centerViewPos = ViewPosFromDepth(clampedUv, centerRawDepth);
    vec3 centerNormal = SampleViewNormal(clampedUv, texel, centerViewPos, centerRawDepth, hasNormalBuffer);

    float maxPlaneDev = 0.0;
    float maxNormalDelta = 0.0;
    float maxLumaDiff = 0.0;
    bool hitSky = false;
    vec3 bestNormal = centerNormal;
    vec2 silGradUv = vec2(0.0);

    vec2 offsets[4] = vec2[4](
        vec2(texel.x, 0.0),
        vec2(-texel.x, 0.0),
        vec2(0.0, texel.y),
        vec2(0.0, -texel.y));

    for (int i = 0; i < 4; ++i)
    {
        vec2 nUv = clamp(clampedUv + offsets[i], vec2(0.0), vec2(1.0));
        vec2 dirSign = offsets[i] / max(texel, vec2(1e-6));
        float nDepth = textureLod(uDepth, nUv, 0.0).r;
        if (IsBackgroundDepth(nDepth))
        {
            hitSky = true;
            silGradUv += dirSign;
            continue;
        }

        float nLinearZ = max(LinearizeReverseZ(nDepth, ViewParams.ge_depthTerms), 0.01);
        vec3 nViewPos = ViewPosFromDepth(nUv, nDepth);
        float planeDev = abs(dot(nViewPos - centerViewPos, centerNormal)) / max(centerLinearZ, 0.05);

        // One-sided foreground ownership keeps 1 px outlines crisp without doubling across silhouettes.
        if (nLinearZ > centerLinearZ)
        {
            maxPlaneDev = max(maxPlaneDev, planeDev);
            silGradUv += dirSign * clamp(planeDev * pc.comicOutlineDepthSensitivity, 0.0, 2.0);
        }

        bool sameSurfaceDepth = (planeDev * pc.comicOutlineDepthSensitivity) < 0.035;
        if (sameSurfaceDepth)
        {
            vec3 nNormal = SampleViewNormal(nUv, texel, nViewPos, nDepth, hasNormalBuffer);
            float normalDelta = 1.0 - max(dot(centerNormal, nNormal), 0.0);
            if (normalDelta > maxNormalDelta)
            {
                maxNormalDelta = normalDelta;
                bestNormal = nNormal;
            }

            if (pc.comicOutlineLumaSensitivity > 0.001)
            {
                float nLuma = LumaRec709(textureLod(uSceneColor, nUv, 0.0).rgb);
                maxLumaDiff = max(maxLumaDiff, abs(centerLuma - nLuma));
            }
        }
    }

    if (hitSky)
    {
        silhouetteEdge = 1.0;
    }
    else
    {
        float depthScore = maxPlaneDev * pc.comicOutlineDepthSensitivity;
        silhouetteEdge = smoothstep(0.015, 0.075, depthScore);
    }

    creaseEdge = smoothstep(0.14, 0.48, maxNormalDelta * pc.comicOutlineNormalSensitivity);
    if (pc.comicOutlineLumaSensitivity > 0.001)
        lumaEdge = smoothstep(0.18, 0.65, maxLumaDiff * pc.comicOutlineLumaSensitivity);

    vec3 edgeDirVS = vec3(1.0, 0.0, 0.0);
    if (creaseEdge >= silhouetteEdge && maxNormalDelta > 0.01)
    {
        vec3 creaseTangent = cross(centerNormal, bestNormal);
        float cLenSq = dot(creaseTangent, creaseTangent);
        if (cLenSq > 1e-6)
            edgeDirVS = creaseTangent * inversesqrt(cLenSq);
    }
    else if (dot(silGradUv, silGradUv) > 1e-4)
    {
        vec2 tUv = vec2(-silGradUv.y, silGradUv.x);
        vec3 silTangent = vec3(tUv.x, -tUv.y, 0.0);
        float sLenSq = dot(silTangent, silTangent);
        if (sLenSq > 1e-6)
            edgeDirVS = silTangent * inversesqrt(sLenSq);
    }
    else
    {
        vec3 silTangent = cross(centerNormal, normalize(-centerViewPos));
        float sLenSq = dot(silTangent, silTangent);
        if (sLenSq > 1e-6)
            edgeDirVS = silTangent * inversesqrt(sLenSq);
    }
    vec3 edgeWS = (ViewParams.ge_invViewRel * vec4(edgeDirVS, 0.0)).xyz;
    float wLenSq = dot(edgeWS, edgeWS);
    edgeDirWS = wLenSq > 1e-6 ? edgeWS * inversesqrt(wLenSq) : vec3(1.0, 0.0, 0.0);
}

void main()
{
    vec4 sceneColor = textureLod(uSceneColor, vUV, 0.0);
    if (pc.comicOutlineIntensity <= 0.0005 || pc.comicOutlineColorA <= 0.0005)
    {
        oColor = sceneColor;
        return;
    }

    vec2 screenSize = max(vec2(textureSize(uDepth, 0)), vec2(1.0));
    vec2 texel = vec2(1.0) / screenSize;
    bool hasNormalBuffer = dot(textureLod(uNormalRoughness, vUV, 0.0).rgb, vec3(1.0)) > 1e-4;

    float bestSilhouette = 0.0;
    float bestCrease = 0.0;
    float bestLuma = 0.0;
    float bestCombined = 0.0;
    float minEdgeDistPx = 100.0;
    vec2 anchorUv = vUV;
    float anchorRawDepth = 0.0;
    float anchorLinearZ = ViewParams.ge_viewRanges.y;
    float anchorLuma = LumaRec709(sceneColor.rgb);
    vec3 anchorEdgeDirWS = vec3(1.0, 0.0, 0.0);

    float cSil = 0.0;
    float cCrease = 0.0;
    float cLuma = 0.0;
    float cRawDepth = 0.0;
    float cLinearZ = 0.0;
    float cLumaVal = 0.0;
    vec3 cEdgeDirWS = vec3(1.0, 0.0, 0.0);
    EvaluateLocalEdgeAt(vUV, texel, hasNormalBuffer, cSil, cCrease, cLuma, cRawDepth, cLinearZ, cLumaVal, cEdgeDirWS);

    float cCombined = max(cSil, max(cCrease, cLuma));
    if (cCombined > 0.02)
    {
        bestSilhouette = cSil;
        bestCrease = cCrease;
        bestLuma = cLuma;
        bestCombined = cCombined;
        minEdgeDistPx = 0.0;
        anchorUv = vUV;
        anchorRawDepth = cRawDepth;
        anchorLinearZ = cLinearZ;
        anchorLuma = cLumaVal;
        anchorEdgeDirWS = cEdgeDirWS;
    }

    float maxW = max(max(pc.comicOutlineMinWidth, pc.comicOutlineMaxWidth), 0.25);
    // Always inspect the r=1 neighborhood for continuous sub-pixel anti-aliasing along
    // diagonal silhouettes and creases, extending search radius up to 3 px for wider strokes.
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
                float sSil = 0.0;
                float sCrease = 0.0;
                float sLuma = 0.0;
                float sRawDepth = 0.0;
                float sLinearZ = 0.0;
                float sLumaVal = 0.0;
                vec3 sEdgeDirWS = vec3(1.0, 0.0, 0.0);
                EvaluateLocalEdgeAt(sUv, texel, hasNormalBuffer, sSil, sCrease, sLuma, sRawDepth, sLinearZ, sLumaVal, sEdgeDirWS);

                float sCombined = max(sSil, max(sCrease, sLuma));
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
                    bool closer = distPx < minEdgeDistPx - 0.05;
                    bool sameDistNearer = abs(distPx - minEdgeDistPx) <= 0.05 &&
                                          (sLinearZ < anchorLinearZ || (abs(sLinearZ - anchorLinearZ) < 0.01 && sCombined > bestCombined));
                    if (closer || sameDistNearer)
                    {
                        minEdgeDistPx = distPx;
                        bestSilhouette = sSil;
                        bestCrease = sCrease;
                        bestLuma = sLuma;
                        bestCombined = sCombined;
                        anchorUv = sUv;
                        anchorRawDepth = sRawDepth;
                        anchorLinearZ = sLinearZ;
                        anchorLuma = sLumaVal;
                        anchorEdgeDirWS = sEdgeDirWS;
                    }
                }
            }
        }
    }

    if (bestCombined <= 0.02 || IsBackgroundDepth(anchorRawDepth))
    {
        vec3 outRgb = sceneColor.rgb;
        if (pc.comicOutlineHatchIntensity > 0.0005 && !IsBackgroundDepth(cRawDepth))
        {
            vec3 cViewPos = ViewPosFromDepth(vUV, cRawDepth);
            vec3 cPosRel = (ViewParams.ge_invViewRel * vec4(cViewPos, 1.0)).xyz;
            vec3 cSectorOrigin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
            vec3 cNormalVS = SampleViewNormal(vUV, texel, cViewPos, cRawDepth, hasNormalBuffer);
            vec3 cWorldNormal = (ViewParams.ge_invViewRel * vec4(cNormalVS, 0.0)).xyz;
            float cNLenSq = dot(cWorldNormal, cWorldNormal);
            cWorldNormal = cNLenSq > 1e-6 ? cWorldNormal * inversesqrt(cNLenSq) : vec3(0.0, 1.0, 0.0);
            float cPixelWorldSize = cLinearZ * (2.0 * abs(ViewParams.ge_invProj[1][1]) / max(screenSize.y, 1.0));
            float cDistFade = GE_ComicDistanceFade(cLinearZ, pc.comicOutlineDistanceFadeStart, pc.comicOutlineDistanceFadeEnd);
            float cLightness = pow(clamp(cLumaVal, 0.0, 1.0), 0.454545);
            float hatch = GE_ComicTriplanarHatch(cPosRel, cSectorOrigin, cWorldNormal, cPixelWorldSize, cLightness,
                                                 pc.comicOutlineHatchDensity, pc.comicOutlineHatchShadowThreshold,
                                                 pc.comicOutlineHatchCrossThreshold, pc.comicOutlineHatchAngle,
                                                 pc.comicOutlineHatchBreakup, pc.comicOutlinePencilGrain);
            float hatchAlpha = clamp(hatch * cDistFade * pc.comicOutlineHatchIntensity * pc.comicOutlineColorA * pc.comicOutlineIntensity, 0.0, 1.0);
            vec3 inkColor = vec3(pc.comicOutlineColorR, pc.comicOutlineColorG, pc.comicOutlineColorB);
            outRgb = GE_ComicInkBlend(outRgb, inkColor, hatchAlpha, pc.comicOutlineBlendMode);
        }
        outRgb = GE_ComicPaperGrain(outRgb, gl_FragCoord.x, gl_FragCoord.y, pc.comicOutlinePaperGrain * pc.comicOutlineIntensity);
        oColor = vec4(outRgb, sceneColor.a);
        return;
    }

    vec3 anchorViewPos = ViewPosFromDepth(anchorUv, anchorRawDepth);
    vec3 anchorPosRel = (ViewParams.ge_invViewRel * vec4(anchorViewPos, 1.0)).xyz;
    vec3 sectorOrigin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    float pixelWorldSize = anchorLinearZ * (2.0 * abs(ViewParams.ge_invProj[1][1]) / max(screenSize.y, 1.0));
    vec3 warpedPosRel = GE_ComicWarpPosition(anchorPosRel, sectorOrigin, pc.comicOutlineGapScale,
                                             pc.comicOutlineGapSpacingRandomness, pixelWorldSize);

    float dashNoise = GE_ComicOctaveNoise3D(warpedPosRel, sectorOrigin, pc.comicOutlineGapScale, pixelWorldSize);
    float toothNoise = GE_ComicOctaveNoise3D(warpedPosRel + vec3(3.17, 7.31, 1.93), sectorOrigin,
                                             pc.comicOutlineGapScale * 2.6, pixelWorldSize);
    float clusterNoise = GE_ComicOctaveNoise3D(anchorPosRel + vec3(23.7, 5.3, 13.9), sectorOrigin,
                                               max(pc.comicOutlineGapScale * 0.23, 0.02), pixelWorldSize);
    float widthNoise = GE_ComicOctaveNoise3D(warpedPosRel + vec3(17.9, 29.3, 8.7), sectorOrigin,
                                             max(pc.comicOutlineGapScale * 0.51, 0.02), pixelWorldSize);
    float nibPressure = GE_ComicOctaveNoise3D(anchorPosRel + vec3(11.3, 4.7, 19.1), sectorOrigin,
                                              pc.comicOutlineGapScale * 0.42, pixelWorldSize);

    float distFade = GE_ComicDistanceFade(anchorLinearZ, pc.comicOutlineDistanceFadeStart, pc.comicOutlineDistanceFadeEnd);
    float localWidth = GE_ComicStrokeWidth(pc.comicOutlineMinWidth,
                                           pc.comicOutlineMaxWidth,
                                           pc.comicOutlineWidthVariation,
                                           bestSilhouette,
                                           pc.comicOutlineSilhouettePriority,
                                           pc.comicOutlineShadowWeight,
                                           anchorLuma,
                                           nibPressure,
                                           distFade);

    float wobbleNoise = GE_ComicOctaveNoise3D(warpedPosRel + vec3(6.41, 12.19, 2.73), sectorOrigin,
                                              max(pc.comicOutlineGapScale * 0.85, 0.02), pixelWorldSize);
    float neighborDensity = clamp((cardEdgeSum * 0.35 + diagEdgeSum * 0.14) / 1.5, 0.0, 1.0);
    float aaEdgeDist = cCombined > 0.02 ? 0.0 : max(0.0, minEdgeDistPx - 0.28 * neighborDensity);
    float coverage = GE_ComicThinEdgeCoverage(bestCombined, localWidth, aaEdgeDist,
                                              pc.comicOutlineIrregularity, wobbleNoise);
    if (cCombined <= 0.02)
    {
        float cornerPocket = smoothstep(0.95, 1.85, cardEdgeSum) * (localWidth < 1.0 ? 0.50 * localWidth : 0.62);
        coverage = max(coverage, bestCombined * cornerPocket);
    }
    float gapMask = 1.0;
    if (pc.comicOutlineGapPattern == 0)
    {
        gapMask = GE_ComicGapMask(pc.comicOutlineGapAmount,
                                  pc.comicOutlineGapSoftness,
                                  pc.comicOutlineGapSpacingRandomness,
                                  pc.comicOutlineGapWidthRandomness,
                                  bestSilhouette,
                                  pc.comicOutlineSilhouettePriority,
                                  dashNoise,
                                  toothNoise,
                                  clusterNoise,
                                  widthNoise);
    }
    else
    {
        gapMask = GE_ComicPatternGapMask(anchorPosRel,
                                         sectorOrigin,
                                         abs(anchorEdgeDirWS),
                                         pc.comicOutlineGapScale,
                                         pixelWorldSize,
                                         pc.comicOutlineGapAmount,
                                         pc.comicOutlineGapSoftness,
                                         pc.comicOutlineGapSpacingRandomness,
                                         pc.comicOutlineGapWidthRandomness,
                                         bestSilhouette,
                                         pc.comicOutlineSilhouettePriority,
                                         pc.comicOutlineGapPattern,
                                         pc.comicOutlineGapCustomPattern);
    }

    float pencilTooth = GE_ComicPencilTooth(anchorPosRel, sectorOrigin, pc.comicOutlineGapScale,
                                            pixelWorldSize, pc.comicOutlinePencilGrain,
                                            anchorLuma, bestSilhouette);
    float finalAlpha = clamp(coverage * gapMask * pencilTooth * distFade * pc.comicOutlineColorA * pc.comicOutlineIntensity, 0.0, 1.0);
    vec3 inkColor = vec3(pc.comicOutlineColorR, pc.comicOutlineColorG, pc.comicOutlineColorB);
    vec3 outRgb = sceneColor.rgb;
    if (pc.comicOutlineHatchIntensity > 0.0005 && !IsBackgroundDepth(cRawDepth))
    {
        vec3 cViewPos = ViewPosFromDepth(vUV, cRawDepth);
        vec3 cPosRel = (ViewParams.ge_invViewRel * vec4(cViewPos, 1.0)).xyz;
        vec3 cNormalVS = SampleViewNormal(vUV, texel, cViewPos, cRawDepth, hasNormalBuffer);
        vec3 cWorldNormal = (ViewParams.ge_invViewRel * vec4(cNormalVS, 0.0)).xyz;
        float cNLenSq = dot(cWorldNormal, cWorldNormal);
        cWorldNormal = cNLenSq > 1e-6 ? cWorldNormal * inversesqrt(cNLenSq) : vec3(0.0, 1.0, 0.0);
        float cPixelWorldSize = cLinearZ * (2.0 * abs(ViewParams.ge_invProj[1][1]) / max(screenSize.y, 1.0));
        float cDistFade = GE_ComicDistanceFade(cLinearZ, pc.comicOutlineDistanceFadeStart, pc.comicOutlineDistanceFadeEnd);
        float cLightness = pow(clamp(cLumaVal, 0.0, 1.0), 0.454545);
        float hatch = GE_ComicTriplanarHatch(cPosRel, sectorOrigin, cWorldNormal, cPixelWorldSize, cLightness,
                                             pc.comicOutlineHatchDensity, pc.comicOutlineHatchShadowThreshold,
                                             pc.comicOutlineHatchCrossThreshold, pc.comicOutlineHatchAngle,
                                             pc.comicOutlineHatchBreakup, pc.comicOutlinePencilGrain);
        float hatchAlpha = clamp(hatch * cDistFade * pc.comicOutlineHatchIntensity * pc.comicOutlineColorA * pc.comicOutlineIntensity, 0.0, 1.0);
        outRgb = GE_ComicInkBlend(outRgb, inkColor, hatchAlpha, pc.comicOutlineBlendMode);
    }
    outRgb = GE_ComicInkBlend(outRgb, inkColor, finalAlpha, pc.comicOutlineBlendMode);
    outRgb = GE_ComicPaperGrain(outRgb, gl_FragCoord.x, gl_FragCoord.y, pc.comicOutlinePaperGrain * pc.comicOutlineIntensity);
    oColor = vec4(outRgb, sceneColor.a);
}
