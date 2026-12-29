// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { add, clamp, cross, dot, length, lerp, normalize, rng, scale, smoothstep, sub, TAU } from '../core/math.js';

// Rocks are built from convex bodies, each a list of planes { n, d } (inside: n.p <= d).
// Hard bodies are cut into exact polygons with a narrow bevel, so every facet can be painted as one brush plane.
// Soft bodies are a sphere shrunk onto the planes with a smooth minimum, for water-worn boulders.
// Unit space: width 1 along the longer horizontal axis, ground at y = 0, a buried foot below it.

const HARD = 1, SOFT = 0, GRASS = 2, WALL = 3;

const plane = (n, d) => ({ n: normalize(n), d });
/** The half space n.p <= d for a normal of any length. */
const halfSpace = (n, d) => ({ n: normalize(n), d: d / length(n) });
const movePlanes = (planes, c) => planes.map(({ n, d }) => ({ n, d: d + dot(n, c) }));
const CLEAR = 0.16; // distance from which a body no longer matters to a point
const outside = (planes, p) => {
  let m = -Infinity;
  for (const { n, d } of planes) {
    m = Math.max(m, dot(n, p) - d);
    if (m > CLEAR) break;
  }
  return m;
};

/** Smooth random displacement field: keeps edges from being ruler-straight. */
function warpField(rand, amount, freq) {
  const waves = Array.from({ length: 5 }, (_, i) => {
    const f = freq * (0.7 + i * 0.45), dir = normalize([rand() - 0.5, rand() - 0.5, rand() - 0.5]);
    const push = normalize([rand() - 0.5, (rand() - 0.5) * 0.6, rand() - 0.5]);
    return { k: scale(dir, f), phase: rand() * TAU, a: scale(push, amount / (1 + i * 0.5)) };
  });
  return (p) => {
    let [x, y, z] = p;
    for (const { k, phase, a } of waves) {
      const s = Math.sin(dot(k, p) + phase);
      x += a[0] * s;
      y += a[1] * s;
      z += a[2] * s;
    }
    return [x, y, z];
  };
}

function tangents(n) {
  const t = normalize(Math.abs(n[1]) < 0.9 ? cross([0, 1, 0], n) : cross([0, 0, -1], n));
  return [t, cross(n, t)];
}

/** Polygon of plane `i` inside all others; each corner remembers which plane made the edge that starts there. */
function facePolygon(planes, i) {
  const { n, d } = planes[i], [t, b] = tangents(n), o = scale(n, d), R = 8;
  let poly = [[-R, -R], [R, -R], [R, R], [-R, R]].map(([u, v]) => ({ p: add(o, add(scale(t, u), scale(b, v))), edge: -1 }));
  for (let j = 0; j < planes.length && poly.length; j++) {
    if (j === i) continue;
    const q = planes[j], next = [];
    for (let k = 0; k < poly.length; k++) {
      const a = poly[k], c = poly[(k + 1) % poly.length];
      const da = dot(q.n, a.p) - q.d, dc = dot(q.n, c.p) - q.d;
      if (da <= 0) next.push(a);
      if (da <= 0 !== dc <= 0) next.push({ p: add(a.p, scale(sub(c.p, a.p), da / (da - dc))), edge: da <= 0 ? j : a.edge });
    }
    poly = next;
  }
  return poly.length > 2 ? poly.filter((v, k) => length(sub(v.p, poly[(k + 1) % poly.length].p)) > 1e-6) : [];
}

/** Moves every side of a convex polygon inward by `w`; null when the polygon is too narrow for it. */
function insetPolygon(poly, n, w) {
  const N = poly.length;
  const inward = poly.map((v, k) => normalize(cross(n, sub(poly[(k + 1) % N].p, v.p))));
  const out = poly.map((v, k) => {
    const a = inward[(k + N - 1) % N], b = inward[k], m = add(a, b), s = dot(m, a);
    return s < 0.25 ? null : add(v.p, scale(m, w / s));
  });
  for (let k = 0; k < N; k++) {
    const a = out[k], b = out[(k + 1) % N];
    if (!a || !b || dot(sub(b, a), sub(poly[(k + 1) % N].p, poly[k].p)) <= 0) return null;
  }
  return out;
}

/** Geodesic sphere with 20 f^2 triangles. */
const spheres = new Map();
function sphere(f) {
  if (spheres.has(f)) return spheres.get(f);
  const g = (1 + Math.sqrt(5)) / 2;
  const v = [[-1, g, 0], [1, g, 0], [-1, -g, 0], [1, -g, 0], [0, -1, g], [0, 1, g], [0, -1, -g], [0, 1, -g], [g, 0, -1], [g, 0, 1], [-g, 0, -1], [-g, 0, 1]];
  const faces = [[0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11], [1, 5, 9], [5, 11, 4], [11, 10, 2], [10, 7, 6], [7, 1, 8], [3, 9, 4], [3, 4, 2], [3, 2, 6], [3, 6, 8], [3, 8, 9], [4, 9, 5], [2, 4, 11], [6, 2, 10], [8, 6, 7], [9, 8, 1]];
  const dirs = [], index = [], seen = new Map();
  for (const [a, b, c] of faces) {
    const id = (i, j) => {
      const p = normalize(add(scale(v[a], f - i - j), add(scale(v[b], i), scale(v[c], j))));
      const key = p.map((x) => Math.round(x * 1e4)).join();
      if (!seen.has(key)) seen.set(key, dirs.push(p) - 1);
      return seen.get(key);
    };
    for (let i = 0; i < f; i++)
      for (let j = 0; j < f - i; j++) {
        index.push(id(i, j), id(i + 1, j), id(i, j + 1));
        if (i + j < f - 1) index.push(id(i + 1, j), id(i + 1, j + 1), id(i, j + 1));
      }
  }
  const s = { dirs, index };
  spheres.set(f, s);
  return s;
}

