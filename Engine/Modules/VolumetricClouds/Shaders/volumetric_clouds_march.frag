#version 450

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).
// Primary raymarch through Tailfin's two-cascade planetary cloud field & optical light
// cache, with curl-warped 4-octave detail erosion, 3-order scattering phase, lightning
// illumination, Rayleigh/aerosol aerial perspective, crepuscular shafts, and rain curtains.
// Outputs RGBA16F (rgb = premultiplied cloud radiance, a = Beer transmittance).

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oClouds;

layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler3D uNearField;
layout(set = 0, binding = 2) uniform sampler3D uNearLight;

layout(set = 0, binding = 3, std140) uniform ViewParamsBlock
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

layout(set = 0, binding = 4, std140) uniform CloudParamsBlock
{
    GE_CLOUD_PARAMS_FIELDS
} CloudParams;

layout(set = 0, binding = 5) uniform sampler3D uFarField;
layout(set = 0, binding = 6) uniform sampler3D uFarLight;
layout(set = 0, binding = 7) uniform sampler3D uDetailNoise;
layout(set = 0, binding = 8) uniform sampler2D uWeatherMap;
layout(set = 0, binding = 9) uniform sampler2D uBlueNoise;
layout(set = 0, binding = 10) uniform sampler3D uNearDiffuse;
layout(set = 0, binding = 11) uniform sampler3D uFarDiffuse;

layout(push_constant) uniform CloudsPC
{
    float shaderAnimationTime;
} pc;

// Mirror of kVolumetricCloudsNoiseFrequency (VolumetricCloudsParamsUBO.h).
const float kBaseScale = 1.0 / 1000.0;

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

// Converts a render-origin-relative position into Tailfin weather coordinates.
vec3 ToWeatherSpace(vec3 rayPosRel, float originY)
{
    vec2 delta = rayPosRel.xz - ViewParams.ge_cameraPosRel.xz;
    float curved = dot(delta, delta) * GE_CLOUD_CURVATURE_FACTOR;
    return vec3(rayPosRel.x + CloudParams.windOffsetRelX,
                rayPosRel.y + originY + curved,
                rayPosRel.z + CloudParams.windOffsetRelZ);
}

vec3 EvalLightningScatter(vec3 posRel)
{
    if (CloudParams.lightningIntensity <= 0.001)
        return vec3(0.0);

    vec3 delta = (posRel - vec3(CloudParams.lightningPosX, CloudParams.lightningPosY, CloudParams.lightningPosZ)) * 0.001;
    vec3 lineAxis = vec3(CloudParams.lightningAxisX, CloudParams.lightningAxisY, CloudParams.lightningAxisZ);
    vec3 closest = lineAxis * clamp(dot(delta, lineAxis), -2.7, 5.5);
    vec3 offset = delta - closest;
    float separation = dot(offset, offset);
    vec3 camToPos = normalize(posRel - ViewParams.ge_cameraPosRel.xyz);
    vec3 camToBolt = normalize(vec3(CloudParams.lightningPosX, CloudParams.lightningPosY, CloudParams.lightningPosZ) -
                               ViewParams.ge_cameraPosRel.xyz);
    float alignment = max(0.0, dot(camToPos, camToBolt));
    float ambient = exp(dot(delta, delta) * -0.0124) * 0.13;
    float hot = exp(separation * -0.325) * 0.76;
    float local = exp(separation * -0.048) * 0.42;
    float light = ambient + hot + local;
    float diffused = pow(alignment, 17.0) * 0.16 + 0.039;
    vec3 boltCol = vec3(CloudParams.lightningColorR, CloudParams.lightningColorG, CloudParams.lightningColorB);
    return boltCol * mix(light, diffused, CloudParams.imcCoreStrength) * CloudParams.lightningIntensity * 1.45;
}

