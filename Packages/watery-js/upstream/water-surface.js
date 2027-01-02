/**
 * Real-time procedural water surface renderer for Three.js & FeldenEngine.
 *
 * Features:
 * - 4-wave Gerstner + FBM surface displacement & analytical normal perturbation
 * - Wind-driven waves (uWindSpeed, uWindDir) + river/stream current (uFlowDir, uFlowSpeed)
 * - Schlick Fresnel (F0 = 0.02) sky/sun reflection + GGX-like sun specular glints
 * - Analytic Snell's law refraction + projected underwater caustics & floor tint
 * - Depth-aware shoreline clipping & soft foam/alpha fade
 * - Underwater Total Internal Reflection (Snell's Window) via DoubleSide & !gl_FrontFacing
 * - Shallow-to-deep absorption + dual-layer animated caustics + crest/shoreline foam
 * - Rain ripple rings (uRainIntensity) + sub-zero ice/frost surface blend (uTemperatureC < 0)
 * - Zero-allocation per-frame uniform updates via syncSignals(signals, dt)
 */

import { getWaterPreset } from './presets.js'
import { IMPACT_RIPPLE_GLSL, MAX_IMPACTS } from './impacts.js'

export const WATER_VERTEX_GLSL = /* glsl */ `
precision highp float;

uniform float uTime;
uniform float uWindSpeed;
uniform vec2 uWindDir;
uniform vec2 uFlowDir;
uniform float uFlowSpeed;
uniform float uTemperatureC;

#ifdef WATER_COURSE
attribute vec4 course; // metres along, metres across, downstream direction in XZ
varying vec4 vCourse;
#endif
#ifdef WATER_SHORE
attribute float shore; // 0 at the bank, 1 in open water
#endif

varying vec3 vWorldPos;
varying vec3 vNormal;
varying vec2 vUv;
varying float vCrest;
varying float vDepthHint;

float hash21(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

float valueNoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  float a = hash21(i);
  float b = hash21(i + vec2(1.0, 0.0));
  float c = hash21(i + vec2(0.0, 1.0));
  float d = hash21(i + vec2(1.0, 1.0));
  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p) {
  float value = 0.0;
  float amp = 0.5;
  for (int i = 0; i < 3; i++) {
    value += amp * valueNoise(p);
    p = p * 2.03 + vec2(17.1, 31.7);
    amp *= 0.5;
  }
  return value;
}

vec3 gerstnerWave(
  vec2 pos,
  vec2 dir,
  float steepness,
  float wavelength,
  float speed,
  float time,
  inout vec3 tangent,
  inout vec3 binormal
) {
  float k = 6.28318530718 / max(wavelength, 0.001);
  float c = sqrt(9.81 / k) * speed;
  vec2 d = normalize(dir);
  float f = k * (dot(d, pos) - c * time);
  float a = steepness / k;

  float cosF = cos(f);
  float sinF = sin(f);

  tangent += vec3(
    -d.x * d.x * (steepness * sinF),
    d.x * (steepness * cosF),
    -d.x * d.y * (steepness * sinF)
  );
  binormal += vec3(
    -d.x * d.y * (steepness * sinF),
    d.y * (steepness * cosF),
    -d.y * d.y * (steepness * sinF)
  );

  return vec3(
    d.x * (a * cosF),
    a * sinF,
    d.y * (a * cosF)
  );
}

void main() {
  vUv = uv;
  vec4 worldBase = modelMatrix * vec4(position, 1.0);
  vec2 xz = worldBase.xz;

  // Dampen wave motion as water freezes below 0 C
  float iceFactor = smoothstep(0.0, 4.0, -uTemperatureC);
  float liquidFactor = 1.0 - iceFactor * 0.92;

  float windAmp = clamp(0.15 + uWindSpeed * 0.08, 0.12, 1.4) * liquidFactor;
  vec2 wDir = length(uWindDir) > 0.0001 ? normalize(uWindDir) : vec2(1.0, 0.0);
  vec2 wPerp = vec2(-wDir.y, wDir.x);

  vec2 flowOffset = uFlowDir * (uFlowSpeed * uTime);
  vec2 sampleXZ = xz - flowOffset;
#ifdef WATER_COURSE
  // Ripples travel along the bed and turn with it.
  vCourse = course;
  sampleXZ = course.xy - vec2(uFlowSpeed * uTime, 0.0);
#endif

  vec3 tangent = vec3(1.0, 0.0, 0.0);
  vec3 binormal = vec3(0.0, 0.0, 1.0);
  vec3 disp = vec3(0.0);

  // 4-wave Gerstner stack
  disp += gerstnerWave(sampleXZ, wDir, 0.16 * windAmp, 14.0, 1.00, uTime, tangent, binormal);
  disp += gerstnerWave(sampleXZ, normalize(wDir * 0.85 + wPerp * 0.52), 0.12 * windAmp, 8.5, 1.15, uTime, tangent, binormal);
  disp += gerstnerWave(sampleXZ, normalize(wDir * 0.72 - wPerp * 0.69), 0.09 * windAmp, 4.8, 1.30, uTime, tangent, binormal);
  disp += gerstnerWave(sampleXZ, normalize(-wDir * 0.35 + wPerp * 0.93), 0.06 * windAmp, 2.6, 1.45, uTime, tangent, binormal);

  // FBM micro-displacement
  float fbmH = (fbm(sampleXZ * 0.35 + wDir * uTime * 0.35) - 0.5) * 0.12 * windAmp;
  disp.y += fbmH;

#ifdef WATER_COURSE
  // A narrow bed has no room for swell, and the banks must stay closed.
  disp = vec3(0.0, disp.y * 0.12, 0.0);
  vec3 lift = normalize(mix(vec3(0.0, 1.0, 0.0), cross(binormal, tangent), 0.35));
  vNormal = normalize(vec3(course.z * lift.x - course.w * lift.z, lift.y, course.w * lift.x + course.z * lift.z));
#else
  vNormal = normalize(cross(binormal, tangent));
#endif
  vec3 displacedWorld = worldBase.xyz + disp;
  vWorldPos = displacedWorld;
  vCrest = clamp(disp.y * 1.8 + fbmH * 2.5, 0.0, 1.0);

  // Edge distance hint for shoreline foam / shallow absorption
  vec2 edgeDist = min(uv, 1.0 - uv);
  vDepthHint = clamp(min(edgeDist.x, edgeDist.y) * 6.0, 0.0, 1.0);
#ifdef WATER_SHORE
  vDepthHint = shore;
#endif

  gl_Position = projectionMatrix * viewMatrix * vec4(displacedWorld, 1.0);
}
`

