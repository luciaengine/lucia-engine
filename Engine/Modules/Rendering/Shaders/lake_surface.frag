#version 450

// Provenance: Adapted from Sierra Water (https://patch.gg/rehan/sierra-water,
// commit f154e614c21097bb628c3a3f6ab4616e44db8ed8) under the MIT License
// (Copyright (c) 2026 Rehan and Sierra Water contributors).

#include "Includes/view_params.glsl"
#include "Includes/compat_profile.glsl"
#include "Includes/view_origin.glsl"

#define GE_EXPOSURE_HISTORY_BINDING 9
#define GE_EXPOSURE_HISTORY_NAME ExposureHistory
#include "Includes/exposure_history.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSurfaceAtlas;
layout(set = 0, binding = 1) uniform sampler2D uSceneColor;
layout(set = 0, binding = 2) uniform sampler2D uSceneDepth;
layout(set = 0, binding = 3) uniform sampler2D uPlanarReflection;
layout(set = 0, binding = 4) uniform sampler2DArrayShadow shadowMap;
layout(set = 0, binding = 5) uniform sampler2D uSkyBackdrop;
layout(set = 0, binding = 6) uniform sampler2D uWaterRipplePool;
layout(set = 0, binding = 12) uniform sampler2D uRainWaves;

layout(set = 0, binding = 8, std140) uniform LakeParams
{
    vec4 CenterYaw;              // xyz = world center, w = cos(yaw)
    vec4 ExtentsSin;             // xy = halfExtents (m), z = sin(yaw), w = edgeFeather
    vec4 GridShapeWind;          // x = divs, y = shape (0=ellipse,1=rect,2=spline), z = windSpeed, w = windRad
    vec4 TimeClarity;            // x = timeSec, y = clarity, z = swellAmp, w = rippleStrength
    vec4 AbsorptionRefr;         // rgb = absorption/m, a = refractionStrength
    vec4 BasinTintPolar;         // rgb = basin scatter tint, w = polarizingFilter (0/1)
    vec4 SkyReturnTintCaustics;  // rgb = deep sky return scatter, w = causticsStrength
    vec4 ShoreReflect;           // x = shoreFoamWidth, y = shoreFoamStrength, z = planarReflStrength, w = planarReflAvail
    vec4 GlitterMisc;            // x = sunGlitterStrength, y = wetShoreHeight, z = hasSunShadows, w = hasHeightFog
    vec4 SunDir;                 // xyz = normalized toward sun, w = 1
    vec4 SunColor;               // rgb = linear sun irradiance
    vec4 SkyHorizon;             // rgb = sky horizon radiance
    vec4 SkyZenith;              // rgb = sky zenith radiance
    vec4 WhirlpoolPose;          // xy = local offset XZ (m), z = radius (m), w = depth (m)
    vec4 WhirlpoolCtrl;          // x = enabled (0/1), y = strength, zw = reserved
    vec4 RippleBoundsXZ;         // (minX, minZ, 1/spanX, 1/spanZ)
    vec4 RippleParams;           // (waterY, heightBand, normalStrength, peakAmplitude)
    vec4 RainBounds;
    vec4 PolygonInfo;            // x = pointCount, y = localOffsetX, z = localOffsetZ, w = featherMeters
    vec4 PolygonPts[16];         // packed polygon vertices (xy = pt 2i, zw = pt 2i+1)
} uLake;

layout(set = 0, binding = 10, std140) uniform LakeShadowData
{
    mat4 shadowVP[4];
    vec4 shadowSplits;
    vec4 shadowParams;
};
#include "Ocean/ocean_sun_shadow.glsl"

layout(set = 0, binding = 11, std140) uniform LakeHeightFogParamsBlock
{
#include "Includes/height_fog_params_fields.glsl"
} HeightFogParams;
#define GE_HEIGHT_FOG_BACKDROP uSkyBackdrop
#include "Includes/height_fog_term.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec3 vPosRel;
layout(location = 2) in vec2 vLocalXZ;
layout(location = 3) in vec3 vBaseNormal;
layout(location = 4) in float vShoreFade;

layout(location = 0) out vec4 oColor;

float saturate(float x) { return clamp(x, 0.0, 1.0); }

vec2 PolygonPoint(int idx)
{
    vec4 packedPt = uLake.PolygonPts[idx >> 1];
    return ((idx & 1) == 0) ? packedPt.xy : packedPt.zw;
}

