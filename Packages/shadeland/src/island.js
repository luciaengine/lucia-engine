// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../Licenses/LICENSE.txt.
import './core/chunks.js';
import { Camera } from './core/camera.js';
import { FrameBlock } from './core/frame.js';
import { blit, createTexture, Program, setState, Target } from './core/gl.js';
import { clamp, mat4, rad, smoothstep } from './core/math.js';
import { SCHEMA, createParams } from './core/params.js';
import { buildTextures } from './core/textures.js';
import beach from './props/beach.js';
import fish from './props/fish.js';
import grass from './props/grass.js';
import palms from './props/palms.js';
import rocks from './props/rocks.js';
import trees from './props/trees.js';
import post from './render/post.js';
import sky from './render/sky.js';
import surface from './render/terrain.js';
import editor from './ui/editor.js';
import caustics from './water/caustics.js';
import foam from './water/foam.js';
import ripples from './water/ripples.js';
import shore from './water/shore.js';
import spray from './water/spray.js';
import swash from './water/swash.js';
import water from './water/water.js';
import history from './world/history.js';
import scatter from './world/scatter.js';
import { SEABED, SIZE, RES, Terrain } from './world/terrain.js';

// Creation order, and the order in which hooks run within a frame.
const MODULES = { scatter, history, shore, swash, foam, caustics, ripples, terrain: surface, rocks, palms, trees, grass, beach, fish, sky, water, spray, post, editor };
const SHADOW_RES = 2048;


/** The host owns the context, clock, viewport and input. */
export function createIsland(gl, canvas, {seed = 1, view = 'hero', params = {}} = {}) {
  if (!gl || !gl.getExtension('EXT_color_buffer_float')) throw new Error('Shadeland needs WebGL 2 with floating point render targets');
  gl.getExtension('EXT_float_blend');
  const limit = Math.min(gl.getParameter(gl.MAX_TEXTURE_SIZE), gl.getParameter(gl.MAX_RENDERBUFFER_SIZE));
  const size = () => Math.min(1, limit / Math.max(canvas.width, canvas.height), Math.sqrt(6000000 / (canvas.width * canvas.height)));
  const programs = new Map();
const screens = {}; // options of the screen-sized render targets, by name
const shared = {};
const ctx = {
  gl,
  canvas,
  shared, // textures bound automatically by sampler name in every program
  params: createParams(params),
  frame: new FrameBlock(gl),
  camera: new Camera(),
  linearFloat: !!gl.getExtension('OES_texture_float_linear'), // without it only 16-bit float textures can be filtered
  targets: {},
  modules: {},
  objectsDirty: true, // set when rocks change; the object map is redrawn and objectVersion advances
  objectVersion: 0,
  time: 0,
  beat: 0, // wave periods elapsed
  drift: [0, 0],
  dt: 0,
  sun: [0, 1, 0],
  /** A render target as large as the picture, which follows its size from then on. Kept as `ctx.targets[name]`. */
  screenTarget(name, options) {
    screens[name] = options;
    resize();
    return ctx.targets[name];
  },
  /** Compiled program, cached by name and defines. */
  program(name, vs, fs, defines) {
    const key = name + JSON.stringify(defines || {});
    if (!programs.has(key)) programs.set(key, new Program(gl, name, vs, fs, shared, defines));
    return programs.get(key);
  },
};

shared._fallback = createTexture(gl, { w: 1, h: 1, format: 'rgba8', data: new Uint8Array([0, 0, 0, 0]) });
shared._shadowFallback = createTexture(gl, { w: 1, h: 1, format: 'depth32f', data: new Float32Array([1]), compare: true });

const shadow = new Target(gl, { w: SHADOW_RES, h: SHADOW_RES, color: [], depth: 'texture' });
gl.bindTexture(gl.TEXTURE_2D, shadow.depth);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_FUNC, gl.LEQUAL);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
shared.uShadowTex = shadow.depth;

// Rock tops seen from straight above (metres, -100 where empty); shore and foam read it.
const objectMap = new Target(gl, { w: RES, h: RES, color: ['r16f'], depth: 'buffer' });
shared.uObjTex = objectMap.color[0];


