// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { clamp, hash2, lerp, rng, smoothstep, TAU } from '../core/math.js';
import { HERO } from './hero.js';

// An island is a plan: `coast` (closed spline) or `land(x, z)` (metres, + inland) gives the outline,
// `cliff(x, z)` 0..1 says where it is rocky, `ridges` are hill crests, `basins` deepen the sea floor
// and `pockets` cut sandy coves into cliffs.
const SEABED = -9.5;
const G = 512; // working grid; only cliffs and the hero beach are evaluated at full resolution
const STEEP = 0.98; // steepest grassy slope down from a cliff top, rise over run
const FLANK = 0.68; // and of a hill

// Seed 1, clockwise from the north-west headland. HERO.coast is spliced in between the two halves.
const COAST_A = [
  [-61, -32], [-64.5, -41], [-64, -51.5], [-57.5, -60.5], [-47.5, -67], [-35, -72], [-21, -74], [-7, -71], [5, -66], [17, -64], [28, -65.5],
  [38, -68], [47, -66], [54, -60], [57, -52], [55, -44.5], [52, -38], [51.5, -31.5],
];
const COAST_B = [
  [66.4, -6.6], [72.5, -1.8], [80.5, 3], [87.5, 9.5], [91, 18.5], [89.5, 28], [83, 35.5], [74, 40], [63.5, 43], [52, 46], [39.5, 50],
  [26, 54], [12, 56.5], [-2, 56.5], [-15, 55.5], [-26, 58], [-35, 64], [-45, 68], [-54.5, 66], [-59.5, 60], [-63.5, 55], [-70, 55.5], [-78, 51.5],
  [-84, 42.5], [-85, 31.5], [-80.5, 22], [-72.5, 14.5], [-64.5, 8.5], [-59, 1.5], [-56.5, -7], [-57, -16], [-58.5, -24.5],
];
// [x, z, radius]
const CLIFFS = [
  [-80, 23, 11], [-85, 36, 14], [-77, 52, 13], [-61, 58, 12], [-49, 68, 13], [-34, 64, 8], [-66, -45, 12], [-61, -57, 12], [-51, -66, 12],
  [-38, -73, 11], [-25, -75, 11], [-13, -73, 9], [59, -51, 10], [53, -63, 11], [41, -69, 9],
];
// Crest lines: { r: half width, lee: how much steeper the north side falls, p: [[x, z, height], ...] }. The northern flanks drop
// out of sight from the south, so each crest stands as an edge against the next hill.
const RIDGES = [
  { r: 30, p: [[-60, -41, 11], [-49, -45, 18], [-40, -45, 22.5], [-31, -42, 21], [-20, -40, 27], [-11, -39, 21], [0, -42, 9]] },
  { r: 15, p: [[-50, -59, 10], [-36, -60, 13], [-20, -58, 12], [-8, -56, 8]] },
  { r: 27, lee: 1.3, p: [[14, -43, 10], [27, -49, 19], [38, -51, 21], [50, -52, 12]] },
  { r: 20, lee: 1.5, p: [[-38, -12, 7], [-20, -17, 12], [-2, -20, 17], [16, -21, 13], [34, -20, 6]] },
  { r: 21, lee: 1.7, p: [[-40, 6, 8], [-22, 4, 13.5], [-2, 7, 15.5], [18, 11, 11.5], [36, 16, 6]] },
  { r: 22, lee: 2.2, p: [[-10, 37, 6], [6, 33, 9.5], [20, 29, 7.5], [32, 27, 4]] },
  { r: 22, lee: 1.3, p: [[36, -6, 5], [50, 6, 8], [64, 14, 6.5], [74, 18, 3.5]] },
  { r: 27, lee: 1.4, p: [[-74, 26, 11], [-69, 38, 14], [-52, 50, 13.5], [-37, 47, 10], [-22, 42, 5]] },
];
// { at: mouth, to: head, r: half widths there, rise: height of the sand at the head }
const POCKETS = [
  { at: [-67, 58.5], to: [-58, 46], r: [9, 6.5], rise: 1.4 },
  { at: [-58, 41], to: [-52, 33], r: [2.6, 2], rise: 1.4 },
];
// Seed 1. Reef mounds, on which `scatter.js` lays flat stones: [x, z, half length, half width, turn, level of the crown]. Two large
// broken masses, a few loose ones close to the beaches and some out on the bank, with open sand between them.
export const REEFS = [
  [33, 66, 9, 6, 0.3, -1.3], [44, 70, 10, 6.5, -0.4, -1.1], [55, 65, 8, 5, 0.7, -1.4], [48, 80, 6, 4, 0.2, -1.9],
  [-80, -21, 10, 6, 1.2, -1.3], [-86, -8, 9, 6, 1.9, -1.2], [-76, -1, 6, 4, 0.4, -1.4], [-95, -20, 6, 4, 1.4, -2],
  [83, -55, 8, 5, 0.9, -1.4], [92, -64, 6, 4, 0.2, -2.1], [-13, 73, 6, 4, -0.3, -1.4], [15, -84, 7, 4.5, 0.2, -1.4],
  [104, -12, 8, 5, 1.5, -1.9], [-56, 92, 9, 5, 0.3, -1.9], [-55, -91, 9, 5, -0.5, -1.8], [82, 84, 9, 5.5, -0.7, -2],
];

const PERM = new Uint8Array(512), GRAD_X = new Float32Array(256), GRAD_Z = new Float32Array(256);
for (let i = 0; i < 256; i++) PERM[i] = i;
for (let i = 255; i > 0; i--) {
  const j = Math.floor(hash2(i, 5, 11) * (i + 1)), t = PERM[i];
  PERM[i] = PERM[j];
  PERM[j] = t;
}
PERM.copyWithin(256, 0, 256);
for (let i = 0; i < 256; i++) {
  GRAD_X[i] = 1.5 * Math.cos((i / 256) * TAU);
  GRAD_Z[i] = 1.5 * Math.sin((i / 256) * TAU);
}

