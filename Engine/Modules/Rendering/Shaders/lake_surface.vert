#version 450

// Provenance: Adapted from Sierra Water (https://patch.gg/rehan/sierra-water,
// commit f154e614c21097bb628c3a3f6ab4616e44db8ed8) under the MIT License
// (Copyright (c) 2026 Rehan and Sierra Water contributors).

#include "Includes/view_params.glsl"
#include "Includes/view_origin.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSurfaceAtlas;

layout(set = 0, binding = 8, std140) uniform LakeParams
{
    vec4 CenterYaw;              // xyz = world center, w = cos(yaw)
    vec4 ExtentsSin;             // xy = halfExtents (m), z = sin(yaw), w = edgeFeather
    vec4 GridShapeWind;          // x = divs, y = shape (0=ellipse,1=rect), z = windSpeed, w = windRad
    vec4 TimeClarity;            // x = timeSec, y = clarity, z = swellAmp, w = rippleStrength
    vec4 AbsorptionRefr;         // rgb = absorption/m, a = refractionStrength
    vec4 BasinTintPolar;         // rgb = basin scatter tint, w = polarizingFilter (0/1)
    vec4 SkyReturnTintCaustics;  // rgb = deep sky return scatter, w = causticsStrength
    vec4 ShoreReflect;           // x = shoreFoamWidth, y = shoreFoamStrength, z = planarReflStrength, w = planarReflAvail
    vec4 GlitterMisc;            // x = sunGlitterStrength, y = atlasMaxMip, zw = reserved
    vec4 SunDir;                 // xyz = normalized toward sun, w = 1
    vec4 SunColor;               // rgb = linear sun irradiance
    vec4 SkyHorizon;             // rgb = sky horizon radiance
    vec4 SkyZenith;              // rgb = sky zenith radiance
    vec4 WhirlpoolPose;          // xy = local offset XZ (m), z = radius (m), w = depth (m)
    vec4 WhirlpoolCtrl;          // x = enabled (0/1), y = strength, zw = reserved
    vec4 RippleBoundsXZ;         // xy = minXZ, zw = invSpanXZ
    vec4 RippleParams;           // x = waterY, y = maxAmplitude, z = normalStrength, w = active (0/1)
} uLake;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec3 vPosRel;
layout(location = 2) out vec2 vLocalXZ;
layout(location = 3) out vec3 vBaseNormal;
layout(location = 4) out float vShoreFade;

float LakeBoundaryDistance(vec2 centeredNorm, float shape)
{
    if (shape > 0.5)
        return max(abs(centeredNorm.x), abs(centeredNorm.y));
    return length(centeredNorm);
}

// Four incommensurate directional gravity modes adapted from Sierra Water's lake-swell.js.
vec3 EvaluateLakeSwell(vec2 p, float time, float windRad, float windForce, float swellAmp)
{
    if (windForce * swellAmp <= 1e-5)
        return vec3(0.0);

    float c = cos(windRad);
    float s = sin(windRad);
    vec2 r = vec2(c * p.x + s * p.y, -s * p.x + c * p.y);

    const vec4 kx = vec4(0.96, 1.15, 0.81, 1.27);
    const vec4 kz = vec4(-0.36, -0.09, 0.31, 0.55);
    const vec4 amp = vec4(0.01904, 0.01680, 0.02240, 0.01344) * (windForce * swellAmp);
    const vec4 phase0 = vec4(0.35, 2.48, 3.11, 5.80);
    // Dispersion omega = sqrt(9.81 * |k|).
    const vec4 kLen = sqrt(kx * kx + kz * kz);
    const vec4 omega = sqrt(9.81 * kLen);

    vec4 a = kx * r.x + kz * r.y + phase0 - omega * time;
    float h = dot(amp, cos(a));
    vec4 dh = -amp * sin(a);
    float drx = dot(dh, kx);
    float drz = dot(dh, kz);
    // Rotate slope back to local XZ.
    vec2 slopeLocal = vec2(c * drx - s * drz, s * drx + c * drz);
    return vec3(slopeLocal, h);
}

// Regularized Euler pressure-balance whirlpool funnel adapted from Sierra Water's vortex-shader.js.
float WhirlpoolDrawdown(vec2 p, float t, float strength, float depth)
{
    float d2 = dot(p, p);
    float r = sqrt(max(1e-5, d2));
    float a = atan(p.y, p.x + 1e-5);
    float neck = smoothstep(0.14, 1.5, r);
    float s = a + 2.42 * log(0.65 + r) - 0.75 * t;
    float warp = sin(2.0 * s + 0.71 * sin(0.71 * r + t)) * 0.041 +
                 sin(3.0 * s - 0.41 * r + 0.26 * t) * 0.027 +
                 0.023 * sin(5.0 * s - 0.62 * t);
    float r2 = d2 * (1.0 + 2.0 * neck * warp);
    float v = r2 / 2.43;
    float profile = 0.67 / (1.0 + r2 / 12.25) + 0.33 / (1.0 + v * v * v);
    float swell = sin(4.0 * s + 0.36 * r + 0.61 * t) * 0.65 +
                  sin(7.0 * s - 1.41 * r - 1.22 * t) * 0.35;
    float ridge = sin(3.0 * a + 3.9 * r + 4.8 * t + 1.3 * sin(s - 0.3 * t) + 1.8 * sin(a + 1.5 * r + 0.7 * t));
    float rim = 1.0 - smoothstep(11.0, 20.0, r);
    return rim * (-profile * depth + strength * neck * (0.117 * swell + 0.029 * ridge) / (1.0 + 0.009 * d2));
}