function resize() {
  const scale = size();
  const w = Math.max(2, Math.floor(canvas.width * scale)), h = Math.max(2, Math.floor(canvas.height * scale));
  for (const name in screens) {
    if (targets[name]) targets[name].resize(w, h);
    else targets[name] = new Target(gl, { ...screens[name], w, h });
  }
}
const { targets } = ctx;
const shadowView = mat4.create(), shadowProj = mat4.create(), shadowMat = mat4.create();
const BIAS = new Float32Array([0.5, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0.5, 0, 0.5, 0.5, 0.5, 1]);

function fillFrame() {
  const { frame, camera, params } = ctx;
  const { w, h } = targets.gbuffer;
  const az = rad(params.sunAzimuth), el = rad(params.sunElevation);
  const sun = (ctx.sun = ctx.sceneSun ?? [Math.sin(az) * Math.cos(el), Math.sin(el), -Math.cos(az) * Math.cos(el)]);
  const focus = camera.pose.target;

  // Orthographic sun view around the focus, snapped to whole texels so shadows do not crawl.
  const radius = Math.min(150, Math.max(13, camera.pose.dist * 0.78));
  const texel = (2 * radius) / SHADOW_RES;
  const up = Math.abs(sun[1]) > 0.99 ? [0, 0, 1] : [0, 1, 0];
  mat4.lookAt(shadowView, [focus[0] + sun[0] * 200, focus[1] + sun[1] * 200, focus[2] + sun[2] * 200], focus, up);
  shadowView[12] = Math.round(shadowView[12] / texel) * texel;
  shadowView[13] = Math.round(shadowView[13] / texel) * texel;
  mat4.ortho(shadowProj, -radius, radius, -radius, radius, 20, 400);
  mat4.multiply(shadowMat, shadowProj, shadowView);
  mat4.multiply(shadowMat, BIAS, shadowMat);

  frame.set('uView', camera.view);
  frame.set('uProj', camera.proj);
  frame.set('uViewProj', camera.viewProj);
  frame.set('uInvViewProj', camera.invViewProj);
  frame.set('uShadowMat', shadowMat);
  frame.set('uCamPos', [...camera.eye, ctx.time]);
  frame.set('uCamFwd', [...camera.fwd, camera.tanHalf]);
  frame.set('uFocus', [...focus, camera.pose.dist]);
  frame.set('uScreen', [w, h, 1 / w, 1 / h]);
  frame.set('uLens', [camera.near, camera.far, camera.aspect, (2 * camera.pose.dist * camera.tanHalf) / h]);
  frame.set('uSun', [...sun, texel]);
  const low = 1 - smoothstep(14, 46, Math.asin(clamp(sun[1], -1, 1)) * 180 / Math.PI);
  frame.set('uSunCol', [1.02, 1 - 0.09 * low, 0.965 - 0.27 * low, 1]);
  frame.set('uShadeCol', [0.7 - 0.06 * low, 0.72 - 0.08 * low, 0.88 - 0.04 * low, 1]);
  const gust = 0.75 + 0.25 * Math.sin(ctx.time * 0.31) + 0.2 * Math.sin(ctx.time * 0.83 + 1.7);
  const wind = ctx.sceneWind ?? [0.83, 0.56, params.wind * gust];
  frame.set('uWind', [...wind, ctx.time * 0.9]);
  for (let i = 0; i < 2; ++i) ctx.drift[i] += wind[i] * wind[2] * ctx.dt;
  // Seen from afar, waves and foam are drawn larger, as a painter would.
  const zoom = smoothstep(24, 170, camera.pose.dist);
  frame.set('uWave', [params.tide, params.wavePeriod, 0.3 * params.waveSize * (1 + 0.7 * zoom), 0.42 * params.breakers * params.waveSize]);
  frame.set('uBeat', [ctx.beat, ...ctx.drift, 1]);
  frame.set('uSea', [params.foam, params.caustics, params.clarity, params.clouds]);
  frame.set('uPaint', [params.ink, params.wash, params.grain, zoom]);
  frame.set('uClimate', [38, 0, 0, 0]);
  for (const key of ['uSunTint','uSeaTint','uCloudTint']) frame.set(key, [1,1,1,0]);
  frame.set('uWorld', [SIZE, 1 / SIZE, RES, SEABED]);
  frame.upload();
}


function each(hook, arg) {
  for (const module of Object.values(ctx.modules)) module[hook]?.(arg);
}