/** Gradient noise like `noise2` in core/math.js, but from tables: islands and brushes need millions of samples. */
export function noise(x, z, seed = 0) {
  const i = Math.floor(x), j = Math.floor(z), fx = x - i, fz = z - j;
  const u = fx * fx * fx * (fx * (fx * 6 - 15) + 10), v = fz * fz * fz * (fz * (fz * 6 - 15) + 10);
  const s = PERM[seed & 255] + (seed >> 8), a = PERM[(i + s) & 255], b = PERM[(i + 1 + s) & 255], k = (j + s * 7) & 255, l = (k + 1) & 255;
  const g0 = PERM[a + k], g1 = PERM[b + k], g2 = PERM[a + l], g3 = PERM[b + l];
  const p = GRAD_X[g0] * fx + GRAD_Z[g0] * fz, q = GRAD_X[g1] * (fx - 1) + GRAD_Z[g1] * fz;
  const r = GRAD_X[g2] * fx + GRAD_Z[g2] * (fz - 1), t = GRAD_X[g3] * (fx - 1) + GRAD_Z[g3] * (fz - 1);
  const m = p + (q - p) * u;
  return m + (r + (t - r) * u - m) * v;
}

const fbm = (x, z, octaves, seed) => {
  let sum = 0;
  for (let i = 0, amp = 0.5; i < octaves; i++, amp *= 0.5, x = x * 2.03 + 11.3, z = z * 2.03 - 7.1) sum += amp * noise(x, z, seed + i * 17);
  return sum;
};

function authoredPlan() {
  const spline = [...COAST_A, ...HERO.coast, ...COAST_B];
  return {
    coast: spline,
    calm: (x, z) => smoothstep(13, 24, Math.hypot(x - 61, z + 17)),
    cliff: (x, z) => {
      let open = 1;
      for (const [a, b, r] of CLIFFS) {
        const q = ((x - a) ** 2 + (z - b) ** 2) / (r * r);
        if (q < 7) open *= 1 - Math.exp(-q);
      }
      return 1 - open;
    },
    ridges: RIDGES,
    // The deep of the hero bay is the head of a channel from the open sea; others come in from the south, the west and the north.
    basins: [
      [74, -29, 8, 2.6], [87, -33, 9, 1.4], [100, -36, 10, 1.6], [16, 99, 11, 2.4], [8, 84, 8, 1.4], [-104, 6, 13, 2.4], [-92, 0, 8, 1], [50, -98, 14, 2.4], [45, -84, 9, 1.2],
      [100, 84, 13, 1.6], [-98, -80, 15, 2],
    ],
    reefs: REEFS,
    pockets: POCKETS,
    base: 3.6,
    beach: 14,
  };
}

const arc = (cx, cz, r, a0, a1, n, radius) =>
  Array.from({ length: n + 1 }, (_, i) => {
    const a = lerp(a0, a1, i / n);
    return [cx + Math.cos(a) * r, cz + Math.sin(a) * r * 0.86, radius(i / n)];
  });

/** Other seeds: a skeleton of thick curves, warped by noise. Each kind has its own silhouette and relief. */
function randomPlan(seed) {
  const r = rng(seed * 7919 + 3), between = (a, b) => lerp(a, b, r()), turn = r() * TAU;
  const kinds = {
    atoll() {
      const n = 26, gap = between(0.1, 0.2), beads = between(0, 9);
      return {
        bones: [arc(0, 0, between(50, 58), 0, TAU * (1 - gap), n, (t) => 7 + 7.5 * smoothstep(-0.2, 0.7, noise(t * 8 + beads, 3.3, seed)) + 6 * smoothstep(0.12, 0, Math.abs(t - 0.5))), [[between(-14, 10), between(-12, 12), 7]]],
        ridges: [], rocky: -0.55, base: 3, basins: [[0, 0, 24, 1.8]], warp: 0.75, grow: 1.05, beach: 7,
      };
    },
    twins() {
      const d = between(35, 41), a = between(20, 25), b = between(15, 20);
      return {
        bones: [[[-d - 14, -10, a - 5], [-d, 6, a]], [[d, -8, b], [d + 13, 9, b - 5]], [[-d, 6, 9], [0, between(-14, 14), 3.6], [d, -8, 8]]],
        ridges: [{ r: a, p: [[-d - 20, -12, 9], [-d - 4, -2, 20], [-d + 8, 10, 9]] }, { r: b, p: [[d - 5, -12, 8], [d + 3, -3, 14], [d + 15, 8, 6]] }],
        rocky: 0.02, base: 3.4, basins: [], warp: 1, grow: 1.2, beach: 10,
      };
    },
    bar() {
      const bend = between(15, 28), k = r() < 0.5 ? 1 : -1;
      return {
        bones: [[[-88, bend * k, 5], [-52, 4 * k, 11], [-12, -bend * 0.5 * k, 13], [30, -2 * k, 17], [58, bend * k, 13], [76, bend * 1.6 * k, 5]]],
        ridges: [{ r: 17, p: [[14, -5 * k, 5], [32, -2 * k, 11.5], [50, bend * 0.8 * k, 6]] }, { r: 13, p: [[-56, 5 * k, 3], [-38, -1 * k, 5.5], [-20, -bend * 0.4 * k, 3]] }],
        rocky: -0.2, base: 2.8, basins: [], warp: 0.85, grow: 1.08, beach: 8,
      };
    },
    crags() {
      const arms = 5, bones = [], ridges = [];
      for (let i = 0; i < arms; i++) {
        const a = (i / arms) * TAU + between(-0.3, 0.3), l = between(36, 58);
        const at = (t, w) => [Math.cos(a) * l * t, Math.sin(a) * l * t, w];
        bones.push([at(0, 24), at(0.55, 16), at(1, 8)]);
        ridges.push({ r: 24, p: [at(0.08, 15), at(0.45, between(13, 18)), at(0.95, between(8, 12))] });
      }
      return { bones, ridges, rocky: 0.3, base: 5, basins: [], warp: 1.1, grow: 1.3, beach: 8 };
    },
    crescent() {
      const w = between(16, 19), at = arc(0, 8, 47, 0.75, TAU - 1.0, 14, (t) => 6 + w * Math.sin(Math.PI * clamp(t * 0.9 + 0.05)));
      return {
        bones: [at],
        ridges: [{ r: 23, p: at.slice(2, 8).map(([x, z], i) => [x * 1.04, z * 1.04, [6, 11, 17, 20, 13, 9][i]]) }, { r: 18, p: at.slice(8, 13).map(([x, z], i) => [x, z, [7, 12, 14, 9, 5][i]]) }],
        rocky: 0.03, base: 3.2, basins: [[8, 8, 17, 1.2]], warp: 0.8, grow: 1.05, beach: 10,
      };
    },
    scattered() {
      const bones = [[[-20, 8, 19], [4, -6, 22], [18, 6, 14]]], ridges = [{ r: 23, p: [[-26, 10, 9], [-6, 0, 18], [8, -8, 15], [20, 4, 7]] }];
      for (let i = 0; i < 6; i++) {
        const a = (i / 6) * TAU + between(-0.25, 0.25), d = between(56, 74), size = between(5, 13), x = Math.cos(a) * d, z = Math.sin(a) * d;
        bones.push([[x, z, size], [x + between(-9, 9), z + between(-9, 9), size * 0.6]]);
        if (size > 7) ridges.push({ r: size * 1.2, p: [[x - 2, z, size * 0.8], [x + 3, z + 1, size * 0.6]] });
      }
      return { bones, ridges, rocky: 0.08, base: 3, basins: [], warp: 0.9, grow: 1.12, beach: 8 };
    },
  };
  const names = Object.keys(kinds), plan = kinds[names[(seed - 2 + names.length * 1000) % names.length]]();
  const g = plan.grow, c = Math.cos(turn) * g, s = Math.sin(turn) * g;
  const spin = ([x, z, ...rest]) => [x * c - z * s, (x * s + z * c) * 0.9, ...rest];
  const bones = plan.bones.map((b) => b.map(([x, z, w]) => spin([x, z, w * g])));
  return {
    ...plan,
    ridges: plan.ridges.map((q) => ({ r: q.r * g, p: q.p.map(spin) })),
    basins: plan.basins.map(spin),
    land(x, z) {
      const k = plan.warp, u = x + k * 15 * noise(x / 41, z / 41, seed + 1), v = z + k * 15 * noise(x / 41, z / 41, seed + 2);
      let d = -1e3;
      for (const b of bones) d = softMax(d, boneDistance(b, u, v), 7);
      return d + k * (6.5 * noise(x / 17, z / 17, seed + 3) + 2.2 * noise(x / 7, z / 7, seed + 4));
    },
    cliff: (x, z) => 0.42 + plan.rocky + 0.75 * noise(x / 37 + 5, z / 37, seed + 9),
  };
}