float LakePolygonSignedDistance(vec2 p, int n)
{
    float minDistSq = 1.0e12;
    bool inside = false;
    vec2 prev = PolygonPoint(n - 1);
    for (int i = 0; i < n; ++i)
    {
        vec2 curr = PolygonPoint(i);
        vec2 e = curr - prev;
        vec2 w = p - prev;
        float denom = dot(e, e);
        float t = (denom > 1e-8) ? clamp(dot(w, e) / denom, 0.0, 1.0) : 0.0;
        vec2 d = w - e * t;
        minDistSq = min(minDistSq, dot(d, d));
        if ((prev.y > p.y) != (curr.y > p.y))
        {
            float xInt = prev.x + (p.y - prev.y) * e.x / (curr.y - prev.y);
            if (p.x < xInt)
                inside = !inside;
        }
        prev = curr;
    }
    float dist = sqrt(minDistSq);
    return inside ? -dist : dist;
}

float LakeEyeDepthFromRaw(float rawDepth, vec2 screenUV)
{
    vec2 ndc = screenUV * 2.0 - 1.0;
    vec4 viewP = ge_invProj * vec4(ndc, rawDepth, 1.0);
    viewP.xyz /= max(abs(viewP.w), 1.0e-20);
    return abs(viewP.z);
}

// Limits screen-space refraction offset so UV gradients remain continuous toward screen edges.
float AvailableRefraction(vec2 uv, vec2 offset)
{
    vec2 space = max(vec2(1e-5), 0.5 + (0.5 - uv) * sign(offset));
    vec2 fraction = abs(offset) / space;
    float m = max(fraction.x, fraction.y) / 0.674;
    return inversesqrt(1.0 + m * m);
}

vec2 FocusProjection(vec2 n, vec2 r)
{
    return n + r * dot(n, r);
}

// Receiver-space refracted solar caustics adapted from Sierra Water's caustics.js (bedFocus).
float LakeBedCaustics(vec2 localXZ, float verticalDrop, float force, vec3 L, float time, vec2 windDir, float viewDist)
{
    float lodFade = 1.0 - smoothstep(18.0, 95.0, viewDist);
    float visible = smoothstep(0.02, 0.30, verticalDrop) * (1.0 - smoothstep(2.4, 7.5, verticalDrop)) * lodFade;
    if (visible < 0.002 || force <= 0.0 || L.y <= 0.03)
        return 1.0;

    float invCos = 0.7502 * inversesqrt(0.43720 + 0.56280 * L.y * L.y);
    vec2 r = L.xz * invCos;
    vec2 still = localXZ + r * verticalDrop;

    float strength = 0.42 * force;
    float travel = strength * min(verticalDrop, 1.65) * (1.0 - L.y * invCos);

    vec2 driftSlow = windDir * (time * 0.045);
    vec2 driftFast = vec2(-windDir.y, windDir.x) * (time * 0.14) - windDir * (time * 0.09);

    vec2 m = GE_TAP_LOD0(uSurfaceAtlas, still * 0.12 - driftSlow).rg - 0.5;
    vec2 slow = travel * FocusProjection(m, r);
    vec2 q = still + slow + 0.12 * m;

    vec2 n0 = GE_TAP_LOD0(uSurfaceAtlas, q * 0.48 - driftFast).rg - 0.5;
    vec2 shift = travel * FocusProjection(n0, r);
    vec2 fast = 0.545 * shift * inversesqrt(1.0 + 164.0 * dot(shift, shift));

    vec2 source = (q + fast) * 0.48 - driftFast;
    float span = (0.055 + 0.014 * min(2.0, verticalDrop)) * 0.48;
    vec2 e = vec2(span, 0.0);
    vec2 x = GE_TAP_LOD0(uSurfaceAtlas, source + e).rg - GE_TAP_LOD0(uSurfaceAtlas, source - e).rg;
    vec2 z = GE_TAP_LOD0(uSurfaceAtlas, source + e.yx).rg - GE_TAP_LOD0(uSurfaceAtlas, source - e.yx).rg;

    float power = 0.5 * travel / max(span, 1e-4);
    vec2 a = power * FocusProjection(x, r);
    vec2 b = power * FocusProjection(z, r);

    vec2 N = 0.425 * strength * (m + n0);
    a -= r * N.x;
    b -= r * N.y;

    float tr = a.x + b.y;
    float J = 1.0 - tr + a.x * b.y - a.y * b.x;
    float flux = 1.0 + clamp(dot(N, L.xz) / max(0.25, L.y), -0.4, 0.47);
    float stretch = 2.0 - 2.0 * tr + dot(a, a) + dot(b, b);

    float scatter = 0.19 + 0.03 * verticalDrop + 0.18 * smoothstep(8.0, 55.0, viewDist);
    float variance = scatter * scatter;
    float fold = variance / (variance * (stretch + variance + 0.42) + J * J) -
                 variance / (variance * (2.42 + variance) + 1.0);
    float diffuse = tr * inversesqrt(1.0 + tr * tr);
    float local = 1.0 + 0.48 * diffuse + 2.15 * fold;
    return mix(1.0, max(0.25, flux * local), visible * saturate(uLake.SkyReturnTintCaustics.a));
}

