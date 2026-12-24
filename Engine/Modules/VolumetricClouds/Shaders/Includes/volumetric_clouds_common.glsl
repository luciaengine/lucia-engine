#ifndef GE_VOLUMETRIC_CLOUDS_COMMON_GLSL
#define GE_VOLUMETRIC_CLOUDS_COMMON_GLSL

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).
// Shared constants, UBO field list, paraboloid shell intersection,
// cascade density/light field evaluation, multiple scattering, phase function,
// sky radiance, crepuscular shafts, and rain curtains.

const float GE_CLOUD_PI = 3.14159265359;
const float GE_CLOUD_TAU = 6.28318530718;
const float GE_CLOUD_PLANET_RADIUS = 6371000.0;
const float GE_CLOUD_CURVATURE_FACTOR = 0.5 / GE_CLOUD_PLANET_RADIUS;
const float GE_CLOUD_MAX_DIST = 115000.0;
const int GE_CLOUD_MARCH_ITERS = 132;
const float GE_CLOUD_DETAIL_CUTOFF = 0.329;
const float GE_CLOUD_BILLOW_SPAN = 2970.0;
const float GE_CLOUD_PLUME_SPAN = 946.0;
const float GE_CLOUD_BILLOW_WEIGHT = 0.455;
const float GE_CLOUD_PLUME_WEIGHT = 0.231;
const float GE_CLOUD_LOCAL_SUN_OFFSET_M = 52.0;

const float GE_CLOUD_WEATHER_SPAN = 64000.0;
const float GE_CLOUD_INV_WEATHER_SPAN = 1.0 / GE_CLOUD_WEATHER_SPAN;
const float GE_CLOUD_ROT37_COS = 0.7986355;
const float GE_CLOUD_ROT37_SIN = 0.601815;
const float GE_CLOUD_GOLDEN_INV = 0.6180339;
const float GE_CLOUD_ROT58_COS = 0.5299193;
const float GE_CLOUD_ROT58_SIN = -0.8480481;
const float GE_CLOUD_CLUSTER_SCALE = 2.15;

const float GE_CLOUD_NEAR_SPAN = 256.0 * 160.0;
const float GE_CLOUD_FAR_SPAN = 208.0 * 1200.0;
const float GE_CLOUD_NEAR_LAYERS = 56.0;
const float GE_CLOUD_FAR_LAYERS = 32.0;
const float GE_CLOUD_NEAR_DIFFUSE_LAYERS = 14.0;
const float GE_CLOUD_FAR_DIFFUSE_LAYERS = 8.0;

