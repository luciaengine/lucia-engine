// Adapted from maxliebscher/AllWeatherJS (MIT License, Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors).
// Source: https://github.com/maxliebscher/AllWeatherJS/tree/4876307de96e7be156c8932195aa4bba9bb71f4f/src/rain-skin.js
//
// Wet dielectric film and attached capillary microdroplets for exposed surfaces.
// The angular bead response (awBeadLight) is shared with pendant/falling drips.
#ifndef GE_ALLWEATHER_RAIN_SKIN_GLSL
#define GE_ALLWEATHER_RAIN_SKIN_GLSL

float awFresnel(float cosine)
{
    float s = 1.0 - clamp(cosine, 0.0, 1.0);
    return 0.0204 + 0.9796 * s * s * s * s * s;
}

vec3 awBeadLight(vec3 base, vec3 n, vec3 view, vec3 up, vec3 light, vec3 sun, vec3 sky)
{
    float facing = clamp(dot(n, view), 0.0, 1.0);
    vec3 r = reflect(-view, n);
    float zenith = dot(r, up);
    float fromSun = clamp(dot(r, light), 0.0, 1.0);
    // Water/air reflection above the horizon; preserve a low inverted sky lobe
    // focused inside the droplet bead.
    float fresnel = awFresnel(facing);
    float bright = smoothstep(0.04, 0.69, zenith);
    float highlight = pow(fromSun, 148.0);
    float arch = pow(max(0.0, zenith), 7.0);
    float focus = pow(max(0.0, -zenith), 7.0) * (1.0 - fresnel);
    vec3 interior = base * (0.26 + 0.73 * facing + 1.94 * focus) + sky * (0.119 * focus);
    vec3 mirror = sky * (0.058 + bright * 1.04 + arch * 3.1);
    return mix(interior, mirror, fresnel) + sky * (0.28 * arch) + sun * (0.85 * highlight + 0.04 * bright * fromSun);
}

vec3 awCell(vec2 p)
{
    vec3 a = fract(vec3(p.x, p.y, p.x) * vec3(0.1031, 0.103, 0.0973));
    a += vec3(dot(a, a.yxz + vec3(33.33)));
    return fract((a.xxy + a.yzz) * a.zyx);
}

// Seeded capillary beads. Keep the full cap inside its cell including the AA
// margin so lookup cost stays constant at any angle.
vec3 awCap(vec2 coord, float width, float water, float sharpness)
{
    vec3 seed = awCell(floor(coord));
    vec2 p = fract(coord) - vec2(0.5) - (seed.xy - vec2(0.5)) * (0.76 - 0.38 * seed.z);
    float size = (0.051 + 0.194 * seed.z * seed.z * seed.z) * (0.43 + 0.57 * sqrt(water));
    p.x += 0.097 * p.y * (seed.y - 0.5);
    p.y *= 0.87 + 0.28 * seed.x;
    vec2 disc = p / size;
    float d = length(disc);
    float sharp = clamp(sharpness, 0.0, 1.0);
    float aaScale = mix(0.68, 0.22, sharp);
    float a = clamp(aaScale * width / size, 0.004, mix(0.87, 0.42, sharp));
    float coverage = fract(5.41 * seed.z + seed.x * 1.711);
    float mask = (1.0 - smoothstep(1.0 - a, 1.0 + a, d)) * smoothstep(0.0, 0.146, water - 1.42 * coverage);
    float fadeStart = mix(0.86, 1.45, sharp);
    float fadeEnd = mix(2.1, 3.0, sharp);
    mask *= 1.0 - smoothstep(fadeStart, fadeEnd, width / size);
    return vec3(disc, mask);
}

vec3 awCap(vec2 coord, float width, float water)
{
    return awCap(coord, width, water, 0.6);
}

// Metric chart projected onto the surface's dominant plane in render-origin-relative
// space so derivatives stay smooth far from world origin and droplets scale with
// WaterDropSize without distortion.
vec2 GE_AllWeatherSurfaceChart(vec3 posRelWS, vec3 normalWS, float dropScale)
{
    float scale = max(dropScale, 0.25);
    vec3 an = abs(normalWS);
    vec2 uv = (an.y >= max(an.x, an.z))
                  ? posRelWS.xz
                  : ((an.x >= an.z) ? posRelWS.zy : posRelWS.xy);
    return uv / scale;
}

struct AWBeadEval
{
    vec3 normalLocal; // unit normal in (t, b, face) space
    float mask;       // anti-aliased 3D dome silhouette coverage [0..1]
    float baseRadius; // normalized flat-base radius for subtle contact meniscus
    float domeZ;      // normalized dome height [0..1] at hit point
    float shadow;     // cast contact shadow on surface [0..1]
    float caustic;    // focused lens caustic on surface [0..1]
};