export const WATER_FRAGMENT_GLSL = /* glsl */ `
precision highp float;

uniform float uTime;
uniform float uWindSpeed;
uniform vec2 uWindDir;
uniform vec2 uFlowDir;
uniform float uFlowSpeed;
uniform float uRainIntensity;
uniform float uTemperatureC;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uSkyColor;
uniform vec3 uShallowColor;
uniform vec3 uDeepColor;
uniform float uClarity;
uniform float uCausticsStrength;
uniform float uFoamStrength;
uniform float uWaterDepth;
uniform float uShoreFade;
uniform float uIOR;
uniform float uShaftStrength;
uniform float uRipple;

varying vec3 vWorldPos;
varying vec3 vNormal;
varying vec2 vUv;
varying float vCrest;
varying float vDepthHint;
#ifdef WATER_COURSE
varying vec4 vCourse;
#endif

float hash21(vec2 p) {
  p = fract(p * vec2(127.1, 311.7));
  p += dot(p, p + 34.23);
  return fract(p.x * p.y);
}

float valueNoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(
    mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
    mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x),
    u.y
  );
}

float fbm(vec2 p) {
  float v = 0.0;
  float a = 0.5;
  for (int i = 0; i < 4; i++) {
    v += a * valueNoise(p);
    p = p * 2.04 + vec2(13.7, 29.3);
    a *= 0.5;
  }
  return v;
}

// Dual-layer animated caustics pattern
float causticsPattern(vec2 p, float t) {
  vec2 p1 = p * 0.85 + vec2(t * 0.22, -t * 0.17);
  vec2 p2 = p * 1.15 + vec2(-t * 0.19, t * 0.25);
  float n1 = abs(valueNoise(p1) - 0.5) * 2.0;
  float n2 = abs(valueNoise(p2) - 0.5) * 2.0;
  float c = pow(clamp(1.0 - min(n1, n2), 0.0, 1.0), 4.0);
  return c;
}

// Raindrop concentric ripple normal perturbation
vec2 rainRippleOffset(vec2 xz, float t, float intensity) {
  if (intensity <= 0.001) return vec2(0.0);
  vec2 grid = xz * 1.8;
  vec2 cell = floor(grid);
  vec2 local = fract(grid) - 0.5;
  float seed = hash21(cell);
  float phase = fract(t * (1.2 + seed * 0.8) + seed);
  float radius = phase * 0.48;
  float dist = length(local);
  float ring = sin((dist - radius) * 42.0) * exp(-abs(dist - radius) * 18.0) * (1.0 - phase);
  vec2 dir = dist > 0.0001 ? local / dist : vec2(0.0);
  return dir * ring * intensity * 0.35;
}

${IMPACT_RIPPLE_GLSL}
void main() {
  vec2 flowOffset = uFlowDir * (uFlowSpeed * uTime);
  vec2 sampleXZ = vWorldPos.xz - flowOffset;
#ifdef WATER_COURSE
  // The middle of the bed runs faster than the banks. Two staggered clocks
  // hide the reset before the shear can pull the pattern apart.
  float shear = uFlowSpeed * (0.45 + 0.75 * vDepthHint);
  float clock = uTime * 0.25;
  vec2 cycle = fract(vec2(clock, clock + 0.5));
  vec2 streamA = vCourse.xy - vec2(shear * cycle.x * 4.0, 0.0);
  vec2 streamB = vCourse.xy - vec2(shear * cycle.y * 4.0, 0.0) + 17.3;
  float streamMix = abs(cycle.x * 2.0 - 1.0);
  sampleXZ = vCourse.xy;
#endif

  float iceFactor = smoothstep(0.0, 4.0, -uTemperatureC);
  float liquidFactor = 1.0 - iceFactor;

  // Analytical + FBM micro-normal perturbation
  vec2 wDir = length(uWindDir) > 0.0001 ? normalize(uWindDir) : vec2(1.0, 0.0);
  float nEps = 0.08;
  float n0 = fbm(sampleXZ * 0.9 + wDir * uTime * 0.6);
  float nx = fbm((sampleXZ + vec2(nEps, 0.0)) * 0.9 + wDir * uTime * 0.6);
  float nz = fbm((sampleXZ + vec2(0.0, nEps)) * 0.9 + wDir * uTime * 0.6);
  vec2 microGrad = vec2(nx - n0, nz - n0) / nEps;
#ifdef WATER_COURSE
  // Long riffles along the bed, finer ones across it.
  vec2 grain = vec2(0.8, 2.1);
  vec2 qA = streamA * grain, qB = streamB * grain;
  vec2 gradA = vec2(fbm(qA + vec2(nEps, 0.0)), fbm(qA + vec2(0.0, nEps))) - fbm(qA);
  vec2 gradB = vec2(fbm(qB + vec2(nEps, 0.0)), fbm(qB + vec2(0.0, nEps))) - fbm(qB);
  vec2 riffle = mix(gradA, gradB, streamMix) / nEps;
  microGrad = vec2(vCourse.z * riffle.x - vCourse.w * riffle.y, vCourse.w * riffle.x + vCourse.z * riffle.y);
#endif
  vec2 rainGrad = rainRippleOffset(vWorldPos.xz, uTime, uRainIntensity * liquidFactor);
  vec3 impactData = sampleImpactRipples(vWorldPos.xz, uTime) * liquidFactor;

  float detailScale = clamp(0.18 + uWindSpeed * 0.04, 0.15, 0.55) * liquidFactor * uRipple;
  vec3 N = normalize(vNormal + vec3(-(microGrad.x * detailScale + rainGrad.x + impactData.x), 0.0, -(microGrad.y * detailScale + rainGrad.y + impactData.y)));

  vec3 V = normalize(cameraPosition - vWorldPos);
  vec3 L = normalize(uSunDir);
  vec3 H = normalize(V + L);

  // Depth-aware shoreline clipping factor
  float depth = max(0.0, vDepthHint * uWaterDepth);
  float shoreClip = smoothstep(0.0, max(uShoreFade, 0.001), depth);

  // Underwater Total Internal Reflection (Snell's Window) when viewed from below
  if (!gl_FrontFacing) {
    vec3 Nunder = -N;
    vec3 refrUnder = refract(-V, Nunder, uIOR);
    float underNdotV = max(dot(Nunder, V), 0.0);
    float underFresnel = 0.02 + 0.98 * pow(1.0 - underNdotV, 5.0);
    vec3 tirColor = mix(uDeepColor * 0.45, uShallowColor * 0.38, clamp(Nunder.y * 0.5 + 0.5, 0.0, 1.0));

    vec3 underColor;
    float underAlpha;
    if (length(refrUnder) == 0.0) {
      // Beyond critical angle (~48.6 deg for IOR 1.333): Total Internal Reflection
      underColor = tirColor;
      underAlpha = 0.96;
    } else {
      // Inside Snell's Window: clear sky & sun transmission cone
      vec3 windowSky = mix(uSkyColor * 0.72, uSkyColor * 1.12, clamp(refrUnder.y, 0.0, 1.0));
      float sunCone = pow(max(dot(refrUnder, L), 0.0), 48.0);
      windowSky += uSunColor * sunCone * 1.35;
      underColor = mix(windowSky, tirColor, clamp(underFresnel * 0.85, 0.0, 0.92));
      underAlpha = mix(0.78, 0.94, underFresnel);
    }

    // Volumetric underwater sun-aligned light shafts
    float shaftAlign = pow(max(dot(-V, L), 0.0), 5.0);
    vec2 shaftUV = sampleXZ - L.xz * (depth * 0.35);
    float shaftRays = causticsPattern(shaftUV * 0.65, uTime * 0.75);
    float shaftMask = (0.35 + 0.65 * shaftAlign) * shaftRays * uShaftStrength * uClarity * liquidFactor;
    underColor += uSunColor * shaftMask * 0.65;

    gl_FragColor = vec4(underColor, underAlpha * shoreClip);
    return;
  }

  // Schlick Fresnel (F0 = 0.02 for water)
  float NdotV = max(dot(N, V), 0.0);
  float fresnel = 0.02 + 0.98 * pow(1.0 - NdotV, 5.0);

  // GGX-like sun specular glints
  float roughness = mix(clamp(0.06 + uWindSpeed * 0.015, 0.05, 0.35), 0.48, iceFactor);
  float a = roughness * roughness;
  float a2 = a * a;
  float NdotH = max(dot(N, H), 0.0);
  float denom = (NdotH * NdotH * (a2 - 1.0) + 1.0);
  float D = a2 / max(3.14159265 * denom * denom, 0.0001);
  float NdotL = max(dot(N, L), 0.0);
  vec3 specular = uSunColor * (D * 0.18 * NdotL * mix(1.0, 0.35, iceFactor));

  // Analytic Refraction: project refracted underwater floor UV
  vec3 refr = refract(-V, N, 1.0 / uIOR);
  vec2 refractedXZ = vWorldPos.xz + refr.xz * (depth / max(0.15, abs(refr.y)));
  vec2 refractedSampleXZ = refractedXZ - flowOffset;
#ifdef WATER_COURSE
  refractedSampleXZ = refractedXZ; // the bed stays where it is
#endif

  // Shallow-to-deep absorption + refracted underwater floor tint
  float depthFactor = clamp(vDepthHint * (1.2 - uClarity * 0.4), 0.0, 1.0);
  float floorNoise = fbm(refractedSampleXZ * 0.65);
  vec3 floorTint = mix(uShallowColor * 0.82, uShallowColor * 1.15, floorNoise);
  vec3 waterBody = mix(floorTint, uDeepColor, depthFactor);

  // Dual-layer animated refracted caustics (strongest in clear, shallow, liquid water)
  float caustics = causticsPattern(refractedSampleXZ, uTime) * uCausticsStrength * (1.0 - depthFactor * 0.65) * uClarity * liquidFactor;
  waterBody += uSunColor * caustics * 0.45;

  // Sky reflection blended via Fresnel
  vec3 skyReflect = mix(uSkyColor * 0.65, uSkyColor, clamp(N.y * 0.5 + 0.5, 0.0, 1.0));
  vec3 color = mix(waterBody, skyReflect, clamp(fresnel * 0.85, 0.0, 0.92));
  color += specular;

  // Shoreline & wave crest foam (depth-aware shoreline fade)
  float foamNoise = fbm(sampleXZ * 1.6 - wDir * uTime * 0.4);
#ifdef WATER_COURSE
  foamNoise = mix(fbm(streamA * 1.6), fbm(streamB * 1.6), streamMix);
#endif
  float shoreFoam = (1.0 - smoothstep(0.0, 0.22, vDepthHint)) * smoothstep(0.35, 0.72, foamNoise) * shoreClip;
  float crestFoam = smoothstep(0.55, 0.92, vCrest + foamNoise * 0.35) * clamp(uWindSpeed * 0.12, 0.0, 1.0);
  float foamMask = clamp((shoreFoam + crestFoam + impactData.z) * uFoamStrength * liquidFactor, 0.0, 1.0);
  color = mix(color, vec3(0.92, 0.96, 0.99), foamMask);

  // Ice/frost surface blend when uTemperatureC < 0
  if (iceFactor > 0.001) {
    float frostNoise = fbm(vWorldPos.xz * 0.55);
    vec3 iceColor = mix(vec3(0.74, 0.86, 0.94), vec3(0.91, 0.96, 0.99), frostNoise);
    color = mix(color, iceColor, iceFactor * 0.85);
  }

  float baseAlpha = mix(clamp(0.72 + depthFactor * 0.24 + fresnel * 0.2 + foamMask * 0.25, 0.65, 0.98), 0.96, iceFactor);
  float alpha = baseAlpha * shoreClip;
  gl_FragColor = vec4(color, alpha);
}
`