// Exact std140 mirror of GameEngine::Engine::Renderer::VolumetricCloudsParamsUBO (528 bytes).
#define GE_CLOUD_PARAMS_FIELDS \
    float radius; \
    float altitude; \
    float thickness; \
    int numStepsLight; \
    float stepSize; \
    float rayOffsetStrength; \
    float cloudScale; \
    float densityMultiplier; \
    float densityOffset; \
    float shapeOffsetX; \
    float shapeOffsetY; \
    float shapeOffsetZ; \
    float shapeWeightR; \
    float shapeWeightG; \
    float shapeWeightB; \
    float shapeWeightA; \
    float detailNoiseScale; \
    float detailNoiseWeight; \
    float detailWeightR; \
    float detailWeightG; \
    float detailWeightB; \
    float detailOffsetX; \
    float detailOffsetY; \
    float detailOffsetZ; \
    float lightAbsorptionThroughCloud; \
    float lightAbsorptionTowardSun; \
    float darknessThreshold; \
    float phaseForward; \
    float phaseBack; \
    float phaseBase; \
    float phaseFactor; \
    float timeScale; \
    float baseSpeed; \
    float detailSpeed; \
    float sunDirX; \
    float sunDirY; \
    float sunDirZ; \
    float sunColorR; \
    float sunColorG; \
    float sunColorB; \
    float sunIntensity; \
    float historyWeight; \
    float shapeOriginX; \
    float shapeOriginY; \
    float shapeOriginZ; \
    float detailOriginX; \
    float detailOriginY; \
    float detailOriginZ; \
    float lightningPosX; \
    float lightningPosY; \
    float lightningPosZ; \
    float lightningRadius; \
    float lightningColorR; \
    float lightningColorG; \
    float lightningColorB; \
    float lightningIntensity; \
    float cloudBase; \
    float cloudTop; \
    float cloudCoverage; \
    float cloudDensityMult; \
    float cloudSigma; \
    float overcastMix; \
    float stormDarkening; \
    float sunVisibility; \
    float skyCover; \
    float rainColumn; \
    float aerialExtinction; \
    float heroClearance; \
    float heroClearPosX; \
    float heroClearPosZ; \
    float imcCoreStrength; \
    float localInCloud; \
    float windOffsetRelX; \
    float windOffsetRelZ; \
    float windAdvectStepX; \
    float windAdvectStepZ; \
    float nearCenterRelX; \
    float nearCenterRelZ; \
    float farCenterRelX; \
    float farCenterRelZ; \
    float cascadeBaseY; \
    float cascadeHeightY; \
    float subpixelX; \
    float subpixelY; \
    float temporalFrame; \
    float motionFactor; \
    float earthHorizonDip; \
    float shaderAnimationTime; \
    float zenithColorR; \
    float zenithColorG; \
    float zenithColorB; \
    float midSkyColorR; \
    float midSkyColorG; \
    float midSkyColorB; \
    float horizonColorR; \
    float horizonColorG; \
    float horizonColorB; \
    float horizonWarmColorR; \
    float horizonWarmColorG; \
    float horizonWarmColorB; \
    float cloudTopAmbientR; \
    float cloudTopAmbientG; \
    float cloudTopAmbientB; \
    float cloudBaseAmbientR; \
    float cloudBaseAmbientG; \
    float cloudBaseAmbientB; \
    float groundBounceColorR; \
    float groundBounceColorG; \
    float groundBounceColorB; \
    float lightningAxisX; \
    float lightningAxisY; \
    float lightningAxisZ; \
    int marchMaxSteps; \
    float marchStepScale; \
    float detailLodScale; \
    float localLightDist; \
    float nearOriginRelX; \
    float nearOriginRelZ; \
    float farOriginRelX; \
    float farOriginRelZ; \
    float cloudFlowX; \
    float cloudFlowY; \
    float cloudFlowZ; \
    float cloudFlowW; \
    float cloudFlowStepX; \
    float cloudFlowStepY; \
    float cloudFlowStepZ; \
    float cloudFlowStepW; \
    float cloudEddyX; \
    float cloudEddyY; \
    float cloudEddyZ; \
    float cloudEddyW;

vec2 TailfinEvalCloudDomainWarpXZ(vec2 xz)
{
    float warpX = sin(dot(xz, vec2(0.000113, 0.000067))) * 210.0 +
                  cos(dot(xz, vec2(-0.000089, 0.000137)) + 1.37) * 135.0 +
                  sin(dot(xz, vec2(-0.000148, -0.000073)) + 2.61) * 70.0;
    float warpZ = cos(dot(xz, vec2(0.000071, -0.000119)) + 0.83) * 215.0 +
                  sin(dot(xz, vec2(-0.000131, -0.000083)) + 2.19) * 130.0 +
                  cos(dot(xz, vec2(0.000059, 0.000157)) + 4.07) * 70.0;
    return vec2(warpX, warpZ);
}

vec4 TailfinSampleWarpedWeatherMap(sampler2D weatherTex, vec2 worldXZ, vec2 warpXZ)
{
    vec2 posWind = worldXZ + warpXZ;
    vec2 uvA = posWind * GE_CLOUD_INV_WEATHER_SPAN;
    vec4 wA = textureLod(weatherTex, uvA, 0.0);

    float rotX = posWind.x * GE_CLOUD_ROT37_COS - posWind.y * GE_CLOUD_ROT37_SIN;
    float rotZ = posWind.x * GE_CLOUD_ROT37_SIN + posWind.y * GE_CLOUD_ROT37_COS;
    vec2 uvB = vec2(rotX, rotZ) * (GE_CLOUD_INV_WEATHER_SPAN * GE_CLOUD_GOLDEN_INV) + vec2(0.31, 0.73);
    vec4 wB = textureLod(weatherTex, uvB, 0.0);

    float cellMod = sin(dot(posWind, vec2(0.000173, -0.000119)) + 0.9) * 0.55 +
                    cos(dot(posWind, vec2(-0.000131, -0.000197)) + 2.3) * 0.45;

    float covGain = mix(0.76, 1.24, wB.r) + cellMod * 0.08;
    float cov = clamp(wA.r * covGain, 0.0, 1.0);
    float tower = clamp(wA.g * mix(0.74, 1.28, wB.g), 0.0, 1.0);
    float top = clamp(wA.b * mix(0.8, 1.2, wB.b) + cellMod * 0.07, 0.2, 1.0);
    float alto = mix(wA.a, wB.a, 0.24);
    return vec4(cov, tower, top, alto);
}