vec4 EvalLocalLight(vec3 pWeather,
                    float blend,
                    float tSample,
                    float density,
                    vec4 field,
                    vec3 lightDir)
{
    vec2 nearOrigin = vec2(CloudParams.nearOriginRelX, CloudParams.nearOriginRelZ);
    vec2 farOrigin = vec2(CloudParams.farOriginRelX, CloudParams.farOriginRelZ);
    vec4 broad = TailfinSampleCascade(uNearLight, uFarLight, pWeather, blend, nearOrigin, farOrigin,
                                      CloudParams.cascadeBaseY, CloudParams.cascadeHeightY,
                                      GE_CLOUD_NEAR_LAYERS, GE_CLOUD_FAR_LAYERS);
    if (CloudParams.localLightDist <= 1.0 || tSample > CloudParams.localLightDist || lightDir.y <= -0.069)
        return broad;

    float layer = smoothstep(0.15, 0.85, CloudParams.overcastMix);
    float anvil = CloudParams.stormDarkening * 0.12 * smoothstep(0.73, 0.94, field.b);
    vec3 shapeScale = vec3(1.0 - layer * 0.12, 1.0 + layer * 0.52 + anvil, 1.0);
    float freqMult = max(CloudParams.detailNoiseScale / 10.0, 0.1);
    float erodeScale = clamp(CloudParams.detailNoiseWeight / 0.1, 0.0, 2.5);
    vec4 cloudEddy = vec4(CloudParams.cloudEddyX, CloudParams.cloudEddyY,
                          CloudParams.cloudEddyZ, CloudParams.cloudEddyW);

    vec3 sun = pWeather + lightDir * GE_CLOUD_LOCAL_SUN_OFFSET_M;
    float margin = broad.a - 0.5;
    vec4 eddy = textureLod(uDetailNoise, sun * shapeScale * freqMult * (1.0 / GE_CLOUD_BILLOW_SPAN) + cloudEddy.xyz, 0.0);
    float slope = margin + ((eddy.r - 0.5) * GE_CLOUD_BILLOW_WEIGHT) * erodeScale;
    float filtered = smoothstep(-0.046, 0.209, slope) * CloudParams.cloudDensityMult;
    float optical = (density * 17.0 + filtered * 79.0) * CloudParams.cloudSigma;
    float sq = broad.r * broad.r;
    float beam = sq * sq * sq;
    float multiple = broad.r * exp(optical * -0.34);
    return vec4(beam * exp(optical * -1.32),
                multiple,
                broad.g * exp(density * -10.0),
                broad.b);
}

float EvalRainVeil(vec3 pWeather, float blend)
{
    if (CloudParams.rainColumn <= 0.01 || pWeather.y <= 0.0)
        return 0.0;
    float depth = max(CloudParams.cloudTop - CloudParams.cloudBase, 1.0);
    float source = CloudParams.cloudBase + depth * 0.28;
    float drop = source - pWeather.y;
    if (drop <= 0.0)
        return 0.0;

    vec2 projected = pWeather.xz + vec2(0.39, -0.26) * drop;
    vec4 cloudFlow = vec4(CloudParams.cloudFlowX, CloudParams.cloudFlowY,
                          CloudParams.cloudFlowZ, CloudParams.cloudFlowW);
    vec3 srcPos = TailfinAdvect(vec3(projected.x, source, projected.y),
                                CloudParams.cloudBase, CloudParams.cloudTop, cloudFlow);
    vec2 nearOrigin = vec2(CloudParams.nearOriginRelX, CloudParams.nearOriginRelZ);
    vec2 farOrigin = vec2(CloudParams.farOriginRelX, CloudParams.farOriginRelZ);
    float sourceWater = TailfinSampleCascade(uNearField, uFarField, srcPos, blend, nearOrigin, farOrigin,
                                             CloudParams.cascadeBaseY, CloudParams.cascadeHeightY,
                                             GE_CLOUD_NEAR_LAYERS, GE_CLOUD_FAR_LAYERS).a;
    vec2 shear = vec2(dot(projected, vec2(0.68, -0.47)), dot(projected, vec2(0.56, 0.83)));
    vec4 streaks = textureLod(uWeatherMap, shear * vec2(0.00013, 0.00038), 0.0);
    float veil = smoothstep(0.27, 0.94, sourceWater) *
                 smoothstep(0.0, depth * 0.14, drop) *
                 smoothstep(0.0, 120.0, pWeather.y) *
                 smoothstep(0.16, 0.78, streaks.r * 0.61 + streaks.g * 0.39);
    return veil * CloudParams.rainColumn;
}

