// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { createTexture, drawFullscreen, FULLSCREEN_VS, generateMips, setState, Target, updateTexture } from '../core/gl.js';

// Signed distance to the waterline, rebuilt by jump flooding whenever the terrain or tide changes.
const RES = 512;
const OPEN_RES = 128;
const FLOOD_RES = 256;
const WIDE = 3; // half width (m) from which a passage lets waves through at full strength

const SEED_FS = /* glsl */ `
#include <world>
in vec2 vUv;
layout(location = 0) out vec2 oSeed;
layout(location = 1) out vec4 oMask;
void main() {
  vec2 xz = (vUv - .5) * uWorld.x;
  float e = uWorld.x / ${RES}., sea = uWave.x, h = heightAt(xz) - sea;
  vec4 n = vec4(heightAt(xz + vec2(e, 0)), heightAt(xz - vec2(e, 0)), heightAt(xz + vec2(0, e)), heightAt(xz - vec2(0, e))) - sea;
  bool land = h > 0.;
  bool edge = any(notEqual(greaterThan(n, vec4(0.)), bvec4(land)));
  vec2 g = vec2(n.x - n.y, n.z - n.w) / (2. * e);
  vec2 move = h * g / max(dot(g, g), 1e-6);
  oSeed = edge ? worldUV(xz - move * min(1., e / max(length(move), 1e-6))) : vec2(9.);
  oMask = vec4(land ? 0. : 1., clamp(-h / 1.5, 0., 1.), 0., 0.);
}`;

const JUMP_FS = /* glsl */ `
uniform sampler2D uSeed;
uniform vec2 uStep;
in vec2 vUv;
out vec2 o;
void main() {
  vec2 best = vec2(9.);
  float d = 1e9;
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec2 s = textureLod(uSeed, vUv + vec2(x, y) * uStep, 0.).rg, v = s - vUv;
#ifdef TILED
    v -= round(v);
#endif
    float q = s.x > 8. ? 1e8 : dot(v, v);
    if (q < d) { d = q; best = s; }
  }
  o = best;
}`;

/**
 * Jump flood: spreads the seeds of `src` (texture uv of the nearest feature, 9 where there is none) up to
 * `reach` texels. `pair` are two rg32f targets; returns the texture holding the result.
 */
export function jumpFlood(ctx, src, pair, reach, tiled = false) {
  let tex = src, i = 0;
  const prog = ctx.program('jump-flood', FULLSCREEN_VS, JUMP_FS, tiled ? { TILED: 1 } : undefined).use();
  for (let step = reach; step >= 1; step /= 2) {
    pair[i].bind();
    prog.set({ uSeed: tex, uStep: [step / pair[i].w, step / pair[i].h] });
    drawFullscreen(ctx.gl);
    tex = pair[i].color[0];
    i ^= 1;
  }
  return tex;
}

// Exposure to the waves: how many compass directions lead to deep water (about half on a straight beach, few in an
// inlet, none in a pond), how much bars and reefs on the way take off, and whether the open sea gets here at all.
const OPEN_FS = /* glsl */ `
#include <world>
uniform sampler2D uSeed;
uniform sampler2D uMask;   // r: 1 at sea, 0 on land; g: depth, 1 from 1.5 m
uniform sampler2D uAccess; // r: wave energy left on the way from the open sea; g: 1 at sea
in vec2 vUv;
out vec4 o;
void main() {
  vec2 xz = (vUv - .5) * uWorld.x, from = xz, bank = xz;
  if (heightAt(xz) > uWave.x) {
    // On land, look out from just off the nearest waterline.
    from = (textureLod(uSeed, vUv, 0.).rg - .5) * uWorld.x;
    vec2 out_ = from - xz;
    out_ /= max(length(out_), .01);
    bank = from + out_;
    from += out_ * 2.5;
  }
  vec4 rays[16]; // direction, how open it is, how much of a wave passes the shallows on it
  vec2 sea = vec2(0.);
  float open = 0.;
  for (int i = 0; i < 16; i++) {
    float a = float(i) * TAU / 16., dry = 0., pass = 1., deepest = 0.;
    vec2 dir = vec2(cos(a), sin(a));
    float last = 0.;
    for (float r = 1.; r < 50.; r += max(1.2, r * .18)) {
      vec2 q = from + dir * r;
      if (any(greaterThan(abs(q), vec2(uWorld.x * .5)))) break;
      vec2 m = textureLod(uMask, worldUV(q), log2(max(r * .25, 2.))).rg;
      dry += (r - last) * smoothstep(.75, .05, m.r);
      last = r;
      // Ground that rises again further out breaks the waves: a quarter gets past a dry bar, half past one 0.3 m down.
      float left = mix(.25, .5, min(m.g / .2, 1.)) + .5 * max((m.g - .2) / .8, 0.);
      pass = min(pass, mix(1., left, smoothstep(.06, .3, deepest - m.g)));
      deepest = max(deepest, m.g);
    }
    float free = exp(-dry / 5.);
    rays[i] = vec4(dir, free, pass);
    sea += dir * free;
    open += free;
  }
  // Waves come in square to the beach, so what lies straight ahead shelters most.
  sea /= max(length(sea), 1e-3);
  float through = 0., all_ = 0.;
  for (int i = 0; i < 16; i++) {
    float ahead = max(dot(rays[i].xy, sea), 0.), share = ahead * ahead * rays[i].z;
    through += share * rays[i].w;
    all_ += share;
  }
  vec2 reached = texture(uAccess, worldUV(bank)).rg;
  float access = min(reached.r / max(reached.g, .05), 1.);
  // Inside a narrow channel nearly every direction is closed; there only the way from its mouth counts.
  float wide = mix(1., smoothstep(.10, .36, open / 16.), smoothstep(.75, 1., access));
  o = vec4(access * wide * min(through / max(all_, 1e-3) / .8, 1.));
}`;

