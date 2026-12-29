// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { createTexture, drawFullscreen, FULLSCREEN_VS, setState, Target, updateTexture } from '../core/gl.js';
import { clamp, lerp, normalize, rng, smoothstep, TAU } from '../core/math.js';
import { blur, crag, generateIsland, noise } from './island.js';

export const SIZE = 256; // metres across, centred on the origin
export const RES = 1024; // height samples per side
export const SEABED = -9.5; // level at and beyond the map border
export const PEAK = 38; // highest ground
const PAINT_RES = 512; // painted cover, 0.5 m cells
const STEPS = 1024; // heights rest on a 1/1024 m grid, so saves are exact
const TILE = 512, TILE_SPAN = 64; // brush pattern texture and the metres it covers
const PAINT_CHANNEL = { 'paint-sand': 0, 'paint-grass': 1, 'paint-rock': 2, 'paint-auto': -1, clear: 3 };
const LUMPS = 32; // cells across the coarse grid on which the raising brush is shaped
const CROWN = 0.42; // share of a pile's height over which its summit is rounded
const PATCH = 0.5, PATCHES = SIZE / PATCH + 1; // squares in metres between whose corners rest slopes are interpolated, and corners per side
const SWEEP = 36000; // texels of sliding ground one brush step may work through
const PATIENCE = 2; // seconds a digging brush rests at the bottom of a new pond before it goes deeper
const CREASE = 0.02; // metres a texel of loose ground may stand out from those around it, more under a small brush

const VERGE = 0.6; // metres over which turf looks ahead for a drop, so that it ends in an even line before the rim of a cliff

// Automatic cover, then the user's paint on top. `Terrain.coverAt` is the same rule on the CPU.
const SURF_FS = /* glsl */ `
#include <world>
uniform sampler2D uBrushTile;
uniform sampler2D uPaintTex;
in vec2 vUv;
out vec4 o;
vec2 slopeOver(vec2 xz, float e) {
  return vec2(heightAt(xz + vec2(e, 0)) - heightAt(xz - vec2(e, 0)), heightAt(xz + vec2(0, e)) - heightAt(xz - vec2(0, e))) / (2. * e);
}
void main() {
  vec2 xz = (vUv - .5) * uWorld.x;
  vec2 g = slopeOver(xz, uWorld.x / uWorld.z);
  float h = heightAt(xz), s = length(g);
  float a = texture(uBrushTile, xz / ${TILE_SPAN}.).r, b = texture(uBrushTile, xz.yx / 149.).r, n = a * .6 + b * .4;
  float line = 1.1 + .85 * n;
  float grass = smoothstep(-.07, .07, h - line) * (1. - smoothstep(1., 1.2, s + (n - .5) * .4)) * (1. - smoothstep(1.1, 1.8, length(slopeOver(xz, ${VERGE}))));
  grass *= 1. - .7 * smoothstep(.62, .68, a) * smoothstep(.42, .6, s + (b - .5) * .3);
  float rock = smoothstep(1.08, 1.35, s + (n - .5) * .4);
  vec3 p = texture(uPaintTex, vUv).rgb;
  p = smoothstep(.4, .6, p + (a - .5) * 2.4 * p * (1. - p));
  rock = mix(rock * (1. - max(p.r, p.g)), 1., p.b);
  grass = mix(grass * (1. - p.r), 1., p.g) * (1. - p.b);
  o = vec4(g, grass, rock);
}`;

/** Overlapping dry-brush dabs of random value: gives cover borders and brush rims their painted irregularity. */
function brushTile() {
  const f = new Float32Array(TILE * TILE).fill(0.5), r = rng(77), k = TILE / TILE_SPAN;
  for (const [count, long, wide, opacity] of [[90, 7, 4, 0.75], [420, 2.6, 1.1, 0.6], [900, 1.1, 0.42, 0.45]])
    for (let n = 0; n < count; n++) {
      const cx = r() * TILE, cz = r() * TILE, a = r() * TAU, c = Math.cos(a), s = Math.sin(a), v = r();
      const l = long * k * (0.6 + 0.8 * r()), w = wide * k * (0.6 + 0.8 * r()), R = Math.ceil(l * 1.1);
      for (let j = -R; j <= R; j++)
        for (let i = -R; i <= R; i++) {
          const u = (i * c + j * s) / l, q = u * u + ((j * c - i * s + 0.25 * u * l * u) / w) ** 2;
          if (q >= 1) continue;
          const o = ((Math.floor(cz) + j) & (TILE - 1)) * TILE + ((Math.floor(cx) + i) & (TILE - 1));
          f[o] = lerp(f[o], v, opacity * smoothstep(1, 0.8, q));
        }
    }
  return Uint8Array.from(f, (v) => Math.round(v * 255));
}

// Cubic B-spline weights, matching `heightAt` in the shader.
const spline = (f, w) => {
  const g = 1 - f;
  w[0] = (g * g * g) / 6;
  w[1] = (4 - 6 * f * f + 3 * f * f * f) / 6;
  w[3] = (f * f * f) / 6;
  w[2] = 1 - w[0] - w[1] - w[3];
};
const WX = [0, 0, 0, 0], WZ = [0, 0, 0, 0];

// Land may not pile up against the edge of the map: how fast the ceiling climbs inward from the border, by texel along it.
const RIM = 60 * (RES / SIZE); // texels from the border beyond which there is no ceiling
const SHELF = Float32Array.from({ length: RES }, (_, i) => 0.3 + 0.15 * noise(i / 60, 0.5, 66));

/** Highest ground sculpting may leave at texel (i, j): below -3 m within 8 m of the border, then an uneven beach slope. */
function ceiling(i, j) {
  if (i >= RIM && j >= RIM && i < RES - RIM && j < RES - RIM) return PEAK;
  const rise = (texels, k) => {
    const d = texels * (SIZE / RES), foot = 15 - 15 * k, hill = Math.max(0, d - 18);
    return d < foot ? lerp(SEABED, -3, d / foot) : -3 + (d - foot) * k + 0.022 * hill * hill;
  };
  return Math.min(PEAK, rise(Math.min(i, RES - 1 - i), SHELF[j]), rise(Math.min(j, RES - 1 - j), SHELF[i]));
}
const CEILING = Float32Array.from({ length: RES * RES }, (_, o) => ceiling(o % RES, (o / RES) | 0));