// Analytic 3D ray-ellipsoid capillary bead inside a bounded surface cell.
// Excludes droplets whose footprint or cast shadow would cross chartBounds.
AWBeadEval awVolumeCap(vec2 coord, float width, float water, float sharpness,
                       vec4 boundsScaled, vec3 vRay, vec3 lightTS)
{
    AWBeadEval res;
    res.normalLocal = vec3(0.0, 0.0, 1.0);
    res.mask = 0.0;
    res.baseRadius = 0.0;
    res.domeZ = 0.0;
    res.shadow = 0.0;
    res.caustic = 0.0;

    const float domeH = 0.68;
    vec2 cellOrigin = floor(coord);
    vec3 seed = awCell(cellOrigin);
    vec2 centerOffset = vec2(0.5) + (seed.xy - vec2(0.5)) * (0.44 - 0.20 * seed.z);
    float size = (0.052 + 0.128 * seed.z * seed.z * seed.z) * (0.45 + 0.55 * sqrt(water));

    // Drop any bead whose 3D footprint or shadow would clip across a surface edge/tip.
    vec2 cellCenter = cellOrigin + centerOffset;
    float edgeMargin = size * 1.45;
    if (cellCenter.x - edgeMargin < boundsScaled.x || cellCenter.x + edgeMargin > boundsScaled.z ||
        cellCenter.y - edgeMargin < boundsScaled.y || cellCenter.y + edgeMargin > boundsScaled.w)
        return res;

    float sharp = clamp(sharpness, 0.0, 1.0);
    float coverage = fract(5.41 * seed.z + seed.x * 1.711);
    float presence = smoothstep(0.0, 0.146, water - 1.42 * coverage);
    float fadeStart = mix(0.86, 1.45, sharp);
    float fadeEnd = mix(2.1, 3.0, sharp);
    presence *= 1.0 - smoothstep(fadeStart, fadeEnd, width / size);
    if (presence <= 0.0001)
        return res;

    vec2 p = fract(coord) - centerOffset;
    p.x += 0.06 * p.y * (seed.y - 0.5);
    p.y *= 0.90 + 0.20 * seed.x;

    // Analytic ray-ellipsoid intersection (radius = size, height = size * domeH).
    vec3 q0 = vec3(p / size, 0.0);
    vec3 vd = vec3(vRay.xy, vRay.z / domeH);
    float A = dot(vd, vd);
    float B = dot(q0.xy, vd.xy);
    float q0Sq = dot(q0.xy, q0.xy);
    float C = q0Sq - 1.0;
    float silSq = (B < 0.0) ? max(0.0, q0Sq - (B * B) / A) : q0Sq;
    float d3D = sqrt(silSq);
    float aaScale = mix(0.68, 0.22, sharp);
    float a = clamp(aaScale * width / size, 0.004, mix(0.87, 0.42, sharp));
    float mask = (1.0 - smoothstep(1.0 - a, 1.0 + a, d3D)) * presence;

    float safeDisc = max(B * B - A * C, 0.0);
    float sHit = max((-B + sqrt(safeDisc)) / A, 0.0);
    vec3 hit = q0 + sHit * vd;
    vec3 nLocal = normalize(vec3(hit.xy, max(hit.z, 0.04) / domeH));

    // Cast contact shadow and focused refractive caustic underneath the bead (clamped to cell).
    vec2 rawShadowOff = -lightTS.xy / max(lightTS.z, 0.65) * (size * domeH * 0.72);
    float shadowOffLen = length(rawShadowOff);
    vec2 shadowOff = (shadowOffLen > size * 0.45) ? (rawShadowOff * (size * 0.45 / shadowOffLen)) : rawShadowOff;
    float dShadow = length((p - shadowOff) / (size * 0.95));
    float shadow = (1.0 - smoothstep(0.30, 1.08, dShadow)) * (1.0 - 0.55 * exp(-dShadow * dShadow * 5.0)) * presence;
    float caustic = exp(-dShadow * dShadow * 6.5) * smoothstep(0.05, 0.45, lightTS.z) * presence;

    res.normalLocal = nLocal;
    res.mask = mask;
    res.baseRadius = sqrt(q0Sq);
    res.domeZ = clamp(hit.z, 0.0, 1.0);
    res.shadow = shadow;
    res.caustic = caustic;
    return res;
}