const FIELD_FS = /* glsl */ `
#include <world>
uniform sampler2D uSeed;
uniform sampler2D uOpen;
in vec2 vUv;
out vec4 o;
void main() {
  vec2 xz = (vUv - .5) * uWorld.x;
  float h = heightAt(xz) - uWave.x;
  vec2 seed = (texture(uSeed, vUv).rg - .5) * uWorld.x, v = xz - seed;
  // Distance to the tangent of the waterline: single seed points would make it scalloped close by.
  vec2 g = vec2(heightAt(seed + vec2(.3, 0)) - heightAt(seed - vec2(.3, 0)), heightAt(seed + vec2(0, .3)) - heightAt(seed - vec2(0, .3)));
  g /= max(length(g), 1e-5);
  float d = min(length(vec2(dot(v, g), max(abs(dot(v, vec2(-g.y, g.x))) - .4, 0.))), 200.);
  // Inland of a beach the ground may rise to a cliff; the way up to there is no steeper than the beach at the waterline.
  float slope = 0., foot = 0.;
  for (int i = 0; i < 10; i++) {
    float a = float(i) * 2.39996, r = sqrt((float(i) + .5) / 10.);
    vec2 at = vec2(cos(a), sin(a)) * r * 2.5;
    slope += length(surfAt(xz + at).rg);
    foot += length(surfAt(seed + at).rg);
  }
  if (h > 0.) slope = min(slope, foot);
  o = vec4(h > 0. ? -d : d, 0., texture(uOpen, vUv).r, clamp(slope / 10., .04, 3.));
}`;

const BLUR_FS = /* glsl */ `
uniform sampler2D uField;
uniform vec2 uDir;
uniform float uFirst;
in vec2 vUv;
out vec4 o;
void main() {
  vec4 c = texture(uField, vUv);
  vec4 sum = vec4(0.);
  vec2 w = vec2(0.);
  for (int i = -7; i <= 7; i++) {
    float k = exp(-float(i * i) / 18.), t = exp(-float(i * i) / 1.2);
    vec4 s = texture(uField, vUv + uDir * float(i) * 2.);
    sum += vec4(t * texture(uField, vUv + uDir * float(i) * .5).r, k * vec3(uFirst > .5 ? s.r : s.g, s.ba));
    w += vec2(t, k);
  }
  // On flatter beaches than one in ten the run-up would reach, and race, too far.
  o = vec4(sum.r / w.x, sum.gb / w.y, max(sum.a / w.y, uFirst > .5 ? 0. : .1));
}`;

/**
 * Follows the sea in from the edge of the map on a coarse grid. The returned function gives pairs of bytes: wave
 * energy left at each cell, and 255 at sea; or null while no cell has changed between land and sea.
 * Narrow channels lose energy with distance from their mouth; ponds get none.
 */