function readSignal(signals, key) {
  if (!signals) return undefined
  return typeof signals.get === 'function' ? signals.get(key) : signals[key]
}

// A horizontal direction: a Vector3 carries it in x and z, a Vector2 in x and y.
function secondAxis(value) {
  return Number.isFinite(value.z) ? value.z : value.y
}

function readDirection(value, defaults) {
  const out = defaults.slice()
  if (!value) return out
  const x = Array.isArray(value) ? value[0] : value.x
  const y = Array.isArray(value) ? value[1] : (out.length === 3 ? value.y : secondAxis(value))
  if (Number.isFinite(x)) out[0] = x
  if (Number.isFinite(y)) out[1] = y
  if (out.length === 3) {
    const z = Array.isArray(value) ? value[2] : value.z
    if (Number.isFinite(z)) out[2] = z
  }
  return out
}

function makeVec2(THREE, x, y) {
  return THREE && typeof THREE.Vector2 === 'function' ? new THREE.Vector2(x, y) : { x, y }
}

function makeVec3(THREE, x, y, z) {
  return THREE && typeof THREE.Vector3 === 'function' ? new THREE.Vector3(x, y, z) : { x, y, z }
}

function makeColor(THREE, hex) {
  if (THREE && typeof THREE.Color === 'function') {
    return new THREE.Color(hex)
  }
  const n = typeof hex === 'number' ? hex : 0xffffff
  return {
    r: ((n >> 16) & 255) / 255,
    g: ((n >> 8) & 255) / 255,
    b: (n & 255) / 255,
  }
}

