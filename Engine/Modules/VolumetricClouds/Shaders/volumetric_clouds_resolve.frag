#version 450

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).
// Temporal resolve for Tailfin volumetric clouds:
// 3x3 log-depth-aware spatial bilateral denoise/upsample, advected wind reprojection
// through ViewParams.ge_prevViewProjRel, 5-tap Catmull-Rom history resampling, and
// Karis-weighted YCoCg variance AABB clipping.
// Packed RGBA16F in and out: rgb = premultiplied cloud radiance, a = Beer transmittance.

#include "../../Rendering/Shaders/Includes/compat_profile.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oResolved;

layout(set = 0, binding = 0) uniform sampler2D uMarch;
layout(set = 0, binding = 1) uniform sampler2D uHistory;

layout(set = 0, binding = 2, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "../../Rendering/Shaders/Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;
#include "../../Rendering/Shaders/Includes/reverse_z.glsl"
#include "../../Rendering/Shaders/Includes/view_origin.glsl"
#include "Includes/volumetric_clouds_common.glsl"

layout(set = 0, binding = 3, std140) uniform CloudResolveParamsBlock
{
    GE_CLOUD_PARAMS_FIELDS
} CloudParams;

layout(set = 0, binding = 4) uniform sampler2D uDepth;

layout(push_constant) uniform CloudsResolvePC
{
    float cloudsHistoryValid;
} pc;

vec3 RgbToYCoCg(vec3 c)
{
    return vec3(dot(c, vec3(0.25, 0.5, 0.25)),
                dot(c, vec3(0.5, 0.0, -0.5)),
                dot(c, vec3(-0.25, 0.5, -0.25)));
}

vec3 YCoCgToRgb(vec3 c)
{
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float Luma(vec3 c)
{
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 KarisEncode(vec3 rgb, float invNorm)
{
    vec3 c = max(rgb, vec3(0.0)) * invNorm;
    return c / (1.0 + Luma(c));
}

vec3 KarisDecode(vec3 encoded, float norm)
{
    vec3 clamped = max(encoded, vec3(0.0));
    float denom = max(1e-4, 1.0 - Luma(clamped));
    return (clamped / denom) * norm;
}

vec3 ClipHistoryToAABB(vec3 history, vec3 boxMin, vec3 boxMax)
{
    vec3 center = 0.5 * (boxMax + boxMin);
    vec3 extents = 0.5 * (boxMax - boxMin) + vec3(1e-6);
    vec3 offset = history - center;
    vec3 unit = abs(offset / extents);
    float maxAxis = max(unit.x, max(unit.y, unit.z));
    return (maxAxis > 1.0) ? (center + offset / maxAxis) : history;
}

vec4 SampleCatmullRom5(sampler2D tex, vec2 uv, vec2 res)
{
    vec2 p = uv * res;
    vec2 corner = floor(p - 0.5) + 0.5;
    vec2 f = p - corner;
    vec2 w0 = f * (-0.5) * (1.0 - f) * (1.0 - f);
    vec2 w3 = f * f * (-0.5) * (1.0 - f);
    vec2 w12 = 1.0 - (w0 + w3);
    vec2 w2 = f * (f * (f * -1.5 + 2.0) + 0.5);
    vec2 center = corner + w2 / max(w12, vec2(1e-5));
    vec2 invRes = 1.0 / max(res, vec2(1.0));

    float wc = w12.x * w12.y;
    vec4 centerTap = GE_TAP_LOD0(tex, center * invRes);
    vec4 neighbors =
        GE_TAP_LOD0(tex, vec2(corner.x - 1.0, center.y) * invRes) * (w0.x * w12.y) +
        GE_TAP_LOD0(tex, vec2(corner.x + 2.0, center.y) * invRes) * (w3.x * w12.y) +
        GE_TAP_LOD0(tex, vec2(center.x, corner.y - 1.0) * invRes) * (w0.y * w12.x) +
        GE_TAP_LOD0(tex, vec2(center.x, corner.y + 2.0) * invRes) * (w3.y * w12.x);
    return max((centerTap * wc + neighbors) / max(w12.x + w12.y - wc, 1e-5), vec4(0.0));
}

vec2 ViewportUvToNdc(vec2 uv)
{
    return vec2(uv.x * 2.0 - 1.0, (1.0 - uv.y) * 2.0 - 1.0);
}

float FetchDepth(vec2 uv)
{
    ivec2 sz = max(textureSize(uDepth, 0), ivec2(1));
    ivec2 px = ivec2(clamp(uv * vec2(sz), vec2(0.0), vec2(sz) - vec2(1.0)));
    return texelFetch(uDepth, px, 0).r;
}

float LinearDistFromDepth(vec2 uv, float depthVal)
{
    if (IsBackgroundDepth(depthVal))
        return GE_CLOUD_MAX_DIST;
    vec2 ndc = ViewportUvToNdc(uv);
    vec4 pV = ViewParams.ge_invProj * vec4(ndc, depthVal, 1.0);
    pV.xyz /= max(pV.w, 1e-6);
    return length(pV.xyz);
}

void main()
{
    vec2 marchSize = vec2(max(textureSize(uMarch, 0), ivec2(1)));
    vec2 invMarch = 1.0 / marchSize;
    vec2 resolveSize = vec2(max(textureSize(uHistory, 0), ivec2(1)));

    vec2 rawPixel = vUV * marchSize - vec2(CloudParams.subpixelX, CloudParams.subpixelY);
    vec2 center = floor(rawPixel) + 0.5;

    float centerDepth = FetchDepth(vUV);
    float centerDist = LinearDistFromDepth(vUV, centerDepth);
    float roWorldY = ViewParams.ge_cameraPosRel.y + GE_ViewOriginOf(ViewParams.ge_renderOrigin).y;
    float slabMin = max(100.0, CloudParams.cloudBase - 360.0);
    float slabMax = CloudParams.cloudTop + 160.0;
    float distToSlab = (roWorldY < slabMin) ? (slabMin - roWorldY)
                     : ((roWorldY > slabMax) ? (roWorldY - slabMax) : 0.0);
    float cloudNearestDist = min(240.0, distToSlab);
    if (!IsBackgroundDepth(centerDepth) && cloudNearestDist > 0.0 && centerDist < cloudNearestDist)
    {
        oResolved = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec2 marchJitterUV = vec2(CloudParams.subpixelX, CloudParams.subpixelY) * invMarch;
    float centerLogDist = log2(centerDist + 1.0);
    float fgBypass = smoothstep(4.6, 6.0, centerLogDist);
    float userHistory = clamp(CloudParams.historyWeight, 0.0, 0.98);
    float smoothBoost = clamp((userHistory - 0.85) / 0.13, 0.0, 1.0);
    float karisNorm = max(CloudParams.sunIntensity * 0.25, 1.0);
    float invKarisNorm = 1.0 / karisNorm;
    float temporalReady = (pc.cloudsHistoryValid > 0.5 ? 1.0 : 0.0) * (1.0 - CloudParams.motionFactor * 0.6);
    float sharpness = mix(0.35, 0.95, temporalReady) * mix(1.0, 0.65, smoothBoost);

    vec3 m1 = vec3(0.0);
    vec3 m2 = vec3(0.0);
    float m1T = 0.0;
    float m2T = 0.0;
    float minT = 1.0;
    float maxT = 0.0;
    float minLogD = centerLogDist;
    float maxLogD = centerLogDist;
    vec4 spatialAccum = vec4(0.0);
    float spatialWeight = 0.0;
    float validWeight = 0.0;

    for (int oy = -1; oy <= 1; ++oy)
    {
        for (int ox = -1; ox <= 1; ++ox)
        {
            vec2 tapCenter = center + vec2(float(ox), float(oy));
            vec2 tapUV = clamp(tapCenter * invMarch, vec2(0.0001), vec2(0.9999));
            vec4 tap = GE_TAP_LOD0(uMarch, tapUV);
            vec2 tapDepthUV = clamp(tapUV + marchJitterUV, vec2(0.0001), vec2(0.9999));
            float tapDepth = FetchDepth(tapDepthUV);
            float tapDist = LinearDistFromDepth(tapDepthUV, tapDepth);
            float tapLogD = log2(tapDist + 1.0);

            float diff = abs(centerLogDist - tapLogD);
            float depthSim = exp(-4.6 * diff);
            float valid = 1.0 - smoothstep(0.3, 1.3, diff);
            vec2 offset = tapCenter - rawPixel;
            float radiusSq = dot(offset, offset);
            float w = depthSim * exp(-sharpness * radiusSq);

            spatialAccum += tap * w;
            spatialWeight += w;

            vec3 tapY = RgbToYCoCg(KarisEncode(tap.rgb, invKarisNorm));
            m1 += tapY * valid;
            m2 += tapY * tapY * valid;
            m1T += tap.a * valid;
            m2T += tap.a * tap.a * valid;
            validWeight += valid;
            if (valid > 0.05)
            {
                minT = min(minT, tap.a);
                maxT = max(maxT, tap.a);
            }
            minLogD = min(minLogD, tapLogD);
            maxLogD = max(maxLogD, tapLogD);
        }
    }

    float count = max(validWeight, 0.001);
    vec3 meanY = m1 / count;
    vec3 varY = max(vec3(0.0), m2 / count - meanY * meanY);
    float meanT = m1T / count;
    float stdT = sqrt(max(0.0, m2T / count - meanT * meanT) + 1e-6);
    vec4 denoisedCurr = (spatialWeight > 0.00008)
                            ? (spatialAccum / max(spatialWeight, 0.00008))
                            : (pc.cloudsHistoryValid > 0.5
                                   ? SampleCatmullRom5(uHistory, vUV, resolveSize)
                                   : vec4(0.0, 0.0, 0.0, 1.0));
    float depthEdgeSpan = maxLogD - minLogD;
    float nearEdgeMask = 1.0 - smoothstep(5.8, 9.2, minLogD);
    float isFgDepthEdge = smoothstep(0.32, 1.0, depthEdgeSpan) * nearEdgeMask;

    float edgeNoise = smoothstep(0.012, 0.12, stdT);
    float wideBlend = clamp(max(edgeNoise * 0.72, CloudParams.motionFactor * 0.55) * (1.0 - isFgDepthEdge), 0.0, 0.75);
    if (wideBlend > 0.01)
    {
        const vec2 kWideOffsets[4] = vec2[4](vec2(-2.0, 0.0), vec2(2.0, 0.0), vec2(0.0, -2.0), vec2(0.0, 2.0));
        vec4 wideAccum = denoisedCurr * 1.5;
        float wideW = 1.5;
        for (int i = 0; i < 4; ++i)
        {
            vec2 tapUV = clamp((center + kWideOffsets[i]) * invMarch, vec2(0.0001), vec2(0.9999));
            vec2 tapDepthUV = clamp(tapUV + marchJitterUV, vec2(0.0001), vec2(0.9999));
            float tapDepth = FetchDepth(tapDepthUV);
            float tapLogD = log2(LinearDistFromDepth(tapDepthUV, tapDepth) + 1.0);
            float depthSim = exp(-4.6 * abs(centerLogDist - tapLogD));
            wideAccum += GE_TAP_LOD0(uMarch, tapUV) * depthSim;
            wideW += depthSim;
        }
        denoisedCurr = mix(denoisedCurr, wideAccum / max(wideW, 1e-4), wideBlend);
    }
    vec4 result = denoisedCurr;

    if (validWeight > 0.85 && pc.cloudsHistoryValid > 0.5 && fgBypass > 0.0)
    {
        vec2 ndc = ViewportUvToNdc(vUV);
        vec4 pV = ViewParams.ge_invProj * vec4(ndc, 0.5, 1.0);
        pV.xyz /= max(pV.w, 1e-6);
        vec3 rayDir = normalize(mat3(ViewParams.ge_invViewRel) * normalize(pV.xyz));

        vec2 layer = TailfinIntersectLayer(roWorldY, rayDir.y, slabMin, slabMax);
        float tStart = min(layer.x, centerDist);
        float tEnd = min(layer.y, centerDist);
        float slabSpan = max(tEnd - tStart, 0.0);
        float hitDistM = (denoisedCurr.a > 0.997 || slabSpan <= 1.0)
                             ? GE_CLOUD_MAX_DIST
                             : clamp(tStart + slabSpan * 0.36, 40.0, GE_CLOUD_MAX_DIST);

        float originY = GE_ViewOriginOf(ViewParams.ge_renderOrigin).y;
        vec3 delta = rayDir * hitDistM;
        vec3 worldRel = ViewParams.ge_cameraPosRel.xyz + delta;
        float curved = dot(delta.xz, delta.xz) * GE_CLOUD_CURVATURE_FACTOR;
        vec3 weather = vec3(worldRel.x + CloudParams.windOffsetRelX,
                            worldRel.y + originY + curved,
                            worldRel.z + CloudParams.windOffsetRelZ);
        vec4 cloudFlowStep = vec4(CloudParams.cloudFlowStepX, CloudParams.cloudFlowStepY,
                                  CloudParams.cloudFlowStepZ, CloudParams.cloudFlowStepW);
        vec3 deformation = TailfinCloudDisplacement(weather, CloudParams.cloudBase, CloudParams.cloudTop, cloudFlowStep);
        vec3 worldCloudPosRel = worldRel + deformation +
                                vec3(CloudParams.windAdvectStepX, 0.0, CloudParams.windAdvectStepZ);
        vec4 prevClip = ViewParams.ge_prevViewProjRel * vec4(worldCloudPosRel, 1.0);
        if (prevClip.w > 0.0001)
        {
            vec2 prevNdc = prevClip.xy / max(abs(prevClip.w), 0.0001) + ViewParams.ge_taaJitter.zw;
            vec2 prevUV = vec2(prevNdc.x * 0.5 + 0.5, 1.0 - (prevNdc.y * 0.5 + 0.5));
            vec2 guard = max(vec2(0.002), 2.0 / max(resolveSize, vec2(1.0)));
            if (all(greaterThan(prevUV, guard)) && all(lessThan(prevUV, vec2(1.0) - guard)))
            {
                vec3 stdY = sqrt(varY + vec3(1e-7));

                float flashRelax = clamp(CloudParams.lightningIntensity, 0.0, 1.0);
                float imcLiveMotion = CloudParams.localInCloud * 0.18;
                float screenMotionPx = length((prevUV - vUV) * resolveSize);
                float pixelMotion = smoothstep(1.2, 7.0, screenMotionPx);
                float motion = max(max(CloudParams.motionFactor, imcLiveMotion), pixelMotion);

                float stillGamma = mix(2.0, 2.75, smoothBoost);
                float motionGamma = mix(1.15, 1.65, smoothBoost);
                float gamma = mix(stillGamma, motionGamma, max(max(isFgDepthEdge, flashRelax * 0.55), motion));
                vec3 boxMinY = meanY - stdY * gamma;
                vec3 boxMaxY = meanY + stdY * gamma;

                vec4 prev = SampleCatmullRom5(uHistory, prevUV, resolveSize);
                vec3 prevY = RgbToYCoCg(KarisEncode(prev.rgb, invKarisNorm));
                vec3 clippedY = ClipHistoryToAABB(prevY, boxMinY, boxMaxY);
                vec3 clippedRgb = max(vec3(0.0), KarisDecode(YCoCgToRgb(clippedY), karisNorm));

                float tMinBound = max(minT, meanT - stdT * gamma);
                float tMaxBound = min(maxT, meanT + stdT * gamma);
                float tSlack = mix(0.012, 0.028, smoothBoost) * (1.0 - isFgDepthEdge) * (1.0 - motion);
                float clippedT = clamp(prev.a, max(0.0, tMinBound - tSlack), min(1.0, tMaxBound + tSlack));

                vec2 pixelDelta = center - rawPixel;
                float confidence = smoothstep(0.02, 0.42, dot(pixelDelta, pixelDelta));
                float stillAlpha = (userHistory <= 0.0001) ? 0.0 : clamp(max(userHistory, 0.90) + confidence * 0.05, 0.0, 0.96);
                float movingAlpha = mix(0.45, 0.68, smoothBoost) * clamp(userHistory / 0.85, 0.0, 1.0);
                float baseAlpha = mix(stillAlpha, movingAlpha, motion);
                float edgeAlpha = baseAlpha * mix(1.0, 0.26, isFgDepthEdge);
                float temporalAlpha = edgeAlpha * fgBypass * (1.0 - flashRelax * 0.41);

                result = vec4(mix(denoisedCurr.rgb, clippedRgb, temporalAlpha),
                              clamp(mix(denoisedCurr.a, clippedT, temporalAlpha), 0.0, 1.0));
            }
        }
    }

    oResolved = vec4(min(max(result.rgb, vec3(0.0)), vec3(60000.0)), clamp(result.a, 0.0, 1.0));
}