// Precomputed-gradient variant so callers with alpha-test or crossfade discards
// can hoist screen derivatives into uniform control flow ahead of any discard.
vec3 awRainSkinWithGrads(vec3 rgb, vec2 su, vec2 sv, vec3 pu, vec3 pv,
                         vec3 n, vec3 view, vec3 up,
                         vec3 light, vec3 sun, vec3 sky, float wetness, vec2 chart,
                         float sharpness, vec4 chartBounds)
{
    float water = clamp(wetness, 0.0, 1.0);
    if (water <= 0.0001)
        return rgb;
    float sharp = clamp(sharpness, 0.0, 1.0);
    vec3 face = n * (dot(view, n) < 0.0 ? -1.0 : 1.0);
    float cosV = clamp(dot(view, face), 0.0, 1.0);
    float reflectance = awFresnel(cosV);
    vec3 r = reflect(-view, face);
    float visibleSky = smoothstep(-0.21, 0.85, dot(r, up));
    float glint = pow(clamp(dot(r, light), 0.0, 1.0), 55.0);
    vec3 film = rgb * vec3(0.72, 0.79, 0.78) + sky * (0.023 + 0.57 * reflectance) * visibleSky + sun * (0.16 * glint);
    vec3 coat = mix(rgb, film, water);
    // Below ~1 px/mm outside close focus, return only the smooth wet film.
    float width = sqrt(max(dot(su, su), dot(sv, sv)));
    float maxWidth = mix(0.0034, 0.0065, sharp);
    if (width >= maxWidth)
        return coat;
    float det = su.x * sv.y - su.y * sv.x;
    if (abs(det) < 1.0e-16)
        return coat;
    vec3 ax = (pu * sv.y - pv * su.y) * sign(det);
    vec3 ay = (pv * su.x - pu * sv.x) * sign(det);
    ax -= face * dot(ax, face);
    float len = dot(ax, ax);
    if (len <= 1.0e-24)
        return coat;
    vec3 t = ax * inversesqrt(len);
    vec3 b = cross(face, t);
    b *= (dot(ay, b) < 0.0 ? -1.0 : 1.0);

    vec3 viewTS = vec3(dot(view, t), dot(view, b), max(dot(view, face), 0.12));
    vec3 vRay = normalize(vec3(viewTS.xy * 0.85, max(viewTS.z, 0.58)));
    vec3 lightTS = vec3(dot(light, t), dot(light, b), max(dot(light, face), 0.15));

    AWBeadEval cap = awVolumeCap(chart * 119.0, width * 119.0, water, sharp,
                                 chartBounds * 119.0, vRay, lightTS);
    AWBeadEval fine;
    fine.normalLocal = vec3(0.0, 0.0, 1.0);
    fine.mask = 0.0;
    fine.baseRadius = 0.0;
    fine.domeZ = 0.0;
    fine.shadow = 0.0;
    fine.caustic = 0.0;
    if (width < mix(0.00127, 0.0024, sharp))
    {
        fine = awVolumeCap(chart * 338.0 + vec2(0.73, 0.27), width * 338.0, water * 0.7, sharp,
                           chartBounds * 338.0 + vec4(0.73, 0.27, 0.73, 0.27), vRay, lightTS);
    }

    float surfWeight = smoothstep(0.03, 0.24, cosV);
    float castShadow = max(cap.shadow, fine.shadow) * surfWeight;
    float castCaustic = max(cap.caustic, fine.caustic) * surfWeight;
    vec3 groundedCoat = coat * (1.0 - 0.30 * castShadow)
                      + (coat * 0.55 + sun * 0.06) * castCaustic;

    AWBeadEval win = (fine.mask > cap.mask) ? fine : cap;
    if (win.mask <= 0.0001)
        return groundedCoat;

    vec3 curved = normalize(t * win.normalLocal.x + b * win.normalLocal.y + face * win.normalLocal.z);
    float facing = clamp(dot(curved, view), 0.0, 1.0);
    vec3 refl = reflect(-view, curved);
    float zenith = dot(refl, up);
    float fromSun = clamp(dot(refl, light), 0.0, 1.0);
    float fresnel = awFresnel(facing);
    float bright = smoothstep(0.02, 0.68, zenith);
    float arch = pow(max(0.0, zenith), 6.0);
    float focus = pow(max(0.0, -zenith), 5.0) * (1.0 - fresnel);
    float specPow = mix(140.0, 260.0, sharp);
    float highlight = pow(fromSun, specPow);
    // Clear refractive body preserves the underlying leaf/surface hue and adds a bright lower caustic lobe.
    vec3 interior = coat * (0.58 + 0.46 * facing + 1.55 * focus) + sky * (0.14 * focus);
    vec3 mirror = sky * (0.08 + bright * 1.15 + arch * 3.0);
    vec3 bead = mix(interior, mirror, fresnel) + sky * (0.30 * arch) +
                sun * (mix(0.85, 1.25, sharp) * highlight + 0.045 * bright * fromSun);
    // Subtle thin meniscus darkening only right at the flat contact perimeter, never across the dome top.
    float baseMeniscus = smoothstep(0.76, 0.99, win.baseRadius) *
                         (1.0 - smoothstep(0.0, 0.38, win.domeZ)) * (0.24 * sharp);
    bead *= (1.0 - baseMeniscus);
    return mix(groundedCoat, bead, win.mask * surfWeight);
}