/**
 * Create the uniform dictionary for the water ShaderMaterial.
 * Works both with Three.js (passing `THREE` as second arg) and headless in Node.
 *
 * @param {object} [options]
 * @param {object|null} [THREE=null]
 */
export function createWaterUniforms(options = {}, THREE = null) {
  const merged = typeof options.preset === 'string'
    ? { ...getWaterPreset(options.preset), ...options }
    : options

  const windDir = readDirection(merged.windDir, [1, 0])
  const flowDir = readDirection(merged.flowDir, [0, 0])
  const sunDir = readDirection(merged.sunDir, [0.45, 0.78, 0.42])

  return {
    uTime: { value: merged.time ?? 0 },
    uRipple: { value: merged.ripple ?? 1 },
    uWindSpeed: { value: merged.windSpeed ?? 2.0 },
    uWindDir: { value: makeVec2(THREE, windDir[0], windDir[1]) },
    uFlowDir: { value: makeVec2(THREE, flowDir[0], flowDir[1]) },
    uFlowSpeed: { value: merged.flowSpeed ?? 0.0 },
    uRainIntensity: { value: merged.rainIntensity ?? 0.0 },
    uTemperatureC: { value: merged.temperatureC ?? 15.0 },
    uSunDir: { value: makeVec3(THREE, sunDir[0], sunDir[1], sunDir[2]) },
    uSunColor: { value: makeColor(THREE, merged.sunColor ?? 0xfff4d6) },
    uSkyColor: { value: makeColor(THREE, merged.skyColor ?? 0x7cb8e8) },
    uShallowColor: { value: makeColor(THREE, merged.shallowColor ?? 0x2aa8a8) },
    uDeepColor: { value: makeColor(THREE, merged.deepColor ?? 0x0a3b5c) },
    uClarity: { value: merged.clarity ?? 0.75 },
    uCausticsStrength: { value: merged.causticsStrength ?? 0.65 },
    uFoamStrength: { value: merged.foamStrength ?? 0.7 },
    uWaterDepth: { value: merged.waterDepth ?? 2.5 },
    uShoreFade: { value: merged.shoreFade ?? 0.35 },
    uIOR: { value: merged.ior ?? 1.333 },
    uShaftStrength: { value: merged.shaftStrength ?? 0.45 },
    uImpacts: { value: merged.impacts instanceof Float32Array ? merged.impacts : new Float32Array(MAX_IMPACTS * 4) },
  }
}