function render(dt = 0, camera) {
  dt = clamp(dt, 0, 0.1);
  ctx.time += dt;
  ctx.beat += dt / ctx.params.wavePeriod;
  resize();
  ctx.dt = dt;
  ctx.sceneSun = camera?.sun;
  ctx.sceneWind = camera?.wind;
  if (camera) {
    // A free camera has no orbit pivot. Focus the terrain quadtree, brush and shadows
    // on the first visible surface, including when a shallow view looks into a hill.
    const { eye, fwd } = camera;
    const sea = fwd[1] < -0.001 ? (ctx.params.tide - eye[1]) / fwd[1] : 420;
    const ground = ctx.terrain.raycast(eye, fwd, 420);
    const land = ground ? Math.hypot(...ground.map((v, i) => v - eye[i])) : 420;
    const dist = clamp(Math.min(land, sea > 0 ? sea : 420), 0.8, 420);
    camera.pose = { target: eye.map((v, i) => v + fwd[i] * dist), dist,
      yaw: Math.atan2(-fwd[0], -fwd[2]) * 180 / Math.PI, pitch: -Math.asin(clamp(fwd[1], -1, 1)) * 180 / Math.PI,
      fov: 2 * Math.atan(camera.tanHalf) * 180 / Math.PI };
    Object.assign(ctx.camera, camera);
    mat4.lookAt(ctx.camera.view, camera.eye, camera.pose.target, camera.up);
    mat4.perspective(ctx.camera.proj, 2 * Math.atan(camera.tanHalf), camera.aspect, camera.near, camera.far);
    mat4.multiply(ctx.camera.viewProj, ctx.camera.proj, ctx.camera.view);
    mat4.invert(ctx.camera.invViewProj, ctx.camera.viewProj);
  } else {
    ctx.camera.update(dt, targets.gbuffer.w / targets.gbuffer.h, (x, z) => Math.max(ctx.terrain.heightAt(x,z), ctx.params.tide));
  }
  fillFrame();
  ctx.terrain.flush();
  each('update', dt);
  if (ctx.objectsDirty) {
    ctx.objectsDirty = false;
    ctx.objectVersion++;
    objectMap.bind();
    setState(gl);
    gl.clearColor(-100, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    each('drawObjectMap');
  }
  each('prepass', dt);

  shadow.bind();
  setState(gl, { offset: [1.6, 3] });
  gl.clearDepth(1);
  gl.clear(gl.DEPTH_BUFFER_BIT);
  each('drawShadow');

  targets.gbuffer.bind();
  setState(gl);
  gl.clearColor(0, 0, 0, 0);
  gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
  each('drawOpaque');
  targets.gbuffer.resolve();

  targets.scene.bind();
  each('drawInk');
  blit(gl, targets.scene, targets.comp);
  blit(gl, targets.gbuffer, targets.comp, { color: false, depth: true });
  targets.comp.bind();
  each('drawWater');
  each('drawOverlay');

  gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  gl.viewport(0, 0, canvas.outputWidth || canvas.width, canvas.outputHeight || canvas.height);
  each('drawFinal');
}

  buildTextures(ctx);
  ctx.terrain = new Terrain(ctx, Math.round(clamp(seed, 1, 1e9)));
  ctx.beat = ctx.time / ctx.params.wavePeriod;
  // Opaque pass (painted colour + info), then ink-outlined scene, then scene + water.
  ctx.screenTarget('gbuffer', { color: ['rgba16f', 'rgba8'], depth: 'texture', samples: 4 });
  ctx.screenTarget('scene', { color: ['rgba16f'] });
  ctx.screenTarget('comp', { color: ['rgba16f'], depth: 'texture' });
  ctx.camera.terrain = ctx.terrain;
  ctx.camera.aspect = targets.gbuffer.w / targets.gbuffer.h;
  ctx.camera.set(view, true);
  ctx.camera.update(0, targets.gbuffer.w / targets.gbuffer.h, null);
  fillFrame();

  for (const create of Object.values(MODULES)) {
    const module = create(ctx);
    ctx.modules[module.name] = module;
  }
  for (const program of programs.values()) program.finish();
  return {
    ctx, render, shadow, objectMap,
    set(values) {
      for (const [key, value] of Object.entries(values)) {
        if (!Object.hasOwn(SCHEMA, key) || !Number.isFinite(value)) throw new TypeError('Invalid island parameter: ' + key);
        const { min, max } = SCHEMA[key];
        ctx.params.set(key, clamp(value, min, max));
      }
    },
  };
}