/** Turns bodies into triangles. `coarse` leaves out bevels and most curvature, for rocks that are small on screen and for shadows. */
class Skin {
  constructor(seed, coarse) {
    this.rand = rng(seed);
    this.coarse = coarse;
    this.verts = []; // { p, n, uv, edge, face, body, fn, kind }
    this.index = [];
    this.bodies = [];
  }

  vertex(v) {
    return this.verts.push(v) - 1;
  }

  /** Flat-faced body. `bevel` is the rounded border width, `warp` the wobble of its edges, `seg` their subdivision length; bodies of one `group` share an outline. */
  hard(planes, { bevel = 0.03, warp = 0.012, freq = 5, seg = 0.16, kind = HARD, group } = {}) {
    const { rand, coarse } = this, body = this.bodies.push(planes) - 1;
    const bend = warpField(rand, warp, freq);
    const put = (p, n, rest) => {
      const [t, b] = tangents(n), e = 0.01, q = bend(p);
      const m = normalize(cross(sub(bend(add(p, scale(t, e))), q), sub(bend(add(p, scale(b, e))), q)));
      return this.vertex({ p: q, n: m, ...rest });
    };
    for (let i = 0; i < planes.length; i++) {
      const poly = facePolygon(planes, i);
      if (poly.length < 3) continue;
      const n = planes[i].n, N = poly.length, [t, b] = tangents(n);
      const mid = scale(poly.reduce((s, v) => add(s, v.p), [0, 0, 0]), 1 / N);
      const reach = poly.map((v, k) => {
        const c = poly[(k + 1) % N].p;
        return length(cross(sub(c, v.p), sub(mid, v.p))) / length(sub(c, v.p));
      });
      const inner = Math.min(...reach);
      if (inner < 1e-3) continue;
      const w = Math.min(bevel, inner * 0.45);
      const inset = insetPolygon(poly, n, w) || poly.map((v) => add(mid, scale(sub(v.p, mid), 1 - w / inner)));
      const face = rand(), shift = [rand() * 9, rand() * 9];
      const attr = (p, edge) => ({ uv: [dot(p, t) + shift[0], dot(p, b) + shift[1]], edge, face, body, group, fn: n, kind });
      if (coarse) {
        const rim = poly.map((v) => put(v.p, n, attr(v.p, inner)));
        for (let k = 2; k < N; k++) this.index.push(rim[0], rim[k - 1], rim[k]);
        continue;
      }
      const centre = put(mid, n, attr(mid, inner));
      const outerRing = [], innerRing = [];
      for (let k = 0; k < N; k++) {
        const v = poly[k], c = poly[(k + 1) % N], before = poly[(k + N - 1) % N].edge;
        const side = v.edge < 0 ? n : planes[v.edge].n, last = before < 0 ? n : planes[before].n;
        const steps = Math.max(1, Math.round(length(sub(c.p, v.p)) / seg));
        for (let s = 0; s < steps; s++) {
          const f = s / steps, m = normalize(s ? add(n, side) : add(add(n, side), last));
          const sink = bevel * 0.3 * (1 - (s ? dot(n, side) : Math.min(dot(n, side), dot(n, last), dot(side, last))));
          const p = add(add(v.p, scale(sub(c.p, v.p), f)), scale(m, -sink));
          const q = add(inset[k], scale(sub(inset[(k + 1) % N], inset[k]), f));
          outerRing.push(put(p, m, attr(p, 0)));
          innerRing.push(put(q, n, attr(q, w)));
        }
      }
      for (let k = 0, M = outerRing.length; k < M; k++) {
        const l = (k + 1) % M;
        this.index.push(outerRing[k], outerRing[l], innerRing[l], outerRing[k], innerRing[l], innerRing[k], innerRing[k], innerRing[l], centre);
      }
    }
    return this;
  }

