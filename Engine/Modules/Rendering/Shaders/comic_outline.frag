#version 450

// Full-scene hand-inked comic outline and pencil hatching pass.
// Supports object-anchored ("sticky") coordinates + render layer masks via the on-demand
// ComicAnchor depth-equal pass, isotropic 3x3 Scharr smoothing, pre-TAA HDR operation
// for zero temporal jitter, and independent distance thinning / opacity fading.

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
    int Pad1;
    int Pad2;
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

void EvaluateLocalEdgeAt(vec2 uv,
                         vec2 texel,
                         bool hasNormalBuffer,
                         bool filterOutlineLayers,
                         float toDisplay,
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
    centerLuma = GE_ComicDisplayLightness(LumaRec709(textureLod(uSceneColor, clampedUv, 0.0).rgb),
                                          toDisplay, pc.HdrInput);

    if (IsBackgroundDepth(centerRawDepth))
    {
        centerLinearZ = ViewParams.ge_viewRanges.y;
        return;
    }

    if (filterOutlineLayers)
    {
        uint centerMask = SampleLayerMask(clampedUv, centerRawDepth);
        if (!GE_ComicLayerAllowed(centerMask, pc.OutlineLayers))
        {
            centerLinearZ = max(LinearizeReverseZ(centerRawDepth, ViewParams.ge_depthTerms), 0.01);
            return;
        }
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

    // 3x3 isotropic Scharr weights for smooth diagonal and curved edge gradients.
    float scharrDepthX = 0.0;
    float scharrDepthY = 0.0;
    vec3 scharrNormX = vec3(0.0);
    vec3 scharrNormY = vec3(0.0);

    vec2 offsets[8] = vec2[8](
        vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0),
        vec2(1.0, 1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(-1.0, -1.0));
    float wx[8] = float[8](10.0, -10.0, 0.0, 0.0, 3.0, -3.0, 3.0, -3.0);
    float wy[8] = float[8](0.0, 0.0, 10.0, -10.0, 3.0, 3.0, -3.0, -3.0);

    int tapCount = pc.LineSmoothing > 0.01 ? 8 : 4;
    for (int i = 0; i < tapCount; ++i)
    {
        vec2 dirSign = offsets[i];
        vec2 nUv = clamp(clampedUv + dirSign * texel, vec2(0.0), vec2(1.0));
        float nDepth = textureLod(uDepth, nUv, 0.0).r;
        if (IsBackgroundDepth(nDepth))
        {
            if (i < 4)
            {
                hitSky = true;
                silGradUv += dirSign;
            }
            scharrDepthX += wx[i] * 1.0;
            scharrDepthY += wy[i] * 1.0;
            continue;
        }

        float nLinearZ = max(LinearizeReverseZ(nDepth, ViewParams.ge_depthTerms), 0.01);
        vec3 nViewPos = ViewPosFromDepth(nUv, nDepth);
        float planeDev = abs(dot(nViewPos - centerViewPos, centerNormal)) / max(centerLinearZ, 0.05);

        if (nLinearZ > centerLinearZ)
        {
            if (i < 4)
            {
                maxPlaneDev = max(maxPlaneDev, planeDev);
                silGradUv += dirSign * clamp(planeDev * pc.DepthSensitivity, 0.0, 2.0);
            }
            float clDev = clamp(planeDev * pc.DepthSensitivity, 0.0, 1.5);
            scharrDepthX += wx[i] * clDev;
            scharrDepthY += wy[i] * clDev;
        }

        bool sameSurfaceDepth = (planeDev * pc.DepthSensitivity) < 0.035;
        if (sameSurfaceDepth)
        {
            vec3 nNormal = SampleViewNormal(nUv, texel, nViewPos, nDepth, hasNormalBuffer);
            float normalDelta = 1.0 - max(dot(centerNormal, nNormal), 0.0);
            if (i < 4 && normalDelta > maxNormalDelta)
            {
                maxNormalDelta = normalDelta;
                bestNormal = nNormal;
            }
            scharrNormX += wx[i] * nNormal;
            scharrNormY += wy[i] * nNormal;

            if (i < 4 && pc.LumaSensitivity > 0.001)
            {
                float nLuma = GE_ComicDisplayLightness(LumaRec709(textureLod(uSceneColor, nUv, 0.0).rgb),
                                                       toDisplay, pc.HdrInput);
                maxLumaDiff = max(maxLumaDiff, abs(centerLuma - nLuma));
            }
        }
    }

    float rawSil = hitSky ? 1.0 : smoothstep(0.015, 0.075, maxPlaneDev * pc.DepthSensitivity);
    float rawCrease = smoothstep(0.14, 0.48, maxNormalDelta * pc.NormalSensitivity);

    if (pc.LineSmoothing > 0.01)
    {
        float sDepthMag = length(vec2(scharrDepthX, scharrDepthY)) / 16.0;
        float sNormMag = (length(scharrNormX) + length(scharrNormY)) / 24.0;
        float sSil = hitSky ? 1.0 : smoothstep(0.018, 0.095, sDepthMag);
        float sCrease = smoothstep(0.16, 0.56, sNormMag * pc.NormalSensitivity);
        silhouetteEdge = GE_ComicScharrSmooth(rawSil, sSil, pc.LineSmoothing);
        creaseEdge = GE_ComicScharrSmooth(rawCrease, sCrease, pc.LineSmoothing);
    }
    else
    {
        silhouetteEdge = rawSil;
        creaseEdge = rawCrease;
    }

    if (pc.LumaSensitivity > 0.001)
        lumaEdge = smoothstep(0.18, 0.65, maxLumaDiff * pc.LumaSensitivity);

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
    bool filterOutlineLayers = hasLayers && (pc.OutlineLayers != 0xFFFFFFFFu);
    bool filterHatchLayers = hasLayers && (pc.HatchLayers != 0xFFFFFFFFu);

    float bestSilhouette = 0.0;
    float bestCrease = 0.0;
    float bestLuma = 0.0;
    float bestCombined = 0.0;
    float minEdgeDistPx = 100.0;
    vec2 anchorUv = vUV;
    float anchorRawDepth = 0.0;
    float anchorLinearZ = ViewParams.ge_viewRanges.y;
    float anchorLuma = GE_ComicDisplayLightness(LumaRec709(sceneColor.rgb), toDisplay, pc.HdrInput);
    vec3 anchorEdgeDirWS = vec3(1.0, 0.0, 0.0);

    float cSil = 0.0;
    float cCrease = 0.0;
    float cLuma = 0.0;
    float cRawDepth = 0.0;
    float cLinearZ = 0.0;
    float cLumaVal = 0.0;
    vec3 cEdgeDirWS = vec3(1.0, 0.0, 0.0);
    EvaluateLocalEdgeAt(vUV, texel, hasNormalBuffer, filterOutlineLayers, toDisplay,
                        cSil, cCrease, cLuma, cRawDepth, cLinearZ, cLumaVal, cEdgeDirWS);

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
                float sSil = 0.0;
                float sCrease = 0.0;
                float sLuma = 0.0;
                float sRawDepth = 0.0;
                float sLinearZ = 0.0;
                float sLumaVal = 0.0;
                vec3 sEdgeDirWS = vec3(1.0, 0.0, 0.0);
                EvaluateLocalEdgeAt(sUv, texel, hasNormalBuffer, filterOutlineLayers, toDisplay,
                                    sSil, sCrease, sLuma, sRawDepth, sLinearZ, sLumaVal, sEdgeDirWS);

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

    vec3 inkColor = pc.Color.rgb * fromDisplay;
    vec3 outRgb = sceneColor.rgb;

    bool allowHatchPixel = !IsBackgroundDepth(cRawDepth) &&
                           (!filterHatchLayers || GE_ComicLayerAllowed(SampleLayerMask(vUV, cRawDepth), pc.HatchLayers));
    if (pc.HatchIntensity > 0.0005 && allowHatchPixel)
    {
        float cPixelWorldSize = cLinearZ * (2.0 * abs(ViewParams.ge_invProj[1][1]) / max(screenSize.y, 1.0));
        float cDistOpacity = GE_ComicDistanceOpacity(cLinearZ, pc.DistanceFadeStart, pc.DistanceFadeEnd,
                                                     pc.DistanceFadeEnabled, pc.DistanceMinOpacity);
        float hatch = GE_ComicTriplanarHatch(cHatchPos, cHatchOrigin, cHatchNormal, cPixelWorldSize, cLumaVal,
                                             pc.HatchDensity, pc.HatchShadowThreshold,
                                             pc.HatchCrossThreshold, pc.HatchAngle,
                                             pc.HatchBreakup, pc.PencilGrain);
        float hatchAlpha = clamp(hatch * cDistOpacity * pc.HatchIntensity * pc.Color.a * pc.Intensity, 0.0, 1.0);
        outRgb = GE_ComicInkBlend(outRgb, inkColor, hatchAlpha, pc.BlendMode);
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
        float aaEdgeDist = cCombined > 0.02 ? 0.0 : max(0.0, minEdgeDistPx - 0.34 * neighborDensity * (0.5 + 0.5 * pc.LineSmoothing));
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
                                             abs(anchorEdgeDirWS),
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
        outRgb = GE_ComicInkBlend(outRgb, inkColor, finalAlpha, pc.BlendMode);
    }

    if (pc.HdrInput != 0)
        outRgb = GE_ComicPaperGrainHDR(outRgb, gl_FragCoord.x, gl_FragCoord.y, pc.PaperGrain * pc.Intensity, fromDisplay);
    else
        outRgb = GE_ComicPaperGrain(outRgb, gl_FragCoord.x, gl_FragCoord.y, pc.PaperGrain * pc.Intensity);
    oColor = vec4(outRgb, sceneColor.a);
}