vec4 EvalCloudShafts(vec3 rayOriginRel,
                     vec3 rayDir,
                     float startT,
                     float endT,
                     float shaftPhase,
                     float originY,
                     vec3 sunDir,
                     vec3 directSun,
                     vec3 cloudBaseAmbient,
                     vec3 cloudTopAmbient)
{
    float span = endT - startT;
    if (span <= 240.0 || (sunDir.y <= -0.07 && CloudParams.rainColumn <= 0.01))
        return vec4(0.0, 0.0, 0.0, 1.0);

    float mu = max(0.0, dot(rayDir, sunDir));
    float forwardMie = pow(mu, 7.0) * 0.42 + pow(mu, 34.0) * 1.15;
    if (CloudParams.rainColumn <= 0.01 && (CloudParams.localLightDist <= 1.0 || forwardMie < 0.004))
        return vec4(0.0, 0.0, 0.0, 1.0);

    int taps = (CloudParams.rainColumn > 0.01) ? 19 : clamp((CloudParams.marchMaxSteps + 4) / 7, 5, 11);
    float stepLen = span / float(taps);
    vec3 rainColor = cloudBaseAmbient * 0.72 + cloudTopAmbient * 0.22 +
                     vec3(0.39, 0.54, 0.88) * CloudParams.lightningIntensity;

    vec2 nearOrigin = vec2(CloudParams.nearOriginRelX, CloudParams.nearOriginRelZ);
    vec2 farOrigin = vec2(CloudParams.farOriginRelX, CloudParams.farOriginRelZ);
    vec2 farCenter = vec2(CloudParams.farCenterRelX, CloudParams.farCenterRelZ);
    vec4 cloudFlow = vec4(CloudParams.cloudFlowX, CloudParams.cloudFlowY,
                          CloudParams.cloudFlowZ, CloudParams.cloudFlowW);
    vec2 camWeatherXZ = ViewParams.ge_cameraPosRel.xz + vec2(CloudParams.windOffsetRelX, CloudParams.windOffsetRelZ);

    vec3 light = vec3(0.0);
    float trans = 1.0;
    for (int i = 0; i < 19; ++i)
    {
        if (i >= taps)
            break;
        float dither = fract(shaftPhase + float(i) * 0.75487767);
        float dist = startT + (float(i) + dither) * stepLen;
        vec3 sampleRel = rayOriginRel + rayDir * dist;
        vec3 pWeather = ToWeatherSpace(sampleRel, originY);
        if (pWeather.y <= 0.0)
            continue;
        float visibility = TailfinSunlight(uNearLight, uFarLight, pWeather, sunDir, camWeatherXZ,
                                           CloudParams.cloudBase, CloudParams.cloudTop, cloudFlow,
                                           nearOrigin, farOrigin, farCenter,
                                           CloudParams.cascadeBaseY, CloudParams.cascadeHeightY);
        vec3 parcel = TailfinAdvect(pWeather, CloudParams.cloudBase, CloudParams.cloudTop, cloudFlow);
        float blend = TailfinCascadeWeightWeather(parcel.xz, camWeatherXZ);
        float rainLoad = (CloudParams.rainColumn > 0.01) ? EvalRainVeil(parcel, blend) * 0.000175 : 0.0;
        float air = exp(max(0.0, pWeather.y) * (-1.0 / 4900.0)) * CloudParams.aerialExtinction * 0.35;
        float groundFade = smoothstep(0.0, 120.0, pWeather.y);
        vec3 shaftGlow = directSun * forwardMie * visibility * groundFade;
        if (rainLoad > 0.0)
        {
            float sigma = air + rainLoad;
            float t = exp(-sigma * stepLen);
            float wet = clamp(rainLoad / max(1e-8, sigma), 0.0, 1.0);
            vec3 scattered = rainColor * wet + shaftGlow;
            light += scattered * trans * (1.0 - t);
            trans *= t;
        }
        else
        {
            // Keep clear sky transmittance intact so composite height fog never doubles over SkyRenderer.
            light += shaftGlow * trans * (1.0 - exp(-air * stepLen));
        }
    }
    return vec4(light, trans);
}