  /** Water-worn body around `c`: an ellipsoid of radii `r` ground flat by planes relative to `c`. Higher `k` gives crisper planes, `f` is the mesh detail. */
  soft(r3, planes, { c = [0, 0, 0], k = 12, f = 8, warp = 0.02, freq = 4, kind = SOFT } = {}) {
    const { rand } = this, body = this.bodies.push(movePlanes(planes, c)) - 1;
    const bend = warpField(rand, warp, freq), size = planes.reduce((s, q) => s + q.d, 0) / planes.length;
    const { dirs, index } = sphere(this.coarse ? Math.ceil(f * 0.3) : f), first = this.verts.length, face = rand(), shift = [rand() * 9, rand() * 9];
    for (const dir of dirs) {
      const g = planes.map(({ n, d }) => (dot(n, dir) * size) / d);
      const order = [...g].sort((a, b) => b - a), oval = Math.hypot(dir[0] / r3[0], dir[1] / r3[1], dir[2] / r3[2]);
      g.push(oval * size);
      const top = Math.max(order[0], g[planes.length]);
      let sum = 0, crisp = [0, 0, 0];
      g.forEach((x, i) => {
        sum += Math.exp((x - top) * k);
        const slope = i < planes.length ? scale(planes[i].n, 1 / planes[i].d) : dir.map((v, a) => v / (r3[a] * r3[a] * oval));
        crisp = add(crisp, scale(slope, Math.exp((x - top) * k * 2.2)));
      });
      const r = size / (top + Math.log(sum) / k);
      const flat = Math.hypot(dir[0], dir[2]) || 1, polar = Math.acos(clamp(dir[1], -1, 1)) * size;
      this.vertex({
        p: bend(add(c, scale(dir, r))), n: [0, 0, 0], fn: normalize(crisp), kind, face, body,
        uv: [(dir[0] / flat) * polar + shift[0], (dir[2] / flat) * polar + shift[1]],
        edge: ((order[0] - order[1]) / top) * r * 0.7,
      });
    }
    for (let i = 0; i < index.length; i += 3) {
      const tri = [index[i] + first, index[i + 1] + first, index[i + 2] + first];
      const [a, b, d] = tri.map((j) => this.verts[j]);
      const n = cross(sub(b.p, a.p), sub(d.p, a.p));
      for (const v of [a, b, d]) v.n = add(v.n, n);
      this.index.push(...tri);
    }
    for (let i = first; i < this.verts.length; i++) this.verts[i].n = normalize(this.verts[i].n);
    return this;
  }

  /** Loose grass blades hanging and standing around the polygon `rim`, part of the body added last. */
  fringe(rim, size, count) {
    const { rand } = this, mid = scale(rim.reduce(add), 1 / rim.length), lengths = rim.map((p, k) => length(sub(rim[(k + 1) % rim.length], p))), round = lengths.reduce((s, l) => s + l, 0);
    for (let i = 0; i < (this.coarse ? count / 2 : count); i++) {
      let at = rand() * round, k = 0;
      while (k < rim.length - 1 && at > lengths[k]) at -= lengths[k++];
      const edge = add(rim[k], scale(sub(rim[(k + 1) % rim.length], rim[k]), at / lengths[k])), out = normalize([edge[0] - mid[0], 0, edge[2] - mid[2]]), side = [-out[2], 0, out[0]];
      const long = size * (0.6 + rand() * 0.8), root = add(edge, scale(sub(mid, edge), rand() * 0.2));
      const tip = add(root, add(scale(out, long * (0.2 + rand() * 0.5)), add(scale(side, long * (rand() - 0.5)), [0, long * (rand() * 1.5 - 1.1), 0])));
      const n = normalize(add(out, [0, 1.4, 0])), rest = { n, fn: n, kind: GRASS, face: rand(), body: this.bodies.length - 1, edge: 1, uv: [rand(), rand()] };
      const [a, b, d] = [add(root, scale(side, size * 0.13)), add(root, scale(side, -size * 0.13)), tip].map((p) => this.vertex({ p, ...rest }));
      this.index.push(a, b, d, b, a, d);
    }
    return this;
  }

  /** Fits the unit box (or reuses `fit`), darkens creases between bodies, drops buried triangles and packs the arrays. */
  pack(tall, fit) {
    const { verts, bodies } = this;
    const depthIn = verts.map((v) => {
      let m = Infinity;
      bodies.forEach((planes, b) => { if (b !== v.body) m = Math.min(m, outside(planes, v.p)); });
      return m;
    });
    const near = verts.map((v) => {
      const p = add(v.p, scale(v.n, 0.05));
      let m = Infinity;
      bodies.forEach((planes, b) => { if (b !== v.body) m = Math.min(m, outside(planes, p)); });
      return smoothstep(-0.02, 0.11, m);
    });
    const kept = [];
    for (let i = 0; i < this.index.length; i += 3) {
      const t = this.index.slice(i, i + 3);
      if (!t.every((j) => depthIn[j] < -0.035)) kept.push(...t);
    }
    if (!fit) {
      let x0 = Infinity, x1 = -Infinity, z0 = Infinity, z1 = -Infinity, y1 = 0;
      for (const { p } of verts) {
        if (p[1] < 0) continue;
        x0 = Math.min(x0, p[0]); x1 = Math.max(x1, p[0]);
        z0 = Math.min(z0, p[2]); z1 = Math.max(z1, p[2]);
        y1 = Math.max(y1, p[1]);
      }
      const s = 1 / (tall ? y1 : Math.max(x1 - x0, z1 - z0));
      fit = { s, cx: tall ? 0 : (x0 + x1) / 2, cz: tall ? 0 : (z0 + z1) / 2, height: y1 * s };
    }
    const { s, cx, cz } = fit;
    const n = verts.length, pos = new Float32Array(n * 3), normal = new Float32Array(n * 3), uv = new Float32Array(n * 2);
    const paint = new Float32Array(n * 4), facet = new Float32Array(n * 4);
    verts.forEach((v, i) => {
      pos.set([(v.p[0] - cx) * s, v.p[1] * s, (v.p[2] - cz) * s], i * 3);
      normal.set(v.n, i * 3);
      uv.set([v.uv[0] * s, v.uv[1] * s], i * 2);
      paint.set([v.edge * s, v.face, v.group ?? v.body, near[i]], i * 4);
      facet.set([...v.fn, v.kind], i * 4);
    });
    return { pos, normal, uv, paint, facet, index: new Uint16Array(kept), fit };
  }
}

