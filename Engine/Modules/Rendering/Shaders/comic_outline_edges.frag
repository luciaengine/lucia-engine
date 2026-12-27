#version 450

// Pass 1 of the two-pass ComicOutline post-process.
// Evaluates depth silhouettes (grazing-angle compensated), per-object ID silhouettes,
// concavity-aware normal creases, shadow-invariant chromaticity edges, and optional
// luminance edges once per pixel, writing (silhouette, crease, colorOrLuma, axisCode)
// into an R8G8B8A8_UNORM buffer consumed by comic_outline.frag.

#include "Includes/compat_profile.glsl"
#include "Includes/reverse_z.glsl"
#include "Includes/screen_position.glsl"
#include "Includes/octahedral_normal.glsl"
#include "Includes/comic_outline.glsl"

#define GE_EXPOSURE_HISTORY_BINDING 6
#define GE_EXPOSURE_HISTORY_NAME ExposureHistory
#include "Includes/exposure_history.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oEdges;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 2) uniform sampler2D uNormalRoughness;
layout(set = 0, binding = 3) uniform usampler2D uLayerMask;
layout(set = 0, binding = 7) uniform sampler2D uSceneDepth;

layout(set = 0, binding = 4, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;

layout(set = 0, binding = 5, std140) uniform ComicOutlineParams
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

uvec2 SampleLayerAndObjectId(vec2 uv, float rawDepth)
{
    if (CoversScene(uv, rawDepth))
        return uvec2(1u, 0u); // Procedural ocean uses default layer and ID 0.
    if (pc.HasAnchor == 0)
        return uvec2(0xFFFFFFFFu, 0u);
    ivec2 dims = max(textureSize(uLayerMask, 0), ivec2(1));
    ivec2 px = clamp(ivec2(floor(uv * vec2(dims))), ivec2(0), dims - ivec2(1));
    return texelFetch(uLayerMask, px, 0).rg;
}

void main()
{
    if (pc.Intensity <= 0.0005 || pc.Color.a <= 0.0005)
    {
        oEdges = vec4(0.0);
        return;
    }

    vec2 clampedUv = clamp(vUV, vec2(0.0), vec2(1.0));
    float centerRawDepth = textureLod(uDepth, clampedUv, 0.0).r;
    if (IsBackgroundDepth(centerRawDepth))
    {
        oEdges = vec4(0.0);
        return;
    }

    bool hasLayers = pc.HasAnchor != 0 || pc.CompareSceneDepth != 0;
    bool filterOutlineLayers = hasLayers && (pc.OutlineLayers != 0xFFFFFFFFu);
    uvec2 centerMeta = SampleLayerAndObjectId(clampedUv, centerRawDepth);
    if (filterOutlineLayers && !GE_ComicLayerAllowed(centerMeta.x, pc.OutlineLayers))
    {
        oEdges = vec4(0.0);
        return;
    }

    float preExp = max(GE_PreExposure(), 1.0e-6);
    float viewExp = max(GE_ResolveExposureScale(ViewParams.ge_exposureParams.x,
                                                  int(ViewParams.ge_exposureParams.y),
                                                  ExposureHistory.exposureScale), 1.0e-6);
    float toDisplay = pc.HdrInput != 0 ? (viewExp / preExp) : 1.0;

    vec2 screenSize = max(vec2(textureSize(uDepth, 0)), vec2(1.0));
    vec2 texel = vec2(1.0) / screenSize;
    bool hasNormalBuffer = dot(textureLod(uNormalRoughness, clampedUv, 0.0).rgb, vec3(1.0)) > 1e-4;

    float centerLinearZ = max(LinearizeReverseZ(centerRawDepth, ViewParams.ge_depthTerms), 0.01);
    vec3 centerViewPos = ViewPosFromDepth(clampedUv, centerRawDepth);
    vec3 centerNormal = SampleViewNormal(clampedUv, texel, centerViewPos, centerRawDepth, hasNormalBuffer);
    vec3 centerViewDir = normalize(-centerViewPos);
    float ndotv = max(dot(centerNormal, centerViewDir), 0.0);
    float grazingScale = GE_ComicGrazingDepthScale(ndotv);

    vec3 centerDisplayRgb = ToDisplayRgb(textureLod(uSceneColor, clampedUv, 0.0).rgb, toDisplay);
    float centerLuma = GE_ComicDisplayLightness(LumaRec709(textureLod(uSceneColor, clampedUv, 0.0).rgb),
                                                toDisplay, pc.HdrInput);

    float maxPlaneDev = 0.0;
    float maxIdEdge = 0.0;
    float maxCreaseEdge = 0.0;
    float maxNormalDelta = 0.0;
    float maxColorEdge = 0.0;
    float maxLumaDiff = 0.0;
    bool hitSky = false;
    vec3 bestNormal = centerNormal;
    vec2 silGradUv = vec2(0.0);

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
        vec3 deltaPos = nViewPos - centerViewPos;
        float rawPlaneDev = abs(dot(deltaPos, centerNormal)) / max(centerLinearZ, 0.05);
        float planeDev = rawPlaneDev / grazingScale;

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

        if (pc.HasAnchor != 0 && pc.ObjectIdSensitivity > 0.001)
        {
            uvec2 nMeta = SampleLayerAndObjectId(nUv, nDepth);
            float idEdge = GE_ComicObjectIdEdge(centerMeta.y, nMeta.y, centerLinearZ, nLinearZ, pc.ObjectIdSensitivity);
            if (idEdge > 0.001)
            {
                if (i < 4)
                {
                    maxIdEdge = max(maxIdEdge, idEdge);
                    silGradUv += dirSign * idEdge;
                }
                scharrDepthX += wx[i] * idEdge;
                scharrDepthY += wy[i] * idEdge;
            }
        }

        bool sameSurfaceDepth = (planeDev * pc.DepthSensitivity) < 0.035;
        if (sameSurfaceDepth)
        {
            vec3 nNormal = SampleViewNormal(nUv, texel, nViewPos, nDepth, hasNormalBuffer);
            float normalDelta = 1.0 - max(dot(centerNormal, nNormal), 0.0);
            float dLenSq = dot(deltaPos, deltaPos);
            float concavity = 0.0;
            if (dLenSq > 1.0e-8)
                concavity = dot(nNormal - centerNormal, deltaPos * inversesqrt(dLenSq));
            float crease = GE_ComicCreaseEdge(normalDelta, concavity, pc.NormalSensitivity);

            if (i < 4)
            {
                if (crease > maxCreaseEdge)
                    maxCreaseEdge = crease;
                if (normalDelta > maxNormalDelta)
                {
                    maxNormalDelta = normalDelta;
                    bestNormal = nNormal;
                }
            }
            scharrNormX += wx[i] * nNormal;
            scharrNormY += wy[i] * nNormal;

            if (i < 4 && (pc.ColorSensitivity > 0.001 || pc.LumaSensitivity > 0.001))
            {
                vec3 nRawRgb = textureLod(uSceneColor, nUv, 0.0).rgb;
                if (pc.ColorSensitivity > 0.001)
                {
                    vec3 nDisplayRgb = ToDisplayRgb(nRawRgb, toDisplay);
                    maxColorEdge = max(maxColorEdge, GE_ComicChromaEdge(centerDisplayRgb, nDisplayRgb, pc.ColorSensitivity));
                }
                if (pc.LumaSensitivity > 0.001)
                {
                    float nLuma = GE_ComicDisplayLightness(LumaRec709(nRawRgb), toDisplay, pc.HdrInput);
                    maxLumaDiff = max(maxLumaDiff, abs(centerLuma - nLuma));
                }
            }
        }
    }

    float rawSil = hitSky ? 1.0 : max(smoothstep(0.015, 0.075, maxPlaneDev * pc.DepthSensitivity), maxIdEdge);
    float rawCrease = maxCreaseEdge;
    float silhouetteEdge = rawSil;
    float creaseEdge = rawCrease;

    if (pc.LineSmoothing > 0.01)
    {
        float sDepthMag = length(vec2(scharrDepthX, scharrDepthY)) / 16.0;
        float sNormMag = (length(scharrNormX) + length(scharrNormY)) / 24.0;
        float sSil = hitSky ? 1.0 : max(smoothstep(0.018, 0.095, sDepthMag), maxIdEdge);
        float sCrease = smoothstep(0.16, 0.56, sNormMag * pc.NormalSensitivity);
        silhouetteEdge = GE_ComicScharrSmooth(rawSil, sSil, pc.LineSmoothing);
        creaseEdge = GE_ComicScharrSmooth(rawCrease, sCrease, pc.LineSmoothing);
    }

    float lumaEdge = pc.LumaSensitivity > 0.001 ? smoothstep(0.18, 0.65, maxLumaDiff * pc.LumaSensitivity) : 0.0;
    float colorOrLuma = max(maxColorEdge, lumaEdge);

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
        vec3 silTangent = cross(centerNormal, centerViewDir);
        float sLenSq = dot(silTangent, silTangent);
        if (sLenSq > 1e-6)
            edgeDirVS = silTangent * inversesqrt(sLenSq);
    }
    vec3 edgeWS = (ViewParams.ge_invViewRel * vec4(edgeDirVS, 0.0)).xyz;
    float wLenSq = dot(edgeWS, edgeWS);
    vec3 absEdgeDir = abs(wLenSq > 1e-6 ? edgeWS * inversesqrt(wLenSq) : vec3(1.0, 0.0, 0.0));
    float axisCode = 1.0;
    if (absEdgeDir.x >= absEdgeDir.y && absEdgeDir.x >= absEdgeDir.z)
        axisCode = 0.0;
    else if (absEdgeDir.y >= absEdgeDir.z)
        axisCode = 0.5;

    oEdges = vec4(clamp(silhouetteEdge, 0.0, 1.0),
                  clamp(creaseEdge, 0.0, 1.0),
                  clamp(colorOrLuma, 0.0, 1.0),
                  axisCode);
}
