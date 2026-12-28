// Lucia Engine Three.js runtime adapter for the vendored dxu/water-shader-lab package.
// Re-exports verbatim upstream simulation modules and adds automatic moving-body
// deformation/splash/wake interaction, pointer tap splashes, and arbitrary placement.
import * as T from 'three';
import { Surface, swells } from '../upstream/waves.js';
import { waveGrid } from '../upstream/wave-grid.mjs';
import { waveLight } from '../upstream/wave-light.mjs';
import { createSpray } from '../upstream/spray.mjs';
import { createShallowWaterBodyTracker } from './tracker.mjs';

export { Surface, swells, waveGrid, waveLight, createSpray, createShallowWaterBodyTracker };

const waterVertex = `
#ifdef GPU_WAVES
uniform sampler2D waveField;
#else
attribute vec4 shape;
#endif
varying vec3 point;
varying vec3 waveData;
varying vec2 vUv;
varying float entrained;
uniform float clock;
uniform float waveLayer;
uniform float shapeRect;
uniform float edgeFeather;
uniform vec2 scaleXZ;
uniform vec4 swells[${swells.length}];
void main(){
  vUv = uv;
  vec2 centered = uv * 2.0 - 1.0;
  vec2 localXZ = position.xz * scaleXZ;
  float bd = shapeRect > 0.5 ? max(abs(centered.x), abs(centered.y)) : length(centered);
  float shoreFade = 1.0 - smoothstep(max(0.0, 1.0 - max(0.02, edgeFeather) * 2.5), 1.0, bd);
  #ifdef GPU_WAVES
  int side = textureSize(waveField, 0).x;
  vec4 shape = texelFetch(waveField, ivec2(gl_VertexID % side, gl_VertexID / side), 0).rbag;
  #endif
  vec3 wave = shape.xyz;
  for (int i = 0; i < ${swells.length}; i++) {
    vec4 a = swells[i];
    float phase = dot(localXZ, a.xy) + clock * a.z;
    wave += a.w * vec3(sin(phase), a.xy * cos(phase));
  }
  wave *= waveLayer * shoreFade;
  vec3 worldPos = (modelMatrix * vec4(localXZ.x, wave.x, localXZ.y, 1.0)).xyz;
  point = worldPos;
  waveData = wave;
  entrained = shape.w;
  gl_Position = projectionMatrix * viewMatrix * vec4(point, 1.0);
}`;