/** 1 for brushes that model a rock pool or an islet, 0 for those that make hills. */
const smallness = (radius) => smoothstep(6, 2, radius);

/** Every tool fades out toward the edge of the map. */
const nearBorder = (i, j) => smoothstep(0, 14 * (RES / SIZE), Math.min(i, j, RES - 1 - i, RES - 1 - j));

/** Texels that really changed during one brush step. */
class Extent {
  constructor() {
    this.reset();
  }
  reset() {
    this.x0 = this.z0 = RES;
    this.x1 = this.z1 = -1;
  }
  add(i, j) {
    if (i < this.x0) this.x0 = i;
    if (i > this.x1) this.x1 = i;
    if (j < this.z0) this.z0 = j;
    if (j > this.z1) this.z1 = j;
  }
  merge({ x0, z0, x1, z1 }) {
    if (x1 >= x0) this.add(x0, z0), this.add(x1, z1);
  }
}
const changed = new Extent();

/** The editable heightfield. CPU arrays are the source of truth; `flush()` mirrors edits to the GPU once per frame. */
export class Terrain {
  constructor(ctx, seed) {
    this.ctx = ctx;
    this.res = RES;
    this.size = SIZE;
    this.cell = SIZE / RES;
    this.heights = new Float32Array(RES * RES);
    this.base = new Float32Array(RES * RES); // heights as of the last history entry; `history.js` keeps it current
    this.paintRes = PAINT_RES;
    this.paint = new Uint8Array(PAINT_RES * PAINT_RES * 4); // painted sand, grass, rock, and where tufts were cleared (0..255); all zero = automatic cover
    this.tile = brushTile();
    this.lump = new Float32Array((LUMPS + 1) ** 2); // brush weights of `brushPile`, and one row of them
    this.lumpRow = new Float32Array(LUMPS + 1);
    this.listeners = new Set();
    this.dirty = null; // texels not yet on the GPU
    this.moved = this.painted = false; // whether heights or paint changed there
    this.edited = null; // texels changed since the last history entry
    this.stroke = 0; // strokes so far; each one shapes its hills and hollows differently
    this.hub = null; // where the brush is, how wide it was and on what ground it stood when the stroke began, and for how long it has stayed near one spot
    this.flow = null; // where loose ground is moving, the pile it belongs to and how far the sweep over it has come
    this.slopes = new Float32Array(RES * RES); // rest slope of loose ground in this stroke, filled in where it is used; 0 = not yet known
    this.corners = new Float32Array(PATCHES * PATCHES); // the same at the corners from which `slopes` is interpolated
    this.profile = new Float32Array(800); // share of it that applies at heights from -10 to 40 m, 16 steps per metre
    this.strata = new Float32Array(800); // the terraces, by the same steps
    this.blocks = new Uint8Array(RES * RES * 4); // rock pattern of the cliff brush in this stroke, filled in where it is used; 0 = not yet known
    const { gl, shared } = ctx;
    shared.uHeightTex = createTexture(gl, { w: RES, h: RES, format: gl.getExtension('OES_texture_float_linear') ? 'r32f' : 'r16f' });
    this.paintTex = createTexture(gl, { w: PAINT_RES, h: PAINT_RES });
    this.tileTex = createTexture(gl, { w: TILE, h: TILE, format: 'r8', wrap: 'repeat', data: this.tile });
    this.surf = new Target(gl, { w: RES, h: RES, color: ['rgba16f'] });
    shared.uSurfTex = this.surf.color[0];
    this.generate(seed);
    this.base.set(this.heights);
  }

  generate(seed) {
    this.seed = seed;
    generateIsland(this.heights, RES, SIZE, seed);
    this.paint.fill(0);
    this.settle(0, 0, RES, RES);
    this.touch(0, 0, RES, RES);
    this.touch(0, 0, RES, RES, true);
  }

  /** Rounds heights in texels [x0,x1) x [z0,z1) to the storage grid (under a millimetre); true if any moved. */
  settle(x0, z0, x1, z1) {
    const h = this.heights;
    let moved = false;
    for (let j = z0; j < z1; j++)
      for (let o = j * RES + x0, end = j * RES + x1; o < end; o++) {
        const v = Math.round(h[o] * STEPS) / STEPS;
        moved ||= v !== h[o];
        h[o] = v;
      }
    return moved;
  }

  /** Marks heights, or else paint, of texels [x0,x1) x [z0,z1) as changed. */
  touch(x0, z0, x1, z1, paint = false) {
    x0 = clamp(Math.floor(x0), 0, RES); z0 = clamp(Math.floor(z0), 0, RES);
    x1 = clamp(Math.ceil(x1), 0, RES); z1 = clamp(Math.ceil(z1), 0, RES);
    if (x1 <= x0 || z1 <= z0) return;
    if (paint) this.painted = true;
    else this.moved = true;
    const grow = (d) => (d ? [Math.min(d[0], x0), Math.min(d[1], z0), Math.max(d[2], x1), Math.max(d[3], z1)] : [x0, z0, x1, z1]);
    this.dirty = grow(this.dirty);
    this.edited = grow(this.edited);
  }

  /**
   * `fn({ x0, z0, x1, z1, height })` runs after edits reach the GPU, with the changed area in metres.
   * `height` is false when only the painted material changed.
   */
  onChange(fn) {
    this.listeners.add(fn);
  }