function softMax(a, b, k) {
  const h = clamp(0.5 + (0.5 * (a - b)) / k);
  return lerp(b, a, h) + k * h * (1 - h);
}

// Distance into a polyline whose points carry a radius; + inside.
function boneDistance(pts, x, z) {
  if (pts.length === 1) return pts[0][2] - Math.hypot(x - pts[0][0], z - pts[0][1]);
  let best = -1e3;
  for (let i = 1; i < pts.length; i++) {
    const [ax, az, ar] = pts[i - 1], [bx, bz, br] = pts[i], ex = bx - ax, ez = bz - az;
    const t = clamp(((x - ax) * ex + (z - az) * ez) / (ex * ex + ez * ez));
    best = Math.max(best, lerp(ar, br, t) - Math.hypot(x - ax - ex * t, z - az - ez * t));
  }
  return best;
}

/** Closed Catmull-Rom through `pts`, roughened into small bays and points except where `calm` is 0. */
function outline(pts, calm) {
  const smooth = [], n = pts.length;
  for (let i = 0; i < n; i++) {
    const p0 = pts[(i + n - 1) % n], p1 = pts[i], p2 = pts[(i + 1) % n], p3 = pts[(i + 2) % n];
    const steps = Math.max(2, Math.ceil(Math.hypot(p2[0] - p1[0], p2[1] - p1[1]) / 0.9));
    for (let s = 0; s < steps; s++) {
      const t = s / steps, t2 = t * t, t3 = t2 * t;
      const cr = (k) => 0.5 * (2 * p1[k] + (p2[k] - p0[k]) * t + (2 * p0[k] - 5 * p1[k] + 4 * p2[k] - p3[k]) * t2 + (3 * p1[k] - p0[k] - 3 * p2[k] + p3[k]) * t3);
      smooth.push([cr(0), cr(1)]);
    }
  }
  const m = smooth.length;
  return smooth.map(([x, z], i) => {
    const a = smooth[(i + m - 1) % m], b = smooth[(i + 1) % m], tx = b[0] - a[0], tz = b[1] - a[1], l = Math.hypot(tx, tz) || 1;
    const d = calm(x, z) * (3 * noise(x / 19, z / 19, 71) + 1.3 * noise(x / 8, z / 8, 72));
    return [x - (tz / l) * d, z + (tx / l) * d];
  });
}

/**
 * Working-grid fields from either form of outline: distances `near` to the coast (+ inland) and `strand` to its sandy stretches,
 * and `wall`, whether the nearest coast is a cliff.
 */