void main()
{
    if (CloudParams.cloudDensityMult <= 0.0 || CloudParams.thickness <= 0.0)
    {
        oClouds = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    vec2 invMarchRes = max(abs(vec2(dFdx(vUV.x), dFdy(vUV.y))), ViewParams.ge_screenSize.zw);
    vec2 uvCoord = clamp(vUV + vec2(CloudParams.subpixelX, CloudParams.subpixelY) * invMarchRes,
                         vec2(0.0001), vec2(0.9999));

    float rawDepth = FetchDepth(uvCoord);
    bool sky = IsBackgroundDepth(rawDepth);
    vec2 ndc = ViewportUvToNdc(uvCoord);
    vec4 pV = ViewParams.ge_invProj * vec4(ndc, sky ? 0.5 : rawDepth, 1.0);
    pV.xyz /= max(pV.w, 1e-6);
    float sceneDist = sky ? GE_CLOUD_MAX_DIST : length(pV.xyz);

    vec3 viewDirV = normalize(pV.xyz);
    vec3 rdWorld = normalize(mat3(ViewParams.ge_invViewRel) * viewDirV);
    vec3 roRel = ViewParams.ge_cameraPosRel.xyz;
    float originY = GE_ViewOriginOf(ViewParams.ge_renderOrigin).y;
    float roWorldY = roRel.y + originY;

    float slabMin = max(100.0, CloudParams.cloudBase - 360.0);
    float slabMax = CloudParams.cloudTop + 160.0;

    vec2 layer = TailfinIntersectLayer(roWorldY, rdWorld.y, slabMin, slabMax);
    float tStart = min(layer.x, sceneDist);
    float tEnd = min(layer.y, sceneDist);
    float marchSpan = tEnd - tStart;

    vec3 accumLight = vec3(0.0);
    float finalT = 1.0;
    float hitDistM = clamp(tStart + marchSpan * 0.36, 40.0, GE_CLOUD_MAX_DIST);

    vec3 lightDir = normalize(vec3(CloudParams.sunDirX, CloudParams.sunDirY, CloudParams.sunDirZ));
    vec3 sunCol = vec3(CloudParams.sunColorR, CloudParams.sunColorG, CloudParams.sunColorB) *
                  max(CloudParams.sunIntensity, 0.0);
    vec3 directSun = sunCol * smoothstep(-0.075, 0.055, lightDir.y);

    vec3 zenithColor = vec3(CloudParams.zenithColorR, CloudParams.zenithColorG, CloudParams.zenithColorB);
    vec3 midSkyColor = vec3(CloudParams.midSkyColorR, CloudParams.midSkyColorG, CloudParams.midSkyColorB);
    vec3 horizonColor = vec3(CloudParams.horizonColorR, CloudParams.horizonColorG, CloudParams.horizonColorB);
    vec3 horizonWarmColor = vec3(CloudParams.horizonWarmColorR, CloudParams.horizonWarmColorG, CloudParams.horizonWarmColorB);
    vec3 cloudTopAmbient = vec3(CloudParams.cloudTopAmbientR, CloudParams.cloudTopAmbientG, CloudParams.cloudTopAmbientB);
    vec3 cloudBaseAmbient = vec3(CloudParams.cloudBaseAmbientR, CloudParams.cloudBaseAmbientG, CloudParams.cloudBaseAmbientB);
    vec3 groundBounceColor = vec3(CloudParams.groundBounceColorR, CloudParams.groundBounceColorG, CloudParams.groundBounceColorB);

    if (marchSpan > 4.0 && sceneDist > 2.6)
    {
        vec4 ranks = texelFetch(uBlueNoise, ivec2(gl_FragCoord.xy) & 63, 0) * (255.0 / 256.0) + (0.5 / 256.0);
        float sequence = fract(ranks.r + CloudParams.temporalFrame * 0.618034);
        float jitter = sequence * 0.68 + 0.16;
        float probePhase = fract(ranks.g + CloudParams.temporalFrame * 0.754877);

        float cosTheta = dot(rdWorld, lightDir);
        vec3 phase = TailfinCloudPhase(cosTheta, CloudParams.phaseForward, CloudParams.phaseBack);

        float transmittance = 1.0;
        float hitDistSum = 0.0;

        float pixelAngle = abs(ViewParams.ge_invProj[1][1]) * 2.0 * invMarchRes.y;
        int maxIters = clamp(CloudParams.marchMaxSteps, 16, GE_CLOUD_MARCH_ITERS);
        float stepScale = clamp(CloudParams.marchStepScale, 0.45, 3.0);
        float detailLodScale = max(CloudParams.detailLodScale, 0.25);
        float featherSpan = mix(15.0, 154.0, smoothstep(250.0, 2450.0, sceneDist));
        float transCutoff = 0.019;
        float t = tStart;
        float emptyRun = 0.0;
        float skipped = 0.0;
        float resume = 0.0;

        vec2 nearOrigin = vec2(CloudParams.nearOriginRelX, CloudParams.nearOriginRelZ);
        vec2 farOrigin = vec2(CloudParams.farOriginRelX, CloudParams.farOriginRelZ);
        vec2 camWeatherXZ = roRel.xz + vec2(CloudParams.windOffsetRelX, CloudParams.windOffsetRelZ);
        vec4 cloudFlow = vec4(CloudParams.cloudFlowX, CloudParams.cloudFlowY,
                              CloudParams.cloudFlowZ, CloudParams.cloudFlowW);
        vec4 cloudEddy = vec4(CloudParams.cloudEddyX, CloudParams.cloudEddyY,
                              CloudParams.cloudEddyZ, CloudParams.cloudEddyW);

        for (int iter = 0; iter < GE_CLOUD_MARCH_ITERS; ++iter)
        {
            if (iter >= maxIters || t >= tEnd || transmittance < transCutoff)
                break;

            float footprint = t * pixelAngle;
            float fineStep = clamp(max(footprint * (2.6 * stepScale), t * (0.0059 * stepScale)),
                                   20.0 * stepScale, 210.0 * stepScale);
            float curStep = min(575.0 * stepScale,
                                fineStep * min(2.85, max((1.0 - transmittance) * 0.92, emptyRun * 0.62) + 1.0));
            float stepLen = min(curStep, tEnd - t);
            float tSample = t + stepLen * jitter;

            vec3 samplePosRel = roRel + rdWorld * tSample;
            vec3 parcel = TailfinAdvect(ToWeatherSpace(samplePosRel, originY),
                                        CloudParams.cloudBase, CloudParams.cloudTop, cloudFlow);
            float blend = TailfinCascadeWeightWeather(parcel.xz, camWeatherXZ);
            vec4 field = TailfinSampleCascade(uNearField, uFarField, parcel, blend, nearOrigin, farOrigin,
                                              CloudParams.cascadeBaseY, CloudParams.cascadeHeightY,
                                              GE_CLOUD_NEAR_LAYERS, GE_CLOUD_FAR_LAYERS);

            if (field.r < GE_CLOUD_DETAIL_CUTOFF)
            {
                float reach = clamp(t * 0.056, 405.0, 1860.0);
                float stride = mix(reach, fineStep * 1.75, smoothstep(0.089, 0.334, field.r));
                bool probe = t >= resume;
                float skipPhase = (skipped > 0.0) ? 1.0 : probePhase;
                float jump = mix(fineStep, stride, skipPhase);
                skipped = probe ? jump : 0.0;
                t += probe ? jump : max(fineStep, (resume - t) * 0.28);
                emptyRun = 0.0;
            }
            else
            {
                if (skipped > fineStep * 2.0 && field.r > 0.355)
                {
                    resume = t + fineStep;
                    t -= skipped * 0.8;
                    skipped = 0.0;
                    continue;
                }
                skipped = 0.0;
                float detailLod = max(footprint, fineStep * 0.265) / detailLodScale;
                float distFade = 1.0 - smoothstep(76000.0, 114000.0, tSample);
                float depthFeather = sky ? 1.0 : smoothstep(0.0, featherSpan, sceneDist - tSample);
                float dens = TailfinMoisture(parcel, detailLod, field, uDetailNoise, cloudEddy,
                                             CloudParams.overcastMix, CloudParams.stormDarkening,
                                             CloudParams.cloudDensityMult, CloudParams.detailNoiseScale,
                                             CloudParams.detailNoiseWeight) *
                             distFade * depthFeather;

                if (dens > 0.000047)
                {
                    float tau = dens * stepLen * CloudParams.cloudSigma;
                    if (stepLen > fineStep * 2.38 && tau > 0.121)
                    {
                        emptyRun = 0.0;
                        continue;
                    }
                    emptyRun = 0.0;

                    vec4 light = EvalLocalLight(parcel, blend, tSample, dens, field, lightDir);
                    vec3 scatterCol = TailfinCloudRadiance(
                        phase, light, field, directSun, dens, lightDir,
                        CloudParams.stormDarkening, CloudParams.skyCover,
                        cloudTopAmbient, cloudBaseAmbient, groundBounceColor) +
                        EvalLightningScatter(samplePosRel);

                    float stepTrans = exp(-tau);
                    float stepOpac = 1.0 - stepTrans;
                    float contribW = transmittance * stepOpac;

                    accumLight += scatterCol * contribW;
                    hitDistSum += tSample * contribW;
                    transmittance *= stepTrans;
                }
                else
                {
                    emptyRun += 1.0;
                }
                t += curStep;
            }
        }

        finalT = transmittance;
        float cloudOpac = 1.0 - finalT;
        if (cloudOpac > 0.002)
        {
            float rawHit = clamp(hitDistSum / cloudOpac, 6.0, GE_CLOUD_MAX_DIST);
            float hitTrust = smoothstep(0.06, 0.45, cloudOpac);
            hitDistM = mix(hitDistM, rawHit, hitTrust);

            if (rawHit > 160.0)
            {
                vec3 centerRel = roRel + rdWorld * rawHit;
                vec3 centerParcel = TailfinAdvect(ToWeatherSpace(centerRel, originY),
                                                  CloudParams.cloudBase, CloudParams.cloudTop, cloudFlow);
                vec3 fill = TailfinCloudIndirect(uNearDiffuse, uFarDiffuse, centerParcel, camWeatherXZ,
                                                 nearOrigin, farOrigin, CloudParams.cascadeBaseY,
                                                 CloudParams.cascadeHeightY, directSun, cloudTopAmbient,
                                                 groundBounceColor, CloudParams.stormDarkening);
                float fillWeight = smoothstep(160.0, 360.0, rawHit);
                accumLight += fill * cloudOpac * fillWeight;

                vec3 limbDir = normalize(vec3(rdWorld.x, max(rdWorld.y, -CloudParams.earthHorizonDip + 0.005), rdWorld.z));
                vec3 horizonTint = TailfinEvalSkyRadianceNoDisc(
                    limbDir, roWorldY, CloudParams.earthHorizonDip, lightDir, sunCol,
                    CloudParams.sunVisibility, CloudParams.skyCover, zenithColor, midSkyColor,
                    horizonColor, horizonWarmColor, cloudBaseAmbient);
                float towardSun = pow(max(cosTheta, 0.0), 7.0);
                vec3 nearTint = mix(midSkyColor * 0.82, horizonTint, towardSun * 0.27 + 0.095);
                float lowAltitudeHaze = 1.0 - smoothstep(2200.0, 11000.0, roWorldY);
                float aerosol = lowAltitudeHaze * 0.7 + towardSun * 0.18;
                float intoLimb = smoothstep(18000.0, 102000.0, rawHit);
                float rayleigh = exp((roWorldY + max(0.0, roWorldY + rdWorld.y * rawHit)) * (-1.0 / 16400.0));
                vec3 extinction = vec3(0.43, 0.75, 1.48) * rayleigh + vec3(aerosol) + vec3(intoLimb * 1.18);
                vec3 transmission = exp(-extinction * (CloudParams.aerialExtinction * rawHit));
                vec3 inscatter = mix(nearTint, horizonTint, intoLimb) * cloudOpac;
                accumLight = mix(inscatter, accumLight, transmission);
            }
        }
    }

    float groundT = GE_CLOUD_MAX_DIST;
    bool hitsGround = false;
    if (rdWorld.y < -1e-4 && roWorldY > 0.0)
    {
        float aGround = (1.0 - rdWorld.y * rdWorld.y) * GE_CLOUD_CURVATURE_FACTOR;
        float discGround = rdWorld.y * rdWorld.y + 4.0 * aGround * roWorldY;
        if (discGround > 0.0 && sky)
        {
            groundT = (roWorldY * 2.0) / max(1e-6, sqrt(max(discGround, 0.0)) - rdWorld.y);
            hitsGround = true;
        }
    }
    float airStart = (roWorldY > slabMax) ? tStart : 0.0;
    float airExit = (rdWorld.y > 0.0) ? tEnd : GE_CLOUD_MAX_DIST;
    float maxAirSpan = min(hitsGround ? groundT : sceneDist, 51000.0);
    float front = mix(maxAirSpan, hitDistM, 1.0 - finalT);
    float airEnd = min(airExit, min(maxAirSpan, front));
    if (airEnd > airStart + 240.0 && CloudParams.imcCoreStrength < 0.05)
    {
        float b = texelFetch(uBlueNoise, ivec2(gl_FragCoord.yx) & 63, 0).b;
        float shaftPhase = fract(b + CloudParams.temporalFrame * 0.618034);
        vec4 air = EvalCloudShafts(roRel, rdWorld, airStart, airEnd, shaftPhase, originY,
                                   lightDir, directSun, cloudBaseAmbient, cloudTopAmbient);
        accumLight = accumLight * air.a + air.rgb;
        finalT *= air.a;
    }

    oClouds = vec4(min(max(accumLight, vec3(0.0)), vec3(60000.0)), clamp(finalT, 0.0, 1.0));
}