// Polarization-aware air-water dielectric Fresnel (n = 1.333) adapted from Sierra Water's optics.js.
float FilmFresnel(vec3 V, vec3 N, float pathMeters)
{
    float v = saturate(dot(V, N));
    float t = sqrt(0.43722 + 0.56278 * v * v);
    float rs = (v - 1.333 * t) / max(1e-5, v + 1.333 * t);
    float rp = (t - 1.333 * v) / max(1e-5, t + 1.333 * v);
    float f = 0.5 * (rs * rs + rp * rp);
    if (uLake.BasinTintPolar.w > 0.5)
    {
        vec3 up = vec3(ge_invViewRel[1][0], ge_invViewRel[1][1], ge_invViewRel[1][2]);
        vec3 analyser = up - V * dot(V, up);
        vec3 perpendicular = cross(V, N);
        float a = dot(analyser, perpendicular);
        float denom = max(1e-6, dot(analyser, analyser) * dot(perpendicular, perpendicular));
        float s2 = saturate((a * a) / denom);
        f = mix(f, mix(rp * rp, rs * rs, s2), 0.94);
    }
    return f * (0.43 + 0.57 * smoothstep(0.0, 0.13, pathMeters));
}

// Wind-aligned anisotropic GGX solar glint adapted from Sierra Water's optics.js.
vec3 DirectSunGlint(vec3 V, vec3 N, vec3 sunDir, vec3 sunColor, vec2 windDir, float windForce, float viewDist, float glitterGain)
{
    if (glitterGain <= 1e-4)
        return vec3(0.0);

    float nv = saturate(dot(N, V));
    float nl = saturate(dot(N, sunDir));
    vec3 R = reflect(-V, N);
    float ldotr = saturate(dot(R, sunDir));
    vec3 toRay = R - sunDir * ldotr;
    const float solarAngularRadius = 0.00465;
    vec3 closest = normalize(sunDir + toRay * min(1.0, solarAngularRadius * inversesqrt(max(1e-6, dot(toRay, toRay)))));
    vec3 H = normalize(V + closest);
    float nh = saturate(dot(N, H));
    float hv = saturate(dot(H, V));
    float fresnel = 0.0204 + 0.9796 * pow(1.0 - hv, 5.0);

    vec3 sx = GE_DFDX(N);
    vec3 sy = GE_DFDY(N);
    float variance = 0.039 * (dot(sx, sx) + dot(sy, sy));
    float a = 0.011 + 0.012 * windForce + 0.032 * smoothstep(10.0, 65.0, viewDist);
    float aa = a * a + min(0.0038, variance);

    float ratio = 1.0 + 0.22 * min(1.0, windForce);
    vec3 tangent = vec3(windDir.x, 0.0, windDir.y);
    tangent -= dot(tangent, N) * N;
    float along = dot(tangent, H);
    float residual = max(0.0, 1.0 - nh * nh);
    float along2 = min(residual, (along * along) / max(1e-3, dot(tangent, tangent)));
    float dn = along2 / ratio + (residual - along2) * ratio + nh * nh * aa;
    float D = aa / (3.14159265 * dn * dn);

    float mask = smoothstep(0.001, 0.09, nl) * smoothstep(0.0, 0.047, nv);
    float spec = min(22.0, (D * fresnel * 0.19) / max(0.19, nv)) * mask;
    return sunColor * (spec * glitterGain);
}

vec2 TurnParcel(vec2 p, float d)
{
    float a = 27.4 * d / (dot(p, p) + 4.35);
    vec2 sc = vec2(sin(a), cos(a));
    return mat2(sc.y, -sc.x, sc.x, sc.y) * p * (1.0 + 0.303 * a);
}