function coastDistance(plan, size) {
  const N = G * G, cell = size / G, at = (i) => (i + 0.5) * cell - size / 2;
  const px = new Float32Array(N).fill(1e5), pz = new Float32Array(N).fill(1e5), inland = new Uint8Array(N);
  const offer = (i, j, x, z) => {
    if (i < 0 || j < 0 || i >= G || j >= G) return;
    const o = j * G + i, ax = at(i), az = at(j);
    if ((x - ax) ** 2 + (z - az) ** 2 < (px[o] - ax) ** 2 + (pz[o] - az) ** 2) { px[o] = x; pz[o] = z; }
  };
  if (plan.coast) {
    const c = outline(plan.coast, plan.calm), n = c.length;
    for (let k = 0; k < n; k++) {
      const [ax, az] = c[k], [bx, bz] = c[(k + 1) % n], ex = bx - ax, ez = bz - az, ee = ex * ex + ez * ez || 1;
      const i0 = Math.floor((Math.min(ax, bx) + size / 2) / cell) - 2, i1 = Math.floor((Math.max(ax, bx) + size / 2) / cell) + 2;
      const j0 = Math.floor((Math.min(az, bz) + size / 2) / cell) - 2, j1 = Math.floor((Math.max(az, bz) + size / 2) / cell) + 2;
      for (let j = j0; j <= j1; j++)
        for (let i = i0; i <= i1; i++) {
          const t = clamp(((at(i) - ax) * ex + (at(j) - az) * ez) / ee);
          offer(i, j, ax + ex * t, az + ez * t);
        }
    }
    for (let j = 0; j < G; j++) {
      const z = at(j), hits = [];
      for (let k = 0; k < n; k++) {
        const [ax, az] = c[k], [bx, bz] = c[(k + 1) % n];
        if (az > z !== bz > z) hits.push(((bx - ax) * (z - az)) / (bz - az) + ax);
      }
      hits.sort((a, b) => a - b);
      for (let q = 0; q + 1 < hits.length; q += 2)
        for (let i = Math.max(0, Math.ceil((hits[q] + size / 2) / cell - 0.5)); i < G && at(i) < hits[q + 1]; i++) inland[j * G + i] = 1;
    }
  } else {
    const f = resample(grid(G / 2, size, plan.land), G / 2, G);
    for (let j = 0; j < G; j++) for (let i = 0; i < G; i++) inland[j * G + i] = f[j * G + i] > 0 ? 1 : 0;
    for (let j = 1; j < G - 1; j++)
      for (let i = 1; i < G - 1; i++) {
        const o = j * G + i, v = inland[o];
        if (inland[o - 1] === v && inland[o + 1] === v && inland[o - G] === v && inland[o + G] === v) continue;
        const gx = (f[o + 1] - f[o - 1]) / (2 * cell), gz = (f[o + G] - f[o - G]) / (2 * cell), k = f[o] / Math.max(gx * gx + gz * gz, 0.05);
        offer(i, j, at(i) - clamp(k * gx, -cell, cell), at(j) - clamp(k * gz, -cell, cell));
      }
  }
  const take = (o, q, ax, az) => {
    if ((px[q] - ax) ** 2 + (pz[q] - az) ** 2 < (px[o] - ax) ** 2 + (pz[o] - az) ** 2) { px[o] = px[q]; pz[o] = pz[q]; }
  };
  // Nearest coast points spread in two sweeps over the grid.
  const spread = () => {
    for (const s of [1, -1])
      for (let b = 1; b < G; b++) {
        const j = s > 0 ? b : G - 1 - b, az = at(j), row = j * G;
        for (let i = 0; i < G; i++) {
          const o = row + i, q = o - s * G, ax = at(i);
          take(o, q, ax, az);
          if (i > 0) take(o, q - 1, ax, az);
          if (i < G - 1) take(o, q + 1, ax, az);
        }
        for (let i = 1; i < G; i++) take(row + i, row + i - 1, at(i), az);
        for (let i = G - 2; i >= 0; i--) take(row + i, row + i + 1, at(i), az);
      }
    const d = new Float32Array(N);
    for (let j = 0, o = 0; j < G; j++) for (let i = 0; i < G; i++, o++) d[o] = Math.hypot(px[o] - at(i), pz[o] - at(j));
    return d;
  };
  const near = spread(), wall = new Float32Array(N);
  for (let o = 0; o < N; o++) {
    wall[o] = smoothstep(0.42, 0.62, plan.cliff(px[o], pz[o]));
    if (near[o] > 1.5 * cell || wall[o] > 0.35) px[o] = pz[o] = 1e5;
  }
  const strand = spread();
  for (let o = 0; o < N; o++) {
    strand[o] = Math.min(strand[o], 60);
    if (!inland[o]) near[o] = -near[o];
  }
  return { near, strand, wall };
}

function grid(n, size, fn) {
  const out = new Float32Array(n * n), cell = size / n;
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) out[j * n + i] = fn((i + 0.5) * cell - size / 2, (j + 0.5) * cell - size / 2);
  return out;
}

/** Enlarges a square field with a Catmull-Rom filter, which leaves no grid creases in slopes. */
function resample(src, n, m, out = new Float32Array(m * m)) {
  const idx = new Int32Array(m * 4), w = new Float32Array(m * 4);
  for (let i = 0; i < m; i++) {
    const u = ((i + 0.5) * n) / m - 0.5, k = Math.floor(u), t = u - k;
    const f = [((2 - t) * t - 1) * t / 2, (t * t * (3 * t - 5) + 2) / 2, ((4 - 3 * t) * t + 1) * t / 2, (t - 1) * t * t / 2];
    for (let q = 0; q < 4; q++) { idx[i * 4 + q] = clamp(k - 1 + q, 0, n - 1); w[i * 4 + q] = f[q]; }
  }
  const wide = new Float32Array(n * m);
  for (let j = 0; j < n; j++)
    for (let i = 0, a = 0; i < m; i++, a += 4)
      wide[j * m + i] = src[j * n + idx[a]] * w[a] + src[j * n + idx[a + 1]] * w[a + 1] + src[j * n + idx[a + 2]] * w[a + 2] + src[j * n + idx[a + 3]] * w[a + 3];
  for (let j = 0, a = 0; j < m; j++, a += 4) {
    const r0 = idx[a] * m, r1 = idx[a + 1] * m, r2 = idx[a + 2] * m, r3 = idx[a + 3] * m;
    for (let i = 0; i < m; i++) out[j * m + i] = wide[r0 + i] * w[a] + wide[r1 + i] * w[a + 1] + wide[r2 + i] * w[a + 2] + wide[r3 + i] * w[a + 3];
  }
  return out;
}

/** Two box blurs of `r` cells, in place, over a w x h block; `tmp` is scratch of the same size. */
export function blur(f, w, h, r, tmp) {
  const line = (src, dst, o, step, n) => {
    let sum = 0;
    for (let k = -r; k <= r; k++) sum += src[o + clamp(k, 0, n - 1) * step];
    for (let i = 0; i < n; i++) {
      dst[o + i * step] = sum / (2 * r + 1);
      sum += src[o + Math.min(i + r + 1, n - 1) * step] - src[o + Math.max(i - r, 0) * step];
    }
  };
  for (let pass = 0; pass < 2; pass++) {
    for (let j = 0; j < h; j++) line(f, tmp, j * w, 1, w);
    for (let i = 0; i < w; i++) line(tmp, f, i, w, h);
  }
  return f;
}

/** Lowers whatever rises more than `rise(o)` from one cell to the next, so hills stay grassy and only cliffs are steep. */
function easeSlopes(h, rise) {
  const ease = (o, s) => {
    const r = rise(o), low = Math.min(h[o - s], h[o - s * G]) + r, across = Math.min(h[o - s * G - 1], h[o - s * G + 1]) + r * Math.SQRT2;
    h[o] = Math.min(h[o], low, across);
  };
  for (let o = G + 1; o < G * G - G - 1; o++) ease(o, 1);
  for (let o = G * G - G - 2; o > G; o--) ease(o, -1);
}

const CELL = 5.2, BLOCKS = 128; // cells repeat every BLOCKS, beyond the map
const JITTER = Float32Array.from({ length: BLOCKS * BLOCKS * 4 }, (_, k) => {
  const v = hash2((k >> 2) % BLOCKS, Math.floor(k / 4 / BLOCKS), 31 + (k & 3));
  return k & 2 ? v : 0.1 + 0.8 * v;
});
/**
 * Blocky rock pattern: jittered cells, each pushed in or out by a constant amount, with narrow joints.
 * Writes [offset -1..1, second random 0..1] to `out`.
 */