float TailfinEvalHG(float cosT, float g)
{
    float g2 = g * g;
    float denom = max(0.045, 1.0 + g2 - 2.0 * g * cosT);
    return (1.0 - g2) / (pow(denom, 1.5) * (4.0 * GE_CLOUD_PI));
}

// Evaluates Tailfin's baked 3D macro cloud field (RG B A = sdfField+0.5, normHeight, hNorm, meanDensity).
vec4 TailfinEvalCloudField(vec3 p,
                           sampler3D shapeNoiseTex,
                           sampler2D weatherTex,
                           float cloudBase,
                           float cloudTop,
                           float cloudCoverage,
                           float cloudScale,
                           float overcastMix,
                           float stormDarkening,
                           float heroClearance,
                           vec2 heroClearPos,
                           float imcCoreStrength)
{
    float thickness = max(cloudTop - cloudBase, 1.0);
    float cb = smoothstep(0.24, 0.56, stormDarkening);
    float lift = clamp((p.y - cloudBase) / thickness, 0.0, 1.0);
    float tilt = lift * lift * cb;
    vec2 warpXZ = TailfinEvalCloudDomainWarpXZ(p.xz) + vec2(2230.0, -1450.0) * tilt;
    vec4 weather = TailfinSampleWarpedWeatherMap(weatherTex, p.xz, warpXZ);

    float weatherBaseVar = clamp((weather.a - 0.75) * 2.8, -1.0, 1.0);
    float baseWave1 = sin(dot(p.xz, vec2(0.00043, 0.00027)) + warpXZ.x * 0.0022);
    float baseWave2 = cos(dot(p.xz, vec2(-0.00033, 0.00053)) + warpXZ.y * 0.0022 + 1.4);
    float baseWave3 = sin(dot(p.xz, vec2(0.00081, -0.00067)) + 2.7) * 0.5;
    float baseWaveFbm = (baseWave1 + baseWave2 + baseWave3) * 0.4;
    float liftScale = clamp(thickness / 4000.0, 0.25, 1.0);
    float baseLift = clamp(weatherBaseVar * 210.0 + baseWaveFbm * 195.0, -320.0, 320.0) * liftScale;

    float effectiveCloudBase = cloudBase + baseLift;
    float slabThickness = max(250.0, cloudTop - effectiveCloudBase);
    float hRaw = (p.y - effectiveCloudBase) / slabThickness;
    float hNorm = clamp(hRaw, 0.0, 1.0);

    float heroDist = length(p.xz - heroClearPos);
    float heroWindow = smoothstep(1100.0, 3400.0, heroDist);
    float clearFactor = mix(1.0, heroWindow, heroClearance);

    float vfrClusterWeight = clamp(1.0 - max(overcastMix * 2.2, stormDarkening * 2.5), 0.0, 1.0);
    vec2 posWind = p.xz + warpXZ;
    float rotCX = posWind.x * GE_CLOUD_ROT58_COS - posWind.y * GE_CLOUD_ROT58_SIN;
    float rotCZ = posWind.x * GE_CLOUD_ROT58_SIN + posWind.y * GE_CLOUD_ROT58_COS;
    vec2 uvC = vec2(rotCX, rotCZ) * (GE_CLOUD_INV_WEATHER_SPAN * GE_CLOUD_CLUSTER_SCALE) + vec2(0.67, 0.29);
    vec4 wC = textureLod(weatherTex, uvC, 0.0);
    float clusterMask = smoothstep(0.22, 0.78, wC.r);

    float vfrBreakStrength = vfrClusterWeight *
                             smoothstep(0.14, 0.42, cloudCoverage) *
                             (1.0 - smoothstep(0.62, 0.96, cloudCoverage));
    float clusterGain = mix(1.0, mix(0.32, 1.26, clusterMask), vfrBreakStrength);
    float stormCellBoost = smoothstep(0.22, 0.76, weather.g) * stormDarkening * 0.58;
    float synopticCov = clamp(weather.r * clusterGain * clearFactor + stormCellBoost + weather.g * 0.1, 0.0, 1.0);
    float stratusFill = overcastMix * overcastMix * 0.5 * smoothstep(0.72, 0.98, cloudCoverage);
    float baseCov = max(mix(synopticCov, 1.0, stratusFill), imcCoreStrength * 0.96);
    float threshold = clamp(1.0 - cloudCoverage, 0.05, 0.9);
    float cov = clamp((baseCov - threshold) / max(1.0 - threshold, 0.1), 0.0, 1.0);

    float variedTop = mix(weather.b, wC.b, 0.45);
    float vfrDomeTop = clamp(variedTop * mix(0.64, 1.12, clusterMask) * mix(0.64, 1.16, wC.g) + 0.16, 0.38, 1.0);
    float updraft = smoothstep(0.36, 0.87, weather.g * 0.37 + wC.g * 0.35 + (wC.a - 0.73) * 0.9 + 0.12);
    float stormTowerTop = mix(0.34, 0.99, smoothstep(0.25, 1.03, updraft)) + (weather.b - 0.55) * 0.39;
    float baseLocalTop = mix(mix(weather.b, vfrDomeTop, vfrClusterWeight), stormTowerTop, cb);
    float covDomeShape = mix(0.44, 1.0, pow(max(cov, 0.0001), 0.5));
    float thermal = smoothstep(0.56, 0.89, wC.a * 0.72 + wC.g * 0.28);
    float cap = mix(1.0, mix(0.48, 1.13, thermal), vfrBreakStrength);
    float taperedTop = mix(baseLocalTop, baseLocalTop * covDomeShape * cap, vfrClusterWeight);
    float localTop = mix(taperedTop, 1.0, imcCoreStrength);
    float h = clamp(hRaw / max(localTop, 0.18), 0.0, 1.0);

    float sheet = smoothstep(0.15, 0.85, overcastMix);
    float shear = hNorm * hNorm * (270.0 + sheet * 440.0 + cb * 1200.0);
    vec2 along = vec2(dot(posWind, vec2(0.64, -0.43)), dot(posWind, vec2(0.63, 0.95)));
    vec2 streaks = mix(posWind, along, sheet);
    vec3 flow = vec3(streaks.x + shear, p.y, streaks.y - shear * 0.68);
    float scaleMult = max(cloudScale / 0.18, 0.05);
    float scale = mix(1.0 / 8050.0, 1.0 / 8700.0, cb) * scaleMult;
    float verticalAspect = mix(0.84 - cb * 0.23, 1.45, sheet) * mix(1.0, clamp(4000.0 / thickness, 0.5, 2.5), 0.55);
    vec3 uvw = flow * vec3(scale, scale * verticalAspect, scale);
    vec3 rotated = vec3(uvw.x * GE_CLOUD_ROT37_COS - uvw.z * GE_CLOUD_ROT37_SIN,
                        uvw.y * 0.8,
                        uvw.x * GE_CLOUD_ROT37_SIN + uvw.z * GE_CLOUD_ROT37_COS) *
                       GE_CLOUD_GOLDEN_INV +
                   vec3(0.37, 0.19, 0.61);

    vec4 secondary = textureLod(shapeNoiseTex, rotated, 0.0);
    vec4 primary = textureLod(shapeNoiseTex, uvw + (secondary.gba - 0.44) * vec3(0.15, 0.115, 0.145), 0.0);
    float convection = dot(primary - vec4(0.288, 0.442, 0.447, 0.445), vec4(0.48, 0.27, 0.2, 0.14)) +
                       (secondary.r - 0.288) * 0.29;

    float tower = (cov - 0.635) * 0.87 + convection * 1.15 + 0.045 - h * h * 0.255 -
                  smoothstep(0.72, 1.08, hRaw / max(localTop, 0.18)) * 0.66;
    float feeder = (cov - 0.505) * 0.62 + convection * 0.68 + (weather.a - 0.76) * 0.48 -
                   smoothstep(0.099, 0.32, hNorm) * 0.85 - 0.095;
    float ice = smoothstep(0.56, 0.83, hNorm);
    float cell = updraft * 0.6 + cov * 0.4;
    float anvil = cb * ice * smoothstep(0.65, 1.0, cell);
    float crest = 0.73 + weather.b * 0.21 + (wC.b - 0.52) * 0.16;
    float falloff = smoothstep(crest - 0.102, crest + 0.1, hNorm);
    float stormCrest = cell - 0.828 - hNorm * 0.16 + anvil * 0.183 + convection * 0.54 -
                       falloff * 0.63 - (1.0 - cb);
    float banks = (max(max(tower, feeder), stormCrest) - (1.0 - clearFactor) * cb * 0.77) * 1.28;
    float inversion = 0.405 + weather.b * 0.35 + wC.b * 0.16 + (cov - 0.68) * 0.26 + convection * 0.526;
    float stratus = (inversion - hRaw) * 1.76 - (1.0 - smoothstep(0.25, 0.55, cov)) * 0.32;

    float drySlot = (1.0 - weather.g) * 0.39 + (1.0 - wC.g) * 0.24;
    float scud = hRaw * 2.85 - drySlot + convection * 1.43;
    float lower = mix(hRaw * 4.0 - 0.12 + convection * 0.43, scud, sheet);
    float upper = (1.0 - hRaw) * 3.5 - 0.16;
    float field = min(min(upper, lower), mix(banks, stratus, sheet));
    float normalizedHeight = mix(max(h, hNorm), hNorm, max(sheet, anvil));
    float meanDensity = smoothstep(-0.089, 0.265, field);
    return clamp(vec4(field + 0.5, normalizedHeight, hNorm, meanDensity), 0.0, 1.0);
}