/**
 * Update water uniforms (and optional mesh Y level) from FeldenEngine WorldSignals
 * with zero per-frame allocations.
 *
 * @param {object} uniforms
 * @param {object|Map|null} signals
 * @param {number} [dt=0]
 * @param {object|null} [mesh=null]
 */
export function syncWaterUniforms(uniforms, signals, dt = 0, mesh = null) {
  const safeDt = Number.isFinite(dt) && dt > 0 ? dt : 0
  uniforms.uTime.value += safeDt

  if (!signals) return

  const windSpeed = readSignal(signals, 'windSpeed')
  if (Number.isFinite(windSpeed)) {
    uniforms.uWindSpeed.value = Math.max(0, windSpeed)
  }

  const windDir = readSignal(signals, 'windDir')
  if (windDir) {
    const wx = Array.isArray(windDir) ? windDir[0] : windDir.x
    const wy = Array.isArray(windDir) ? windDir[1] : secondAxis(windDir)
    if (Number.isFinite(wx) && Number.isFinite(wy)) {
      uniforms.uWindDir.value.x = wx
      uniforms.uWindDir.value.y = wy
    }
  } else {
    const windAngle = readSignal(signals, 'windDirection')
    if (Number.isFinite(windAngle)) {
      uniforms.uWindDir.value.x = Math.cos(windAngle)
      uniforms.uWindDir.value.y = Math.sin(windAngle)
    }
  }

  const flowDir = readSignal(signals, 'flowDir')
  if (flowDir) {
    const fx = Array.isArray(flowDir) ? flowDir[0] : flowDir.x
    const fy = Array.isArray(flowDir) ? flowDir[1] : secondAxis(flowDir)
    if (Number.isFinite(fx) && Number.isFinite(fy)) {
      uniforms.uFlowDir.value.x = fx
      uniforms.uFlowDir.value.y = fy
    }
  }

  const flowSpeed = readSignal(signals, 'flowSpeed')
  if (Number.isFinite(flowSpeed)) {
    uniforms.uFlowSpeed.value = Math.max(0, flowSpeed)
  }

  const rainIntensity = readSignal(signals, 'rainIntensity')
  if (Number.isFinite(rainIntensity)) {
    uniforms.uRainIntensity.value = Math.max(0, rainIntensity)
  }

  const temperatureC = readSignal(signals, 'temperatureC')
  if (Number.isFinite(temperatureC)) {
    uniforms.uTemperatureC.value = temperatureC
  }

  const sunDir = readSignal(signals, 'sunDir')
  if (sunDir) {
    const sx = Array.isArray(sunDir) ? sunDir[0] : sunDir.x
    const sy = Array.isArray(sunDir) ? sunDir[1] : sunDir.y
    const sz = Array.isArray(sunDir) ? sunDir[2] : sunDir.z
    if (Number.isFinite(sx) && Number.isFinite(sy) && Number.isFinite(sz)) {
      uniforms.uSunDir.value.x = sx
      uniforms.uSunDir.value.y = sy
      uniforms.uSunDir.value.z = sz
    }
  }

  const waterLevel = readSignal(signals, 'waterLevel')
  if (mesh && mesh.position && Number.isFinite(waterLevel)) {
    mesh.position.y = waterLevel
  }
}