export function crag(x, z, out) {
  const u = x / CELL, v = z / CELL, i0 = Math.floor(u), j0 = Math.floor(v);
  let near = 1e9, w = 0, a = 0, b = 0;
  for (let j = j0 - 1; j <= j0 + 1; j++)
    for (let i = i0 - 1; i <= i0 + 1; i++) {
      const c = ((j & (BLOCKS - 1)) * BLOCKS + (i & (BLOCKS - 1))) * 4, x0 = i + JITTER[c] - u, z0 = j + JITTER[c + 1] - v, d = Math.sqrt(x0 * x0 + z0 * z0) * CELL;
      if (d > near + 1.2) continue;
      if (d < near - 1.2) w = a = b = 0;
      near = Math.min(near, d);
      const k = Math.exp(-5 * d);
      w += k;
      a += k * JITTER[c + 2];
      b += k * JITTER[c + 3];
    }
  out[0] = (a / w) * 2 - 1;
  out[1] = b / w;
  return out;
}

/** Rounded hills around the ridges of the plan. */
function hills(plan, seed) {
  return (x, z) => {
    const u = x + 5 * noise(x / 23, z / 23, seed + 41), v = z + 5 * noise(x / 23, z / 23, seed + 42);
    let sum = plan.base ** 3;
    for (const { r, lee = 1, p } of plan.ridges) {
      let best = 0;
      for (let i = 1; i < p.length; i++) {
        const [ax, az, ah] = p[i - 1], [bx, bz, bh] = p[i], ex = bx - ax, ez = bz - az;
        const t = clamp(((u - ax) * ex + (v - az) * ez) / (ex * ex + ez * ez));
        const dz = v - az - ez * t, q = (Math.hypot(u - ax - ex * t, dz) / r) * (dz < 0 ? lee : 1);
        if (q < 2.2) best = Math.max(best, lerp(ah, bh, t) * Math.exp(-1.7 * Math.pow(q, 1.9)));
      }
      sum += best ** 3;
    }
    return Math.cbrt(sum);
  };
}

/** Distance from the centre, measured so that equal values form a rounded square. */
const borderDistance = (x, z) => (Math.abs(x) ** 3.2 + Math.abs(z) ** 3.2) ** (1 / 3.2);

/** Depth of the open sea floor `q` metres from the beach: a shallow apron, then an even slope of one in seventeen. */
const seaDepth = (q) => 1.1 * (1 - Math.exp(-q / 9)) + 0.35 * Math.log1p(Math.exp((q - 12) / 6)) - 0.044;