/** Collects the bodies of one rock, then skins them at both levels of detail. */
class Builder {
  constructor(seed) {
    this.seed = seed;
    this.rand = rng(seed);
    this.parts = [];
  }

  hard(...args) {
    this.parts.push(['hard', args]);
    return this;
  }

  soft(...args) {
    this.parts.push(['soft', args]);
    return this;
  }

  fringe(...args) {
    this.parts.push(['fringe', args]);
    return this;
  }

  /** `tall` scales to unit height, `fit` keeps the given frame instead of measuring one. */
  finish({ tall = false, fit: frame } = {}) {
    const skin = (coarse, fit) => {
      const s = new Skin(this.seed + 1, coarse);
      for (const [kind, args] of this.parts) s[kind](...args);
      return s.pack(tall, fit);
    };
    const fine = skin(false, frame), coarse = skin(true, fine.fit);
    return { fine, coarse, height: fine.fit.height, spans: spans(fine.pos) };
  }
}

/** The same mesh with every triangle split into 4^`times`, for a shape seen from so near that its outline needs small notches. */
export function refine(shape, times) {
  const keys = ['pos', 'normal', 'uv', 'paint', 'facet'], { index } = shape, vertices = shape.pos.length / 3, faces = index.length / 3;
  const next = new Uint32Array(faces * 12), middles = new Map(), pairs = [];
  const middle = (a, b) => {
    const id = a < b ? a * 65536 + b : b * 65536 + a;
    let m = middles.get(id);
    if (m === undefined) middles.set(id, (m = vertices + pairs.push(id) - 1));
    return m;
  };
  for (let i = 0; i < faces; i++) {
    const a = index[i * 3], b = index[i * 3 + 1], c = index[i * 3 + 2], ab = middle(a, b), bc = middle(b, c), ca = middle(c, a);
    next.set([a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca], i * 12);
  }
  const fine = { index: next };
  for (const key of keys) {
    const from = shape[key], size = from.length / vertices, to = (fine[key] = new Float32Array(size * (vertices + pairs.length)));
    to.set(from);
    pairs.forEach((id, k) => {
      const a = Math.floor(id / 65536) * size, b = (id % 65536) * size, o = (vertices + k) * size;
      for (let c = 0; c < size; c++) to[o + c] = (from[a + c] + from[b + c]) / 2;
    });
  }
  return times > 1 ? refine(fine, times - 1) : fine;
}

/** Footprint half-extents along the world axes for 32 headings, to fit a requested width whatever the yaw. */
function spans(pos) {
  return Array.from({ length: 32 }, (_, h) => {
    const c = Math.cos((h / 32) * TAU), q = Math.sin((h / 32) * TAU);
    let ex = 0, ez = 0;
    for (let i = 0; i < pos.length; i += 3) {
      if (pos[i + 1] < 0) continue;
      ex = Math.max(ex, Math.abs(c * pos[i] + q * pos[i + 2]));
      ez = Math.max(ez, Math.abs(c * pos[i + 2] - q * pos[i]));
    }
    return [ex, ez];
  });
}

/** Planes touching a rounded ellipsoid, pulled in unevenly so faces differ in size. */
function boulderPlanes(rand, [a, b, c], count, { cut = 0.16, top = [0.1, 1, 0.05], topAt = 0.8, base = 0.25 } = {}) {
  const planes = [plane(top, b * topAt), plane([0, -1, 0], base)];
  const turn = rand() * TAU;
  for (let i = 0; i < count; i++) {
    const y = lerp(0.72, -0.3, (i + 0.5) / count) + (rand() - 0.5) * 0.2, r = Math.sqrt(Math.max(0, 1 - y * y));
    const w = turn + i * 2.4 + (rand() - 0.5) * 0.7, n = [Math.cos(w) * r, y, Math.sin(w) * r];
    planes.push(plane(n, Math.hypot(n[0] * a, n[1] * b, n[2] * c) * (1 - cut * rand())));
  }
  return planes;
}

const pebble = (seed, r) => {
  const b = new Builder(seed);
  return b.soft(r, boulderPlanes(b.rand, r, 7, { topAt: 0.95, base: 0.2, cut: 0.08 }), { k: 9, f: 5, warp: 0.015 }).finish();
};