const waterFragment = `
varying vec3 point, waveData;
varying vec2 vUv;
varying float entrained;
uniform vec2 pixel;
uniform sampler2D pondView, dep, reflected, reflectedDepth;
uniform vec3 eye, center, pondCenter;
uniform float bodyActive, bodyRadius;
uniform vec2 scaleXZ;
uniform vec3 openingBlue;
uniform vec3 absorptionCoeff, hazeDark, hazeLight;
uniform vec3 sunDir, sunColor, skyHorizon, skyZenith;
uniform float shapeRect, edgeFeather;
uniform float bedLayer, depthLayer, reflectionLayer, fresnelLayer, waveLayer, refractionLayer,
              causticLayer, microLayer, glintLayer, foamLayer;
uniform float clock;
uniform mat4 invertVP, mirrorVP, viewProj;
#ifdef GPU_WAVES
uniform sampler2D waveLight;
uniform float waveLightSpan, waveLightDepth;
uniform vec2 sunSlant;
#endif

vec2 hash(vec2 p){
  vec3 q = fract(p.xyx * vec3(0.1031, 0.11369, 0.13787));
  q += dot(q, q.yzx + 19.19);
  return fract((q.xx + q.yz) * q.zy);
}
float noise(vec2 p){
  vec2 i = floor(p), s = smoothstep(0.0, 1.0, fract(p));
  return mix(mix(hash(i).x, hash(i + vec2(1.0, 0.0)).x, s.x),
             mix(hash(i + vec2(0.0, 1.0)).x, hash(i + vec2(1.0, 1.0)).x, s.x), s.y);
}
float caustic(vec2 p){
  vec2 g = floor(p), w = fract(p); float a = 8.0, b = 8.0;
  for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
    vec2 cell = vec2(float(i), float(j)), phase = 6.283 * hash(g + cell);
    vec2 d = cell + 0.5 + 0.382 * sin(phase + clock * 0.63) - w;
    float l = dot(d, d); b = min(b, max(a, l)); a = min(a, l);
  }
  float h = sqrt(b) - sqrt(a);
  return exp(-24.0 * h) + 0.36 * exp(-6.0 * h);
}
vec3 world(vec2 uv, float depth){
  vec4 p = invertVP * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
  return p.xyz / p.w;
}
vec2 screen(mat4 proj, vec3 p){
  vec4 q = proj * vec4(p, 1.0);
  return q.xy / q.w * 0.5 + 0.5;
}
void main(){
  vec2 centered = vUv * 2.0 - 1.0;
  float bd = shapeRect > 0.5 ? max(abs(centered.x), abs(centered.y)) : length(centered);
  if (bd >= 1.0) discard;
  float edgeMask = 1.0 - smoothstep(max(0.0, 1.0 - max(0.002, edgeFeather)), 1.0, bd);
  if (edgeMask <= 0.001) discard;

  vec2 uv = gl_FragCoord.xy * pixel;
  vec3 p = point, ray = normalize(p - eye);
  float depth = texture2D(dep, uv).r;
  vec3 end = world(uv, depth);
  vec2 x = p.xz;
  float h = waveData.x, t = clock;
  vec2 grad = waveData.yz;
  float bubbles = clamp(entrained, 0.0, 1.0);
  vec2 wind = vec2(noise(x * vec2(4.5, 9.1) + t * vec2(0.19, -0.65)),
                   noise(x * vec2(8.0, 6.1) - t * vec2(-0.34, 0.5))) - 0.5;
  vec2 detail = vec2(noise(x * vec2(13.0, 26.0) + 0.72 * t),
                     noise(x * vec2(27.0, 49.0) - 0.62 * t)) - 0.5;
  vec2 slope = grad + 0.067 * wind + 0.026 * detail;
  if (microLayer < 1.0) slope = mix(grad, slope, microLayer);
  vec2 rough = vec2(noise(x * 63.0 + t * 1.28), noise(x * 48.0 - t * 1.16)) - 0.5;
  slope += rough * 0.39 * bubbles * foamLayer;

  vec3 fromBall = p - center;
  float gap = length(fromBall) - bodyRadius;
  float meniscus = 0.0;
  if (bodyActive > 0.5) {
    const float capillaryWidth = 0.005;
    float width = capillaryWidth + 0.5 * fwidth(gap);
    meniscus = (capillaryWidth / width) * exp(-abs(gap) / width) * microLayer;
    slope -= 0.30 * meniscus * fromBall.xz / max(bodyRadius, 0.01);
  }

  vec3 N = normalize(vec3(-slope.x, 1.0, -slope.y));
  if (dot(N, ray) > 0.0) N = normalize(mix(N, -ray, 0.55));
  float angle = max(0.0, -dot(ray, N));
  float fresnel = 0.021 + 0.8 * pow(1.0 - angle, 4.0) * fresnelLayer;
  vec3 reflectedRay = reflect(ray, N);
  vec3 bend = reflectedRay - reflect(ray, vec3(0.0, 1.0, 0.0));
  float z = length(end - p);
  vec2 calm = screen(mirrorVP, vec3(p.x, center.y * 0.0 + p.y - h, p.z));
  vec2 ruv = screen(mirrorVP, vec3(p.x, p.y - h, p.z) + bend * length(p - eye) * 0.182 * waveLayer);
  float border = min(min(ruv.x, ruv.y), min(1.0 - ruv.x, 1.0 - ruv.y));
  ruv = mix(calm, ruv, 0.38 + 0.62 * smoothstep(0.0, 0.06, border));
  ruv = clamp(mix(calm, ruv, smoothstep(0.012, 0.62, z)), 0.002, 0.998);
  if (z < 1.15 && texture2D(reflectedDepth, ruv).r >= 0.99999) ruv = calm;
  vec3 sky = mix(skyHorizon, skyZenith, pow(clamp(max(reflectedRay.y, 0.0), 0.0, 1.0), 0.65));
  vec3 reflection = mix(texture2D(reflected, ruv).rgb, sky, smoothstep(0.18, 0.84, length(slope)) * 0.88 * waveLayer);

  float slopeMag = length(grad);
  vec3 ref = refract(ray, N, 0.752), baseRef = refract(ray, vec3(0.0, 1.0, 0.0), 0.752);
  vec2 coord = screen(viewProj, end + (ref - baseRef) * min(1.4, z) * mix(1.21, 0.44, smoothstep(0.055, 0.57, length(slope))));
  if (refractionLayer < 1.0) coord = mix(uv, coord, refractionLayer);
  vec3 bottom = world(coord, texture2D(dep, coord).r);
  if (bottom.y > p.y + 0.006 || any(lessThan(coord, vec2(0.001))) || any(greaterThan(coord, vec2(0.999)))) {
    coord = uv; bottom = end;
  }
  vec3 bed = texture2D(pondView, coord).rgb;
  float lengthInWater = min(length(p - bottom), 3.0);
  vec2 q = bottom.xz + vec2(-0.38, -0.27) * bottom.y;
  q += 0.088 * (vec2(noise(3.7 * q - 0.2 * t), noise(4.1 * q + 0.11 * t)) - 0.5)
     + 0.037 * sin(q.yx * 8.0 + vec2(0.7, -0.54) * t)
     + 0.012 * sin(q.yx * 16.0 - 0.56 * t);
  float shade = smoothstep(0.020, 0.34, dot(bed, vec3(0.25, 0.55, 0.2)));
  float shore = smoothstep(0.0, 0.42, lengthInWater);
  bed *= mix(vec3(1.0), vec3(1.14, 1.33, 1.32), depthLayer);
  if (causticLayer > 0.0) {
    float light = 1.0 + caustic(q * 2.86 + vec2(0.052, -0.067) * t) * (0.32 + 0.9 * noise(q * 2.0 + 0.19 * t));
    #ifdef GPU_WAVES
    vec2 entryLocal = (bottom.xz - pondCenter.xz) / max(scaleXZ, vec2(1.0e-3)) + sunSlant * (bottom.y - pondCenter.y);
    light *= mix(1.0, texture2D(waveLight, clamp(entryLocal / waveLightSpan + 0.5, vec2(0.001), vec2(0.999))).r,
                 waveLayer * clamp(-(bottom.y - pondCenter.y) / max(waveLightDepth, 0.05), 0.0, 1.0));
    #endif
    bed *= 1.0 - 0.8 * max(0.0, 1.0 - light) * causticLayer;
    bed += (bed + vec3(0.15, 0.26, 0.23)) * vec3(0.88, 1.78, 1.56) * max(0.0, light - 1.0) * (0.32 + 0.68 * shade) * shore * causticLayer;
  }
  vec3 absorption = exp(-lengthInWater * absorptionCoeff);
  vec3 haze = mix(hazeDark, hazeLight, 0.45 + 0.46 * noise(0.68 * q));
  vec3 col = bed * absorption + haze * (1.0 - absorption);
  if (depthLayer < 1.0) col = mix(bed, col, depthLayer);

  if (bodyActive > 0.5) {
    float shadeBall = length(p.xz - center.xz - vec2(0.088, 0.067));
    col *= mix(0.39 + 0.61 * smoothstep(0.089, 0.383, shadeBall), 1.0, smoothstep(0.13, 0.69, center.y));
  }
  if (bedLayer < 1.0) col = mix(openingBlue, col, bedLayer);

  float echo = 0.0;
  if (bodyActive > 0.5) {
    echo = 1.0 - smoothstep(0.185, 0.272, length(cross(center - p, reflectedRay)));
    echo *= step(0.0, dot(center - p, reflectedRay));
  }
  float reflectMix = clamp(fresnel + 0.082 + 0.25 * smoothstep(0.11, 0.68, slopeMag)
                         + 0.25 * pow(1.0 - angle, 1.55) * fresnelLayer + 0.34 * echo, 0.0, 1.0);
  col = mix(col, reflection, reflectMix * mix(0.57, 1.0, shore) * reflectionLayer);

  vec3 sun = normalize(sunDir);
  float spec = max(0.0, dot(reflectedRay, sun));
  col *= 1.0 - 0.48 * meniscus;
  float glitter = noise(x * 97.0 + t * 0.72);
  if (glintLayer > 0.0) {
    vec3 beforeGlints = col;
    col += vec3(0.86, 0.97, 1.0) * 0.34 * meniscus * (1.0 - meniscus) * pow(spec, 5.0);
    col += sunColor * (0.2 * pow(spec, 147.0) + 2.5 * pow(spec, 1540.0));
    col += vec3(0.93, 1.0, 0.94) * smoothstep(0.025, 0.41, slopeMag) * pow(spec, 58.0) * 0.77;
    col += vec3(1.09, 1.0, 0.78)
         * smoothstep(1.028, 1.14, glitter + 0.24 * min(1.0, length(slope)) + 0.104 * max(0.0, dot(N, sun)))
         * (0.025 + pow(spec, 31.0) * 2.6);
    if (glintLayer < 1.0) col = mix(beforeGlints, col, glintLayer);
  }

  float grain = noise(x * 62.0 + 0.56 * t + 2.0 * detail);
  float fleck = noise(x * 139.0 - 0.28 * t + 1.6 * rough);
  float wake = bodyActive > 0.5 ? (1.0 - smoothstep(0.03, 0.14, gap)) * smoothstep(0.04, 0.32, bubbles) : 0.0;
  float steep = smoothstep(0.17, 0.91, slopeMag);
  float crest = steep * smoothstep(0.002, 0.068, h);
  float froth = bubbles * (0.38 + 0.36 * steep) + 0.11 * crest;
  float islands = smoothstep(0.76, 1.17, 0.30 * grain + 0.57 * fleck + 0.37 * glitter
                                       + detail.x * 0.26 + 0.15 * steep + 0.16 * wake);
  float foam = clamp((froth + 0.18 * wake) * islands, 0.0, 0.89);
  if (foamLayer > 0.0) {
    vec3 beforeFoam = col;
    col = mix(col, vec3(0.225, 0.391, 0.356), min(0.2, 0.091 * froth + 0.03 * crest));
    col += vec3(0.025, 0.063, 0.055) * crest * max(0.0, dot(N, sun));
    col = mix(col, vec3(0.87, 1.02, 1.0), foam);
    if (foamLayer < 1.0) col = mix(beforeFoam, col, foamLayer);
  }
  gl_FragColor = vec4(max(col, vec3(0.0)), edgeMask);
}`;