/** Fills `out` (res x res metres above sea level). Seed 1 is the authored island containing the beach of the reference painting. */
export function generateIsland(out, res, size, seed = 1) {
  const plan = seed === 1 ? authoredPlan() : randomPlan(seed);
  const N = G * G, cell = size / G, { near, strand, wall } = coastDistance(plan, size), tmp = new Float32Array(N);
  // Away from the coast the distance is smoothed, which removes creases where two shores are equally far.
  blur(strand, G, G, 5, tmp);
  blur(wall, G, G, 12, tmp);
  const mid = blur(near.slice(), G, G, 6, tmp), far = blur(mid.slice(), G, G, 14, tmp);
  const up = (fn, n = G / 4) => resample(grid(n, size, fn), n, G);
  const land = up(hills(plan, seed)), hummocks = up((x, z) => 0.8 * fbm(x / 17, z / 17, 2, seed + 44));
  const gullies = up((x, z) => Math.max(0, 1 - Math.abs(noise(x / 15, z / 15, seed + 43)) * 3)), steps = up((x, z) => 1.6 * noise(x / 27, z / 27, seed + 45));
  easeSlopes(land, () => FLANK * cell);
  blur(land, G, G, 3, tmp);
  for (let o = 0; o < N; o++) {
    // Shallow gullies furrow the flanks, and slopes pause every few metres.
    const h = land[o] + hummocks[o] - 1.1 * gullies[o] * smoothstep(5, 9, land[o]) * smoothstep(21, 15, land[o]);
    land[o] = h + 0.25 * Math.sin((h + steps[o]) * 1.45);
  }
  const rocky = up((x, z) => smoothstep(0.42, 0.62, plan.cliff(x, z) + 0.16 * noise(x / 9, z / 9, seed + 51)), G / 2);
  const bluff = blur(rocky.map((c, o) => c * smoothstep(20, 10, near[o])), G, G, 6, tmp);
  const wide = up((x, z) => plan.beach * (1 + clamp(0.55 * noise(x / 24, z / 24, seed + 52), -0.4, 0.4)));
  const dip = up((x, z) => {
    let deep = 0;
    for (const [a, b, r, k] of plan.basins) deep += k * Math.exp(-((x - a) ** 2 + (z - b) ** 2) / (r * r));
    return deep;
  });
  const reef = up((x, z) => smoothstep(0.18, 0.5, fbm(x / 15, z / 15, 3, seed + 54) * 1.5) * (0.75 + 0.6 * noise(x / 4.5, z / 4.5, seed + 55)), G / 2);
  const bars = up((x, z) => noise(x / 24, z / 24, seed + 56));
  // The slope runs out in long fingers and is cut by inlets; washes of shallower ground break up its lower half.
  const reach = up((x, z) => 1 / Math.max(0.75, 1.05 + 0.35 * noise(x / 43, z / 43, seed + 57) + 0.25 * noise(x / 21, z / 21, seed + 58)));
  const wash = up((x, z) => smoothstep(0.05, 0.5, noise(x / 19, z / 19, seed + 62) + 0.35 * noise(x / 9, z / 9, seed + 63)));
  // The shelf ends in a long bank, which starts anywhere between the beach and the open sea: here a channel comes in, there a shoal
  // runs out. The last fall, just inside the map, lies in water too deep to show it.
  const room = up((x, z) => Math.max(0, size * 0.49 - borderDistance(x, z)));
  const brink = up((x, z) => 0.64 + 1.1 * noise(x / 44, z / 44, seed + 59) + 0.3 * noise(x / 16, z / 16, seed + 60));
  const inset = up((x, z) => 5 + 18 * noise(x / 33, z / 33, seed + 61) + 7 * noise(x / 12, z / 12, seed + 64));
  const bank = (o, e) => {
    const whole = e + Math.max(0, room[o] - inset[o]) + 1, start = clamp(brink[o], 0, Math.max(0, 1 - 24 / whole));
    return 4.4 * clamp((e / whole - start) / (1 - start)) ** 1.15 + (-SEABED - 4.4) * smoothstep(12, 0, room[o]);
  };

  const soft = new Float32Array(N), top = new Float32Array(N), foot = new Float32Array(N);
  for (let o = 0; o < N; o++) {
    const s = near[o], c = rocky[o], a = Math.abs(s);
    const d = lerp(lerp(s, mid[o], smoothstep(4, 9, a)), far[o], smoothstep(14, 30, a));
    if (s >= 0) {
      // Foreshore, berm, then low dunes where the grass starts. Hills rise only behind sandy shores, not behind cliffs.
      const w = wide[o], beach = 0.1 * d - 0.03 * Math.max(0, d - 3) + 0.95 * smoothstep(w - 4, w + 3, d) - 0.05 * Math.max(0, d - w);
      soft[o] = lerp(beach + 0.16 * bars[o] * smoothstep(3, 8, d), land[o], smoothstep(w - 2, w + 13, strand[o]));
    }
    // Rocky shores stand in deeper water. Sandy ones reach the same floor within a few metres, so the two always join.
    const e = Math.max(0, -d), run = e * lerp(1, reach[o], smoothstep(3, 22, e));
    const out = bank(o, e) ** 3, floor = (drop) => -Math.cbrt(seaDepth(run + 12 * wall[o] * drop * Math.exp(-e / 16)) ** 3 + out);
    const relief = smoothstep(4, 14, e) * (1 - 0.9 * wall[o]), bar = Math.exp(-(((e - 11 - 5 * bars[o]) / 3.2) ** 2)) * smoothstep(-0.15, 0.3, bars[o]);
    const shape = (h) => h * (1 - 0.32 * wash[o] * smoothstep(14, 30, e) * smoothstep(-8.5, -6, h)) + (0.4 * bar + 0.6 * reef[o] * (1 - smoothstep(26, 44, e))) * relief - dip[o] * smoothstep(3, 11, e);
    if (s < 0) soft[o] = shape(floor(smoothstep(0, 12, e)));
    foot[o] = shape(floor(1));
    // Cliff tops belong to the hills behind; the sea below a cliff must not pull them down.
    const high = softMax(land[o], 8.6 + 2.5 * bars[o], 2.5);
    top[o] = s >= 0 ? lerp(soft[o], high, c) : c > 0.3 ? 1e3 : soft[o];
  }
  easeSlopes(top, (o) => lerp(FLANK, STEEP, smoothstep(0, 0.2, bluff[o])) * cell);
  // Steep sand would show as rock, so nothing but the cliff feet falls faster than about two in five under water.
  raiseReefs(soft, foot, near, size, seed, plan.reefs);
  const bed = soft.map((h, o) => (near[o] < 0 ? h : 0));
  easeSlopes(bed, () => 0.42 * cell);
  for (let o = 0; o < N; o++) {
    if (near[o] >= 0) soft[o] = top[o];
    else {
      soft[o] = bed[o];
      foot[o] = Math.min(foot[o], bed[o]);
      top[o] = Math.max(top[o] + STEEP * near[o], 1);
    }
  }
  resample(blur(soft, G, G, 1, tmp), G, res, out);

  // Cliffs: the wall steps in and out with the rock blocks and drops over a lower ledge into deep water.
  const block = [0, 0], fine = [0, 0], k = G / res;
  for (let j = 0; j < G; j++)
    for (let i = 0; i < G; i++) {
      const q = j * G + i;
      if (rocky[q] < 0.004 || near[q] < -14) continue;
      const n = res / G;
      for (let b = 0; b < n; b++)
        for (let a = 0; a < n; a++) {
          const u = clamp((i * n + a + 0.5) * k - 0.5, 0, G - 1.001), v = clamp((j * n + b + 0.5) * k - 0.5, 0, G - 1.001);
          const iu = u | 0, iv = v | 0, fx = u - iu, fz = v - iv, o = iv * G + iu;
          const pick = (f) => lerp(lerp(f[o], f[o + 1], fx), lerp(f[o + G], f[o + G + 1], fx), fz);
          const c = pick(rocky), t = pick(top), base = pick(foot), s = pick(near);
          const x = (u + 0.5) * cell - size / 2, z = (v + 0.5) * cell - size / 2;
          let h;
          if (s < -7) h = base;
          else if (s > 11) h = t;
          else {
            crag(x, z, block);
            crag(x * 2.6 + 40, z * 2.6, fine);
            const e = s + 2.7 * block[0] + 0.75 * fine[0], ledge = 0.24 + 0.42 * block[1];
            const wall = ledge * smoothstep(-2.6, -1.3, e) + (0.93 - ledge) * smoothstep(0.7, 2.3, e) + 0.07 * smoothstep(2, 8, e);
            // Notches cut in from the sea end on dry ledges, never in pits below sea level.
            const low = lerp(base, 0.5 + 0.12 * s, smoothstep(0, 1.6, s));
            h = low + (t - low) * wall + 0.5 * (fine[1] - 0.5) * wall * smoothstep(9, 4, s);
          }
          const p = (j * n + b) * res + i * n + a;
          out[p] = lerp(out[p], h, c);
        }
    }
  for (const p of plan.pockets || []) cutPocket(out, res, size, p);
  if (seed === 1) heroBeach(out, res, size);

  // Land and shoals near the map border sink into the open sea.
  const half = size / 2, step = size / res;
  for (let j = 0, o = 0; j < res; j++)
    for (let i = 0; i < res; i++, o++) {
      const x = Math.abs((i + 0.5) * step - half), z = Math.abs((j + 0.5) * step - half);
      if (out[o] <= SEABED) out[o] = SEABED;
      else if (Math.max(x, z) > half * 0.7) out[o] = lerp(out[o], SEABED, smoothstep(half * 0.92, half * 0.99, Math.max(x, z, borderDistance(x, z) * 0.94)));
    }
}