const boulder = (seed, r, { count = 9, k = 13, f = 10, ...o } = {}) => {
  const b = new Builder(seed);
  return b.soft(r, boulderPlanes(b.rand, r, count, o), { k, f, warp: 0.025, freq: 3 }).finish();
};

/** Hand-placed planes for the rocks traced from the painting: x right, z toward the viewer. */
const sculpted = (seed, planes, { k = 15, f = 13, r = [1, 0.68, 0.8] } = {}) => new Builder(seed).soft(r, planes.map(([x, y, z, d]) => plane([x, y, z], d)), { k, f, warp: 0.035, freq: 3 }).finish();

const faceted = (seed, r, count, o) => {
  const b = new Builder(seed);
  return b.hard(boulderPlanes(b.rand, r, count, { cut: 0.24, ...o }), { bevel: 0.05, warp: 0.02 }).finish();
};

/** Big boulder broken into steps, with smaller stones at its foot. */
function cluster(seed, parts, stones) {
  const b = new Builder(seed), { rand } = b;
  for (const [x, z, a, h, c, count] of parts)
    b.hard(movePlanes(boulderPlanes(rand, [a, h, c], count, { cut: 0.22, topAt: 0.86, top: [(rand() - 0.6) * 0.35, 1, (rand() - 0.3) * 0.35] }), [x, 0, z]), { bevel: 0.045, warp: 0.02 });
  for (const [x, z, r] of stones)
    b.hard(movePlanes(boulderPlanes(rand, [r, r * 0.85, r * 0.9], 9, { cut: 0.2, base: r * 0.5 }), [x, 0, z]), { bevel: r * 0.12, warp: 0.01 });
  return b.finish();
}

const cornersOf = (planes) => planes.flatMap((_, i) => facePolygon(planes, i).map((v) => v.p));
const reach = (planes, n) => Math.max(...cornersOf(planes).map((p) => dot(p, n)));
/** Narrowest width of a body seen from the side. */
function narrowest(planes) {
  const corners = cornersOf(planes);
  return Math.min(...[0, 0.8, 1.6, 2.4].map((w) => {
    const along = corners.map((p) => p[0] * Math.sin(w) + p[2] * Math.cos(w));
    return Math.max(...along) - Math.min(...along);
  }));
}

/**
 * Tall column of rock. `sides` are [heading, distance, taper]: heading 0 faces +z, the distance holds at the ground and shrinks
 * by `taper` per unit of height. `beds` are the heights where tilted breaks run through it, each bed standing out or back by up to `ledge`;
 * `nicks` upright edges of it are split off;
 * `cap` is the slant of its top and `scar` the depth of the oblique cuts. The top breaks into `steps` terraces of height `rise`,
 * each leaving part of the one below free; `sod` grows on the lowest.
 */
function pillar(b, { at: [x, z], sides, top, cap, beds, tilt, lean = [0, 0], base = 0.25, scar = 0.09, ledge = 0.012, nicks = 1, steps = 2, rise = 0.07, sod = false, group, bevel = 0.016 }) {
  const { rand } = b, n = sides.length, heights = Array.from({ length: steps }, () => rise * (0.65 + 0.7 * rand()));
  const crown = top - heights.reduce((sum, h) => sum + h, 0), ends = [-base, ...beds.filter((y) => y < crown - 0.08), crown], under = [-cap[0], -1, -cap[1]];
  const wall = ([w, d, up], back) => {
    const m = [Math.sin(w), 0, Math.cos(w)];
    m[1] = up - lean[0] * m[0] - lean[1] * m[2];
    return halfSpace(m, d - back);
  };
  const put = (planes, o) => b.hard(movePlanes(planes, [x, 0, z]), { bevel, warp: 0.01, freq: 6, seg: 0.34, kind: WALL, group, ...o });
  const broad = Math.min(...sides.map(([, d]) => d));
  let set = 0, cuts = [];
  for (let k = 0; k + 1 < ends.length; k++) {
    const last = k + 2 === ends.length;
    const planes = sides.map(([w, d, up]) => wall([w + (rand() - 0.5) * ledge * 7, d, up], set + (rand() - 0.5) * ledge));
    planes.push(halfSpace([-tilt[0], -1, -tilt[1]], 0.02 - ends[k]), last ? halfSpace([cap[0], 1, cap[1]], crown) : halfSpace([tilt[0], 1, tilt[1]], ends[k + 1]));
    const whole = planes.length;
    for (let i = 0; i < nicks; i++) {
      const s = Math.floor(rand() * n), w = (sides[s][0] + sides[(s + 1) % n][0]) / 2 + (sides[(s + 1) % n][0] < sides[s][0] ? Math.PI : 0) + (rand() - 0.5) * 0.4, m = normalize([Math.sin(w), (rand() - 0.25) * (last ? 0.25 : 0.8), Math.cos(w)]);
      planes.push(plane(m, reach(planes, m) - scar * (0.35 + 0.9 * rand())));
    }
    // Oblique scars shear off big corners, so planes end in slants instead of boxes.
    for (let i = last ? 2 : 0; i > 0; i--) {
      const w = (i - 1.5) * (0.6 + rand() * 1.4), m = normalize([Math.sin(w), 0.3 + rand() * 0.45, Math.cos(w)]);
      planes.push(plane(m, reach(planes, m) - scar * (0.3 + 0.7 * rand())));
    }
    put(planes);
    cuts = planes.slice(whole);
    set = ledge * (k * 0.45 + 1.6 * (rand() - 0.5));
  }
  const inset = sides.map(() => set + 0.01), first = Math.floor(rand() * n);
  let y = crown;
  heights.forEach((h, k) => {
    // Every terrace gives up the ground along one or two of the sides; what was cut off below it stays cut.
    const s = (first + k * 2) % n, open = sides[s][1] * (0.3 + 0.3 * rand());
    if (sod && !k) {
      const turf = [halfSpace([cap[0], 1, cap[1]], y + 0.012), halfSpace(under, 0.02 - y), ...sides.map((side, i) => wall(side, set + (i === s ? 0 : 0.02))), ...cuts];
      put(turf, { kind: GRASS, bevel: 0.008, seg: 0.05 });
      b.fringe(facePolygon(turf, 0).map((v) => add(v.p, [x, 0, z])), 0.034, 180);
    }
    inset[s] += open;
    inset[(s + 1) % n] += sides[(s + 1) % n][1] * 0.35 * rand();
    const block = [...sides.map((side, i) => wall(side, inset[i])), ...cuts, halfSpace(under, 0.05 - y), halfSpace([cap[0], 1, cap[1]], y + h)];
    if (narrowest(block) > broad * 0.8) put(block); // no splinters
    y += h;
  });
}