// Paraboloid curved Earth shell intersection matching toWeather curvature.
vec2 TailfinIntersectLayer(float y, float dy, float bottom, float top)
{
    float a = (1.0 - dy * dy) * GE_CLOUD_CURVATURE_FACTOR;
    float upperD = dy * dy + 4.0 * a * (top - y);
    float lowerD = dy * dy + 4.0 * a * (bottom - y);
    float upper = sqrt(max(upperD, 0.0));
    float lower = sqrt(max(lowerD, 0.0));
    bool descending = dy < 0.0;
    bool above = y > top;
    bool below = y < bottom;
    const float eps = 1e-9;

    float entryTop = ((y - top) * 2.0) / max(eps, upper - dy);
    float entryBottom = ((bottom - y) * 2.0) / max(eps, lower + dy);
    float entry = above ? entryTop : (below ? entryBottom : 3.6);
    float exitTop = descending
                        ? (upper - dy) / max(eps, a * 2.0)
                        : ((top - y) * 2.0) / max(eps, upper + dy);
    bool hitsBase = descending && y >= bottom && lowerD > 0.0;
    float exitBase = ((y - bottom) * 2.0) / max(eps, lower - dy);
    float endT = hitsBase ? exitBase : exitTop;
    bool valid = (upperD > 0.0) && (!above || descending);
    return vec2(min(entry, GE_CLOUD_MAX_DIST), valid ? min(endT, GE_CLOUD_MAX_DIST) : 0.0);
}