  /** Uploads pending edits and refreshes slope/cover maps. */
  flush() {
    if (!this.dirty) return;
    const { ctx, moved, painted } = this;
    const { gl, shared } = ctx;
    const [x0, z0, x1, z1] = this.dirty;
    this.dirty = null;
    this.moved = this.painted = false;
    if (moved) updateTexture(gl, shared.uHeightTex, this.heights, x0, z0, x1 - x0, z1 - z0);
    if (painted) {
      const k = PAINT_RES / RES, px = Math.floor(x0 * k), pz = Math.floor(z0 * k);
      updateTexture(gl, this.paintTex, this.paint, px, pz, Math.ceil(x1 * k) - px, Math.ceil(z1 * k) - pz);
    }
    this.surf.bind();
    setState(gl, { depth: false, write: false });
    ctx.program('surface-maps', FULLSCREEN_VS, SURF_FS).use().set({ uBrushTile: this.tileTex, uPaintTex: this.paintTex });
    drawFullscreen(gl);
    const w = (i) => i * this.cell - SIZE / 2;
    const rect = { x0: w(x0), z0: w(z0), x1: w(x1), z1: w(z1), height: moved };
    this.listeners.forEach((fn) => fn(rect));
  }

  /** Bilinear height in metres; outside the map returns the seabed level. */
  heightAt(x, z) {
    const u = (x / SIZE + 0.5) * RES - 0.5, v = (z / SIZE + 0.5) * RES - 0.5;
    const i = Math.floor(u), j = Math.floor(v);
    if (i < 0 || j < 0 || i >= RES - 1 || j >= RES - 1) return SEABED;
    const h = this.heights, o = j * RES + i, fx = u - i, fz = v - j;
    return lerp(lerp(h[o], h[o + 1], fx), lerp(h[o + RES], h[o + RES + 1], fx), fz);
  }

  normalAt(x, z, e = 0.5) {
    return normalize([this.heightAt(x - e, z) - this.heightAt(x + e, z), 2 * e, this.heightAt(x, z - e) - this.heightAt(x, z + e)]);
  }

  /** Steepness as rise over run. */
  slopeAt(x, z, e = 0.5) {
    return Math.hypot(this.heightAt(x + e, z) - this.heightAt(x - e, z), this.heightAt(x, z + e) - this.heightAt(x, z - e)) / (2 * e);
  }

  /** Height as the shaders see it (B-spline filtered). */
  smoothAt(x, z) {
    const u = (x / SIZE + 0.5) * RES - 0.5, v = (z / SIZE + 0.5) * RES - 0.5, i = Math.floor(u), j = Math.floor(v);
    if (i < 1 || j < 1 || i >= RES - 2 || j >= RES - 2) return SEABED;
    spline(u - i, WX);
    spline(v - j, WZ);
    let sum = 0;
    for (let b = 0, o = (j - 1) * RES + i - 1; b < 4; b++, o += RES)
      sum += WZ[b] * (this.heights[o] * WX[0] + this.heights[o + 1] * WX[1] + this.heights[o + 2] * WX[2] + this.heights[o + 3] * WX[3]);
    return sum;
  }

  /** Brush pattern 0..1 with one tile spanning `span` metres. */
  patternAt(x, z, span = TILE_SPAN) {
    const u = (x / span) * TILE - 0.5, v = (z / span) * TILE - 0.5, i = Math.floor(u), j = Math.floor(v), fx = u - i, fz = v - j, m = TILE - 1, t = this.tile;
    const a = (j & m) * TILE, b = ((j + 1) & m) * TILE, l = i & m, r = (i + 1) & m;
    return lerp(lerp(t[a + l], t[a + r], fx), lerp(t[b + l], t[b + r], fx), fz) / 255;
  }

  /** [grass, rock] cover, each 0..1. */
  coverAt(x, z) {
    const slopeOver = (e) => Math.hypot(this.smoothAt(x + e, z) - this.smoothAt(x - e, z), this.smoothAt(x, z + e) - this.smoothAt(x, z - e)) / (2 * e);
    const h = this.smoothAt(x, z), s = slopeOver(this.cell);
    const a = this.patternAt(x, z), b = this.patternAt(z, x, 149), n = a * 0.6 + b * 0.4;
    let grass = smoothstep(-0.07, 0.07, h - 1.1 - 0.85 * n) * (1 - smoothstep(1, 1.2, s + (n - 0.5) * 0.4)) * (1 - smoothstep(1.1, 1.8, slopeOver(VERGE)));
    grass *= 1 - 0.7 * smoothstep(0.62, 0.68, a) * smoothstep(0.42, 0.6, s + (b - 0.5) * 0.3);
    let rock = smoothstep(1.08, 1.35, s + (n - 0.5) * 0.4);
    const u = clamp((x / SIZE + 0.5) * PAINT_RES - 0.5, 0, PAINT_RES - 1.001), v = clamp((z / SIZE + 0.5) * PAINT_RES - 0.5, 0, PAINT_RES - 1.001);
    const i = u | 0, j = v | 0, fx = u - i, fz = v - j, o = (j * PAINT_RES + i) * 4, P = this.paint, down = PAINT_RES * 4;
    const layer = (c) => {
      const p = lerp(lerp(P[o + c], P[o + 4 + c], fx), lerp(P[o + down + c], P[o + down + 4 + c], fx), fz) / 255;
      return p && smoothstep(0.4, 0.6, p + (a - 0.5) * 2.4 * p * (1 - p));
    };
    const sand = layer(0), green = layer(1), stone = layer(2);
    rock = lerp(rock * (1 - Math.max(sand, green)), 1, stone);
    grass = lerp(grass * (1 - sand), 1, green) * (1 - stone);
    return [grass, rock];
  }

  grassAt(x, z) {
    return this.coverAt(x, z)[0];
  }

  rockAt(x, z) {
    return this.coverAt(x, z)[1];
  }