/** Where breaks cross a column of height `top`: `n` uneven beds. */
const bedding = (rand, top, n) => Array.from({ length: n - 1 }, (_, i) => (top * (i + 0.8 + (rand() - 0.5) * 0.4)) / n);

const BUTTRESS = 1.25; // height of the unit buttress

/**
 * Cliff buttress facing +z with the rim of the wall along the x axis: a prow with one broad plane on each side of its ridge,
 * lower shoulders beside it, a block leaning on its side and a broken one at its foot. Every top is a stepped, nearly level ledge.
 * Its back leans into the slope. `lean` tips the main fractures sideways; `m` mirrors it.
 */
function buttress(seed, m, { ridge = 0, open = 0.55, shoulders = [0.86, 0.7], toe = 0.36, lean = 0 } = {}) {
  const b = new Builder(seed), { rand } = b, vary = (v, by) => v + (rand() - 0.5) * by;
  const tilt = [m * vary(0.1 + lean * 0.5, 0.1), vary(0.06, 0.06)], back = [Math.PI, 0.4, 0.2];
  const put = (group, x, z, sides, top, cap, beds, o) =>
    pillar(b, { at: [m * x, z], sides: [...sides.map(([w, d, up]) => [m * w, d, up]), back], top, cap: [m * cap, vary(0.06, 0.1)], beds: bedding(rand, top, beds), tilt, group, lean: [m * lean, 0], base: 0.5, ...o }); // the ground before the wall may fall away
  put(0, ridge - lean * 0.5, 0, [[-1.38, 0.38, vary(0.13, 0.08)], [-open, vary(0.28, 0.03), vary(0.07, 0.04)], [open + 0.12, vary(0.29, 0.03), vary(0.06, 0.04)], [1.42, 0.36, vary(0.12, 0.08)]],
    BUTTRESS, vary(0, 0.24), 3, { steps: 3, rise: 0.06 });
  put(1, ridge - 0.33 - lean * 0.4, -0.05, [[-1.3, 0.28, vary(0.15, 0.08)], [vary(-0.35, 0.3), 0.23, vary(0.05, 0.03)], [0.95, 0.25, 0.03]], BUTTRESS * shoulders[0], vary(-0.1, 0.2), 2);
  put(2, ridge + 0.34 - lean * 0.4, -0.07, [[-0.8, 0.26, 0.03], [vary(0.3, 0.3), 0.24, vary(0.05, 0.03)], [1.3, 0.28, vary(0.15, 0.08)]], BUTTRESS * shoulders[1], vary(0.1, 0.2), 2);
  put(3, ridge + vary(-0.2, 0.1), 0.1, [[-1.2, 0.16, 0.08], [vary(-0.4, 0.2), 0.19, 0.08], [0.7, 0.18, 0.08], [1.5, 0.15, 0.08]], BUTTRESS * vary(0.58, 0.12), vary(0, 0.24), 2);
  put(4, ridge + vary(0.16, 0.3), 0.16, [[-1.2, 0.17, 0.12], [vary(-0.3, 0.2), 0.2, 0.14], [0.8, 0.2, 0.12], [1.5, 0.18, 0.1]], BUTTRESS * toe, vary(0, 0.3), 1);
  return b.finish({ fit: { s: 1, cx: 0, cz: 0, height: BUTTRESS } });
}

/**
 * Sea stack: columns [x, z, size, top, slant] of unequal height crowded together, their tops slanted and stepped, with blocks leaning
 * against them up to half their height and smaller ones around the foot.
 */