vec3 TailfinCloudDisplacement(vec3 p, float cloudBase, float cloudTop, vec4 flow)
{
    const vec3 kRoll = vec3(0.00113, -0.00074, 0.00079);
    const vec3 kCell = vec3(-0.00067, 0.00039, 0.00141);
    float h = clamp((p.y - cloudBase) / max(cloudTop - cloudBase, 1.0), 0.0, 1.0);
    float shear = h * h;
    float roll = sin(dot(p, kRoll));
    float cell = cos(dot(p, kCell));
    float tilt = flow.w * h * 0.46;
    float lift = flow.y * (cell * 0.54 + 0.62) + flow.w * roll;
    return vec3(flow.x * shear + tilt * roll,
                lift * 4.0 * h * (1.0 - h),
                flow.z * shear - tilt * cell);
}

vec3 TailfinAdvect(vec3 p, float cloudBase, float cloudTop, vec4 flow)
{
    return p + TailfinCloudDisplacement(p, cloudBase, cloudTop, flow);
}

vec3 TailfinCascadeUVW(vec3 p, vec2 origin, float span, float baseY, float heightY, float layers)
{
    float halfZ = 0.5 / max(layers, 1.0);
    return vec3((p.xz - origin) / span + 0.5,
                clamp((p.y - baseY) / max(heightY, 1.0), halfZ, 1.0 - halfZ));
}

vec2 TailfinCascadeDistanceFromCenter(vec3 p, vec2 center, float span)
{
    return abs((p.xz - center) / span);
}

float TailfinCascadeWeightWeather(vec2 pWeatherXZ, vec2 camWeatherXZ)
{
    vec2 d = pWeatherXZ - camWeatherXZ;
    return smoothstep(11500.0 * 11500.0, 18600.0 * 18600.0, dot(d, d));
}

float TailfinCascadeWeightRel(vec2 rayPosRelXZ, vec2 camPosRelXZ)
{
    vec2 d = rayPosRelXZ - camPosRelXZ;
    return smoothstep(11500.0 * 11500.0, 18600.0 * 18600.0, dot(d, d));
}