  /** First hit of a ray with the ground, or null. */
  raycast(origin, dir, maxDist = 900) {
    let t = 0, prev = 0;
    if (origin[1] > PEAK + 2 && dir[1] < 0) t = prev = (PEAK + 2 - origin[1]) / dir[1];
    while (t < maxDist) {
      const x = origin[0] + dir[0] * t, y = origin[1] + dir[1] * t, z = origin[2] + dir[2] * t;
      const gap = y - this.heightAt(x, z);
      if (gap < 0) {
        let a = prev, b = t;
        for (let i = 0; i < 14; i++) {
          const m = (a + b) / 2;
          if (origin[1] + dir[1] * m < this.heightAt(origin[0] + dir[0] * m, origin[2] + dir[2] * m)) b = m;
          else a = m;
        }
        return [origin[0] + dir[0] * b, origin[1] + dir[1] * b, origin[2] + dir[2] * b];
      }
      if (y < SEABED - 1) return null;
      prev = t;
      t += Math.max(0.08, gap * 0.35);
    }
    return null;
  }

  /** Forgets the pile of the last stroke, so the next one starts a landform of its own. */
  startStroke() {
    this.stroke++;
    this.hub = this.flow = null;
    this.slopes.fill(0);
    this.corners.fill(0);
    this.blocks.fill(0);
  }

  /** One step of letting ground that is still sliding come to rest; false once it lies still. */
  rest() {
    const { flow } = this;
    if (flow) this.slump(flow.x0, flow.z0, flow.x1, flow.z1, flow.pile);
    return !!this.flow;
  }

  /**
   * One brush step.
   * tool: 'raise' | 'lower' (strength = metres per second at the centre), 'smooth' | 'noise' | 'flatten' (strength = blend rate, 1 is brisk),
   * 'cliff' (strength as raise), 'push' (moves land by dx, dz metres; strength up to 1), 'paint-sand' | 'paint-grass' | 'paint-rock' | 'paint-auto',
   * 'clear' (no grass tufts here, until grass is painted again).
   * `level` is the height aimed at by flatten and cliff.
   */
  brush({ tool, x, z, radius, strength = 1, dt = 1 / 60, level = 0, dx = 0, dz = 0 }) {
    const hub = (this.hub ||= { x, z, radius, ground: this.heightAt(x, z), spot: [x, z], held: 0, rested: 0 });
    hub.x = x;
    hub.z = z;
    if (Math.hypot(x - hub.spot[0], z - hub.spot[1]) > radius * 0.4) {
      hub.spot = [x, z];
      hub.held = hub.rested = 0;
    }
    hub.held += dt;
    if (tool in PAINT_CHANNEL) return this.brushPaint(PAINT_CHANNEL[tool], x, z, radius, strength * dt);
    if (tool === 'raise' || tool === 'lower') return this.brushPile(tool === 'raise' ? 1 : -1, x, z, radius, strength * dt, dt);
    if (tool === 'cliff') return this.brushCliff(x, z, radius, strength * dt, level);
    if (tool === 'push') {
      const steps = Math.ceil(Math.hypot(dx, dz) / (radius * 0.2));
      for (let i = 0; i < steps; i++) this.brushLand(tool, x + dx * (i / steps - 1), z + dz * (i / steps - 1), radius, Math.min(1, strength), level, dx / steps, dz / steps);
      return;
    }
    this.brushLand(tool, x, z, radius, strength * dt, level, 0, 0);
  }

  /** Copies the block around a brush into scratch memory and fills in the soft, slightly ragged brush weights. */
  block(x, z, radius, margin) {
    const c = this.cell, ci = (x / SIZE + 0.5) * RES - 0.5, cj = (z / SIZE + 0.5) * RES - 0.5, r = radius / c;
    const i0 = clamp(Math.floor(ci - r) - margin, 0, RES - 1), i1 = clamp(Math.ceil(ci + r) + margin, 0, RES - 1);
    const j0 = clamp(Math.floor(cj - r) - margin, 0, RES - 1), j1 = clamp(Math.ceil(cj + r) + margin, 0, RES - 1);
    const w = i1 - i0 + 1, h = j1 - j0 + 1, n = w * h;
    if (!(this.scratch?.old.length >= n)) {
      const room = Math.ceil(n * 1.6); // brush blocks vary a little from step to step
      this.scratch = { old: new Float32Array(room), mask: new Float32Array(room), work: new Float32Array(room), tmp: new Float32Array(room) };
    }
    const { old, mask } = this.scratch;
    for (let j = 0, o = 0; j < h; j++) {
      const row = (j0 + j) * RES + i0;
      for (let i = 0; i < w; i++, o++) {
        old[o] = this.heights[row + i];
        const di = i0 + i - ci, dj = j0 + j - cj;
        let q = (di * di + dj * dj) / (r * r);
        mask[o] = 0;
        if (q >= 1) continue;
        q *= 1 + 0.42 * q * (this.tile[(((j0 + j) >> 1) & (TILE - 1)) * TILE + (((i0 + i) >> 1) & (TILE - 1))] / 255);
        if (q >= 1) continue;
        mask[o] = (1 - q) * (1 - q) * nearBorder(i0 + i, j0 + j);
      }
    }
    return { i0, j0, w, h };
  }