/**
 * Water that follows a bed: a ribbon along `path`, ordered downstream.
 * The level of each point is its `y`. Bends are rounded, ripples follow them.
 *
 * @param {object} THREE
 * @param {{x:number,y:number,z:number,width?:number}[]} path
 * @param {object} [options]
 * @param {number} [options.width=3] - Metres, unless a point has its own
 * @param {number} [options.step=2] - Metres between two cross sections
 * @param {number} [options.across=6] - Quads from bank to bank
 */
export function createCourseGeometry(THREE, path, { width = 3, step = 2, across = 6 } = {}) {
  if (!Array.isArray(path) || path.length < 2) throw new TypeError('A water course needs at least two points')
  for (const p of path) if (![p.x, p.y, p.z, p.width ?? width].every(Number.isFinite) || !((p.width ?? width) > 0)) throw new TypeError('Invalid point in the water course')
  for (let i = 1; i < path.length; i++) if (Math.hypot(path[i].x - path[i - 1].x, path[i].z - path[i - 1].z) < 1e-6) throw new RangeError('Repeated point in the water course')
  if (!(Number.isFinite(step) && step > 0) || !Number.isInteger(across) || across < 2) throw new RangeError('Invalid resolution of the water course')
  const rows = []
  // Centripetal spline: uneven spacing of the points makes no loops.
  const gap = (a, b) => Math.max(1e-4, Math.hypot(b.x - a.x, b.z - a.z) ** 0.5)
  const blend = (a, b, u, v, t) => ((v - t) * a + (t - u) * b) / (v - u)
  for (let i = 0; i + 1 < path.length; i++) {
    const b = path[i], c = path[i + 1]
    const a = path[i - 1] ?? { x: 2 * b.x - c.x, z: 2 * b.z - c.z }, d = path[i + 2] ?? { x: 2 * c.x - b.x, z: 2 * c.z - b.z }
    const t1 = gap(a, b), t2 = t1 + gap(b, c), t3 = t2 + gap(c, d), n = Math.max(1, Math.ceil(Math.hypot(c.x - b.x, c.z - b.z) / step))
    for (let k = 0; k < n + (i + 2 === path.length ? 1 : 0); k++) {
      const s = k / n, t = t1 + (t2 - t1) * s
      const on = q => {
        const A = blend(a[q], b[q], 0, t1, t), B = blend(b[q], c[q], t1, t2, t), C = blend(c[q], d[q], t2, t3, t)
        return blend(blend(A, B, 0, t2, t), blend(B, C, t1, t3, t), t1, t2, t)
      }
      rows.push({ x: on('x'), y: b.y + (c.y - b.y) * s, z: on('z'), w: (b.width ?? width) * (1 - s) + (c.width ?? width) * s })
    }
  }
  const position = [], normal = [], uv = [], course = [], shore = [], index = []
  let along = 0
  rows.forEach((p, i) => {
    const q = rows[Math.max(0, i - 1)], r = rows[Math.min(rows.length - 1, i + 1)], l = Math.hypot(r.x - q.x, r.z - q.z) || 1
    const tx = (r.x - q.x) / l, tz = (r.z - q.z) / l
    if (i) along += Math.hypot(p.x - q.x, p.z - q.z)
    for (let k = 0; k <= across; k++) {
      const v = k / across, side = (v - 0.5) * p.w
      position.push(p.x - tz * side, p.y, p.z + tx * side)
      normal.push(0, 1, 0)
      uv.push(along, v)
      course.push(along, side, tx, tz)
      shore.push(1 - Math.abs(2 * v - 1) ** 2)
      if (i && k) {
        const e = i * (across + 1) + k
        index.push(e - across - 2, e - across - 1, e - 1, e - across - 1, e, e - 1)
      }
    }
  })
  const geometry = new THREE.BufferGeometry()
  for (const [name, data, size] of [['position', position, 3], ['normal', normal, 3], ['uv', uv, 2], ['course', course, 4], ['shore', shore, 1]]) geometry.setAttribute(name, new THREE.Float32BufferAttribute(data, size))
  geometry.setIndex(index)
  return geometry
}