vec2 SampleWaterRipplePoolSlope(vec3 worldPos, out float rippleFoam)
{
    rippleFoam = 0.0;
    if (uLake.RippleBoundsXZ.z <= 0.0 || uLake.RippleBoundsXZ.w <= 0.0 || uLake.RippleParams.w <= 1e-5)
        return vec2(0.0);
    vec2 ruv = (worldPos.xz - uLake.RippleBoundsXZ.xy) * uLake.RippleBoundsXZ.zw;
    if (any(lessThan(ruv, vec2(0.0))) || any(greaterThan(ruv, vec2(1.0))))
        return vec2(0.0);
    float dy = abs(worldPos.y - uLake.RippleParams.x);
    float band = max(uLake.RippleParams.y, 0.05);
    if (dy > band)
        return vec2(0.0);
    vec3 n = textureLod(uWaterRipplePool, ruv, 0.0).xyz * 2.0 - 1.0;
    float rLen = length(n);
    if (rLen <= 1e-4)
        return vec2(0.0);
    n /= rLen;
    vec2 edge = min(ruv, 1.0 - ruv);
    float edgeFade = smoothstep(0.0, 0.08, min(edge.x, edge.y));
    float bandFade = 1.0 - smoothstep(band * 0.65, band, dy);
    float mask = edgeFade * bandFade;
    rippleFoam = smoothstep(0.10, 0.55, length(n.xz)) * mask;
    return (-n.xz / max(abs(n.y), 0.15)) * mask;
}