vec4 TailfinSampleCascade(sampler3D nearTex,
                          sampler3D farTex,
                          vec3 p,
                          float blend,
                          vec2 nearOrigin,
                          vec2 farOrigin,
                          float baseY,
                          float heightY,
                          float nearLayers,
                          float farLayers)
{
    vec4 res = vec4(0.0);
    if (blend < 1.0)
    {
        res = textureLod(nearTex,
                         TailfinCascadeUVW(p, nearOrigin, GE_CLOUD_NEAR_SPAN, baseY, heightY, nearLayers),
                         0.0);
    }
    if (blend > 0.0)
    {
        vec4 coarse = textureLod(farTex,
                                 TailfinCascadeUVW(p, farOrigin, GE_CLOUD_FAR_SPAN, baseY, heightY, farLayers),
                                 0.0);
        res = mix(res, coarse, blend);
    }
    return res;
}

float TailfinTransmission(float solar)
{
    float sq = solar * solar;
    return sq * sq * sq * 0.55 + solar * 0.34 + sqrt(max(solar, 0.0)) * 0.11;
}

float TailfinSunlight(sampler3D nearLight,
                      sampler3D farLight,
                      vec3 p,
                      vec3 lightDir,
                      vec2 camWeatherXZ,
                      float cloudBase,
                      float cloudTop,
                      vec4 cloudFlow,
                      vec2 nearOrigin,
                      vec2 farOrigin,
                      vec2 farCenter,
                      float baseY,
                      float heightY)
{
    float lift = max(0.0, cloudBase - 375.0 - p.y);
    float t = lift / max(lightDir.y, 0.038);
    vec3 entry = p + vec3(lightDir.x * t, lift, lightDir.z * t);
    float low = mix(cloudBase, cloudTop, 0.27);
    float run = max(0.0, low - entry.y) / max(lightDir.y, 0.1);
    vec3 anchor = entry + lightDir * run;
    vec3 shift = TailfinCloudDisplacement(anchor, cloudBase, cloudTop, cloudFlow);
    float below = 1.0 - smoothstep(cloudBase, low, entry.y);
    float along = shift.y * below / max(lightDir.y, 0.1);
    vec3 shadow = entry + shift - lightDir * along;
    float blend = TailfinCascadeWeightWeather(shadow.xz, camWeatherXZ);
    vec4 visibility = TailfinSampleCascade(nearLight, farLight, shadow, blend, nearOrigin, farOrigin,
                                           baseY, heightY, GE_CLOUD_NEAR_LAYERS, GE_CLOUD_FAR_LAYERS);
    vec2 edge = TailfinCascadeDistanceFromCenter(entry, farCenter, GE_CLOUD_FAR_SPAN);
    float fade = smoothstep(0.39, 0.49, max(edge.x, edge.y));
    float through = TailfinTransmission(visibility.r);
    return mix(through, 1.0, fade);
}

vec3 TailfinRotate(vec3 p)
{
    return vec3(dot(p, vec3(0.8, 0.0, -0.6)),
                dot(p, vec3(0.36, 0.8, 0.48)),
                dot(p, vec3(0.48, -0.6, 0.64)));
}