function createFlood({ heights, res, size }) {
  const N = FLOOD_RES, STEP = res / N, A = 5, B = 7, FAR = 60000; // a step to a side costs 5, to a corner 7
  const land = new Uint8Array(N * N).fill(2);
  const room = new Uint16Array(N * N); // way to the nearest land
  const way = new Uint16Array(N * N); // way from the last place wide enough for full waves
  const out = new Uint8Array(N * N * 2);
  const metre = (A * N) / size, wide = WIDE * metre;
  const energy = Uint8Array.from({ length: 256 }, (_, d) => 255 * Math.min(1, 5 ** ((2 * WIDE - d / metre) / (8 - WIDE)))); // a fifth is left 8 m in
  let x0, x1, z0, z1; // cells around all land; the sea outside is open
  /** One sweep over `way`, forward (s = 1) or backward (s = -1); true if anything got closer to the sea. */
  const sweep = (s) => {
    let moved = false;
    for (let j = z0; j <= z1; j++)
      for (let i = x0, o = s > 0 ? j * N + x0 : (z0 + z1 - j) * N + x1; i <= x1; i++, o += s) {
        const old = way[o];
        if (old === 0 || land[o]) continue;
        const a = way[o - s], b = way[o - s * N], c = way[o - s * (N + 1)], e = way[o - s * (N - 1)];
        const d = room[o] >= wide && !(a && b && c && e) ? 0 : Math.min(a + A, b + A, c + B, e + B);
        if (d >= old) continue;
        way[o] = d;
        moved = true;
      }
    return moved;
  };
  return (sea) => {
    let changed = false;
    x0 = z0 = N;
    x1 = z1 = 0;
    for (let j = 0, o = 0; j < N; j++)
      for (let i = 0, h = j * STEP * res + (STEP / 2) * (res + 1); i < N; i++, o++, h += STEP) {
        const dry = heights[h] + heights[h - res - 1] >= 2 * sea ? 1 : 0;
        if (dry !== land[o]) changed = true;
        land[o] = dry;
        if (!dry) continue;
        if (i < x0) x0 = i;
        if (i > x1) x1 = i;
        if (j < z0) z0 = j;
        z1 = j;
      }
    if (!changed) return null;
    x0 = Math.max(x0 - WIDE, 1);
    z0 = Math.max(z0 - WIDE, 1);
    x1 = Math.min(x1 + WIDE, N - 2);
    z1 = Math.min(z1 + WIDE, N - 2);
    way.fill(0);
    room.fill(wide);
    // Distance to land by two sweeps.
    for (let j = z0; j <= z1; j++)
      for (let i = x0, o = j * N + x0; i <= x1; i++, o++) {
        way[o] = FAR;
        room[o] = land[o] ? 0 : Math.min(wide, room[o - 1] + A, room[o - N] + A, room[o - N - 1] + B, room[o - N + 1] + B);
      }
    for (let j = z1; j >= z0; j--)
      for (let i = x1, o = j * N + x1; i >= x0; i--, o--) if (room[o]) room[o] = Math.min(room[o], room[o + 1] + A, room[o + N] + A, room[o + N + 1] + B, room[o + N - 1] + B);
    for (let s = 1; sweep(s); s = -s);
    out.fill(255);
    for (let j = z0; j <= z1; j++)
      for (let i = x0, o = j * N + x0; i <= x1; i++, o++) {
        out[o * 2] = energy[Math.min(way[o], 255)];
        if (land[o]) out[o * 2 + 1] = 0;
      }
    return out;
  };
}

export default function create(ctx) {
  const { gl, shared, terrain, params } = ctx;
  const seeds = [0, 1].map(() => new Target(gl, { w: RES, h: RES, color: ['rg32f'], filter: 'nearest' }));
  const first = new Target(gl, { w: RES, h: RES, color: ['rg32f', 'rg8'], filter: 'nearest' });
  const mask = new Target(gl, { w: RES, h: RES, color: ['rg8'], mips: true });
  const open = new Target(gl, { w: OPEN_RES, h: OPEN_RES, color: ['r8'] });
  const flood = createFlood(terrain);
  const accessTex = createTexture(gl, { w: FLOOD_RES, h: FLOOD_RES, format: 'rg8' });
  const fields = [0, 1].map(() => new Target(gl, { w: RES, h: RES, color: ['rgba16f'] }));
  shared.uShoreTex = fields[0].color[0];

  const pass = (target, name, fs, uniforms) => {
    target.bind();
    ctx.program(name, FULLSCREEN_VS, fs).use().set(uniforms || {});
    drawFullscreen(gl);
  };

  function rebuild() {
    const access = flood(params.tide);
    if (access) updateTexture(gl, accessTex, access, 0, 0, FLOOD_RES, FLOOD_RES);
    setState(gl, { depth: false, write: false });
    pass(first, 'shore-seed', SEED_FS);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, first.fbo);
    gl.readBuffer(gl.COLOR_ATTACHMENT1);
    gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, mask.fbo);
    gl.blitFramebuffer(0, 0, RES, RES, 0, 0, RES, RES, gl.COLOR_BUFFER_BIT, gl.NEAREST);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, first.fbo);
    gl.readBuffer(gl.COLOR_ATTACHMENT0);
    generateMips(gl, mask.color[0]);
    const nearest = jumpFlood(ctx, first.color[0], seeds, RES / 2);
    pass(open, 'shore-open', OPEN_FS, { uSeed: nearest, uMask: mask.color[0], uAccess: accessTex });
    pass(fields[0], 'shore-field', FIELD_FS, { uSeed: nearest, uOpen: open.color[0] });
    pass(fields[1], 'shore-blur', BLUR_FS, { uField: fields[0].color[0], uDir: [1 / RES, 0], uFirst: 1 });
    pass(fields[0], 'shore-blur', BLUR_FS, { uField: fields[1].color[0], uDir: [0, 1 / RES], uFirst: 0 });
  }

  let stale = true;
  terrain.onChange((rect) => (stale ||= rect.height));
  params.on((key) => (stale ||= key === 'tide'));
  return {
    name: 'shore',
    prepass() {
      if (stale) rebuild();
      stale = false;
    },
  };
}