void main()
{
    float edgeMask = 1.0;
    int polyN = int(uLake.PolygonInfo.x + 0.5);
    if (uLake.GridShapeWind.y > 1.5 && polyN >= 3)
    {
        float sdf = LakePolygonSignedDistance(vLocalXZ, min(polyN, 32));
        if (sdf >= 0.0)
            discard;
        float featherM = max(0.08, uLake.PolygonInfo.w);
        edgeMask = smoothstep(0.0, featherM, -sdf);
    }
    else
    {
        vec2 centered = vUv * 2.0 - 1.0;
        float bd = (uLake.GridShapeWind.y > 0.5 && uLake.GridShapeWind.y < 1.5)
            ? max(abs(centered.x), abs(centered.y))
            : length(centered);
        if (bd >= 1.0)
            discard;
        float feather = max(0.002, uLake.ExtentsSin.w);
        edgeMask = 1.0 - smoothstep(max(0.0, 1.0 - feather), 1.0, bd);
    }
    if (edgeMask <= 0.001)
        discard;

    vec3 eyeToFrag = vPosRel - ge_cameraPosRel.xyz;
    float viewDist = length(eyeToFrag);
    vec3 viewDir = eyeToFrag / max(viewDist, 1e-4);
    vec3 V = -viewDir;

    float time = uLake.TimeClarity.x;
    float windForce = uLake.GridShapeWind.z;
    float windRad = uLake.GridShapeWind.w;
    float rippleStrength = uLake.TimeClarity.w;
    vec2 windDir = vec2(cos(windRad), sin(windRad));
    vec2 crossDir = vec2(-windDir.y, windDir.x);

    // Multi-scale Sierra Water wind & capillary ripples with footprint distance damping.
    vec2 uvMacro = vLocalXZ * 0.095 - windDir * (time * 0.055 * (0.4 + 0.6 * windForce));
    vec2 uvMicro = (mat2(0.891, 0.454, -0.454, 0.891) * vLocalXZ) * 0.31 -
                   (windDir * 0.16 + crossDir * 0.07) * (time * (0.4 + 0.6 * windForce));
    vec2 uvFine = (mat2(0.391, 0.920, -0.920, 0.391) * vLocalXZ) * 0.88 -
                  (windDir * 0.27 - crossDir * 0.14) * (time * (0.4 + 0.6 * windForce));
    vec2 uvGust = vLocalXZ * 0.022 - windDir * (time * 0.032);

    vec4 sMacro = texture(uSurfaceAtlas, uvMacro);
    vec4 sMicro = texture(uSurfaceAtlas, uvMicro + (sMacro.rg - 0.5) * 0.08);
    vec4 sFine  = texture(uSurfaceAtlas, uvFine  + (sMicro.rg - 0.5) * 0.05);
    vec4 sGust  = texture(uSurfaceAtlas, uvGust);

    float gust = 0.43 + 0.57 * smoothstep(0.32, 0.72, sGust.b + 0.41 * (sGust.g - 0.5));
    float footprintDamp = 1.0 - 0.78 * smoothstep(14.0, 75.0, viewDist);
    float waveAmp = (0.035 + 0.19 * windForce * gust) * rippleStrength * vShoreFade * footprintDamp;

    vec2 localSlope = ((sMacro.rg - 0.5) * 0.55 + (sMicro.rg - 0.5) * 0.38 + (sFine.rg - 0.5) * 0.26) * waveAmp;

    // Whirlpool spiral slope & upgraded dual-octave micro-bubble lace.
    float vortexAirWell = 0.0;
    float vortexFoam = 0.0;
    float vortexWash = 0.0;
    float vortexRimLight = 1.0;
    if (uLake.WhirlpoolCtrl.x > 0.5 && uLake.WhirlpoolCtrl.y > 1e-4)
    {
        float radius = max(0.3, uLake.WhirlpoolPose.z);
        float strength = uLake.WhirlpoolCtrl.y;
        vec2 p = (vLocalXZ - uLake.WhirlpoolPose.xy) / radius;
        float d = dot(p, p);
        if (d < 400.0)
        {
            float r = sqrt(max(1e-5, d));
            float t = time * strength;
            float theta = atan(p.y, p.x + 1e-5);
            vec2 e = p / r;
            vec2 side = vec2(-e.y, e.x);
            float wet = strength * (1.0 - smoothstep(11.0, 20.0, r));

            float beat = fract(t * 1.16);
            float k = smoothstep(0.0, 1.0, abs(2.0 * beat - 1.0));
            vec2 u = TurnParcel(p, (beat - 0.5) * 0.862);
            vec2 v = TurnParcel(p, (fract(beat + 0.5) - 0.5) * 0.862);

            vec4 belt = mix(GE_TAP_LOD0(uSurfaceAtlas, 0.22 * u), GE_TAP_LOD0(uSurfaceAtlas, 0.22 * v), k);
            vec4 film = mix(GE_TAP_LOD0(uSurfaceAtlas, 0.85 * u + (belt.rg - 0.5) * 0.14),
                            GE_TAP_LOD0(uSurfaceAtlas, 0.85 * v + (belt.rg - 0.5) * 0.14), k);
            vec4 microFoam = mix(GE_TAP_LOD0(uSurfaceAtlas, 2.35 * u + (film.rg - 0.5) * 0.10),
                                 GE_TAP_LOD0(uSurfaceAtlas, 2.35 * v + (film.rg - 0.5) * 0.10), k);

            float roll = theta + 2.42 * log(0.65 + r) - 0.75 * t;
            float rough = (belt.b - 0.5) * 0.92 + (film.b - 0.5) * 0.62 + (microFoam.b - 0.5) * 0.36;
            float a = roll + 0.24 * rough + 0.22 * sin(roll + 0.4 * t);
            float comb = 0.50 * sin(3.0 * a + 0.72 * sin(2.0 * a + 1.4 * t)) +
                         0.27 * sin(6.0 * a - 0.48 * t + 0.53 * sin(r * 0.81 - t)) +
                         0.19 * sin(11.0 * a + 0.81 * r - 2.1 * t) +
                         0.14 * cos(2.0 * a - 1.2 * t);
            float draw = 1.0 - smoothstep(1.8, 10.3, r);
            float strap = smoothstep(0.19, 0.82, comb + 0.65 * rough);
            float cellEdge = mix(film.a, microFoam.a, 0.55);
            float flecks = smoothstep(0.42, 0.86, cellEdge) * 1.45 + (belt.a - 0.46) * 0.55;
            float bands = 0.28 * strap + 0.22 * comb + 0.30 * draw + 0.40 * rough;
            float bubbles = smoothstep(0.50, 1.12, bands + 0.58 * flecks) *
                            (0.45 + 0.55 * smoothstep(0.28, 0.78, microFoam.a));
            float inner = r + (0.27 * comb + 0.28 * rough) * smoothstep(0.12, 1.28, r);
            vortexAirWell = smoothstep(0.13, 0.92, strength) * (1.0 - smoothstep(1.12, 3.24, inner));
            vortexRimLight = clamp(0.62 + 0.40 * flecks + 0.34 * rough + 0.14 * comb, 0.16, 1.08);
            localSlope += wet * (0.58 + 0.94 * draw) *
                          ((belt.rg - 0.5) * 0.38 + (film.rg - 0.5) * 0.28 +
                           e * (0.08 * sin(15.0 * a + 2.15 * r + 0.7 * t) + 0.12 * rough) +
                           side * (0.056 * comb));
            vortexFoam = bubbles * wet * smoothstep(0.55, 1.65, inner);
            vortexWash = wet * clamp(0.61 * draw + 0.36 * strap + 0.16 * rough, 0.0, 1.0);
        }
    }

    float cYaw = uLake.CenterYaw.w;
    float sYaw = uLake.ExtentsSin.z;
    vec2 worldSlopeXZ = vec2(cYaw * localSlope.x - sYaw * localSlope.y,
                             sYaw * localSlope.x + cYaw * localSlope.y);
    vec3 worldPos = vPosRel + GE_ViewOrigin();
    float rippleFoam = 0.0;
    worldSlopeXZ += SampleWaterRipplePoolSlope(worldPos, rippleFoam) * vShoreFade;
    vec2 rainUV = (worldPos.xz - uLake.RainBounds.xy) * uLake.RainBounds.zw;
    if (uLake.RainBounds.z > 0.0 && all(greaterThanEqual(rainUV, vec2(0))) && all(lessThanEqual(rainUV, vec2(1))))
    {
        vec3 n = textureLod(uRainWaves, rainUV, 0.0).rgb * 2.0 - 1.0;
        worldSlopeXZ -= (n.xz - 1.0 / 255.0) * vShoreFade / max(n.y, 0.15);
    }

    bool underwaterSide = (dot(V, vBaseNormal) < 0.0);
    vec3 N = normalize(vBaseNormal + vec3(-worldSlopeXZ.x, 0.0, -worldSlopeXZ.y));
    if (underwaterSide)
        N = -N;
    if (dot(N, V) < 0.0)
        N = normalize(vec3(N.x, abs(N.y) * (underwaterSide ? -1.0 : 1.0), N.z));

    vec2 screenUV = clamp(gl_FragCoord.xy * ge_screenSize.zw, vec2(0.0), vec2(1.0));
    float preExp = max(GE_PreExposure(), 1.0e-6);
    vec3 sunDir = normalize(uLake.SunDir.xyz);
    vec3 sunRad = uLake.SunColor.rgb;
    vec3 skyAmb = 0.55 * uLake.SkyHorizon.rgb + 0.45 * uLake.SkyZenith.rgb;

    float sunVis = (uLake.GlitterMisc.z > 0.5) ? saturate(OceanSunVisibility(vPosRel)) : 1.0;

    // Viewed from beneath the surface: Snell's window into sky + total internal reflection outside critical angle.
    if (underwaterSide)
    {
        float cosTheta = saturate(dot(V, N));
        vec3 refrAir = refract(-V, N, 1.333);
        float tirMask = (dot(refrAir, refrAir) < 1e-4) ? 1.0 : smoothstep(0.60, 0.72, 1.0 - cosTheta * cosTheta);
        vec3 airDir = (dot(refrAir, refrAir) > 1e-4) ? refrAir : reflect(-V, N);
        vec3 skyThrough = mix(uLake.SkyHorizon.rgb, uLake.SkyZenith.rgb, pow(saturate(abs(airDir.y)), 0.65));
        float sunDisk = pow(saturate(dot(normalize(airDir), sunDir)), 48.0) * sunVis;
        skyThrough += sunRad * sunDisk * 0.45;
        vec3 tirDeep = (uLake.BasinTintPolar.rgb * 0.85 + uLake.SkyReturnTintCaustics.rgb * 0.35) *
                       (sunRad * 0.28 * sunVis + skyAmb * 0.65);
        vec3 underCol = mix(skyThrough, tirDeep, saturate(tirMask));
        if (uLake.GlitterMisc.w > 0.5)
        {
            vec3 fogS = vec3(0.0);
            float fogT = 1.0;
            GE_HeightFogSurface(ge_cameraPosRel.xyz, viewDir, viewDist, screenUV, fogS, fogT);
            underCol = underCol * fogT + fogS;
        }
        oColor = vec4(underCol * preExp, edgeMask * 0.92);
        return;
    }

    float fragEyeZ = LakeEyeDepthFromRaw(gl_FragCoord.z, screenUV);
    float baseRaw = GE_TAP_LOD0(uSceneDepth, screenUV).r;
    float baseSceneEye = LakeEyeDepthFromRaw(baseRaw, screenUV);
    bool haveBed = baseRaw > 1.0e-6;
    float basePath = haveBed ? max(0.0, baseSceneEye - fragEyeZ) : 24.0;

    // Snell refracted bed ray + screen-space scene color grab.
    vec3 ray = refract(-V, N, 0.7502);
    float refrScale = uLake.AbsorptionRefr.a * min(1.0, basePath * 0.55) * 0.055;
    vec2 screenOffset = vec2(dot(worldSlopeXZ, vec2(ge_invViewRel[0][0], ge_invViewRel[0][2])),
                             -worldSlopeXZ.y * max(0.35, V.y)) * (-refrScale * (12.0 / max(1.0, fragEyeZ * 0.12)));
    float safeFrac = AvailableRefraction(screenUV, screenOffset);
    vec2 grabUV = clamp(screenUV + screenOffset * safeFrac, vec2(0.0), vec2(1.0));

    float refrRaw = GE_TAP_LOD0(uSceneDepth, grabUV).r;
    float refrSceneEye = LakeEyeDepthFromRaw(refrRaw, grabUV);
    if (refrRaw <= 1.0e-6 || refrSceneEye < fragEyeZ)
    {
        grabUV = screenUV;
        refrRaw = baseRaw;
        refrSceneEye = baseSceneEye;
    }

    float colDepth = (refrRaw > 1.0e-6) ? max(0.0, refrSceneEye - fragEyeZ) : basePath;
    float verticalDrop = min(45.0, colDepth * max(0.28, V.y));
    float rayPath = verticalDrop / max(0.45, -ray.y);
    float downPath = verticalDrop * 1.193;

    float nl = saturate(dot(N, sunDir));
    vec3 directIr = (sunRad / 3.14159265) * (0.28 + 0.72 * nl) * sunVis;
    vec3 sceneIrradiance = directIr + skyAmb * 0.85;

    // Sample refracted seabed and apply shadow-gated Sierra Water bed caustics.
    vec3 bottom = (refrRaw > 1.0e-6)
        ? (GE_TAP_LOD0(uSceneColor, grabUV).rgb / preExp)
        : (uLake.BasinTintPolar.rgb * 0.35 * sceneIrradiance);

    if (refrRaw > 1.0e-6 && uLake.SkyReturnTintCaustics.a > 0.01 && sunVis > 0.01)
    {
        float caustics = LakeBedCaustics(vLocalXZ, verticalDrop,
                                         max(0.35, windForce), sunDir,
                                         time, windDir, viewDist);
        bottom *= mix(1.0, caustics, sunVis);
    }

    // Sierra Water 3-band spectral clear-water absorption + volumetric emerald/sky-return scatter.
    float clarity = max(0.1, uLake.TimeClarity.y);
    vec3 tau = uLake.AbsorptionRefr.rgb * (rayPath + downPath) +
               0.22 * rayPath + 0.03 * verticalDrop;
    vec3 transmission = exp(-tau / clarity);
    vec3 veil = 1.0 - exp(-uLake.AbsorptionRefr.rgb * rayPath / clarity);

    float clearBasin = 0.85 * smoothstep(0.55, 3.2, verticalDrop) * smoothstep(0.35, 1.15, clarity);
    float escape = smoothstep(0.105, 0.78, dot(V, N));
    float sunward = clamp(0.66 + 1.45 * dot(N.xz, sunDir.xz), 0.25, 1.25);
    float aperture = 0.15 + 0.85 * smoothstep(0.065, 0.52, dot(V, N));

    vec3 basin = (uLake.BasinTintPolar.rgb * (0.65 + 0.35 * sunward)) * (0.28 + 0.82 * escape) +
                 uLake.SkyReturnTintCaustics.rgb * clearBasin * aperture;
    vec3 scatterRadiance = basin * sceneIrradiance;

    vec3 waterBody = scatterRadiance * veil + bottom * transmission * 0.56278;

    // Wet shore darkening + sheen in the shallow shore zone.
    float wetBand = uLake.GlitterMisc.y;
    if (haveBed && wetBand > 1e-3 && basePath < wetBand)
    {
        float bankWet = 1.0 - smoothstep(0.0, wetBand, basePath);
        waterBody *= 1.0 - 0.30 * bankWet;
    }

    // Planar reflection + physical sky gradient fallback.
    vec3 R = reflect(-V, N);
    R.y = max(R.y, 0.004);
    vec3 skyFallback = mix(uLake.SkyHorizon.rgb, uLake.SkyZenith.rgb, pow(saturate(R.y), 0.65));
    vec3 reflected = skyFallback;
    if (uLake.ShoreReflect.w > 0.5)
    {
        vec2 reflBase = vec2(screenUV.x, 1.0 - screenUV.y);
        vec2 reflUV = reflBase + vec2(worldSlopeXZ.x, -worldSlopeXZ.y) * 0.045;
        vec2 clampedUV = clamp(reflUV, vec2(0.002), vec2(0.998));
        float rim = max(abs(reflUV.x - 0.5), abs(reflUV.y - 0.5));
        float borderFade = 1.0 - smoothstep(0.44, 0.50, rim);
        vec4 planarSample = GE_TAP_LOD0(uPlanarReflection, clampedUV);
        float cover = saturate(planarSample.a) * borderFade;
        vec3 planarRad = planarSample.rgb * max(0.0, uLake.ShoreReflect.z);
        reflected = mix(skyFallback, planarRad, cover);
    }

    float fresnel = FilmFresnel(V, N, rayPath);
    vec3 color = mix(waterBody, reflected, fresnel);

    // Shadow-gated wind-aligned anisotropic solar glitter.
    color += DirectSunGlint(V, N, sunDir, sunRad * 0.0085, windDir, windForce, viewDist, uLake.GlitterMisc.x) *
             (0.35 + 0.65 * (1.0 - fresnel)) * sunVis;

    // Shoreline swash flecks & shallow contact meniscus.
    float foamWidth = uLake.ShoreReflect.x;
    float foamStrength = uLake.ShoreReflect.y;
    if (haveBed && foamWidth > 1e-3 && foamStrength > 1e-3 && basePath < foamWidth)
    {
        float shallowMask = 1.0 - smoothstep(0.015, foamWidth, basePath);
        float bankWet = 1.0 - smoothstep(0.0, 0.14 * foamWidth + 0.03, basePath);
        color *= 1.0 - 0.24 * bankWet;

        float waveCrest = smoothstep(-0.01, 0.03, sMicro.b - 0.5);
        float flecks = smoothstep(0.50, 0.84, sFine.a + 0.55 * (sMicro.r - 0.5) + 0.35 * (sMacro.b - 0.5));
        float foam = shallowMask * smoothstep(0.004, 0.03, basePath) * (0.06 + 0.74 * flecks) *
                     (0.35 + 0.65 * waveCrest) * foamStrength;
        vec3 bubbleColor = vec3(0.76, 0.84, 0.83) * sceneIrradiance * (0.72 + 0.45 * sMacro.b);
        color = mix(color, bubbleColor, saturate(foam));
    }

    // Whirlpool intake shading: aerated teal collar, dark central cavity, micro-bubble lace.
    if (vortexWash > 0.001 || vortexAirWell > 0.001 || vortexFoam > 0.001)
    {
        vec3 suspended = vec3(0.046, 0.234, 0.232) * sceneIrradiance;
        color = mix(color, suspended, 0.46 * vortexWash);
        color = mix(color, vec3(0.0024, 0.011, 0.015) * sceneIrradiance + 0.13 * suspended * vortexRimLight,
                    vortexAirWell * 0.968);
        vec3 vortexBubbles = vec3(0.78, 0.92, 0.94) * sceneIrradiance * vortexRimLight * (1.0 - 0.84 * vortexAirWell);
        color = mix(color, vortexBubbles, saturate(vortexFoam));
    }

    if (rippleFoam > 0.001)
    {
        vec3 splashFoam = vec3(0.82, 0.90, 0.92) * sceneIrradiance;
        color = mix(color, splashFoam, saturate(rippleFoam * 0.45));
    }

    // Height fog matching the scene forward pass.
    if (uLake.GlitterMisc.w > 0.5)
    {
        vec3 fogScatter = vec3(0.0);
        float fogTransmittance = 1.0;
        GE_HeightFogSurface(ge_cameraPosRel.xyz, viewDir, viewDist, screenUV, fogScatter, fogTransmittance);
        color = color * fogTransmittance + fogScatter;
    }

    float waterContactAlpha = haveBed ? smoothstep(0.0, 0.035, basePath) : 1.0;
    float alpha = saturate(edgeMask * waterContactAlpha);
    oColor = vec4(color * preExp, alpha);
}