float TailfinMoisture(vec3 p,
                      float lod,
                      vec4 field,
                      sampler3D detailTex,
                      vec4 cloudEddy,
                      float overcastMix,
                      float stormDarkening,
                      float cloudDensityMult,
                      float detailNoiseScale,
                      float detailNoiseWeight)
{
    float layer = smoothstep(0.15, 0.85, overcastMix);
    float anvil = stormDarkening * 0.12 * smoothstep(0.73, 0.94, field.b);
    vec3 scale = vec3(1.0 - layer * 0.12, 1.0 + layer * 0.52 + anvil, 1.0);
    float freqMult = max(detailNoiseScale / 10.0, 0.1);
    vec3 flow = p * scale * freqMult;
    float erodeScale = clamp(detailNoiseWeight / 0.1, 0.0, 2.5);

    vec4 large = textureLod(detailTex, flow * (1.0 / GE_CLOUD_BILLOW_SPAN) + cloudEddy.xyz, 0.0);
    vec3 plume = TailfinRotate(flow) * (1.0 / GE_CLOUD_PLUME_SPAN) +
                 cloudEddy.xyz * 2.0 +
                 (large.gba - 0.5) * cloudEddy.w;
    vec4 medium = textureLod(detailTex, plume, 0.0);
    float humidity = field.r - 0.5 +
                     ((large.r - 0.5) * GE_CLOUD_BILLOW_WEIGHT) * erodeScale +
                     ((medium.r - 0.5) * GE_CLOUD_PLUME_WEIGHT * (1.0 - smoothstep(23.0, 94.0, lod))) * erodeScale;

    if (lod < 34.0 && humidity > -0.092 && humidity < 0.275)
    {
        vec4 fine = textureLod(detailTex,
                               flow.zxy * (1.0 / 269.0) + cloudEddy.zxy * 4.0 + (medium.gba - 0.5) * 0.168,
                               0.0);
        float weight = 1.0 - smoothstep(6.0, 34.0, lod);
        humidity += (fine.r - 0.5) * 0.131 * weight * erodeScale;
        if (lod < 11.0)
        {
            vec4 spray = textureLod(detailTex,
                                    TailfinRotate(flow.yzx) * (1.0 / 78.0) +
                                        cloudEddy.yzx * 7.0 +
                                        (fine.gba - 0.5) * 0.202,
                                    0.0);
            float tiny = 1.0 - smoothstep(2.0, 11.0, lod);
            humidity += (spray.r - 0.5) * 0.055 * tiny * erodeScale;
        }
    }

    float softness = smoothstep(12.0, 87.0, lod) * 0.054;
    float edge = smoothstep(-0.004 - softness, 0.172 + softness, humidity);
    float fade = smoothstep(0.0, 0.045, field.b) * (1.0 - smoothstep(0.93, 1.0, field.b));
    return edge * fade * cloudDensityMult;
}

vec3 TailfinCloudPhase(float cosTheta, float phaseForward, float phaseBack)
{
    float fwdG = clamp(phaseForward, 0.1, 0.95);
    float backG = clamp(phaseBack, 0.05, 0.9);
    float forward = min(TailfinEvalHG(cosTheta, fwdG), 4.85);
    float single = (forward * 0.38 + TailfinEvalHG(cosTheta, 0.44) * 0.36 + TailfinEvalHG(cosTheta, -backG) * 0.26) * 17.7;
    float second = mix(0.079577, TailfinEvalHG(cosTheta, 0.3), 0.61) * 5.95;
    return vec3(single, second, 0.216);
}

vec3 TailfinCloudRadiance(vec3 phase,
                          vec4 light,
                          vec4 field,
                          vec3 directSun,
                          float density,
                          vec3 lightDir,
                          float stormDarkening,
                          float skyCover,
                          vec3 cloudTopAmbient,
                          vec3 cloudBaseAmbient,
                          vec3 groundBounceColor)
{
    float tower = stormDarkening * (smoothstep(0.15, 0.83, field.b) * -0.55 + 0.63);
    float height = smoothstep(0.02, 0.92, field.g);
    float skyView = light.b * 0.91 + 0.09;
    float core = smoothstep(0.001, 0.014, density);
    float above = height * 0.47 + skyView * 0.53;
    float sunEnergy = phase.r * light.r * (core * 0.3 + 0.91) +
                      phase.g * light.g * (above * 0.48 + 0.52) +
                      phase.b * sqrt(max(light.g, 0.0)) * above * 0.72;
    float lowLight = 1.0 - smoothstep(-0.035, 0.18, lightDir.y);
    vec3 tint = mix(vec3(0.53, 0.29, 0.13), vec3(1.35, 1.24, 0.96), field.b);
    vec3 scatter = directSun * sunEnergy * (skyView * 0.27 + 0.73) * (1.0 - tower) * mix(vec3(1.0), tint, lowLight);
    vec3 sky = mix(cloudBaseAmbient, cloudTopAmbient, height);
    float coolBase = smoothstep(0.02, 0.32, field.b);
    float diffuse = skyCover * (coolBase * 0.19 + 0.024) * (1.0 - skyView * 0.28);
    vec3 ambient = sky * (skyView * 0.41 + 0.087 + diffuse) * (1.0 - tower);
    vec3 ground = groundBounceColor * (1.0 - field.g) * (light.a * 0.74 + 0.26) *
                  (1.0 - stormDarkening * 0.7) * 0.25;
    return scatter + ambient + ground;
}