/**
 * Creates a full Shallow Water pond in a Three.js scene with planar reflections,
 * Snell bed refraction, Voronoi caustics, breaking crown sheets, ballistic spray
 * droplets, all 11 breakdown layers, automatic moving-body interaction, and
 * pointer-click splash support.
 */
export function createLuciaShallowWater({
  scene,
  renderer,
  position = [0, 0, 0],
  halfExtents = [4.5, 4.5],
  shape = 'ellipse',
  edgeFeather = 0.04,
  layers: initialLayers = {},
  absorptionCoefficients = [2.96, 1.1, 0.84],
  hazeDark = [0.002, 0.048, 0.056],
  hazeLight = [0.006, 0.137, 0.146],
  openingBlue = [0.00273, 0.21223, 0.42327],
  sunDir = [-0.42, 0.74, -0.53],
  sunColor = [1.0, 0.88, 0.59],
  skyHorizon = [0.62, 0.76, 0.79],
  skyZenith = [0.16, 0.31, 0.5],
  autoInteractBodies = true,
  interactionHeightBand = 1.25,
  bodyRadius = 0.245,
  ambientSplashInterval = 0,
  causticReferenceDepth = 0.58,
  interactivePointer = true,
  solver = 'auto',
} = {}) {
  const center = new T.Vector3(position[0] ?? 0, position[1] ?? 0, position[2] ?? 0);
  const rx = Math.max(0.5, Math.abs(halfExtents[0] ?? 4.5));
  const rz = Math.max(0.5, Math.abs(halfExtents[1] ?? 4.5));
  const gpu = solver !== 'cpu' && !!renderer?.extensions?.has?.('EXT_color_buffer_float')
    && (renderer?.capabilities?.maxVertexTextures ?? 0) > 0;

  const ground = (x, z) => {
    const nx = x / 4.5, nz = z / 4.5;
    return shape === 'rectangle' ? -0.5 : (nx * nx + nz * nz <= 1.0 ? -0.5 : 0.25);
  };
  const water = new Surface(ground, gpu ? (w, k) => waveGrid(renderer, w, k, solver === 'gpu') : null);
  const focus = gpu
    ? waveLight(renderer, water.field, {
        cellSize: water.stepSize,
        toSun: new T.Vector3(...sunDir).normalize(),
        depth: Math.max(0.05, causticReferenceDepth),
      })
    : null;

  const layers = {
    bed: { value: initialLayers.transparency ?? 1 },
    depth: { value: initialLayers.absorption ?? 1 },
    reflection: { value: initialLayers.reflections ?? 1 },
    fresnel: { value: initialLayers.fresnel ?? 1 },
    waves: { value: initialLayers.waves ?? 1 },
    refraction: { value: initialLayers.refraction ?? 1 },
    caustics: { value: initialLayers.caustics ?? 1 },
    micro: { value: initialLayers.fineRipples ?? 1 },
    glints: { value: initialLayers.sunlight ?? 1 },
    foam: { value: initialLayers.foam ?? 1 },
    spray: { value: initialLayers.spray ?? 1 },
  };
  const spray = createSpray(water, layers.spray);
  const group = new T.Group();
  group.name = 'Shallow Water';
  group.position.copy(center);
  group.userData.ignoreShallowWater = true;

  const sprayContainer = new T.Group();
  sprayContainer.position.copy(center);
  sprayContainer.userData.ignoreShallowWater = true;
  sprayContainer.add(spray.group);
  const mirrorSprayScene = new T.Scene();

  const grid = new T.PlaneGeometry(water.span, water.span, water.segments, water.segments);
  grid.rotateX(-Math.PI / 2);
  if (!gpu) grid.setAttribute('shape', new T.BufferAttribute(water.shape, 4).setUsage(T.DynamicDrawUsage));

  const vp = new T.Matrix4(), inv = new T.Matrix4(), mirrorVP = new T.Matrix4();
  const mirrored = new T.PerspectiveCamera();
  const makeTarget = () => new T.WebGLRenderTarget(4, 4, {
    type: T.HalfFloatType,
    depthTexture: new T.DepthTexture(4, 4, T.UnsignedIntType),
  });
  const baseTarget = makeTarget();
  const mirrorTarget = makeTarget();

  const uniforms = {
    swells: { value: new Float32Array(swells.flat()) },
    pondView: { value: baseTarget.texture },
    dep: { value: baseTarget.depthTexture },
    reflected: { value: mirrorTarget.texture },
    reflectedDepth: { value: mirrorTarget.depthTexture },
    pixel: { value: new T.Vector2(1 / 1280, 1 / 720) },
    invertVP: { value: inv },
    mirrorVP: { value: mirrorVP },
    viewProj: { value: vp },
    eye: { value: new T.Vector3() },
    center: { value: center.clone() },
    pondCenter: { value: center.clone() },
    bodyActive: { value: 0 },
    bodyRadius: { value: bodyRadius },
    scaleXZ: { value: new T.Vector2((2 * rx) / water.span, (2 * rz) / water.span) },
    shapeRect: { value: shape === 'rectangle' ? 1 : 0 },
    edgeFeather: { value: edgeFeather },
    openingBlue: { value: new T.Color(...openingBlue) },
    absorptionCoeff: { value: new T.Vector3(...absorptionCoefficients) },
    hazeDark: { value: new T.Vector3(...hazeDark) },
    hazeLight: { value: new T.Vector3(...hazeLight) },
    sunDir: { value: new T.Vector3(...sunDir) },
    sunColor: { value: new T.Vector3(...sunColor) },
    skyHorizon: { value: new T.Vector3(...skyHorizon) },
    skyZenith: { value: new T.Vector3(...skyZenith) },
    clock: { value: 0 },
    bedLayer: layers.bed,
    depthLayer: layers.depth,
    reflectionLayer: layers.reflection,
    fresnelLayer: layers.fresnel,
    waveLayer: layers.waves,
    refractionLayer: layers.refraction,
    causticLayer: layers.caustics,
    microLayer: layers.micro,
    glintLayer: layers.glints,
    foamLayer: layers.foam,
  };
  if (gpu) {
    uniforms.waveField = { value: water.field.texture };
    uniforms.waveLight = { value: focus.texture };
    uniforms.waveLightSpan = { value: focus.span };
    uniforms.waveLightDepth = { value: focus.depth };
    uniforms.sunSlant = { value: focus.slant };
  }

  const material = new T.ShaderMaterial({
    defines: gpu ? { GPU_WAVES: 1 } : {},
    uniforms,
    vertexShader: waterVertex,
    fragmentShader: waterFragment,
    transparent: true,
    depthWrite: true,
  });
  const mesh = new T.Mesh(grid, material);
  mesh.frustumCulled = false;
  mesh.userData.ignoreShallowWater = true;
  group.add(mesh);
  scene.add(group);
  scene.add(sprayContainer);

  const tracker = createShallowWaterBodyTracker({
    center,
    halfExtents: [rx, rz],
    shape,
    interactionHeightBand,
    defaultRadius: bodyRadius,
  });
  let impactNumber = 0;
  let ambientTimer = 0;
  let lag = 0;
  let waterDirty = true;
  const ballPos = new T.Vector3(0, 100, 0);

  function impact(worldX, worldZ, power = 1, entryRadius = 0) {
    const lx = (worldX - center.x) / uniforms.scaleXZ.value.x;
    const lz = (worldZ - center.z) / uniforms.scaleXZ.value.y;
    const hit = water.impact(lx, lz, power, entryRadius, ++impactNumber * 2.39996);
    spray.impact(hit);
    waterDirty = true;
    return hit;
  }

  function step(dt) {
    const clamped = Math.min(Math.max(dt, 0), 0.05);
    lag += clamped;
    const fixed = 1 / 60;
    const candidates = [];
    if (autoInteractBodies) {
      scene.traverse((obj) => {
        if (obj.isMesh && obj !== mesh && !obj.userData?.ignoreShallowWater) candidates.push(obj);
      });
    }
    while (lag >= fixed) {
      lag -= fixed;
      if (autoInteractBodies) {
        const primary = tracker.step(candidates, fixed, {
          onEnter: (h) => {
            const hit = water.impact(h.lx / uniforms.scaleXZ.value.x, h.lz / uniforms.scaleXZ.value.y, h.power, h.radius, ++impactNumber * 2.39996);
            spray.impact(hit);
          },
          onMove: (h) => {
            const sx = uniforms.scaleXZ.value.x, sz = uniforms.scaleXZ.value.y;
            const lx = h.lx / sx, lz = h.lz / sz;
            const hWater = water.sample(lx, lz);
            const under = h.radius * h.radius - (h.ly - hWater) * (h.ly - hWater);
            if (under <= 0) return;
            const r = Math.sqrt(under);
            water.moveBody(lx, lz, r, h.vx / sx, h.vz / sz, h.vy, h.entered);
            if (r > 0.06) spray.trail(lx, lz, r, h.vx / sx, h.vz / sz, h.vy);
          },
        });
        if (primary) {
          uniforms.bodyActive.value = 1;
          uniforms.center.value.set(primary.worldX, primary.worldY, primary.worldZ);
          uniforms.bodyRadius.value = primary.radius;
          ballPos.set(primary.x / uniforms.scaleXZ.value.x, primary.y, primary.z / uniforms.scaleXZ.value.y);
        } else {
          uniforms.bodyActive.value = 0;
          ballPos.set(0, 100, 0);
        }
      }
      if (ambientSplashInterval > 0.05) {
        ambientTimer += fixed;
        if (ambientTimer >= ambientSplashInterval) {
          ambientTimer %= ambientSplashInterval;
          const a = ++impactNumber * 2.39996;
          impact(center.x + Math.cos(a * 1.37) * rx * 0.42, center.z + Math.sin(a * 2.11) * rz * 0.42, 0.96, 0);
        }
      }
      water.step(fixed);
      spray.step(fixed, ballPos);
      waterDirty = true;
    }
  }

  function resize(w, h) {
    if (w <= 0 || h <= 0) return;
    baseTarget.setSize(w, h);
    mirrorTarget.setSize(Math.ceil(w * 0.8), Math.ceil(h * 0.8));
    uniforms.pixel.value.set(1 / w, 1 / h);
  }

  function updateMirrorCamera(camera) {
    mirrored.copy(camera);
    mirrored.position.y = 2 * center.y - camera.position.y;
    mirrored.up.set(0, 1, 0).applyQuaternion(camera.quaternion);
    mirrored.up.y *= -1;
    const f = camera.getWorldDirection(new T.Vector3());
    f.y *= -1;
    mirrored.lookAt(mirrored.position.clone().add(f));
    mirrored.updateMatrixWorld();
    mirrorVP.multiplyMatrices(mirrored.projectionMatrix, mirrored.matrixWorldInverse);
  }

  function preRender(camera, timeSeconds) {
    if (!renderer) return;
    camera.updateMatrixWorld();
    vp.multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse);
    inv.copy(vp).invert();
    uniforms.eye.value.copy(camera.position);
    uniforms.clock.value = timeSeconds;
    if (waterDirty) {
      water.pack();
      if (gpu) focus.render();
      else grid.attributes.shape.needsUpdate = true;
      waterDirty = false;
    }
    const prevTarget = renderer.getRenderTarget();
    const prevGroupVis = group.visible;
    const prevSprayVis = sprayContainer.visible;
    group.visible = false;
    sprayContainer.visible = false;
    renderer.setRenderTarget(baseTarget);
    renderer.render(scene, camera);
    updateMirrorCamera(camera);
    renderer.setRenderTarget(mirrorTarget);
    renderer.render(scene, mirrored);
    if (spray.visible()) {
      const prevParent = sprayContainer.parent;
      const prevAutoClear = renderer.autoClear;
      try {
        spray.background(baseTarget.texture, true, scene.environment ?? null);
        sprayContainer.visible = true;
        mirrorSprayScene.add(sprayContainer);
        renderer.autoClear = false;
        renderer.render(mirrorSprayScene, mirrored);
      } finally {
        renderer.autoClear = prevAutoClear;
        if (prevParent) prevParent.add(sprayContainer);
        sprayContainer.visible = false;
      }
    }
    spray.background(baseTarget.texture, false, scene.environment ?? null);
    group.visible = prevGroupVis;
    sprayContainer.visible = prevSprayVis;
    renderer.setRenderTarget(prevTarget);
  }

  let detachPointer = null;
  if (interactivePointer && renderer?.domElement) {
    const dom = renderer.domElement;
    const raycaster = new T.Raycaster();
    const onPointerUp = (e) => {
      if (e.button !== 0 || !dom.clientWidth || !dom.clientHeight || !lastCamera) return;
      const rect = dom.getBoundingClientRect();
      const ndc = new T.Vector2(
        ((e.clientX - rect.left) / rect.width) * 2 - 1,
        -(((e.clientY - rect.top) / rect.height) * 2 - 1),
      );
      raycaster.setFromCamera(ndc, lastCamera);
      const plane = new T.Plane(new T.Vector3(0, 1, 0), -center.y);
      const hit = raycaster.ray.intersectPlane(plane, new T.Vector3());
      if (!hit) return;
      const lx = hit.x - center.x, lz = hit.z - center.z;
      const inside = shape === 'rectangle'
        ? Math.abs(lx) <= rx && Math.abs(lz) <= rz
        : (lx / rx) ** 2 + (lz / rz) ** 2 <= 1;
      if (inside) impact(hit.x, hit.z, 1.0, 0);
    };
    dom.addEventListener('pointerup', onPointerUp);
    detachPointer = () => dom.removeEventListener('pointerup', onPointerUp);
  }
  let lastCamera = null;

  return {
    group,
    sprayContainer,
    surface: water,
    layers,
    impact,
    step,
    resize,
    preRender(camera, timeSeconds) {
      lastCamera = camera;
      preRender(camera, timeSeconds);
    },
    dispose() {
      detachPointer?.();
      scene.remove(group);
      scene.remove(sprayContainer);
      grid.dispose();
      material.dispose();
      baseTarget.dispose();
      mirrorTarget.dispose();
    },
  };
}