  /** Moves land about inside the brush. */
  brushLand(tool, x, z, radius, amount, level, dx, dz) {
    const c = this.cell, H = this.heights, local = tool === 'smooth' || tool === 'noise', brisk = 1 + 1.5 * smallness(radius);
    const wave = clamp(0.5 * radius, 1.3, 12); // width of the largest humps that roughening makes
    const span = Math.ceil((tool === 'noise' ? 0.23 * wave : 0.2 + 0.1 * radius) / c);
    const { i0, j0, w, h } = this.block(x, z, radius, tool === 'push' ? Math.ceil(Math.hypot(dx, dz) / c) + 3 : local ? span * 2 : 1);
    const { old, mask, work, tmp } = this.scratch;
    if (local) blur(copy(old, work, w * h), w, h, span, tmp);
    if (tool === 'push') blurMask(mask, w, h, radius > 2 ? 2 : 1, tmp);
    const depth = amount * Math.min(0.2 + 0.35 * radius, 1.6); // of the ground a pushing brush shoves along
    changed.reset();
    for (let j = 1; j < h - 1; j++)
      for (let i = 1; i < w - 1; i++) {
        const o = j * w + i, m = mask[o], a = old[o], p = (j0 + j) * RES + i0 + i;
        let v;
        if (tool === 'push') {
          // Carries what is there along, and shoves a heap of loose ground before it that leaves a hollow where it was taken up.
          const next = Math.max(0, cubic(mask, w, h, i - dx / c, j - dz / c));
          if (m <= 0 && next <= 0) continue;
          v = cubic(old, w, h, i - (amount * m * dx) / c, j - (amount * m * dz) / c) + depth * (next - m);
        } else if (m <= 0) continue;
        else if (tool === 'flatten') v = lerp(a, level, 1 - Math.exp(-8 * amount * m));
        else if (tool === 'smooth') v = lerp(a, work[o], 1 - Math.exp(-9 * brisk * amount * m));
        else v = lerp(a, work[o] + relief((i0 + i) * c, (j0 + j) * c, wave), 1 - Math.exp(-5 * brisk * amount * m)); // repeated strokes settle instead of growing spikes
        H[p] = v > a ? Math.max(a, Math.min(v, CEILING[p])) : Math.max(v, SEABED);
        if (H[p] !== a) changed.add(i0 + i, j0 + j);
      }
    this.touchChanged();
    if (tool === 'push') this.slump(i0, j0, i0 + w - 1, j0 + h - 1, { sign: 1, radius, i: (x / SIZE + 0.5) * RES, j: (z / SIZE + 0.5) * RES, reach: radius / c, top: PEAK, crown: 0 });
  }

  /**
   * Raises (sign 1) or digs (sign -1). The brush is a lumpy patch fixed to the ground, so no hill or lagoon comes out round.
   * Digging that begins on land makes a pond: held in place it gathers speed, the more ground there is above the tide, then widens to the whole
   * brush and rests at wading depth. Only holding on for `PATIENCE` seconds more digs deeper.
   */
  brushPile(sign, x, z, radius, amount, dt) {
    const c = this.cell, H = this.heights, B = this.base, L = this.lump, row = this.lumpRow, N = LUMPS + 1, seed = this.seed + this.stroke * 7;
    const ci = (x / SIZE + 0.5) * RES - 0.5, cj = (z / SIZE + 0.5) * RES - 0.5, r = radius / c, mesh = LUMPS / (2 * r), small = smallness(radius);
    const { hub } = this, { tide } = this.ctx.params, pond = sign < 0 && hub.ground > tide, held = pond ? smoothstep(0.2, 1.2, hub.held) : 0;
    const wade = Math.min(0.3 + 0.3 * radius, 1.45), peak = (1.2 + 0.25 * small) * amount;
    if (pond && this.heightAt(x, z) < tide - 0.8 * wade) hub.rested += dt;
    const bed = pond ? tide - wade - 0.5 * Math.max(0, hub.rested - PATIENCE) : SEABED, brake = pond ? 2.2 : 1.5;
    for (let b = 0, k = 0; b < N; b++)
      for (let a = 0; a < N; a++, k++) {
        const u = (2 * a) / LUMPS - 1, v = (2 * b) / LUMPS - 1, d = u * u + v * v;
        if (d >= 1) {
          L[k] = 0;
          continue;
        }
        const s = x / radius + u, t = z / radius + v, lump = noise(s / 0.75, t / 0.75, seed) + 0.2 * noise(s / 0.29, t / 0.29, seed + 8);
        const q = clamp(d * (1.25 + 0.75 * lump) + 0.25 * lump);
        L[k] = peak * (1 - q) * lerp(1 - q, 1 + q, held) * nearBorder(ci + u * r, cj + v * r);
      }
    const i0 = clamp(Math.ceil(ci - r), 0, RES - 1), i1 = clamp(Math.floor(ci + r), 0, RES - 1), j0 = clamp(Math.ceil(cj - r), 0, RES - 1), j1 = clamp(Math.floor(cj + r), 0, RES - 1);
    let top = -Infinity, thick = 0;
    changed.reset();
    for (let j = j0; j <= j1; j++) {
      const v = (j - cj + r) * mesh, b = Math.min(v | 0, LUMPS - 1);
      for (let a = 0; a < N; a++) row[a] = lerp(L[b * N + a], L[b * N + N + a], v - b);
      for (let i = i0; i <= i1; i++) {
        const u = (i - ci + r) * mesh, a = Math.min(u | 0, LUMPS - 1), m = lerp(row[a], row[a + 1], u - a), p = j * RES + i, was = H[p];
        if (m > 0) {
          // Growth slows a little around the waterline, giving the beach time to form, and as the pile outgrows its brush.
          const tall = (was - B[p]) / Math.max(radius, 2.6), shore = Math.max(0, 1 - ((was - 0.3) / 1.6) ** 2);
          let rate = (m * (1 - 0.45 * shore)) / (1 + (1.5 + 1.5 * small) * tall * tall);
          if (held) rate = lerp(rate, m * (0.55 + 0.17 * clamp(was - tide, 0, 15)), held);
          H[p] = sign > 0 ? Math.max(was, Math.min(was + rate * clamp((PEAK - was) / 6), CEILING[p])) : was - rate * clamp((was - bed - (pond ? 0.9 * wade * (1 - m / peak) ** 2 : 0)) / brake);
          if (H[p] !== was) changed.add(i, j);
        }
        if (sign * H[p] > top) {
          top = sign * H[p];
          thick = Math.abs(H[p] - B[p]);
        }
      }
    }
    this.touchChanged();
    this.slump(i0, j0, i1, j1, { sign, radius, i: ci, j: cj, reach: r, top, crown: CROWN * thick });
  }

  touchChanged() {
    if (changed.x1 >= 0) this.touch(changed.x0, changed.z0, changed.x1 + 1, changed.z1 + 1);
  }

