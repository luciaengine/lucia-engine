// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk, drawFullscreen, FULLSCREEN_VS, setState, Target } from '../core/gl.js';
import { clamp } from '../core/math.js';

// Interactive ripples: a small wave equation on a window that follows the camera focus. It sleeps when the sea is still.
const RES = 512;
const STEP = 1 / 60;
const LIFE = 7; // seconds until a splash has faded for good
const MAX_DROPS = 12;
const STIR = 0.28; // seconds between splashes while the seabed is being reshaped

chunk('ripples', /* glsl */ `
#include <noise>
uniform sampler2D uRippleTex; // r: surface offset (m), g: its previous value
uniform vec4 uRippleWin;      // window centre xz, 1 / size, 1 while anything moves
// x: height (m), yz: its slope along world x and z, w: how fast it rises (m/s). Smooth between the cells of the simulation.
vec4 rippleState(vec2 xz) {
  if (uRippleWin.w < .5) return vec4(0.);
  vec2 uv = (xz - uRippleWin.xy) * uRippleWin.z + .5, m = min(uv, 1. - uv);
  if (min(m.x, m.y) <= 0.) return vec4(0.);
  vec2 st = uv * ${RES}., i = floor(st), f = st - i;
  mat3x2 w = mat3x2(.5 * (1. - f) * (1. - f), .5 + f * (1. - f), .5 * f * f), g = mat3x2(f - 1., 1. - 2. * f, f);
  vec4 sum = vec4(0.);
  for (int k = 0; k < 9; k++) {
    int a = k % 3, b = k / 3;
    vec2 h = textureLod(uRippleTex, (i + vec2(a, b) - .5) / ${RES}., 0.).rg;
    sum += vec4(h.r * vec3(w[a].x * w[b].y, g[a].x * w[b].y, w[a].x * g[b].y), (h.r - h.g) * w[a].x * w[b].y);
  }
  return sum * vec4(1., vec2(${RES}. * uRippleWin.z), ${1 / STEP}.) * smoothstep(0., .06, min(m.x, m.y));
}
vec3 rippleAt(vec2 xz) { return rippleState(xz).xyz; }
// Finer rings riding on the outer flank of every ring, and finer ones between them from closer by: 0..1. px: metres per pixel.
float ringlets(vec2 p, float px) {
  if (uRippleWin.w < .5 || px > .012) return 0.;
  vec4 s = rippleState(p);
  // Height and slope together tell how far a point has turned from the crest (0) to the trough (PI), whatever the size of the wave.
  const float TURNS = 8.; // radians per metre in a ring of common size
  float steep = length(s.yz) / TURNS, size = length(vec2(s.x, steep));
  if (size < .0008) return 0.;
  float turn = atan(steep, s.x) / PI, line = 0.;
  float outer = smoothstep(.1, .6, s.w / (size * TURNS));
  for (int i = 0; i < 2; i++) {
    float count = i == 0 ? 5. : 15., seen = i == 0 ? smoothstep(.012, .006, px) : smoothstep(.0045, .002, px) * .55;
    float at = turn * count, off = abs(fract(at + .5) - .5) * PI / (TURNS * count);
    // Each ring is broken in its own places.
    float dab = textureLod(uDabTex, p / 2.3 + floor(at + .5) * .19, 2.).r;
    line = max(line, (1. - smoothstep(px * .4, px * 1.5, off)) * step(.5, at) * seen * smoothstep(.46, .62, dab));
  }
  return line * outer * smoothstep(1., .15, turn) * smoothstep(.0008, .005, size);
}
`);

const FS = /* glsl */ `
#include <world>
uniform sampler2D uPrev;
uniform vec4 uFrom; // window of uPrev: centre, 1 / size
uniform vec4 uTo;   // window being written: centre, size
uniform vec4 uDrops[${MAX_DROPS}]; // xz, radius, strength
uniform int uDropCount;
in vec2 vUv;
out vec4 o;
void main() {
  vec2 xz = uTo.xy + (vUv - .5) * uTo.z, uv = (xz - uFrom.xy) * uFrom.z + .5;
  bool known = all(greaterThan(uv, vec2(0.))) && all(lessThan(uv, vec2(1.)));
  float cell = uTo.z / ${RES}.;
  float depth = uWave.x - max(heightAt(xz), objectTop(xz));
  if (depth < -.02) { o = vec4(0.); return; }
  vec2 s = known ? textureLod(uPrev, uv, 0.).rg : vec2(0.);
  float e = cell * uFrom.z, sum = 0.;
  if (known) sum = textureLod(uPrev, uv + vec2(e, 0), 0.).r + textureLod(uPrev, uv - vec2(e, 0), 0.).r + textureLod(uPrev, uv + vec2(0, e), 0.).r + textureLod(uPrev, uv - vec2(0, e), 0.).r;
  // Waves run at about 1.7 m/s and slow down over the shallows; the scheme stays stable below .5.
  float speed = min(1.7 * sqrt(clamp(depth / .6, .12, 1.)) * ${STEP.toFixed(6)} / cell, .68);
  float next = 2. * s.r - s.g + speed * speed * (sum - 4. * s.r);
  next = mix(next, sum * .25, .004) * .992;
  vec2 rim = smoothstep(vec2(0.), vec2(.05), min(vUv, 1. - vUv));
  next *= mix(.9, 1., min(rim.x, rim.y));
  for (int i = 0; i < uDropCount; i++) {
    float r = distance(xz, uDrops[i].xy) / uDrops[i].z;
    next -= uDrops[i].w * (1. - r * r) * exp(-r * r * 1.6);
  }
  next = clamp(next, -.35, .35);
  o = vec4(next, s.r, 0., 0.);
}`;