/**
 * Still water inside an outline that its centre can see all of. Flat at Y = 0.
 *
 * @param {object} THREE
 * @param {{x:number,z:number}[]} outline
 * @param {object} [options]
 * @param {number} [options.shelf=3] - Metres from the bank to open water
 * @param {number} [options.rings=10]
 */
export function createPondGeometry(THREE, outline, { shelf = 3, rings = 10 } = {}) {
  if (!Array.isArray(outline) || outline.length < 3 || !outline.every(p => Number.isFinite(p.x) && Number.isFinite(p.z))) throw new TypeError('A pond needs an outline of at least three points')
  if (!(Number.isFinite(shelf) && shelf > 0) || !Number.isInteger(rings) || rings < 2) throw new RangeError('Invalid shelf or rings')
  const n = outline.length, cx = outline.reduce((s, p) => s + p.x, 0) / n, cz = outline.reduce((s, p) => s + p.z, 0) / n
  const turn = outline.reduce((s, p, i) => { const q = outline[(i + 1) % n]; return s + p.x * q.z - q.x * p.z }, 0) > 0
  const position = [cx, 0, cz], normal = [0, 1, 0], uv = [cx, cz], shore = [1], index = []
  for (let r = 1; r <= rings; r++) {
    const k = 1 - (1 - r / rings) ** 1.6
    outline.forEach((p, i) => {
      const x = cx + (p.x - cx) * k, z = cz + (p.z - cz) * k
      let d = Infinity
      for (let j = 0; j < n; j++) {
        const a = outline[j], b = outline[(j + 1) % n], vx = b.x - a.x, vz = b.z - a.z
        const t = Math.max(0, Math.min(1, ((x - a.x) * vx + (z - a.z) * vz) / (vx * vx + vz * vz || 1)))
        d = Math.min(d, Math.hypot(x - a.x - vx * t, z - a.z - vz * t))
      }
      position.push(x, 0, z)
      normal.push(0, 1, 0)
      uv.push(x, z)
      shore.push(Math.min(1, d / shelf))
      const j = (i + 1) % n, o = 1 + (r - 1) * n, q = o - n
      const add = (a, b, c) => turn ? index.push(a, c, b) : index.push(a, b, c)
      if (r === 1) add(0, o + i, o + j)
      else { add(q + i, o + i, o + j); add(q + i, o + j, q + j) }
    })
  }
  const geometry = new THREE.BufferGeometry()
  for (const [name, data, size] of [['position', position, 3], ['normal', normal, 3], ['uv', uv, 2], ['shore', shore, 1]]) geometry.setAttribute(name, new THREE.Float32BufferAttribute(data, size))
  geometry.setIndex(index)
  return geometry
}