function stack(seed, { columns, lean, wide = 0.27, sod = false }) {
  const b = new Builder(seed), { rand } = b, tilt = [0.1 * (rand() - 0.5) + 0.08, 0.1];
  columns.forEach(([x, z, size, top, cap], group) => {
    const n = 5 + (group === 0), turn = rand() * TAU, taper = 0.36 * wide * size;
    const sides = Array.from({ length: n }, (_, i) => [turn + ((i + (rand() - 0.5) * 0.6) / n) * TAU, wide * size * (0.8 + rand() * 0.3), taper * (0.7 + rand() * 0.6)]);
    pillar(b, { at: [x, z], sides, top, cap, beds: bedding(rand, top, top > 0.6 ? 6 : 4), tilt, lean: [lean[0] * (1 - 0.7 * group), lean[1]], group, base: 0.15, scar: 0.08, ledge: 0.03, nicks: 2, steps: 3 - (group > 0), rise: 0.075, sod: sod && !group, bevel: 0.011 });
  });
  for (let i = 0, turn = rand() * TAU; i < 7; i++) {
    const tall = i < 2, w = turn + ((i * 2 + rand() * 0.6) / 7) * TAU, r = tall ? 0.12 + rand() * 0.03 : 0.06 + rand() * 0.06, q = wide * 1.3 + r * 0.7;
    const slant = [(rand() - 0.5) * 0.7, 1, (rand() - 0.5) * 0.7];
    b.hard(movePlanes(boulderPlanes(rand, [r * 1.25, tall ? 0.36 + rand() * 0.16 : 0.16 + rand() * 0.2, r], tall ? 11 : 9, { cut: 0.2, base: 0.2, top: slant }), [Math.cos(w) * q, 0, Math.sin(w) * q]), { bevel: 0.012, warp: 0.008, seg: 0.28 });
  }
  return b.finish({ tall: true });
}

/**
 * All meshes by use. `rock` is split by size because small rocks need less detail;
 * `traced` are the named rocks of the painting.
 */