void main()
{
    uint divs = max(1u, uint(uLake.GridShapeWind.x));
    uint quadIdx = uint(gl_VertexIndex) / 6u;
    uint corner = uint(gl_VertexIndex) % 6u;

    uint qx = quadIdx % divs;
    uint qz = quadIdx / divs;

    uvec2 offset = uvec2(0u);
    if (corner == 1u || corner == 3u)
        offset = uvec2(1u, 0u);
    else if (corner == 2u || corner == 4u)
        offset = uvec2(0u, 1u);
    else if (corner == 5u)
        offset = uvec2(1u, 1u);

    vec2 uv = vec2(float(qx + offset.x), float(qz + offset.y)) / float(divs);
    vec2 centered = uv * 2.0 - 1.0;
    vec2 localXZ = centered * uLake.ExtentsSin.xy;

    float bd = LakeBoundaryDistance(centered, uLake.GridShapeWind.y);
    float feather = max(0.02, uLake.ExtentsSin.w);
    float shoreFade = 1.0 - smoothstep(max(0.0, 1.0 - feather * 2.5), 1.0, bd);

    float time = uLake.TimeClarity.x;
    float windForce = uLake.GridShapeWind.z;
    float windRad = uLake.GridShapeWind.w;
    float swellAmp = uLake.TimeClarity.z;

    vec3 swell = EvaluateLakeSwell(localXZ, time, windRad, windForce, swellAmp);
    // Broad fetch-weighted surface wave from procedural atlas.
    vec2 windDir = vec2(cos(windRad), sin(windRad));
    vec2 windShift = windDir * (time * 0.028 * windForce);
    float atlasWave = textureLod(uSurfaceAtlas, localXZ * 0.032 - windShift, 1.5).b - 0.5;
    float heightDisp = (swell.z + atlasWave * 0.055 * windForce * swellAmp) * shoreFade;
    vec2 localSlope = swell.xy * shoreFade;

    // Optional interactive whirlpool / intake funnel deformation on the shared lake mesh.
    if (uLake.WhirlpoolCtrl.x > 0.5 && uLake.WhirlpoolCtrl.y > 1e-4)
    {
        float radius = max(0.3, uLake.WhirlpoolPose.z);
        float depth = max(0.05, uLake.WhirlpoolPose.w);
        float strength = uLake.WhirlpoolCtrl.y;
        vec2 p = (localXZ - uLake.WhirlpoolPose.xy) / radius;
        if (dot(p, p) < 400.0)
        {
            const vec2 eps = vec2(0.028, 0.0);
            float y = WhirlpoolDrawdown(p, time * strength, strength, depth) * shoreFade;
            float gx = (WhirlpoolDrawdown(p + eps, time * strength, strength, depth) -
                        WhirlpoolDrawdown(p - eps, time * strength, strength, depth)) / (2.0 * radius * eps.x);
            float gz = (WhirlpoolDrawdown(p + eps.yx, time * strength, strength, depth) -
                        WhirlpoolDrawdown(p - eps.yx, time * strength, strength, depth)) / (2.0 * radius * eps.x);
            heightDisp += y;
            localSlope += vec2(gx, gz) * shoreFade;
        }
    }

    float cYaw = uLake.CenterYaw.w;
    float sYaw = uLake.ExtentsSin.z;
    vec2 worldOffsetXZ = vec2(cYaw * localXZ.x - sYaw * localXZ.y,
                              sYaw * localXZ.x + cYaw * localXZ.y);
    vec2 worldSlopeXZ = vec2(cYaw * localSlope.x - sYaw * localSlope.y,
                             sYaw * localSlope.x + cYaw * localSlope.y);

    vec3 worldPos = vec3(uLake.CenterYaw.x + worldOffsetXZ.x,
                         uLake.CenterYaw.y + heightDisp,
                         uLake.CenterYaw.z + worldOffsetXZ.y);
    vec3 posRel = worldPos - GE_ViewOrigin();

    vUv = uv;
    vPosRel = posRel;
    vLocalXZ = localXZ;
    vBaseNormal = normalize(vec3(-worldSlopeXZ.x, 1.0, -worldSlopeXZ.y));
    vShoreFade = shoreFade;
    gl_Position = ge_proj * ge_viewRel * vec4(posRel, 1.0);
}