/** Soft mounds on the shelf, 8 to 20 m across: the `planned` ones, or groups at random, which `scatter.js` finds by their shape. */
function raiseReefs(soft, foot, near, size, seed, planned) {
  const r = rng(seed * 311 + 7), cell = size / G, at = (i) => (i + 0.5) * cell - size / 2, reefs = [];
  const mound = (x, z, long = lerp(5, 9, r()), wide = long * lerp(0.6, 0.9, r()), turn = r() * TAU, top = lerp(-1.8, -1.1, r())) => {
    const c = Math.cos(turn), s = Math.sin(turn);
    const i = Math.floor((x + size / 2) / cell), j = Math.floor((z + size / 2) / cell), n = Math.ceil((long * 1.4) / cell);
    for (let b = Math.max(0, j - n); b <= Math.min(G - 1, j + n); b++)
      for (let a = Math.max(0, i - n); a <= Math.min(G - 1, i + n); a++) {
        const dx = at(a) - x, dz = at(b) - z, q = Math.max(0, Math.hypot((dx * c + dz * s) / long, (dz * c - dx * s) / wide) + 0.35 * noise(at(a) / 4, at(b) / 4, seed + 64));
        const o = b * G + a, lift = Math.max(0, top - soft[o]) * smoothstep(1, 0.35, q);
        soft[o] += lift;
        foot[o] += lift;
      }
  };
  if (planned) return planned.forEach((p) => mound(...p));
  for (let tries = 0; reefs.length < 7 && tries < 4000; tries++) {
    const i = Math.floor(r() * G), j = Math.floor(r() * G), o = j * G + i, x = at(i), z = at(j);
    if (soft[o] > -1.9 || soft[o] < -5 || near[o] > -24 || near[o] < -52 || reefs.some((q) => Math.hypot(q[0] - x, q[1] - z) < 32)) continue;
    reefs.push([x, z]);
    mound(x, z);
    for (let k = Math.floor(r() * 3), a = r() * TAU; k > 0; k--, a += lerp(1.5, 3, r())) {
      const d = lerp(9, 14, r());
      mound(x + Math.cos(a) * d, z + Math.sin(a) * d);
    }
  }
}

/** Cuts a sandy cove, or a narrow dark recess, out of a cliff. The sand runs on under water until it meets the floor. */
function cutPocket(out, res, size, { at: [ax, az], to: [bx, bz], r: [ra, rb], rise }) {
  const cell = size / res, ex = bx - ax, ez = bz - az, length = Math.hypot(ex, ez), reach = 14, block = [0, 0], fine = [0, 0];
  const index = (v) => clamp(Math.floor((v + size / 2) / cell), 0, res - 1);
  for (let j = index(Math.min(az, bz) - reach); j <= index(Math.max(az, bz) + reach); j++)
    for (let i = index(Math.min(ax, bx) - reach); i <= index(Math.max(ax, bx) + reach); i++) {
      const x = (i + 0.5) * cell - size / 2, z = (j + 0.5) * cell - size / 2, o = j * res + i;
      const along = ((x - ax) * ex + (z - az) * ez) / length, across = Math.abs((x - ax) * ez - (z - az) * ex) / length;
      const inside = along > length ? rb - Math.hypot(across, along - length) : lerp(ra, rb, clamp(along / length)) - across;
      if (inside < -3 || along < -12) continue;
      crag(x, z, block);
      crag(x * 2.6 + 40, z * 2.6, fine);
      const open = along > 0 ? smoothstep(-0.4, 1.3, inside + 0.18 * ra * block[0] + 0.4 * fine[0]) : smoothstep(-0.4, lerp(1.3, 5, Math.min(1, -along / 5)), inside) * smoothstep(-12, -4, along);
      const sand = along > 0 ? rise * (1 - (1 - Math.min(1, along / length)) ** 1.6) : 0.12 * along;
      out[o] = lerp(out[o], sand, open);
    }
}

// Water depth read off the colours of the reference painting, placed where the hero camera sees that patch of sea floor: [x, z, metres].
const HERO_DEPTH = [
  [56.7, -24.8, 0.77], [58.1, -25.3, 1.17], [59.6, -25.9, 1.6], [61.3, -26.2, 1.87], [63.0, -27.0, 2.43], [64.8, -27.6, 2.89], [66.6, -27.7, 3], [68.6, -28.3, 3.49], [70.7, -28.9, 3.93],
  [72.7, -29.1, 4.08], [74.5, -28.8, 3.84], [76.0, -28.2, 3.41], [57.6, -22.9, 0.85], [59.1, -23.3, 1.21], [60.5, -23.7, 1.54], [62.1, -24.2, 1.94], [63.8, -24.8, 2.48], [65.5, -25.1, 2.75],
  [67.3, -25.7, 3.25], [69.4, -26.8, 4.19], [71.5, -27.2, 4.59], [73.2, -27.0, 4.37], [74.9, -26.6, 4.06], [76.5, -26.3, 3.82], [58.6, -21.1, 0.86], [59.9, -21.4, 1.16], [61.4, -21.7, 1.41],
  [62.8, -22.1, 1.86], [64.4, -22.7, 2.47], [66.1, -23.2, 2.92], [68.0, -23.9, 3.58], [69.8, -24.2, 3.93], [71.5, -24.1, 3.82], [73.4, -24.4, 4.1], [75.2, -24.5, 4.19], [59.4, -19.4, 0.78],
  [60.7, -19.6, 1.05], [62.1, -19.9, 1.3], [63.5, -20.3, 1.82], [65.1, -20.9, 2.4], [66.7, -21.2, 2.74], [68.2, -21.3, 2.89], [69.9, -21.6, 3.16], [71.8, -22.0, 3.68], [73.7, -22.5, 4.23],
  [75.4, -22.5, 4.18], [60.2, -17.8, 0.61], [61.4, -18.0, 0.91], [62.7, -18.3, 1.23], [64.1, -18.6, 1.61], [65.5, -18.9, 1.97], [67.0, -19.0, 2.2], [68.4, -19.1, 2.3], [69.8, -19.1, 2.3],
  [72.0, -20.2, 3.61], [73.5, -20.1, 3.5], [60.9, -16.4, 0.51], [62.1, -16.6, 0.89], [63.3, -16.8, 1.11], [64.6, -16.9, 1.31], [65.9, -17.1, 1.62], [67.3, -17.3, 1.86], [68.8, -17.6, 2.3],
  [70.5, -18.0, 2.84], [71.9, -18.1, 2.92], [73.2, -18.0, 2.81], [61.5, -15.1, 0.37], [62.6, -15.2, 0.64], [63.8, -15.4, 0.86], [65.1, -15.5, 1.12], [66.3, -15.7, 1.35], [67.6, -15.8, 1.56],
  [69.0, -16.1, 1.98], [70.5, -16.3, 2.39], [71.8, -16.3, 2.37], [62.1, -13.9, 0.18], [63.2, -14.0, 0.41], [64.3, -14.1, 0.65], [65.4, -14.2, 0.87], [66.6, -14.3, 1.09], [67.9, -14.5, 1.41],
  [69.2, -14.7, 1.71], [70.6, -14.8, 1.95], [71.8, -14.8, 1.99], [62.6, -12.8, 0.12], [63.6, -12.9, 0.28], [64.7, -13.0, 0.42], [65.8, -13.1, 0.61], [66.9, -13.2, 0.84], [68.1, -13.3, 1.12],
  [69.4, -13.4, 1.36], [70.6, -13.5, 1.52], [63.0, -11.9, 0.08], [64.0, -11.9, 0.16], [65.1, -12.0, 0.25], [66.1, -12.0, 0.39], [67.2, -12.1, 0.61], [68.3, -12.2, 0.85], [69.4, -12.2, 0.98],
  [70.5, -12.2, 1.01], [63.5, -11.0, 0.04], [64.4, -11.0, 0.08], [65.4, -11.1, 0.17], [66.4, -11.1, 0.25], [67.4, -11.2, 0.49], [68.5, -11.2, 0.74], [69.5, -11.2, 0.7],
];