export function buildShapes() {
  return {
    pebble: [pebble(3, [0.5, 0.3, 0.4]), pebble(8, [0.5, 0.26, 0.33]), pebble(15, [0.5, 0.34, 0.45])],
    small: [
      boulder(21, [0.5, 0.36, 0.4], { f: 6 }), boulder(34, [0.5, 0.32, 0.44], { f: 6, count: 8 }), boulder(47, [0.5, 0.42, 0.42], { f: 6, k: 16 }),
      faceted(52, [0.5, 0.42, 0.42], 15, { top: [0.3, 1, 0.12] }), faceted(63, [0.5, 0.36, 0.45], 16, { top: [-0.22, 1, 0.2] }),
    ],
    rock: [
      boulder(101, [0.5, 0.42, 0.42], { count: 16, k: 26, f: 13, cut: 0.34, top: [0.35, 1, 0.3], topAt: 0.95 }), boulder(117, [0.5, 0.38, 0.42], { count: 15, k: 24, f: 13, cut: 0.34, top: [-0.35, 1, 0.3], topAt: 0.92 }),
      faceted(203, [0.5, 0.48, 0.44], 19), faceted(219, [0.5, 0.42, 0.42], 18), faceted(233, [0.5, 0.54, 0.46], 21),
      cluster(301, [[0, -0.04, 0.44, 0.5, 0.38, 21], [-0.2, 0.16, 0.28, 0.3, 0.24, 17], [0.22, 0.14, 0.27, 0.24, 0.24, 16]], [[0.4, 0.28, 0.07]]),
      cluster(317, [[-0.06, 0, 0.42, 0.36, 0.36, 20], [0.2, -0.08, 0.28, 0.44, 0.27, 18], [0.12, 0.2, 0.24, 0.2, 0.2, 15]], [[-0.36, 0.3, 0.08]]),
      cluster(401, [[0.02, -0.08, 0.3, 0.55, 0.26, 18], [-0.22, 0.02, 0.24, 0.37, 0.24, 16], [0.12, 0.16, 0.25, 0.3, 0.19, 16], [0.3, -0.06, 0.18, 0.42, 0.22, 15], [-0.1, 0.18, 0.2, 0.24, 0.17, 14], [0.02, -0.26, 0.24, 0.34, 0.16, 14]], [[-0.36, 0.3, 0.09], [0.32, 0.27, 0.09], [-0.08, 0.41, 0.045]]),
      cluster(433, [[0.05, -0.06, 0.26, 0.38, 0.24, 15], [-0.08, 0.08, 0.24, 0.27, 0.2, 14], [-0.32, -0.16, 0.17, 0.25, 0.16, 12], [0.32, -0.12, 0.16, 0.22, 0.17, 12], [0.22, 0.24, 0.19, 0.17, 0.15, 13]], [[-0.27, 0.24, 0.1], [-0.05, 0.36, 0.035], [0.44, 0.12, 0.05]]),
    ],
    traced: {
      great: sculpted(501, [[-0.16, 1, 0.02, 0.55], [0.3, 1, 0.12, 0.57], [-0.6, 0.72, 0.4, 0.73], [-0.4, 0.62, 0.68, 0.64], [-0.1, 0.12, 0.99, 0.74], [0.12, 0.8, 0.58, 0.6], [0.62, 0.16, 0.77, 0.64], [0.86, 0.36, 0.3, 0.76], [0.55, -0.4, 0.73, 0.66], [-0.9, 0.3, 0.2, 0.9], [-0.35, 0.7, -0.7, 0.7], [0.5, 0.65, -0.6, 0.77], [0, -1, 0, 0.4]], { k: 26, f: 16 }),
      group: sculpted(517, [[-0.22, 1, 0.2, 0.55], [0.34, 1, 0.2, 0.58], [-0.62, 0.62, 0.45, 0.72], [-0.36, 0.3, 0.88, 0.62], [0.3, 0.62, 0.74, 0.62], [0.55, 0.2, 0.8, 0.7], [0.82, 0.5, 0.1, 0.8], [-0.5, 0.6, -0.7, 0.72], [0.4, 0.7, -0.6, 0.72], [0, -1, 0, 0.4]], { k: 26, f: 15 }),
      warm: sculpted(533, [[-0.3, 1, 0.16, 0.56], [0.1, 1, 0.3, 0.6], [-0.52, 0.58, 0.62, 0.68], [-0.12, 0.3, 0.95, 0.6], [0.7, 0.55, 0.34, 0.6], [0.5, 0.2, 0.85, 0.66], [-0.86, 0.45, 0.2, 0.82], [0.3, 0.7, -0.75, 0.74], [0, -1, 0, 0.4]], { k: 30, f: 16 }),
      cream: sculpted(549, [[-0.1, 1, 0.2, 0.54], [0.36, 1, 0.16, 0.6], [-0.6, 0.6, 0.5, 0.76], [-0.1, 0.4, 0.92, 0.62], [0.45, 0.45, 0.78, 0.66], [0.8, 0.5, 0.2, 0.8], [0.1, 0.7, -0.7, 0.72], [0, -1, 0, 0.4]], { k: 24, f: 12 }),
      block: sculpted(563, [[-0.16, 1, 0.12, 0.52], [0.36, 0.9, 0.3, 0.6], [-0.4, 0.45, 0.85, 0.62], [0.25, 0.4, 0.9, 0.6], [0.76, 0.5, 0.35, 0.68], [-0.85, 0.5, 0.1, 0.8], [0.4, 0.7, -0.6, 0.72], [0, -1, 0, 0.4]], { k: 26, f: 10, r: [1, 0.72, 0.9] }),
    },
    stack: [
      stack(601, { columns: [[0, 0, 0.96, 1, [0.42, 0.2]], [0.2, 0.09, 0.78, 0.78, [0.5, 0.2]], [-0.18, 0.12, 0.72, 0.55, [-0.4, 0.35]], [0.02, 0.2, 0.55, 0.88, [0.1, 0.5]]], lean: [-0.09, -0.03] }),
      stack(613, { columns: [[-0.03, 0, 1, 1, [0.18, 0.22]], [0.21, 0.1, 0.8, 0.7, [0.45, 0.4]], [-0.17, 0.15, 0.7, 0.5, [-0.35, 0.45]], [0.05, -0.2, 0.6, 0.86, [0.3, -0.3]]], lean: [0.07, -0.05], wide: 0.28, sod: true }),
      stack(631, { columns: [[0.03, -0.02, 0.94, 1, [-0.5, 0.25]], [-0.19, 0.07, 0.82, 0.8, [-0.55, 0.2]], [0.17, 0.14, 0.7, 0.52, [0.4, 0.45]], [-0.06, 0.2, 0.55, 0.66, [-0.2, 0.5]]], lean: [0.1, 0.02] }),
      stack(647, { columns: [[0, 0, 0.96, 1, [0.5, -0.15]], [-0.19, 0.11, 0.82, 0.62, [-0.3, 0.5]], [0.18, 0.13, 0.68, 0.8, [0.45, 0.4]], [-0.03, 0.21, 0.52, 0.9, [0.1, 0.45]]], lean: [-0.06, 0.08], wide: 0.28 }),
    ],
    buttress: [
      buttress(701, 1, { lean: 0.22 }), buttress(719, -1, { ridge: 0.05, open: 0.62, shoulders: [0.74, 0.92], toe: 0.3 }), buttress(733, 1, { ridge: -0.06, open: 0.46, shoulders: [0.94, 0.58], toe: 0.46, lean: 0.3 }),
      buttress(751, -1, { open: 0.7, shoulders: [0.82, 0.8], toe: 0.24 }), buttress(769, 1, { ridge: 0.08, open: 0.5, shoulders: [0.62, 0.88], toe: 0.4, lean: -0.18 }), buttress(787, -1, { ridge: -0.04, open: 0.58, shoulders: [0.9, 0.66], toe: 0.5 }),
      buttress(809, 1, { open: 0.66, shoulders: [0.7, 0.96], toe: 0.32, lean: 0.26 }), buttress(823, -1, { ridge: 0.03, open: 0.52, shoulders: [0.96, 0.74], toe: 0.42 }),
    ],
  };
}