  /**
   * How rest slopes change with height for piles made with a brush of `radius`. Gentle around the waterline, so new land gets a sandbar and
   * a beach, then growing to their full value; the smaller the brush, the narrower that beach. Higher up they alternate between treads and
   * risers, broad ones that carry smaller ones.
   */
  ease(radius) {
    if (this.eased === radius) return;
    this.eased = radius;
    const gentle = lerp(0.27, 0.62, smallness(radius)), foot = clamp(0.45 * radius, 0.8, 5.5), step = clamp(0.32 * radius, 0.7, 5);
    for (let i = 0; i < this.profile.length; i++) {
      const h = i / 16 - 10, wave = noise(h / step, 0.5, 67) + 0.6 * noise((h / step) * 2.7, 0.5, 68);
      this.profile[i] = h < 0.3 ? lerp(1.4, gentle, smoothstep(-2, -0.4, h)) : lerp(gentle, 1, smoothstep(0.5, 0.5 + foot, h));
      this.strata[i] = 1 + clamp(2.2 * wave, -0.6, 0.7) * smoothstep(0.5, 0.8 + 0.5 * foot, h);
    }
  }

  /** Rest slope (rise over run) at texel (i, j) for this stroke. */
  restAt(i, j) {
    const u = ((i + 0.5) * this.cell) / PATCH, v = ((j + 0.5) * this.cell) / PATCH, a = u | 0, b = v | 0, k = b * PATCHES + a, C = this.corners;
    const at = (o, x, z) => C[o] || (C[o] = this.restNear(x * PATCH - SIZE / 2, z * PATCH - SIZE / 2));
    return (this.slopes[j * RES + i] = lerp(lerp(at(k, a, b), at(k + 1, a + 1, b), u - a), lerp(at(k + PATCHES, a, b + 1), at(k + PATCHES + 1, a + 1, b + 1), u - a), v - b));
  }

  /**
   * Gentle along a few ridge lines that run out from the brush and steep between them, so a growing pile sends out spurs with gullies
   * between, and one flank is always steeper than another. Each spur carries smaller spurs, and those smaller ones again. Wide brushes make
   * larger forms, small ones steeper forms. As the brush travels, it leaves a crest with ribs to either side.
   */
  restNear(x, z) {
    const { x: cx, z: cz, radius } = this.hub, L = clamp(radius / 12, 0.14, 1.6), seed = this.seed + this.stroke * 7;
    const u = x + 4 * L * noise(x / 17 / L, z / 17 / L, seed + 1) + 1.2 * L * noise(x / 6 / L, z / 6 / L, seed + 7);
    const v = z + 4 * L * noise(x / 17 / L, z / 17 / L, seed + 2) + 1.2 * L * noise(x / 6 / L, z / 6 / L, seed + 8);
    const dx = (u - cx) / L, dz = (v - cz) / L, r = Math.sqrt(dx * dx + dz * dz + 1), turn = (0.85 + r / 70) / r;
    const p = dx * turn + (0.03 * cx) / L, q = dz * turn + (0.03 * cz) / L, spur = (k, s) => smoothstep(0, 0.4, Math.abs(noise(p * k, q * k, s)));
    const flank = 0.7 + 0.2 * clamp(1.5 * noise(x / 27 / L, z / 27 / L, seed + 5), -1, 1);
    // Slopes pause and drop again on the way down, which gives the skyline shoulders.
    let rest = lerp(0.36, 1.25 * flank, spur(1, seed + 3)) * (1 + 0.4 * noise(x / 12 / L, z / 12 / L, seed + 6));
    // Every doubling of the way down, the spurs fork.
    for (let k = 2, least = Math.max(0.9, 1.2 * L); k <= 16; k *= 2) {
      const on = smoothstep(least, 2 * least, (r * L) / k);
      if (on) rest *= 1 + on * lerp(-0.4, 0.3, spur(k, seed + 9 + k));
    }
    return lerp(0.55, clamp(rest, 0.26, 1.15), smoothstep(1, 5, r)) * (1 + 0.3 * smallness(radius));
  }

  /**
   * Freshly piled ground (above `base`) spreads until it lies at its rest slope; for a dug `pile` (sign -1), ground around the hole slides in.
   * Untouched ground never moves. Works on the texels [i0,i1] x [j0,j1] and follows the moving ground outward from one step to the next.
   * The quarters around the brush are swept outward from it, as the ground flows; what is too much for one step goes on in the next one.
   * They overlap, so that no seam forms between them.
   */
  slump(i0, j0, i1, j1, pile) {
    let { flow } = this;
    const start = (x0, z0, x1, z1) => (this.flow = { x0, z0, x1, z1, pile, found: new Extent(), turn: 0, row: -1 });
    if (flow?.pile.sign !== pile.sign || flow.x0 > i1 || flow.x1 < i0 || flow.z0 > j1 || flow.z1 < j0) flow = start(i0, j0, i1, j1);
    flow.pile = pile;
    i0 = Math.max(1, Math.min(i0, flow.x0) - 8); i1 = Math.min(RES - 2, Math.max(i1, flow.x1) + 8);
    j0 = Math.max(1, Math.min(j0, flow.z0) - 8); j1 = Math.min(RES - 2, Math.max(j1, flow.z1) + 8);
    this.ease(pile.radius);
    const ci = clamp(Math.round(pile.i), i0, i1), cj = clamp(Math.round(pile.j), j0, j1), lap = Math.min(8, Math.ceil(pile.reach / 4));
    changed.reset();
    for (let room = SWEEP; room > 0 && flow.turn < 4; ) {
      const di = flow.turn & 1 ? 1 : -1, dj = flow.turn & 2 ? 1 : -1, i2 = di > 0 ? i1 : i0, j2 = dj > 0 ? j1 : j0;
      const a = clamp(ci - lap * di, i0, i1), b = flow.row < 0 ? clamp(cj - lap * dj, j0, j1) : flow.row, wide = (i2 - a) * di + 1;
      const rows = Math.min((j2 - b) * dj + 1, Math.ceil(room / wide));
      if (rows > 0) this.spread(a, b, i2, b + dj * (rows - 1), di, dj, pile);
      room -= Math.max(1, rows) * wide;
      flow.row = b + dj * rows;
      if ((j2 - flow.row) * dj >= 0) continue;
      flow.turn++;
      flow.row = -1;
    }
    flow.found.merge(changed);
    flow.x0 = Math.min(flow.x0, changed.x0); flow.x1 = Math.max(flow.x1, changed.x1);
    flow.z0 = Math.min(flow.z0, changed.z0); flow.z1 = Math.max(flow.z1, changed.z1);
    if (flow.turn > 3) {
      // All quarters had their turn: ground that came to rest drops out.
      const { x0, x1, z0, z1 } = flow.found;
      if (x1 < 0) this.flow = null;
      else start(x0, z0, x1, z1);
    }
    this.touchChanged();
  }