vec3 TailfinCloudIndirect(sampler3D nearDiffuse,
                          sampler3D farDiffuse,
                          vec3 pWeather,
                          vec2 camWeatherXZ,
                          vec2 nearOrigin,
                          vec2 farOrigin,
                          float baseY,
                          float heightY,
                          vec3 directSun,
                          vec3 cloudTopAmbient,
                          vec3 groundBounceColor,
                          float stormDarkening)
{
    float blend = TailfinCascadeWeightWeather(pWeather.xz, camWeatherXZ);
    vec4 cache = TailfinSampleCascade(nearDiffuse, farDiffuse, pWeather, blend, nearOrigin, farOrigin,
                                      baseY, heightY, GE_CLOUD_NEAR_DIFFUSE_LAYERS, GE_CLOUD_FAR_DIFFUSE_LAYERS);
    vec3 sky = cloudTopAmbient * cache.b * 0.082;
    vec3 ground = groundBounceColor * cache.a * 0.137;
    vec3 bounced = directSun * (cache.r * 0.26 + cache.g * 0.39);
    return (bounced + sky + ground) * (1.0 - stormDarkening * 0.56);
}

vec3 TailfinEvalSkyRadianceNoDisc(vec3 rayDir,
                                  float camWorldY,
                                  float earthHorizonDip,
                                  vec3 sunDir,
                                  vec3 sunColor,
                                  float sunVisibility,
                                  float skyCover,
                                  vec3 zenithColor,
                                  vec3 midSkyColor,
                                  vec3 horizonColor,
                                  vec3 horizonWarmColor,
                                  vec3 cloudBaseAmbient)
{
    vec3 dir = normalize(rayDir);
    float limbElev = dir.y + earthHorizonDip;
    float posUp = max(limbElev, 0.0);

    float highAltLimb = smoothstep(3000.0, 12000.0, camWorldY);
    float falloff = highAltLimb * 9.8 + 9.2;
    float horizToMid = 1.0 - exp(-posUp * falloff);
    float midToZenith = pow(clamp(posUp, 0.0, 1.0), 0.53);

    float cosSun = dot(dir, sunDir);
    float sunAlign = clamp(cosSun * 0.5 + 0.5, 0.0, 1.0);
    float warmBand = pow(sunAlign, 3.8) * (1.0 - smoothstep(0.0, 0.23, posUp)) * (1.0 - skyCover * 0.84);
    float limbBand = (1.0 - smoothstep(0.0, 0.062, posUp)) * smoothstep(-0.07, 0.0, limbElev) * highAltLimb *
                     (1.0 - skyCover * 0.72);
    float lowSunMask = 1.0 - smoothstep(0.12, 0.46, sunDir.y);
    float antiSolar = pow(clamp(-cosSun * 0.5 + 0.5, 0.0, 1.0), 2.4) *
                      (1.0 - smoothstep(0.0, 0.24, posUp)) * lowSunMask * (1.0 - skyCover);

    float dayGlow = smoothstep(-0.145, 0.05, sunDir.y);
    vec3 horizonCol = mix(horizonColor, horizonWarmColor, warmBand) +
                      vec3(0.18, 0.38, 0.48) * (limbBand * 0.14 * dayGlow) +
                      vec3(0.12, 0.05, 0.14) * (antiSolar * 0.35 * dayGlow);

    vec3 skyBase = mix(horizonCol, midSkyColor, horizToMid);
    skyBase = mix(skyBase, zenithColor, midToZenith);

    float belowFade = smoothstep(0.0, 0.16, -limbElev);
    vec3 nadirTint = horizonColor * 0.5 + cloudBaseAmbient * 0.34;
    skyBase = mix(skyBase, nadirTint, belowFade);

    float cosPos = max(cosSun, 0.0);
    float mieBroad = pow(cosPos, 12.0) * 0.13;
    float mieTight = pow(cosPos, 145.0) * 0.72 + pow(cosPos, 1700.0) * 1.1;
    float horizonBoost = mix(1.34, 0.72, smoothstep(0.05, 0.48, posUp));
    vec3 mieHalo = sunColor * (mieBroad + mieTight) * horizonBoost * sunVisibility *
                   smoothstep(-0.06, 0.02, limbElev);
    return skyBase + mieHalo;
}

vec4 TailfinSampleFieldAndLight(sampler3D nearField,
                                sampler3D farField,
                                vec3 p,
                                float blend,
                                vec2 nearOrigin,
                                vec2 farOrigin,
                                float baseY,
                                float heightY)
{
    return TailfinSampleCascade(nearField, farField, p, blend, nearOrigin, farOrigin, baseY, heightY,
                                GE_CLOUD_NEAR_LAYERS, GE_CLOUD_FAR_LAYERS);
}

#endif
