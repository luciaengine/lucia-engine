// Clean-room half-resolution 3D ray-marched volumetric god rays driven by the
// live Cascaded Shadow Map (ge_shadowMapArray) and overhead volumetric cloud
// transmittance map (uCloudShadowMap).
// Requires volumetric_fog_common.glsl (with GE_VOLUMETRIC_FOG_BIND_DENSITY_NOISE)
// plus ShadowData, ge_shadowMapArray, and uCloudShadowMap to be declared beforehand.
#ifndef GE_VOLUMETRIC_GOD_RAYS_GLSL
#define GE_VOLUMETRIC_GOD_RAYS_GLSL

float FogGodRayJitter(vec2 pixelCoord)
{
    uint frame = uint(max(GE_VOLUMETRIC_FOG.uJitterParams.x, 0.0)) & 63u;
    vec2 p = pixelCoord + vec2(5.588238 * float(frame));
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

bool FogGodRayHasCloudShadow(vec3 sunDir)
{
    return ge_cloudShadowSource.z != 0u && ge_cloudShadowRect.w > 0.0 && sunDir.y > 0.01;
}

float FogGodRaySampleCloudShadow(vec3 positionRel, vec3 sunDir)
{
    if (!FogGodRayHasCloudShadow(sunDir))
        return 1.0;
    float floorRel = uintBitsToFloat(ge_cloudShadowSource.y);
    if (positionRel.y >= floorRel)
        return 1.0;
    float t = (floorRel - positionRel.y) / max(sunDir.y, 0.05);
    vec2 hitXZ = positionRel.xz + sunDir.xz * t;
    vec2 uv = (hitXZ - ge_cloudShadowRect.xy) * ge_cloudShadowRect.z + 0.5;
    vec2 edge = smoothstep(vec2(0.0), vec2(0.08), uv) * (1.0 - smoothstep(vec2(0.92), vec2(1.0), uv));
    float edgeMask = edge.x * edge.y;
    if (edgeMask <= 0.0)
        return 1.0;
    float cloudT = textureLod(uCloudShadowMap, uv, 0.0).r;
    return mix(1.0, clamp(cloudT, 0.0, 1.0), ge_cloudShadowRect.w * edgeMask);
}

float FogGodRaySampleShadow(vec3 positionRel, vec3 sunDir)
{
    int numCascades = int(ge_shadowParams.z + 0.5);
    if (numCascades <= 0)
        return 1.0;

    float linearDepth = abs((GE_VOLUMETRIC_FOG.uView * vec4(positionRel, 1.0)).z);
    if (linearDepth > ge_shadowParams.w)
        return 1.0;

    int cascadeIdx = numCascades - 1;
    for (int i = 0; i < numCascades; ++i)
    {
        if (linearDepth < ge_shadowSplits[i])
        {
            cascadeIdx = i;
            break;
        }
    }

    vec3 biasedPos = positionRel - sunDir * (ge_shadowParams.y * 0.12 + GE_VOLUMETRIC_FOG.uFogExtraParams.y);
    vec4 shadowClip = ge_shadowVP[cascadeIdx] * vec4(biasedPos, 1.0);
    vec3 shadowNDC = shadowClip.xyz / max(shadowClip.w, 1.0e-6);
    vec2 shadowUV = shadowNDC.xy * 0.5 + 0.5;
    shadowUV.y = 1.0 - shadowUV.y;
    float refDepth = shadowNDC.z + ge_shadowParams.x;

    if (shadowUV.x < 0.0 || shadowUV.x > 1.0 ||
        shadowUV.y < 0.0 || shadowUV.y > 1.0 ||
        refDepth < 0.0 || refDepth > 1.0)
        return 1.0;

    // Single hardware-PCF compare tap preserves crisp trunk and branch shadow cuts.
    return texture(ge_shadowMapArray, vec4(shadowUV, float(cascadeIdx), refDepth));
}

vec3 FogComputeGodRays(vec2 uv, float centerDistance, float rawDepth, vec2 pixelCoord)
{
    if (GE_VOLUMETRIC_FOG.uDensityParams.z > 0.5 || GE_VOLUMETRIC_FOG.uHeightParams.w < 0.5)
        return vec3(0.0);

    float rayShare = clamp(GE_VOLUMETRIC_FOG.uSunDirection.w, 0.0, 1.0);
    if (rayShare <= 0.001)
        return vec3(0.0);

    vec3 sunDir = normalize(GE_VOLUMETRIC_FOG.uSunDirection.xyz + vec3(0.0, 1.0e-5, 0.0));
    bool hasCsm = int(ge_shadowParams.z + 0.5) > 0 && ge_shadowParams.w > 0.01;
    bool hasClouds = FogGodRayHasCloudShadow(sunDir);
    if (!hasCsm && !hasClouds)
        return vec3(0.0);

    float density = max(GE_VOLUMETRIC_FOG.uAlbedoDensity.w, 0.0);
    float sunPeak = max(GE_VOLUMETRIC_FOG.uSunColor.r,
                        max(GE_VOLUMETRIC_FOG.uSunColor.g, GE_VOLUMETRIC_FOG.uSunColor.b));
    if (density <= 1.0e-5 || sunPeak <= 0.0)
        return vec3(0.0);

    float csmRange = max(ge_shadowParams.w, 0.01);
    float maxGridDist = max(GE_VOLUMETRIC_FOG.uVolumeParams.x, 0.01);
    float nearCap = hasClouds ? maxGridDist : min(maxGridDist, csmRange);
    float marchMax = (rawDepth <= 1.0e-6) ? nearCap : min(centerDistance, nearCap);
    if (marchMax <= 0.02)
        return vec3(0.0);

    vec3 rayOrigin = FogRayOriginFromUv(uv);
    vec3 viewRay = FogWorldRayFromUv(uv);
    float phase = FogDualLobePhase(dot(viewRay, sunDir), GE_VOLUMETRIC_FOG.uEmissionAnisotropy.w);

    const int kSteps = 64;
    const float kDistPower = 1.45;
    float jitter = FogGodRayJitter(pixelCoord);
    float baseHeight = GE_VOLUMETRIC_FOG.uHeightParams.x;
    float invFalloff = 1.0 / max(GE_VOLUMETRIC_FOG.uHeightParams.y, 0.01);
    bool useNoise = GE_VOLUMETRIC_FOG.uNoiseParams.x > 0.5;
    float invNoiseScale = 1.0 / max(GE_VOLUMETRIC_FOG.uNoiseParams.y, 0.01);
    vec3 noiseOffset = GE_VOLUMETRIC_FOG.uNoiseVelocityTime.xyz * GE_VOLUMETRIC_FOG.uNoiseVelocityTime.w +
                       GE_VOLUMETRIC_FOG.uNoiseOriginPhase.xyz;
    float noiseStrength = GE_VOLUMETRIC_FOG.uNoiseParams.z;
    float noiseContrast = GE_VOLUMETRIC_FOG.uNoiseParams.w;

    float transmittance = 1.0;
    float nearIntegral = 0.0;
    float farIntegral = 0.0;
    for (int i = 0; i < kSteps; ++i)
    {
        float u0 = float(i) / float(kSteps);
        float u1 = float(i + 1) / float(kSteps);
        float t0 = marchMax * pow(u0, kDistPower);
        float t1 = marchMax * pow(u1, kDistPower);
        float dt = max(t1 - t0, 1.0e-4);
        float tMid = mix(t0, t1, jitter);
        vec3 p = rayOrigin + viewRay * tMid;

        float sigma = density * exp(-max(p.y - baseHeight, 0.0) * invFalloff);
        if (useNoise)
        {
            vec3 noiseP = p * invNoiseScale + noiseOffset;
            float n = FogApplyDensityThreshold(
                pow(clamp(FogDensityNoise(noiseP), 0.0, 1.0), noiseContrast),
                GE_VOLUMETRIC_FOG.uDensityParams.x,
                GE_VOLUMETRIC_FOG.uDensityParams.y);
            sigma *= mix(1.0, n * 1.8, noiseStrength);
        }

        float stepT = exp(-sigma * dt);
        float scatterW = transmittance * (1.0 - stepT);
        float linearDepth = abs((GE_VOLUMETRIC_FOG.uView * vec4(p, 1.0)).z);
        float csmFade = hasCsm ? (1.0 - smoothstep(csmRange * 0.82, csmRange, linearDepth)) : 0.0;
        float rayCoverage = hasClouds ? 1.0 : csmFade;
        float vis = (hasCsm ? FogGodRaySampleShadow(p, sunDir) : 1.0) * FogGodRaySampleCloudShadow(p, sunDir);
        nearIntegral += scatterW * vis * rayCoverage;
        transmittance *= stepT;
        if (transmittance < 0.005)
            break;
    }

    // Distant atmospheric crepuscular shafts between the fog grid and the cloud layer underside.
    if (hasClouds && transmittance > 0.01)
    {
        float floorRel = uintBitsToFloat(ge_cloudShadowSource.y);
        if (rayOrigin.y < floorRel)
        {
            float cloudCeilingT = (viewRay.y > 0.001) ? max((floorRel - rayOrigin.y) / viewRay.y, 0.0) : 3200.0;
            float cloudExtent = 0.5 / max(ge_cloudShadowRect.z, 1.0e-6);
            float cloudSpanMax = min(cloudCeilingT, min(cloudExtent * 0.85, 3200.0));
            float farEnd = (rawDepth <= 1.0e-6) ? cloudSpanMax : min(centerDistance, cloudSpanMax);
            if (farEnd > maxGridDist + 1.0)
            {
                const int kFarSteps = 24;
                float sigmaFarBase = min(density * 0.004, 0.00014);
                float farHeightScale = max((floorRel - baseHeight) * 0.65, 250.0);
                float farInvFalloff = 1.0 / farHeightScale;
                float sunAlign = smoothstep(-0.15, 0.85, dot(viewRay, sunDir));
                float zenithFade = 1.0 - smoothstep(0.55, 0.92, viewRay.y);
                float spanLen = farEnd - maxGridDist;
                for (int j = 0; j < kFarSteps; ++j)
                {
                    float v0 = float(j) / float(kFarSteps);
                    float v1 = float(j + 1) / float(kFarSteps);
                    float t0 = maxGridDist + spanLen * (v0 * v0);
                    float t1 = maxGridDist + spanLen * (v1 * v1);
                    float dt = max(t1 - t0, 1.0e-4);
                    float tMid = mix(t0, t1, jitter);
                    vec3 p = rayOrigin + viewRay * tMid;

                    float sigma = sigmaFarBase * exp(-max(p.y - baseHeight, 0.0) * farInvFalloff);
                    float stepT = exp(-sigma * dt);
                    float scatterW = transmittance * (1.0 - stepT);
                    float farFade = (1.0 - smoothstep(cloudSpanMax * 0.75, cloudSpanMax, tMid)) * zenithFade;
                    float cloudVis = FogGodRaySampleCloudShadow(p, sunDir);
                    farIntegral += scatterW * cloudVis * sunAlign * farFade;
                    transmittance *= stepT;
                    if (transmittance < 0.005)
                        break;
                }
            }
        }
    }

    vec3 sunRadiance = GE_VOLUMETRIC_FOG.uSunColor.rgb * GE_VOLUMETRIC_FOG.uAlbedoDensity.rgb * rayShare;
    float farPhase = min(phase, 1.75);
    return sunRadiance * (nearIntegral * phase + farIntegral * farPhase);
}

#endif // GE_VOLUMETRIC_GOD_RAYS_GLSL