  /** Sweeps from texel (i0, j0) to (i1, j1), solving |gradient| = rest slope from the higher neighbour on either axis. */
  spread(i0, j0, i1, j1, di, dj, pile) {
    const H = this.heights, B = this.base, R = this.slopes, F = this.profile, T = this.strata, c = this.cell;
    const { sign: s, crown } = pile, bed = s > 0 ? 0 : 0.12, summit = pile.top - crown, crease = Math.max(CREASE, 0.48 / pile.reach);
    const fresh = (o) => s * (H[o] - B[o]) >= 0.005;
    let x0 = RES, x1 = -1, z0 = RES, z1 = -1;
    for (let j = j0; (j1 - j) * dj >= 0; j += dj)
      for (let i = i0, o = j * RES + i0; (i1 - i) * di >= 0; i += di, o += di) {
        const own = s * H[o], west = s * H[o - 1], east = s * H[o + 1], north = s * H[o - RES], south = s * H[o + RES];
        let h = own, a = west > east ? west : east, b = north > south ? north : south, up = a > b ? a : b;
        if (up > h) {
          const share = R[o] || this.restAt(i, j), at = clamp((s * up + 10) * 16, 0, 799), level = clamp(at + 50 * share - 25, 0, 799);
          let rest = (bed + share * F[at | 0] * T[level | 0]) * c;
          if (crown > 0 && up > summit) {
            // Slopes ease toward the summit under the brush, which rounds it.
            const away = Math.hypot(i - pile.i, j - pile.j) / pile.reach;
            if (away < 1.4) rest *= lerp(Math.sqrt(Math.max(0, pile.top - up) / crown + 0.03), 1, smoothstep(1, 1.4, away));
          }
          const steepX = a > h ? a - h : 0, steepZ = b > h ? b - h : 0;
          if (steepX * steepX + steepZ * steepZ > rest * rest * 1.0001) {
            // Only moved ground pushes on. Slopes that were already there may stay, but a pile on them thins out downhill.
            const bed0 = s * B[o];
            let da = 0, db = 0;
            a = b = -1e3;
            if (fresh(o + 1)) a = east, da = s * B[o + 1] - bed0;
            if (west > a && fresh(o - 1)) a = west, da = s * B[o - 1] - bed0;
            if (fresh(o - RES)) b = north, db = s * B[o - RES] - bed0;
            if (south > b && fresh(o + RES)) b = south, db = s * B[o + RES] - bed0;
            up = a > b ? a : b;
            if (up > h) {
              if (da < 0) da = 0;
              if (db < 0) db = 0;
              const slope = Math.sqrt(da * da + db * db), fall = Math.max(rest, slope + Math.min(0.6 * slope, 0.35 * Math.max(0.1 * c, c - slope))), gap = a - b;
              h = Math.max(h, gap >= fall || -gap >= fall ? up - fall : (a + b - Math.sqrt(2 * fall * fall - gap * gap)) / 2);
            }
          }
        }
        if (s > 0 && h - B[o] > 0.05) {
          // Pools that the gullies leave between spurs silt up.
          const low = Math.min(west, east, north, south);
          if (low > h) h = low;
        }
        if (h - s * B[o] > 0.05) {
          // Takes the edge off sharp crests and creases.
          const bend = (west + east + north + south) / 4 - h, sharp = bend > 0 ? bend - crease : bend + crease;
          if (bend * sharp > 0) h += 0.3 * sharp;
        }
        if (h > own && s > 0) h = Math.max(own, Math.min(h, CEILING[o]));
        const move = h - own;
        if (move < 5e-4 && move > -5e-4) continue;
        H[o] = s * h;
        if (i < x0) x0 = i;
        if (i > x1) x1 = i;
        if (j < z0) z0 = j;
        if (j > z1) z1 = j;
      }
    if (x1 >= x0) changed.add(x0, z0), changed.add(x1, z1);
  }