// Signed distance to a traced line running north to south; + on its landward (west) side.
function lineDistance(line, x, z) {
  let best = 1e9, side = 1;
  for (let i = 1; i < line.length; i++) {
    const [ax, az] = line[i - 1], [bx, bz] = line[i], ex = bx - ax, ez = bz - az;
    const t = clamp(((x - ax) * ex + (z - az) * ez) / (ex * ex + ez * ez));
    const dx = x - ax - ex * t, dz = z - az - ez * t, d = dx * dx + dz * dz;
    if (d < best) { best = d; side = ex * (z - az) - ez * (x - ax) > 0 ? 1 : -1; }
  }
  return Math.sqrt(best) * side;
}

// The sea floor that the `hero` view shows at 16:9.
const HERO_FLOOR = [[54.2, -10.8], [69.8, -10.8], [78.4, -30], [45.6, -30]];

/** The point of a convex outline nearest to one outside it; null inside. */
function nearestOn(outline, x, z) {
  let best = Infinity, inside = true, point = null;
  for (let i = 0; i < outline.length; i++) {
    const [ax, az] = outline[i], [bx, bz] = outline[(i + 1) % outline.length], ex = bx - ax, ez = bz - az;
    if (ex * (z - az) - ez * (x - ax) > 0) inside = false;
    const t = clamp(((x - ax) * ex + (z - az) * ez) / (ex * ex + ez * ez)), px = ax + ex * t, pz = az + ez * t, d = Math.hypot(x - px, z - pz);
    if (d < best) { best = d; point = [px, pz, d]; }
  }
  return inside ? null : point;
}

/** Lays the traced shoreline of the reference painting into the heightfield and blends it into the surrounding beach. */
function heroBeach(out, res, size) {
  const cell = size / res, at = (i) => (i + 0.5) * cell - size / 2, index = (x) => Math.floor((x + size / 2) / cell);
  const EASE = 15, i0 = index(43), i1 = index(94), j0 = index(-46), j1 = index(0), w = i1 - i0 + 1, h = j1 - j0 + 1;
  const patch = new Float32Array(w * h), mask = new Float32Array(w * h), around = patch.map((_, o) => out[(j0 + Math.floor(o / w)) * res + i0 + (o % w)]);
  for (let j = 0; j < h; j++)
    for (let i = 0; i < w; i++) {
      const x = at(i0 + i), z = at(j0 + j), o = j * w + i;
      const dx = Math.max(51 - x, x - 73.5, 0), dz = Math.max(-24.6 - z, z + 10.9, 0), m = smoothstep(7, 0, Math.hypot(dx, dz * 1.2));
      mask[o] = m;
      if (m <= 0) continue;
      const coast = lineDistance(HERO.coast, x, z), foam = lineDistance(HERO.foamEdge, x, z), wet = lineDistance(HERO.wetEdge, x, z);
      if (wet > 0) patch[o] = 0.28 + 0.11 * wet - 0.045 * Math.max(0, wet - 2.5) + 0.09 * noise(x / 3.4, z / 2.1, 81) * smoothstep(0.8, 3, wet);
      else if (foam > 0) patch[o] = 0.12 + 0.16 * (foam / (foam - wet));
      else if (coast > 0) patch[o] = 0.12 * (coast / (coast - foam));
      else {
        let sum = 0, weight = 1e-6;
        for (const [a, b, d] of HERO_DEPTH) {
          const k = Math.exp(-((x - a) ** 2 + (z - b) ** 2) / 1.2);
          sum += k * d;
          weight += k;
        }
        const e = -coast, painted = lerp(-0.1 * e, -sum / weight, smoothstep(0.4, 3, e));
        patch[o] = lerp(out[(j0 + j) * res + i0 + i], painted, smoothstep(0.002, 0.05, weight));
      }
    }
  blur(patch, w, h, 1, new Float32Array(w * h));
  for (let j = 0; j < h; j++)
    for (let i = 0; i < w; i++) {
      const p = (j0 + j) * res + i0 + i, m = mask[j * w + i];
      out[p] = lerp(out[p], patch[j * w + i], m);
    }

  // The painting says nothing about the floor beyond its edges: from there it passes gently into the floor around.
  const laid = patch.map((_, o) => out[(j0 + Math.floor(o / w)) * res + i0 + (o % w)]);
  const laidAt = (x, z) => {
    const u = (x + size / 2) / cell - 0.5 - i0, v = (z + size / 2) / cell - 0.5 - j0, i = Math.floor(u), j = Math.floor(v), o = j * w + i;
    return lerp(lerp(laid[o], laid[o + 1], u - i), lerp(laid[o + w], laid[o + w + 1], u - i), v - j);
  };
  for (let o = 0; o < w * h; o++) {
    const i = i0 + (o % w), j = j0 + Math.floor(o / w), near = laid[o] < 0 && nearestOn(HERO_FLOOR, at(i), at(j));
    if (!near || near[2] > EASE) continue;
    const eased = lerp(laidAt(near[0], near[1]), around[o], smoothstep(0, EASE, near[2]));
    out[j * res + i] = lerp(laid[o], eased, smoothstep(0.1, 0.8, -laid[o]));
  }
}