/** The scene's fog, tone mapping and output colour space, as for any built-in material. */
function matchScene(vertex, fragment) {
  const output = '#include <tonemapping_fragment>\n  #include <colorspace_fragment>\n  #include <fog_fragment>'
  return [
    vertex.replace('void main() {', '#include <fog_pars_vertex>\nvoid main() {').replace(/(gl_Position = [^;]+;)/, 'vec4 mvPosition = viewMatrix * vec4(displacedWorld, 1.0);\n  $1\n  #include <fog_vertex>'),
    fragment.replace('void main() {', '#include <fog_pars_fragment>\nvoid main() {').replaceAll(/(gl_FragColor = [^;]+;)/g, '$1\n  ' + output)
  ]
}

/**
 * Create a Three.js real-time procedural water surface mesh + ShaderMaterial.
 *
 * @param {object} THREE - The Three.js module namespace (`import * as THREE from 'three'`)
 * @param {object} [options]
 * @param {number} [options.width=100]
 * @param {number} [options.depth=100]
 * @param {number} [options.segments=128]
 * @param {number} [options.waterLevel=0]
 * @param {object} [options.geometry] - Replaces the rectangle. `createCourseGeometry` and
 *   `createPondGeometry` supply the attributes `course` and `shore`
 * @param {number} [options.ripple=1] - Strength of the fine ripples, 0 for a mirror
 * @param {boolean} [options.matchScene=false] - Apply the renderer's tone mapping, its
 *   output colour space and the fog of the scene
 */
export function createWaterSurface(THREE, options = {}) {
  if (!THREE || typeof THREE.ShaderMaterial !== 'function' || typeof THREE.PlaneGeometry !== 'function') {
    throw new TypeError('createWaterSurface(THREE, options) requires the Three.js namespace as its first argument.')
  }

  const width = options.width ?? 100
  const depth = options.depth ?? 100
  const segmentsX = options.segmentsX ?? options.segments ?? 128
  const segmentsZ = options.segmentsZ ?? options.segments ?? 128
  const waterLevel = options.waterLevel ?? 0

  const geometry = options.geometry ?? new THREE.PlaneGeometry(width, depth, segmentsX, segmentsZ)
  if (!options.geometry && typeof geometry.rotateX === 'function') {
    geometry.rotateX(-Math.PI / 2)
  }

  const uniforms = createWaterUniforms(options, THREE)
  const defines = {}
  if (geometry.attributes?.course) defines.WATER_COURSE = ''
  if (geometry.attributes?.shore) defines.WATER_SHORE = ''
  if (options.matchScene) Object.assign(uniforms, THREE.UniformsUtils.clone(THREE.UniformsLib.fog))
  const [vertexShader, fragmentShader] = options.matchScene ? matchScene(WATER_VERTEX_GLSL, WATER_FRAGMENT_GLSL) : [WATER_VERTEX_GLSL, WATER_FRAGMENT_GLSL]

  const material = new THREE.ShaderMaterial({
    vertexShader,
    fragmentShader,
    uniforms,
    defines,
    fog: !!options.matchScene,
    transparent: true,
    depthWrite: false,
    side: options.side ?? THREE.DoubleSide,
  })

  const mesh = new THREE.Mesh(geometry, material)
  mesh.name = options.name ?? 'WateryJS_Surface'
  if (mesh.position) {
    mesh.position.y = waterLevel
  }

  return {
    mesh,
    geometry,
    material,
    uniforms,
    syncSignals(signals, dt = 0) {
      syncWaterUniforms(uniforms, signals, dt, mesh)
    },
    dispose() {
      if (typeof geometry.dispose === 'function') geometry.dispose()
      if (typeof material.dispose === 'function') material.dispose()
    },
  }
}