export default function create(ctx) {
  const { gl, shared, terrain } = ctx;
  const format = ctx.linearFloat ? 'rg32f' : 'rg16f'; // the water samples it with linear filtering
  let front = new Target(gl, { w: RES, h: RES, color: [format] });
  let back = new Target(gl, { w: RES, h: RES, color: [format] });
  const prog = ctx.program('ripples', FULLSCREEN_VS, FS);
  const drops = [];
  const view = new Float32Array(4); // uRippleWin, handed to the water shader
  let from = null, awake = 0, owed = 0, clock = ctx.time, last = -Infinity; // last: time of the latest splash
  let drawn = false; // whether the program has been used at all

  const sleep = () => {
    awake = owed = view[3] = 0;
    from = null;
    drops.length = 0;
  };
  const clear = () => {
    for (const t of [front, back]) {
      t.bind();
      gl.clearColor(0, 0, 0, 0);
      gl.clear(gl.COLOR_BUFFER_BIT);
    }
  };
  // The window grows in powers of two with distance and moves in whole cells, so scrolling never blurs the waves.
  const windowNow = () => {
    const { target, dist } = ctx.camera.pose;
    const size = 40 * 2 ** clamp(Math.ceil(Math.log2(dist / 26)), 0, 3), cell = (size / RES) * 8;
    return [Math.round(target[0] / cell) * cell, Math.round(target[2] / cell) * cell, size];
  };
  const step = () => {
    const to = windowNow(), src = from || to;
    setState(gl, { depth: false, write: false });
    back.bind();
    prog.use().set({ uPrev: front.color[0], uFrom: [src[0], src[1], 1 / src[2], 0], uTo: [...to, 0], uDropCount: drops.length });
    if (drops.length) prog.set({ uDrops: drops.flat() });
    drawFullscreen(gl);
    drops.length = 0;
    from = to;
    [front, back] = [back, front];
    drawn = true;
  };

  const ripples = {
    name: 'ripples',
    window: view,
    /** Pushes the surface down at (x, z): radius in metres, strength about 0.02 (a pebble) to 0.2 (a boulder), metres. */
    splash(x, z, radius = 0.4, strength = 0.06) {
      last = ctx.time;
      if (drops.length < MAX_DROPS) drops.push([x, z, Math.max(radius, 0.12), strength]);
    },
    prepass(dt) {
      const jump = Math.abs(ctx.time - clock) > 0.25;
      clock = ctx.time;
      // One step of calm water behind the veil, because some drivers compile a shader only when it first draws.
      if (!drawn) {
        step();
        return sleep();
      }
      // A frozen or relocated clock starts from calm water, which keeps still frames reproducible.
      if (jump || (!dt && !awake)) return sleep();
      if (!dt || (!drops.length && awake <= 0)) return;
      if (drops.length) {
        if (awake <= 0) clear();
        awake = LIFE;
      }
      awake -= dt;
      if (awake <= 0) return sleep();
      owed = Math.min(owed + dt, STEP * 4);
      while (owed > STEP * 0.99) {
        owed -= STEP;
        step();
      }
      if (!from) return;
      shared.uRippleTex = front.color[0];
      view.set([from[0], from[1], 1 / from[2], 1]);
    },
  };

  // Reshaping the seabed stirs the water a little, unless something splashed just now. Whole-map changes
  // (new island, undo of everything) do not.
  terrain.onChange(({ x0, z0, x1, z1, height }) => {
    if (height === false || Math.abs(ctx.time - last) < STIR) return;
    const r = Math.max(x1 - x0, z1 - z0) / 2, x = (x0 + x1) / 2, z = (z0 + z1) / 2;
    if (r > 30 || terrain.heightAt(x, z) > ctx.params.tide + 0.3) return;
    const a = Math.random() * 6.283, q = Math.random() * r * 0.6;
    ripples.splash(x + Math.cos(a) * q, z + Math.sin(a) * q, clamp(r * 0.3, 0.3, 1.6), 0.004);
  });
  return ripples;
}