  /**
   * Lifts ground to a plateau around `level`; every cell has a fixed goal, so repeated strokes settle instead of growing. The higher the wall,
   * the more its top rolls, its rim steps from block to block and gullies notch it. A narrow brush makes narrow blocks and lets the wall fall
   * in one step.
   */
  brushCliff(x, z, radius, amount, level) {
    const H = this.heights, K = this.blocks, c = this.cell, reach = radius + 4, block = [0, 0], fine = [0, 0], blend = 1 - Math.exp(-1.5 * amount);
    const lift = level - this.hub.ground, wild = smoothstep(2, 6, lift) * smoothstep(3, 8, this.hub.radius), roll = wild * Math.min(1.6, 0.08 * lift);
    const broad = smoothstep(2.5, 6, this.hub.radius), dense = lerp(2.4, 1, broad), jut = lerp(0.35, 0.6, broad);
    const at = (v) => Math.round((v + SIZE / 2) / c);
    const i0 = clamp(at(x - reach), 0, RES - 1), i1 = clamp(at(x + reach), 0, RES - 1), j0 = clamp(at(z - reach), 0, RES - 1), j1 = clamp(at(z + reach), 0, RES - 1);
    changed.reset();
    for (let j = j0; j <= j1; j++)
      for (let i = i0; i <= i1; i++) {
        const o = j * RES + i, a = H[o], wx = (i + 0.5) * c - SIZE / 2, wz = (j + 0.5) * c - SIZE / 2, dx = wx - x, dz = wz - z;
        const out = Math.sqrt(dx * dx + dz * dz) - radius * 0.8;
        if (out > reach - radius * 0.8 || level + 0.6 + roll - 4.5 * Math.max(0, out - 4.4) < a) continue;
        let goal = level + 0.3 * noise(wx / 6, wz / 6, 64);
        if (roll) goal += roll * clamp(2.4 * noise(wx / 14, wz / 14, 71), -1, 1);
        if (out > -3) {
          const k = o * 4;
          if (!K[k]) {
            crag(wx * dense, wz * dense, block);
            crag(wx * dense * 2.6 + 40, wz * dense * 2.6, fine);
            K[k] = 128 + 126 * block[0];
            K[k + 1] = 254 * block[1];
            K[k + 2] = 128 + 126 * fine[0];
            K[k + 3] = 254 * fine[1];
          }
          // Rock blocks step in and out; each leaves a ledge of its own width part-way down the wall.
          let e = out + Math.min(1.9, 0.3 + radius * 0.25) * (K[k] / 126 - 1) + jut * (K[k + 2] / 126 - 1);
          const ledge = (broad * K[k + 1]) / 141;
          if (roll) {
            const rim = smoothstep(-3, -1, out), notch = rim * smoothstep(0.16, 0.05, Math.abs(noise(wx / 11, wz / 11, 72))) * smoothstep(-0.05, 0.1, noise(wx / 19, wz / 19, 73));
            goal -= roll * (0.7 * rim * (K[k + 1] / 254) + notch);
            e += 0.9 * wild * notch;
          }
          goal += 0.4 * (K[k + 3] / 254 - 0.5) - 4.5 * (clamp(e, 0, 1) + Math.max(0, e - 1 - ledge));
        }
        goal = Math.min(goal, CEILING[o]);
        if (goal <= a) continue;
        H[o] = a + Math.min(goal - a, (goal - a) * blend + 1.5 * amount) * nearBorder(i, j);
        if (H[o] !== a) changed.add(i, j);
      }
    this.touchChanged();
  }

  /** Paint keeps the brush profile as its limit, so holding the brush never hardens into a disc. */
  brushPaint(channel, x, z, radius, amount) {
    const P = this.paint, k = PAINT_RES / SIZE, ci = (x + SIZE / 2) * k - 0.5, cj = (z + SIZE / 2) * k - 0.5, r = radius * k, rate = 1 - Math.exp(-10 * amount);
    const i0 = clamp(Math.floor(ci - r), 0, PAINT_RES), i1 = clamp(Math.ceil(ci + r), -1, PAINT_RES - 1);
    const j0 = clamp(Math.floor(cj - r), 0, PAINT_RES), j1 = clamp(Math.ceil(cj + r), -1, PAINT_RES - 1);
    const covers = channel === 3 ? 0 : channel === 1 || channel < 0 ? 4 : 3; // channels this one pushes back; only grass brings tufts back
    changed.reset();
    for (let j = j0; j <= j1; j++)
      for (let i = i0; i <= i1; i++) {
        const q = Math.hypot(i - ci, j - cj) / r;
        if (q >= 1) continue;
        const goal = 255 * smoothstep(1, 0.55, q), o = (j * PAINT_RES + i) * 4;
        let room = 255 - goal, painted = false;
        if (channel >= 0) {
          const p = P[o + channel];
          if (goal > p) P[o + channel] = Math.ceil(p + (goal - p) * rate);
          room = 255 - P[o + channel];
          painted = P[o + channel] !== p;
        }
        for (let l = 0; l < covers; l++) {
          const p = P[o + l];
          if (l === channel || p <= room) continue;
          P[o + l] = channel < 0 ? Math.floor(lerp(p, room, rate)) : room;
          painted ||= P[o + l] !== p;
        }
        if (painted) changed.add(i, j);
      }
    const s = RES / PAINT_RES;
    if (changed.x1 >= 0) this.touch(changed.x0 * s, changed.z0 * s, (changed.x1 + 1) * s, (changed.z1 + 1) * s, true);
  }
}

function copy(from, to, n) {
  to.set(n === from.length ? from : from.subarray(0, n));
  return to;
}

/** Rough ground around 0, in metres: humps `wave` metres wide with creases between them, and smaller ones on those down to the size of a cell. */
function relief(x, z, wave) {
  let sum = 0;
  for (let w = wave, seed = 61, high = 1; w > 0.9 && seed < 65; w /= 2.3, high *= 0.75, seed++) sum += w * high * (0.2 * Math.abs(noise(x / w, z / w, seed)) + 0.2 * noise(z / w, x / w, seed) - 0.05);
  return sum;
}

/** Takes the brush pattern's hard edges out of the weights used for displacement. */
function blurMask(mask, w, h, span, tmp) {
  blur(mask, w, h, span, tmp);
  for (let i = 0; i < w; i++) mask[i] = mask[(h - 1) * w + i] = 0;
  for (let j = 0; j < h; j++) mask[j * w] = mask[j * w + w - 1] = 0;
}

const catmull = (a, b, c, d, x) => b + 0.5 * x * (c - a + x * (2 * a - 5 * b + 4 * c - d + x * (3 * (b - c) + d - a)));

function cubic(f, w, h, u, v) {
  const i = clamp(Math.floor(u), 1, w - 3), j = clamp(Math.floor(v), 1, h - 3), s = clamp(u - i), a = (j - 1) * w + i, b = a + w, c = b + w, d = c + w;
  return catmull(
    catmull(f[a - 1], f[a], f[a + 1], f[a + 2], s), catmull(f[b - 1], f[b], f[b + 1], f[b + 2], s),
    catmull(f[c - 1], f[c], f[c + 1], f[c + 2], s), catmull(f[d - 1], f[d], f[d + 1], f[d + 2], s), clamp(v - j));
}