vec3 awRainSkinWithGrads(vec3 rgb, vec2 su, vec2 sv, vec3 pu, vec3 pv,
                         vec3 n, vec3 view, vec3 up,
                         vec3 light, vec3 sun, vec3 sky, float wetness, vec2 chart,
                         float sharpness)
{
    return awRainSkinWithGrads(rgb, su, sv, pu, pv, n, view, up, light, sun, sky, wetness, chart,
                               sharpness, vec4(-1.0e9, -1.0e9, 1.0e9, 1.0e9));
}

vec3 awRainSkinWithGrads(vec3 rgb, vec2 su, vec2 sv, vec3 pu, vec3 pv,
                         vec3 n, vec3 view, vec3 up,
                         vec3 light, vec3 sun, vec3 sky, float wetness, vec2 chart)
{
    return awRainSkinWithGrads(rgb, su, sv, pu, pv, n, view, up, light, sun, sky, wetness, chart, 0.6);
}

// Evaluate in uniform control flow before per-pixel early-outs or alpha discard.
vec3 awRainSkin(vec3 rgb, vec3 p, vec2 chart, vec3 n, vec3 view, vec3 up,
                vec3 light, vec3 sun, vec3 sky, float wetness)
{
    vec2 su = dFdx(chart);
    vec2 sv = dFdy(chart);
    vec3 pu = dFdx(p);
    vec3 pv = dFdy(p);
    return awRainSkinWithGrads(rgb, su, sv, pu, pv, n, view, up, light, sun, sky, wetness, chart, 0.6);
}

// Engine convenience wrapper using precomputed position derivatives hoisted before any discard.
vec3 GE_ApplyAllWeatherSurfaceRainWithGrads(vec3 rgb, vec3 posRelWS, vec3 posDx, vec3 posDy,
                                            vec3 normalWS, vec3 viewDirWS,
                                            vec3 sunDirWS, vec3 sunRad, vec3 skyRad,
                                            float wetness, float dropScale, float sharpness)
{
    float scale = max(dropScale, 0.25);
    vec2 chart = GE_AllWeatherSurfaceChart(posRelWS, normalWS, scale);
    vec2 su = GE_AllWeatherSurfaceChart(posDx, normalWS, scale);
    vec2 sv = GE_AllWeatherSurfaceChart(posDy, normalWS, scale);
    return awRainSkinWithGrads(rgb, su, sv, posDx, posDy, normalWS, viewDirWS,
                               vec3(0.0, 1.0, 0.0), sunDirWS, sunRad, skyRad, wetness, chart, sharpness);
}

vec3 GE_ApplyAllWeatherSurfaceRainWithGrads(vec3 rgb, vec3 posRelWS, vec3 posDx, vec3 posDy,
                                            vec3 normalWS, vec3 viewDirWS,
                                            vec3 sunDirWS, vec3 sunRad, vec3 skyRad,
                                            float wetness, float dropScale)
{
    return GE_ApplyAllWeatherSurfaceRainWithGrads(rgb, posRelWS, posDx, posDy, normalWS, viewDirWS,
                                                  sunDirWS, sunRad, skyRad, wetness, dropScale, 0.6);
}

// Engine convenience wrapper. Always call in uniform control flow.
vec3 GE_ApplyAllWeatherSurfaceRain(vec3 rgb, vec3 posRelWS, vec3 normalWS, vec3 viewDirWS,
                                   vec3 sunDirWS, vec3 sunRad, vec3 skyRad,
                                   float wetness, float dropScale)
{
    vec2 chart = GE_AllWeatherSurfaceChart(posRelWS, normalWS, dropScale);
    return awRainSkin(rgb, posRelWS, chart, normalWS, viewDirWS, vec3(0.0, 1.0, 0.0),
                      sunDirWS, sunRad, skyRad, wetness);
}

#endif // GE_ALLWEATHER_RAIN_SKIN_GLSL
