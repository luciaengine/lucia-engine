// Clean-room screen-space radial crepuscular light shafts (god rays) coupled to
// the view's volumetric fog density, anisotropy, and sun scattering color.
// Requires volumetric_fog_common.glsl (GE_VOLUMETRIC_FOG, FogNdcToUv, FogWorldRayFromUv,
// FogDualLobePhase) to be included beforehand.
#ifndef GE_VOLUMETRIC_GOD_RAYS_GLSL
#define GE_VOLUMETRIC_GOD_RAYS_GLSL

float FogGodRayDither(vec2 pixelCoord, float frame)
{
    vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
    float ign = fract(magic.z * fract(dot(pixelCoord, magic.xy)));
    return fract(ign + fract(frame * 0.61803398875));
}

vec3 FogComputeGodRays(vec2 uv, float centerDistance, ivec2 depthSize, sampler2D depthTex)
{
    if (GE_VOLUMETRIC_FOG.uDensityParams.z > 0.5)
        return vec3(0.0);

    float density = max(GE_VOLUMETRIC_FOG.uAlbedoDensity.w, 0.0);
    float sunPeak = max(GE_VOLUMETRIC_FOG.uSunColor.r,
                        max(GE_VOLUMETRIC_FOG.uSunColor.g, GE_VOLUMETRIC_FOG.uSunColor.b));
    if (density <= 1.0e-5 || sunPeak <= 0.0)
        return vec3(0.0);

    vec3 sunDir = normalize(GE_VOLUMETRIC_FOG.uSunDirection.xyz + vec3(0.0, 1.0e-5, 0.0));
    vec3 camFwd = FogWorldRayFromUv(vec2(0.5, 0.5));
    float camSunAlign = dot(camFwd, sunDir);
    if (camSunAlign <= 0.05)
        return vec3(0.0);

    mat4 vp = inverse(GE_VOLUMETRIC_FOG.uInvViewProj);
    vec3 sunTarget = GE_VOLUMETRIC_FOG.uCameraPos.xyz + sunDir * 100.0;
    vec4 sunClip = vp * vec4(sunTarget, 1.0);
    if (sunClip.w <= 1.0e-4)
        return vec3(0.0);

    vec2 sunNdc = sunClip.xy / sunClip.w;
    float edgeDist = max(abs(sunNdc.x), abs(sunNdc.y));
    float offscreenFade = 1.0 - smoothstep(0.85, 1.85, edgeDist);
    if (offscreenFade <= 0.001)
        return vec3(0.0);

    vec2 sunUv = FogNdcToUv(sunNdc);
    vec2 toSunUv = sunUv - uv;
    float span = length(toSunUv);
    if (span <= 1.0e-5)
        return vec3(0.0);

    // Clamp radial march span so off-screen sun positions keep dense sample spacing.
    vec2 marchDelta = toSunUv * min(1.0, 0.65 / span);
    const int kSteps = 24;
    vec2 stepUv = marchDelta / float(kSteps);
    float jitter = FogGodRayDither(uv * vec2(depthSize), GE_VOLUMETRIC_FOG.uJitterParams.x);

    float accum = 0.0;
    float weightSum = 0.0;
    float decay = 1.0;
    vec2 maxPx = vec2(max(depthSize - ivec2(1), ivec2(0)));

    for (int i = 0; i < kSteps; ++i)
    {
        vec2 sampleUv = uv + stepUv * (float(i) + jitter);
        if (any(lessThan(sampleUv, vec2(0.0))) || any(greaterThan(sampleUv, vec2(1.0))))
            break;

        ivec2 px = ivec2(clamp(sampleUv * vec2(depthSize), vec2(0.0), maxPx));
        float rawD = texelFetch(depthTex, px, 0).r;
        // Reverse-Z: sky / far gap has rawD ~ 0.0; occluding leaves/trunks have rawD > 0.
        float skyOpen = 1.0 - smoothstep(0.0, 1.0e-4, rawD);
        accum += skyOpen * decay;
        weightSum += decay;
        decay *= 0.935;
    }

    if (weightSum <= 1.0e-4)
        return vec3(0.0);

    float shaft = accum / weightSum;
    vec3 viewRay = FogWorldRayFromUv(uv);
    float viewPhase = FogDualLobePhase(max(dot(viewRay, sunDir), 0.0),
                                       max(GE_VOLUMETRIC_FOG.uEmissionAnisotropy.w, 0.60));
    float optical = 1.0 - exp(-density * 28.0);
    float nearFade = smoothstep(0.5, 4.0, centerDistance);

    return GE_VOLUMETRIC_FOG.uSunColor.rgb * GE_VOLUMETRIC_FOG.uAlbedoDensity.rgb *
           (shaft * viewPhase * optical * offscreenFade * nearFade * 0.22);
}

#endif // GE_VOLUMETRIC_GOD_RAYS_GLSL
