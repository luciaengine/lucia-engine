// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { createTexture, drawFullscreen, FULLSCREEN_VS, InstanceStream, Mesh, setState } from '../core/gl.js';
import { add, clamp, cross, dot, length, lerp, mix3, normalize, rng, scale, smoothstep, sub, TAU } from '../core/math.js';

// Broadleaf trees and shrubs. Shapes are built once in "tree units" (height 1, foot at the origin):
// a solid mesh (bark plus a dark core inside every leaf mass) and a shell of leaf cards around the masses.
// Leaves are flat: each one takes a single paint plane, so the borders between planes are leaf shaped.
// Close by, every card gives way to a clump of smaller ones, each a spray of leaves on a twig (see SPRAYS): there the
// shader works out each leaf from its formula, so veins, bites and spots stay sharp at any distance.
// Scatter items: `variant` 1..5 asks for a shape in the order of the tables below, 0 lets the seed choose;
// `tint` 0 (olive) .. 0.5 (deep green) .. 1 (blue sage) overrides the hue taken from the grove and the seed.

const CELL = 256; // atlas cell in px; the atlas is 4 x 2 cells
const ATLAS_LEVELS = 6; // down to 8 px per cell
const INK = 0.6;
const SPRAY_INK = 0.3;
const SPRAY = 256; // px per spray in the index map
const MOST_LEAVES = 24; // per spray
const SWAP_PX = [20, 30]; // leaves of this length, at a picture height of 882 px, give way to sprays; every clump has its own moment
const REACH = 0.45; // metres from the eye at which foliage starts to make room
const SWAP_SPAN = 5; // px of growth that one exchange takes
const LEAF_PX = 7.5; // cards grow and thin out so that a leaf never gets smaller than this on screen
const MAX_GROW = 3.6;
const NARROWEST = 0.8, WIDEST = 1.22; // width of single plants against their variant, on each axis of its own
const SMALLEST = 0.68, LARGEST = 1.36; // size of single trees against what the scatter asks for
const LEAN = 0.34; // most that the top of a tree stands beside its foot, in tree heights
const FLARE = 0.55; // how much single trees spread toward the top like a parasol, or narrow like a cone
const EASE = 0.5; // s that a plant takes at least to make way for the view, or to come back
const GROUP_SHARE = 0.6; // below this share of cards a crown is outlined as a whole and uses the coarse solid
const GROVE_SHARE = 0.3; // below this one the crowns of a grove share their outline
const ALL_SPRAYS = 2; // stands for the share of a plant whose cards have all been exchanged
const BANDS = [1.5, GROUP_SHARE, GROVE_SHARE, 0]; // instances are drawn in bands of card share, each as long as its largest
const SHADOW_SHARE = 0.3; // of the cards in view; they grow to match
const GROVE_RADIUS = 6.5; // m around the first plant of a grove
const CELLS = { round: [0, 1, 2], paddle: [3, 4], sprig: [5], twig: [6], flower: [7] };

// ---------------------------------------------------------------- shapes

// `masses` are x, y, z, radius: one that leads, the others much smaller, with air left between some of them.
const TREES = [
  // umbrella
  { masses: [[-0.03, 0.75, 0, 0.35], [-0.36, 0.6, 0.1, 0.25], [0.34, 0.62, -0.12, 0.24], [0.14, 0.53, 0.32, 0.17], [-0.1, 0.54, -0.34, 0.2], [0.55, 0.47, 0.12, 0.13]], flat: 0.78, fork: 0.32, trunk: 0.05, card: 0.105 },
  // round and tall
  { masses: [[0.03, 0.72, 0, 0.32], [-0.21, 0.51, 0.1, 0.23], [0.25, 0.55, -0.07, 0.2], [0.02, 0.45, -0.25, 0.16], [0.12, 0.42, 0.25, 0.13]], flat: 0.94, fork: 0.27, trunk: 0.045, card: 0.105 },
  // wide
  { masses: [[-0.18, 0.72, 0, 0.36], [0.28, 0.65, 0.07, 0.3], [0.02, 0.56, -0.36, 0.22], [0.03, 0.51, 0.36, 0.17], [0.62, 0.49, -0.08, 0.15], [-0.55, 0.52, 0.12, 0.18]], flat: 0.74, fork: 0.28, trunk: 0.062, card: 0.105 },
  // small
  { masses: [[-0.04, 0.7, 0.02, 0.36], [0.28, 0.51, 0.1, 0.23], [-0.31, 0.49, -0.08, 0.2], [0.05, 0.46, -0.3, 0.17], [-0.04, 0.42, 0.29, 0.13]], flat: 0.85, fork: 0.27, trunk: 0.045, card: 0.115 },
  // swept by the trade wind (local +x is turned downwind)
  { masses: [[0.06, 0.76, 0, 0.27], [0.4, 0.69, 0.08, 0.33], [0.77, 0.55, -0.04, 0.19], [-0.17, 0.58, -0.08, 0.17], [0.28, 0.54, -0.32, 0.18], [0.3, 0.5, 0.36, 0.13]], flat: 0.72, fork: 0.3, trunk: 0.05, card: 0.105, lean: 0.3 },
];
const BUSHES = [
  // round
  { masses: [[-0.08, 0.56, 0, 0.45], [0.38, 0.34, 0.1, 0.33], [-0.44, 0.27, 0.14, 0.28], [0.06, 0.3, -0.38, 0.3], [0.1, 0.17, 0.44, 0.21]], flat: 0.92, stems: 6, card: 0.2, cells: 'round', sprays: 22 },
  // low and spreading
  { masses: [[-0.32, 0.52, 0, 0.54], [0.44, 0.38, 0.1, 0.46], [-0.88, 0.2, 0.1, 0.33], [0.05, 0.22, 0.55, 0.35], [0.95, 0.15, -0.1, 0.25], [0, 0.26, -0.52, 0.38]], flat: 0.85, stems: 6, card: 0.26, cells: 'paddle', sprays: 30 },
  // flowering hibiscus
  { masses: [[0, 0.6, 0, 0.45], [0.35, 0.43, 0.12, 0.31], [-0.37, 0.38, -0.06, 0.29], [0.02, 0.28, 0.37, 0.24], [0, 0.31, -0.37, 0.27]], flat: 0.92, stems: 8, card: 0.2, cells: 'round', sprays: 30, flowers: 15 },
  // two lobes
  { masses: [[-0.42, 0.53, 0, 0.5], [0.52, 0.33, 0.08, 0.41], [0.06, 0.24, -0.34, 0.31], [-0.92, 0.17, 0.1, 0.25], [0.1, 0.18, 0.38, 0.26]], flat: 0.92, stems: 6, card: 0.24, cells: 'paddle', sprays: 24 },
  // leafy
  { masses: [[0, 0.54, 0, 0.47], [0.39, 0.29, 0.1, 0.31], [-0.37, 0.31, 0.12, 0.31], [0.02, 0.23, -0.4, 0.25], [0.05, 0.18, 0.4, 0.18]], flat: 0.95, stems: 6, card: 0.33, cells: 'sprig', sprays: 20 },
];

// ---------------------------------------------------------------- sprays

const SPRAY_CELLS = { round: [0, 1], paddle: [2], sprig: [3], twig: 4, bloom: 5 };
// What a card turns into: which sprays, how large against the card, and how many.
const SPRAY_KINDS = {
  tree: { cells: SPRAY_CELLS.round, ratio: 0.72, count: 6 },
  round: { cells: SPRAY_CELLS.round, ratio: 0.94, count: 4 },
  paddle: { cells: SPRAY_CELLS.paddle, ratio: 0.92, count: 4 },
  sprig: { cells: SPRAY_CELLS.sprig, ratio: 0.78, count: 4 },
};
const WOOD = 2, PETAL = 3; // blades up to 1 are leaves: 0 round .. 1 pointed, below 0 widest toward the tip

/**
 * Leaves of the six sprays, uppermost first: foot, direction, length, half width, bow of the midrib, blade.
 * Card space: -.5 .. .5, +y grows out of the crown.
 */
const SPRAYS = [
  leafySpray(5, { len: 0.235, wide: 0.31, blade: 0.6 }),
  leafySpray(23, { len: 0.215, wide: 0.35, blade: 0.35 }),
  leafySpray(41, { len: 0.25, wide: 0.24, blade: -0.45 }),
  rosette(7),
  bareTwig(11),
  Array.from({ length: 5 }, (_, i) => [0, 0, (i / 5) * TAU + 0.3, 0.46, 0.2, i % 2 ? 0.08 : -0.06, PETAL]),
];

function leafySpray(seed, { len, wide, blade }) {
  const rand = rng(seed), stems = [[0, -0.47, 1.5, 0.66], [0.01, -0.3, 0.72, 0.36], [0, -0.22, 2.36, 0.36]], leaves = [];
  stems.forEach(([x, y, a, l], k) => {
    const pairs = k ? 2 : 4, at = (t) => [x + Math.cos(a) * l * t, y + Math.sin(a) * l * t];
    leaves.push([...at(1), a + (rand() - 0.5) * 0.3, len * 0.95, len * wide, (rand() - 0.5) * 0.3, blade]);
    for (let i = pairs * 2 - 1; i >= 0; i--) {
      const t = 0.97 - (0.76 * (pairs * 2 - 1 - i)) / (pairs * 2), turn = (i & 1 ? 1 : -1) * (0.75 + rand() * 0.45), s = len * (0.82 + rand() * 0.3);
      if (k || t > 0.42) leaves.push([...at(t), a + turn, s, s * wide * (0.85 + rand() * 0.3), turn * -0.25, blade]);
    }
  });
  // Leaves at the tips lie on top, the stems run between them.
  const wood = stems.map(([x, y, a, l], k) => [x, y, a, l, k ? 0.003 : 0.0042, 0.05, WOOD]);
  return [...leaves.slice(0, 9), ...wood, ...leaves.slice(9)];
}

function rosette(seed) {
  const rand = rng(seed);
  const leaves = Array.from({ length: 9 }, (_, i) => {
    const turn = (i & 1 ? 1 : -1) * (0.18 + 0.21 * i), s = 0.46 - 0.012 * i + rand() * 0.05;
    return [0, -0.26 + 0.008 * i, TAU / 4 + turn, s, s * (0.18 + rand() * 0.04), turn * -0.22, 0.85];
  });
  return [...leaves, [0, -0.48, TAU / 4, 0.3, 0.007, 0, WOOD]];
}

function bareTwig(seed) {
  const rand = rng(seed), wood = [[0, -0.49, 1.6, 0.86, 0.0055, 0.1, WOOD]], leaves = [];
  for (let i = 0; i < 5; i++) {
    const t = 0.25 + i * 0.15, a = 1.6 + (i & 1 ? 1 : -1) * (0.6 + rand() * 0.3), l = 0.36 - i * 0.045, x = Math.cos(1.6) * 0.86 * t, y = -0.49 + 0.86 * t;
    wood.push([x, y, a, l, 0.003, 0.12, WOOD]);
    for (let k = 0; k < 2; k++) leaves.push([x + Math.cos(a) * l * (0.95 - k * 0.3), y + Math.sin(a) * l * (0.95 - k * 0.3), a + (k ? 0.9 : -0.2) + rand() * 0.4, 0.13, 0.04, 0.1, 0.6]);
  }
  return [...leaves, ...wood];
}

// ---------------------------------------------------------------- growth

// A mass is a dome with a flatter underside, pushed out by a handful of soft lumps of uneven size.
function growMasses(spec, rand) {
  const top = Math.max(...spec.masses.map(([, y, , r]) => y + r * spec.flat * 1.08));
  return spec.masses.map(([x, y, z, r], i) => {
    const lumps = Array.from({ length: 10 }, (_, j) => {
      const up = 1 - (1.6 * (j + 0.5)) / 10, a = j * 2.39996 + rand() * 0.8, s = Math.sqrt(1 - up * up);
      return { d: [Math.cos(a) * s, up, Math.sin(a) * s], swell: 0.24 + 0.24 * rand(), tight: 9 + 7 * rand() };
    });
    return { c: [x, y / top, z], r: [r * (0.95 + rand() * 0.16), (r * spec.flat) / top, r * (0.95 + rand() * 0.16)], lumps, phase: rand() * TAU, id: 0.1 + i * 0.15 };
  });
}

const swell = (m, d) => m.lumps.reduce((s, l) => s + l.swell * Math.exp(l.tight * (dot(d, l.d) - 1)), 0.74);
const within = (m, p) => [(p[0] - m.c[0]) / m.r[0], (p[1] - m.c[1]) / (m.r[1] * (p[1] < m.c[1] ? 0.66 : 1)), (p[2] - m.c[2]) / m.r[2]];
/** Distance from the middle of the mass: 1 on its surface. */
function depthIn(m, p) {
  const o = within(m, p), l = length(o);
  return l < 1e-4 ? 0 : l / swell(m, scale(o, 1 / l));
}
const onMass = (m, d, lift) => {
  const s = swell(m, d) * lift;
  return [m.c[0] + d[0] * m.r[0] * s, m.c[1] + d[1] * m.r[1] * (d[1] < 0 ? 0.66 : 1) * s, m.c[2] + d[2] * m.r[2] * s];
};
function massNormal(m, p) {
  const e = 0.01, at = depthIn(m, p);
  return normalize([0, 1, 2].map((k) => depthIn(m, p.map((v, i) => (i === k ? v + e : v))) - at));
}

/** Where a point lies in the whole crown: 0 in the middle, length 1 at the outside. */
function crownFrame(masses) {
  const lo = [0, 1, 2].map((k) => Math.min(...masses.map((m) => m.c[k] - m.r[k]))), hi = [0, 1, 2].map((k) => Math.max(...masses.map((m) => m.c[k] + m.r[k])));
  return (p) => {
    const q = p.map((v, k) => (2 * v - lo[k] - hi[k]) / (hi[k] - lo[k]));
    return scale(q, 1 / Math.max(1, length(q)));
  };
}

const SKY = Array.from({ length: 24 }, (_, i) => {
  const y = 1 - (2 * (i + 0.5)) / 24, a = i * 2.39996, s = Math.sqrt(1 - y * y);
  return [Math.cos(a) * s, y, Math.sin(a) * s];
});

/** Openness at a point of mass `own`: rays that leave the crown see sky, rays that hit the ground count a little. */
function openness(p, n, masses, own) {
  let sum = 0, total = 0;
  for (const d of SKY) {
    const w = dot(n, d) + 0.15;
    if (w <= 0) continue;
    total += w;
    let clear = d[1] < -0.1 ? 0.3 : 1;
    for (const m of masses) {
      const o = within(m, p), v = [d[0] / m.r[0], d[1] / m.r[1], d[2] / m.r[2]];
      const a = dot(v, v), b = dot(o, v), c = dot(o, o) - 0.8;
      if (c > 0 && b < 0 && b * b > a * c) {
        clear *= 0.25;
        break;
      }
    }
    sum += w * clear;
  }
  // The creases between the lumps are closed in too.
  const q = within(own, p);
  return (sum / total) * lerp(0.3, 1, smoothstep(0.82, 1.06, swell(own, normalize(q))));
}

/** 0, 1/2, 1/4, 3/4, 1/8 …: the numbers below any limit belong to evenly spaced steps. */
function halving(i) {
  let r = 0;
  for (let f = 0.5; i; i >>= 1, f /= 2) r += f * (i & 1);
  return r;
}

function leafCards(spec, masses, crownAt, rand) {
  const cards = [];
  const pick = (list) => list[Math.floor(rand() * list.length)];
  const push = (m, d, lift, size, cell, rank) => {
    const p = onMass(m, d, lift);
    if (p[1] < 0.02 || masses.some((o) => o !== m && depthIn(o, p) < 0.9)) return false;
    const n = massNormal(m, p);
    cards.push({ p, n, m, size, cell, rank, crown: crownAt(p), roll: (rand() - 0.5) * (cell < 3 ? 6.28 : 0.9), hash: rand(), swap: rand(), open: openness(p, n, masses, m) });
    return true;
  };
  for (const m of masses) {
    const r = (m.r[0] + m.r[1] + m.r[2]) / 3, count = Math.round((30 * r * r) / (spec.card * spec.card));
    for (let i = 0; i < count; i++) {
      const y = 1 - (2 * (i + 0.5)) / count, a = i * 2.39996 + m.phase, s = Math.sqrt(1 - y * y);
      const d = normalize([Math.cos(a) * s + (rand() - 0.5) * 0.2, y + (rand() - 0.5) * 0.2, Math.sin(a) * s + (rand() - 0.5) * 0.2]);
      // Rank spreads every prefix of the list evenly over all masses: the first cards alone still cover the tree.
      push(m, d, 0.9 + rand() * 0.11, spec.card * (0.75 + rand() * 0.5), pick(CELLS[spec.cells || 'round']), halving(i) * 0.92 + rand() * 0.08);
    }
  }
  // Loose leaves are spread by surface, so the small masses do not collect them.
  const area = masses.reduce((s, m) => s + m.r[0] * m.r[0], 0);
  const anyMass = () => {
    let at = rand() * area;
    return masses.find((m) => (at -= m.r[0] * m.r[0]) <= 0) || masses[0];
  };
  const outward = (up) => normalize([rand() * 2 - 1, rand() * (1 + up) - up * 0.6 + 0.1, rand() * 2 - 1]);
  const sprinkle = (n, up, make) => {
    for (let i = 0, guard = 0; i < n && guard < n * 30; guard++) if (make(anyMass(), outward(up))) i++;
  };
  const reach = spec.stems ? 0.06 : 0.035;
  sprinkle(spec.sprays || 46, 0.8, (m, d) => push(m, d, 1 + ((0.4 + rand()) * reach) / m.r[0], spec.card * (spec.stems ? 0.7 : 0.5) * (1 + rand() * 0.4), pick(CELLS[spec.stems && rand() < 0.5 ? 'sprig' : 'twig']), 0.25 + rand() * 0.7));
  const blooms = [];
  sprinkle(spec.flowers || 0, 0.4, (m, d) => {
    const p = onMass(m, d, 1.08);
    if (blooms.some((b) => length(sub(b, p)) < 0.23) || !push(m, d, 1.08, 0.17 * (0.75 + rand() * 0.4), CELLS.flower[0], rand() * 0.05)) return false;
    return blooms.push(p);
  });
  return cards.sort((a, b) => a.rank - b.rank);
}

/** The clump of sprays that takes the place of each card: a little dome with a dark lower layer, a lit upper one and twigs that come from the wood. */
function sprayCards(spec, masses, parents, wood, rand) {
  const { cells, ratio, count } = spec.stems ? SPRAY_KINDS[spec.cells] : SPRAY_KINDS.tree, sprays = [];
  const forks = wood.filter((w) => w.loose).flatMap((w) => bend(w.path, 8).slice(3));
  for (const parent of parents) {
    const { p, n, m, size, cell } = parent, bloom = cell === CELLS.flower[0], loose = cell === CELLS.twig[0];
    const a0 = rand() * TAU, side = normalize(cross(n, Math.abs(n[1]) < 0.9 ? [0, 1, 0] : [1, 0, 0])), up = cross(n, side);
    const many = bloom ? 3 : loose ? 2 : count;
    for (let i = 0; i < many; i++) {
      const low = !bloom && !loose && i >= Math.ceil(many * 0.55), twig = low && i === many - 1 && rand() < 0.5;
      const a = a0 + i * 2.39996, r = bloom ? 0.36 : 0.52 * Math.sqrt((i + 0.35) / many), out = add(scale(side, Math.cos(a)), scale(up, Math.sin(a)));
      const at = add(p, add(scale(out, r * size), scale(n, size * (twig ? -0.05 : low ? -0.2 : 0.24 * (1 - 3 * r * r)))));
      if (at[1] < 0.02 || masses.some((o) => o !== m && depthIn(o, at) < 0.88)) continue;
      // A twig spans the way from the nearest wood to its leaves.
      const fork = twig && forks.reduce((a, b) => (length(sub(b, at)) < length(sub(a, at)) ? b : a));
      sprays.push({
        ...parent,
        p: twig ? mix3(fork, at, 0.5) : at,
        n: normalize(twig ? sub(at, fork) : add(n, scale(out, r * 1.5))),
        size: twig ? length(sub(at, fork)) : size * (bloom ? 0.62 : ratio * (0.82 + rand() * 0.36)),
        cell: bloom ? SPRAY_CELLS.bloom : twig ? SPRAY_CELLS.twig : cells[Math.floor(rand() * cells.length)],
        roll: twig ? 0 : (rand() - 0.5) * (bloom ? 6 : 1.5),
        hash: rand(),
        open: parent.open * (twig || low ? 0.6 : 1.1 - 0.4 * r),
      });
    }
  }
  return sprays.sort((a, b) => a.swap - b.swap);
}

const bend = ([a, b, c], n) =>
  Array.from({ length: n + 1 }, (_, i) => {
    const t = i / n, s = 1 - t;
    return [0, 1, 2].map((k) => s * s * a[k] + 2 * s * t * b[k] + t * t * c[k]);
  });

/**
 * Trunk, roots, limbs and twigs, each a quadratic curve through `path` that narrows from `from` to `to`; `crest` is a second curve
 * that carries on from its end, `collar` a swelling where it leaves the wood it grows from.
 */
function skeleton(spec, masses, rand) {
  const wood = [];
  if (spec.stems) {
    for (let i = 0; i < spec.stems; i++) {
      const m = masses[i % masses.length], a = (i / spec.stems) * TAU + rand(), foot = [m.c[0] * 0.5 + Math.cos(a) * 0.09, -0.06, m.c[2] * 0.5 + Math.sin(a) * 0.09];
      const tip = add(m.c, [Math.cos(a) * m.r[0] * 0.5, 0, Math.sin(a) * m.r[2] * 0.5]);
      wood.push({ path: [foot, [lerp(foot[0], tip[0], 0.35), tip[1] * 0.6, lerp(foot[2], tip[2], 0.35)], tip], from: 0.018, to: 0.002, steps: 5, sides: 5, phase: m.phase, loose: 1 });
    }
    return wood;
  }
  const lean = spec.lean || 0.04, w = spec.trunk, fork = [lean * 0.35, spec.fork, 0.01];
  // Trunk and roots reach well below the foot, for trees on slopes. The trunk never ends in the open: it runs on into the leading mass.
  const path = [[0, -0.18, 0], [lean * -0.05, spec.fork * 0.42, 0.02], fork], top = masses[0].c, rise = sub(fork, path[1]);
  const crest = [fork, add(fork, scale(rise, (0.45 * length(sub(top, fork))) / length(rise))), top];
  const trunk = [path[0], sub(scale(fork, 2), mix3(path[0], top, 0.5)), top];
  wood.push({ path, crest, limb: trunk, from: w * 0.9, to: w * 0.1, taper: 1.5, steps: 9, sides: 12, flare: 1 });
  for (let i = 0; i < 6; i++) {
    const a = (i + rand() * 0.6) * (TAU / 6), out = [Math.cos(a), 0, Math.sin(a)], reach = w * (2.3 + rand() * 1.3);
    wood.push({ path: [[0, 0.1, 0], add(scale(out, w * 1.1), [0, 0.01, 0]), add(scale(out, reach), [0, -0.13, 0])], limb: trunk, from: w * 0.4, to: w * 0.05, steps: 5, sides: 6, fine: true });
  }
  const leader = bend(crest, 10), stem = [...bend(path, 10).slice(7), ...leader.slice(1, 4)];
  masses.forEach((m, k) => {
    const thick = w * clamp(0.26 + 1.1 * m.r[0], 0.36, 0.54);
    let limb = trunk, along = leader;
    if (k) {
      // Limbs part from the trunk at different heights, first upward with it, then out, and end in the middle of their leaves.
      const from = stem[(k * 2) % stem.length], ahead = 0.3 + rand() * 0.12;
      limb = [from, [lerp(from[0], m.c[0], ahead), lerp(from[1], m.c[1], 0.62 + rand() * 0.2), lerp(from[2], m.c[2], ahead)], m.c];
      along = bend(limb, 10);
      wood.push({ path: limb, from: thick, to: thick * 0.15, collar: 0.35, steps: 6, sides: 7, phase: m.phase, loose: 1, start: 0.3 });
    }
    // Twigs part from the limb in its own direction and spread inside the mass, so that none of them ends in the open.
    for (let i = 0; i < 3; i++) {
      const at = 4 + Math.floor(rand() * 4), s = along[at], a = rand() * TAU, tip = onMass(m, normalize([Math.cos(a), -0.2 - rand() * 0.3, Math.sin(a)]), 0.72);
      const onward = sub(along[at + 1], s), turn = add(s, scale(onward, (0.45 * length(sub(tip, s))) / length(onward)));
      wood.push({ path: [s, turn, tip], limb, from: thick * lerp(0.6, 0.36, (at - 4) / 3), to: w * 0.025, steps: 4, sides: 4, fine: true, phase: m.phase, loose: 1, start: 0.5 });
    }
  });
  return wood;
}

/** Wood and leaf cores as one indexed mesh. The coarse one serves the distance and the shadows. */
function solidMesh(gl, masses, wood, crownAt, coarse) {
  // How far bark has come into the leaves, which stand out from the masses by about the size of a card: 0 in the open, 1 at the mass.
  const buried = (p) => smoothstep(0.17, 0.04, Math.min(...masses.map((m) => (depthIn(m, p) - 1) * m.r[1])));
  const pos = [], nrm = [], info = [], base = [], via = [], tip = [], index = [];
  // `kind` below .5 is bark, half of how far it is buried: `own` is its radius, info (angle, length along, phase, looseness), a the curve of the limb it goes with.
  // 1 is a core: `own` is the id of the mass, info (openness, -, phase, looseness), a[0] the place in the whole crown.
  const vertex = (p, kind, n, own, data, [a, b, c]) => {
    pos.push(...p, kind);
    nrm.push(...n, own);
    info.push(...data);
    base.push(...a);
    via.push(...b);
    tip.push(...c);
  };
  /** Joins rows of `sides + 1` vertices; with `poles` the first and last row are single points. */
  const skin = (first, rows, sides, poles) => {
    for (let i = 0; i < rows; i++)
      for (let j = 0; j < sides; j++) {
        const a = first + i * (sides + 1) + j, c = a + sides + 1;
        if (!poles || i) index.push(a, a + 1, c);
        if (!poles || i < rows - 1) index.push(a + 1, c + 1, c);
      }
  };
  for (const { path, crest, limb = path, from, to, taper = 1, steps, sides, fine, flare = 0, collar = 0, phase = 0, loose = 0, start = 0 } of wood) {
    if (coarse && fine) continue;
    const rows = coarse ? Math.ceil(steps / 3) : steps, points = bend(path, rows), n = coarse ? Math.ceil(sides / 2) : sides, first = pos.length / 4;
    if (crest) points.push(...bend(crest, Math.ceil(rows * 0.6)).slice(1));
    const last = points.length - 1;
    let side = normalize(cross(sub(points[1], points[0]), [0.31, 0.12, 0.94])), along = start;
    points.forEach((p, i) => {
      const t = normalize(sub(points[Math.min(i + 1, last)], points[Math.max(i - 1, 0)]));
      side = normalize(sub(side, scale(t, dot(side, t))));
      const up = cross(t, side);
      if (i) along += length(sub(p, points[i - 1]));
      const root = flare * smoothstep(0.11, -0.04, p[1]);
      for (let j = 0; j <= n; j++) {
        const a = (j / n) * TAU, d = add(scale(side, Math.cos(a)), scale(up, Math.sin(a))), ridge = 0.5 + 0.5 * Math.cos(a * 5 + 1.3);
        const r = lerp(from, to, (i / last) ** taper) * (1 + root * (0.25 + 0.5 * ridge) + 0.12 * (ridge - 0.5) + collar * (1 - i / last) ** 5);
        const at = add(p, scale(d, r));
        vertex(at, buried(at) * 0.49, d, r, [a / TAU, along, phase, loose * (i / last)], limb);
      }
    });
    skin(first, last, n, false);
  }
  // The core stays below the leaves, or bald patches show. The coarse one cannot follow the lumps and fits under the creases.
  const [rings, sides] = coarse ? [5, 8] : [9, 14];
  for (const m of masses) {
    const first = pos.length / 4;
    for (let i = 0; i <= rings; i++)
      for (let j = 0; j <= sides; j++) {
        const t = (i / rings) * Math.PI, a = (j / sides) * TAU, d = [Math.sin(t) * Math.cos(a), Math.cos(t), Math.sin(t) * Math.sin(a)];
        const p = onMass(m, d, coarse ? 0.7 / swell(m, d) : 0.84), n = massNormal(m, p);
        vertex(p, 1, n, m.id, [openness(p, n, masses, m), 0, m.phase, 1], [crownAt(p), p, p]);
      }
    skin(first, rings, sides, true);
  }
  return new Mesh(gl, { attrs: [pos, nrm, info, base, via, tip].map((data, loc) => ({ loc, size: loc < 3 ? 4 : 3, data: new Float32Array(data) })), index: new Uint32Array(index) });
}

function cardMesh(gl, cards) {
  const n = cards.length, attrs = [4, 4, 4, 3, 4].map((size, loc) => ({ loc, size, data: new Float32Array(n * 4 * size) })), index = new Uint32Array(n * 6);
  cards.forEach((c, i) => {
    const values = [
      [...c.p, c.size],
      [...c.n, c.cell],
      [c.roll, i / n, c.open, c.m.phase],
      [c.m.r[0] * 0.55, c.m.id, c.hash],
      [...c.crown, c.swap],
    ];
    for (let v = 0; v < 4; v++) attrs.forEach((a, k) => a.data.set(values[k], (i * 4 + v) * a.size));
    index.set([0, 1, 2, 2, 1, 3].map((v) => i * 4 + v), i * 6);
  });
  return new Mesh(gl, { attrs, index });
}

function buildVariant(gl, spec, seed) {
  const rand = rng(seed), masses = growMasses(spec, rand), crownAt = crownFrame(masses);
  const cards = leafCards(spec, masses, crownAt, rand), wood = skeleton(spec, masses, rand), sprays = sprayCards(spec, masses, cards, wood, rand);
  const low = Math.min(...masses.map((m) => m.c[1] - m.r[1] * 0.7));
  return {
    reach: Math.max(...masses.map((m) => Math.hypot(m.c[0], m.c[2]) + m.r[0] * 1.15)) * WIDEST + (spec.stems ? 0 : LEAN),
    middle: (1 + Math.max(low, 0)) / 2,
    leaf: spec.card * 0.33,
    windward: !!spec.lean,
    cards: cards.length,
    sprays: sprays.length,
    shell: cardMesh(gl, cards),
    clumps: cardMesh(gl, sprays),
    solid: [false, true].map((coarse) => solidMesh(gl, masses, wood, crownAt, coarse)),
  };
}

// ---------------------------------------------------------------- leaf atlas

// rg centre of the leaf under the pixel (cell space), b its hash, a signed distance to its own edge (.5 = edge).
// Every mip level is drawn from the formula, so distant foliage keeps its coverage and its leaf shapes.
const ATLAS_FS = /* glsl */ `
#include <noise>
in vec2 vUv;
out vec4 o;
vec4 best;
void leaf(vec2 p, vec2 at, float ang, vec2 half_, float point, float hash) {
  vec2 q = rot2(-ang) * (p - at);
  q.y /= half_.y; q.x /= half_.x;
  float t = q.x * .5 + .5;
  // Egg shaped, the tip more or less pointed.
  float w = sqrt(max(1. - q.x * q.x, 0.)) * mix(1.08 - .16 * t, 1.25 - .75 * t, point);
  float d = min((w - abs(q.y)) * half_.y, (1. - abs(q.x)) * half_.x);
  if (abs(q.x) >= 1.) d = -length(vec2(max(abs(q.x) - 1., 0.) * half_.x, abs(q.y) * half_.y));
  if (d > 0. || (best.a <= 0. && d > best.a)) best = vec4(at, hash, d);
}
void main() {
  vec2 g = vUv * vec2(4., 2.), p = fract(g) - .5;
  float cell = floor(g.x) + 4. * floor(g.y);
  best = vec4(0., 0., .5, -1.);
  if (cell < 5.) {
    // Clusters: rounded leaves (0-2) or paddles (3-4) fanning out from the middle.
    bool paddle = cell > 2.5;
    for (float i = 0.; i < 9.; i++) {
      vec2 h = hash22(vec2(i * 3.7 + 1.3, cell * 17.1 + 2.9)), k = hash22(vec2(i * 5.1 + 7.7, cell * 9.3 + 4.1));
      float a = (i + h.x * .8) * (i < 6. ? TAU_ / 6. : TAU_ / 3.) + cell, r = i < 6. ? .27 + .05 * h.y : .1;
      vec2 s = paddle ? vec2(.155, .068) * (.9 + .3 * k.x) : vec2(.14, .084) * (.8 + .5 * k.x);
      leaf(p, r * vec2(cos(a), sin(a)), a + (k.y - .5) * (paddle ? .7 : 1.3), s, paddle ? .5 : .65, fract(h.x * 7.3 + k.y));
    }
  } else if (cell < 6.) {
    // Sprig: a rosette of long pointed leaves reaching toward +y.
    for (float i = 0.; i < 7.; i++) {
      vec2 h = hash22(vec2(i * 3.1 + .7, 41.3));
      float side = i < 6. ? (mod(i, 2.) * 2. - 1.) : 0., a = PI_ * .5 + side * (1.75 - .5 * floor(i * .5) + .2 * h.x);
      vec2 s = vec2(.18, .066) * (.9 + .2 * h.y);
      leaf(p, vec2(0., -.2 + .06 * floor(i * .5)) + (s.x + .02) * vec2(cos(a), sin(a)), a, s, .8, fract(h.x + h.y * 5.));
    }
  } else if (cell < 7.) {
    // Loose leaves that float free of the outline.
    leaf(p, vec2(-.12, -.02), 2.2, vec2(.15, .085), .3, .3);
    leaf(p, vec2(.15, .05), .9, vec2(.14, .08), .3, .6);
    leaf(p, vec2(.02, .28), 1.7, vec2(.11, .065), .3, .8);
  } else {
    for (float i = 0.; i < 6.; i++) {
      float a = mod(i, 5.) * TAU_ / 5. + PI_ * .5;
      vec2 c = vec2(cos(a), sin(a));
      vec2 q = rot2(-a) * (p - c * .235);
      float d = .155 + .012 * cos(atan(q.y, q.x) * 6.) - length(q * vec2(.82, 1.));
      // The last petal repeats the first one behind its neighbour, so the overlap goes round.
      if (i > 4. && q.y > 0.) continue;
      if (d > 0. || (best.a <= 0. && d > best.a)) best = vec4(c * .235, fract(i * .37), d);
    }
  }
  o = vec4(best.xy + .5, best.z, clamp(.5 + best.a * 5., 0., 1.));
}`.replaceAll('TAU_', '6.28318530718').replaceAll('PI_', '3.14159265359');

function bakeAtlas(ctx) {
  const { gl } = ctx;
  const tex = createTexture(gl, { w: CELL * 4, h: CELL * 2, format: 'rgba8', mips: true, aniso: 4 });
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAX_LEVEL, ATLAS_LEVELS - 1);
  const fbo = gl.createFramebuffer();
  gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
  setState(gl, { depth: false, write: false });
  ctx.program('trees-atlas', FULLSCREEN_VS, ATLAS_FS).use();
  for (let level = 0; level < ATLAS_LEVELS; level++) {
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, level);
    gl.viewport(0, 0, tex.w >> level, tex.h >> level);
    drawFullscreen(gl);
  }
  gl.deleteFramebuffer(fbo);
  return tex;
}

// One leaf, petal or twig of a spray, worked out from the table: its place under a point and the distance to its edge.
const BLADES = /* glsl */ `
uniform sampler2D uSprayTable; // two texels per leaf, a row per spray
struct Blade {
  float d;    // to the edge, in cards; positive inside
  float t, y; // along the midrib 0..1, across it in cards
  float w;    // half width here
  vec2 axis;  // of the midrib
  vec2 mid;   // centre of the leaf
  float len, kind;
};
Blade bladeAt(int cell, int i, vec2 p, float slim) {
  vec4 a = texelFetch(uSprayTable, ivec2(i * 2, cell), 0), b = texelFetch(uSprayTable, ivec2(i * 2 + 1, cell), 0);
  vec2 q = p - a.xy;
  q = vec2(dot(q, a.zw), dot(q, vec2(-a.w, a.z)));
  float t = q.x / b.x, u = clamp(t, 0., 1.), v = 1. - u;
  q.y -= b.z * b.x * u * v;
  float shape;
  if (b.w > 2.5) shape = 2.25 * u * sqrt(v) * (1. + .05 * sin(u * 23. + float(i)));
  else if (b.w > 1.5) shape = (1. - .9 * u) * smoothstep(0., .1, u);
  else {
    float r = b.w < 0. ? v : u;
    shape = mix(2. * sqrt(u * v), 2.6 * sqrt(r) * (1. - r), abs(b.w)) * slim * (1. + .05 * sin(t * 19. + float(i) * 2.3));
  }
  float w = b.y * shape, d = (w - abs(q.y)) * .92;
  if (t < 0. || t > 1.) d = -length(vec2(t < 0. ? q.x : q.x - b.x, q.y));
  return Blade(d, t, q.y, w, a.zw, a.xy + a.zw * b.x * .5, b.x, b.w);
}`;

// The three uppermost leaves near every point of a spray, as numbers in the table: all a pixel has to look at.
const INDEX_FS = /* glsl */ `
${BLADES}
out vec4 o;
void main() {
  int cell = int(gl_FragCoord.x) / ${SPRAY}, found = 0;
  vec2 p = fract(gl_FragCoord.xy / ${SPRAY}.) - .5;
  vec3 top = vec3(0.);
  for (int i = 0; i < ${MOST_LEAVES}; i++) {
    if (found < 3 && texelFetch(uSprayTable, ivec2(i * 2 + 1, cell), 0).x > 0. && bladeAt(cell, i, p, 1.).d > -.03) {
      top += (found == 0 ? vec3(1., 0., 0.) : found == 1 ? vec3(0., 1., 0.) : vec3(0., 0., 1.)) * float(i + 1) / 255.;
      found++;
    }
  }
  o = vec4(top, 1.);
}`;

/** Draws the index map of all sprays and returns it with the table of their leaves. */
function bakeSprays(ctx) {
  const { gl } = ctx, data = new Float32Array(MOST_LEAVES * 8 * SPRAYS.length);
  SPRAYS.forEach((leaves, row) =>
    leaves.forEach(([x, y, a, len, half, bow, blade], i) => data.set([x, y, Math.cos(a), Math.sin(a), len, half, bow, blade], (row * MOST_LEAVES + i) * 8)),
  );
  const table = createTexture(gl, { w: MOST_LEAVES * 2, h: SPRAYS.length, format: 'rgba16f', data, filter: 'nearest' });
  const map = createTexture(gl, { w: SPRAY * SPRAYS.length, h: SPRAY, format: 'rgba8', filter: 'nearest' });
  const fbo = gl.createFramebuffer();
  gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
  gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, map, 0);
  gl.viewport(0, 0, map.w, map.h);
  setState(gl, { depth: false, write: false });
  ctx.program('trees-sprays-bake', FULLSCREEN_VS, INDEX_FS).use().set({ uSprayTable: table });
  drawFullscreen(gl);
  gl.deleteFramebuffer(fbo);
  return { table, map };
}

// ---------------------------------------------------------------- shaders

const PAINTER_SUN = /* glsl */ `
// A direction, also of a vector that has none.
vec3 unit(vec3 v) { return v / max(length(v), 1e-5); }
// Like a painter, bends the light a little toward the viewer: no tree is ever a plain backlit silhouette.
vec3 painterSun() { return unit(uSun.xyz - vec3(uCamFwd.x, 0., uCamFwd.z) * .75); }`;

const CLEARANCE = /* glsl */ `
// What is left of things this far from the eye: nothing right before it.
float nearby(float away) {
  float reach = ${REACH};
  return smoothstep(.48 * reach, reach, away);
}
// How much is left of foliage at a point. A plant that makes way for the view (veil 0..1) opens from the middle of the
// picture outward until all of it is gone.
float clearance(vec3 wp, float veil, float ragged) {
  vec3 off = wp - uCamPos.xyz;
  float deep = dot(off, uCamFwd.xyz), aside = length(off - uCamFwd.xyz * deep) / (max(deep, .01) * uCamFwd.w * uLens.z);
  float hole = veil * 2.4 - .35;
  return nearby(length(off)) * smoothstep(hole, hole + .35, aside + ragged * .2);
}`;

const INSTANCE = /* glsl */ `
#include <shadow>
${PAINTER_SUN}
layout(location = 8) in vec4 iPlace;  // foot, height in metres
layout(location = 9) in vec4 iLook;   // yaw, hue, seed, share of the cards to draw
layout(location = 10) in vec4 iGrove; // point the depth is squeezed toward, outline id
layout(location = 11) in vec4 iNear;  // how far the plant has made way for the view, eye inside the crown 0..1, length of its large leaves (m)
vec3 turn(vec3 v) { float c = cos(iLook.x), s = sin(iLook.x); return vec3(c * v.x + s * v.z, v.y, c * v.z - s * v.x); }
// 1 for trees, 0 for shrubs.
float tallness() { return smoothstep(2.4, 3.4, iPlace.w); }
// Tree units, turned. No two plants have the same build: slim or wide, trees also parasol or cone, leggy or low in the crown, and leaning.
vec3 pose(vec3 p) {
  vec4 own = fract(iLook.z * vec4(91.7, 53.3, 137.9, 71.1));
  float tree = tallness(), h = clamp(p.y, 0., 1.);
  p.xz *= mix(vec2(${NARROWEST}), vec2(${WIDEST}), own.xy) * (1. + tree * ${FLARE * 2} * (fract(iLook.z * 29.9) - .5) * (h - .6) * h);
  p.y += tree * (own.z - .5) * .7 * h * (1. - h);
  if (uClimate.x < 38.) p.xz *= mix(1., max(.09, 1.35-1.37*h), tree);
  p.xz += tree * ${LEAN} * own.w * h * sqrt(h) * sin(own.z * 40. + vec2(1.57, 0.));
  return turn(p);
}
// Posed tree units -> world. The crown leans with the gusts, each mass also bobs on its branch.
vec3 toWorld(vec3 p, float phase, float loose) {
  float t = uTime, lag = dot(iPlace.xz, uWind.xy) * .22, z = uWind.z, h = max(p.y, 0.);
  float bend = z * (.016 + .013 * sin(t * 1.15 - lag + iLook.z * 2.) + .005 * sin(t * 2.7 - lag * 2. + iLook.z * 40.)) * h * h;
  vec3 bob = vec3(sin(t * 1.9 + phase - lag), .7 * sin(t * 2.3 + phase * 1.7), cos(t * 1.6 + phase * 1.3)) * loose * z * .006;
  return iPlace.xyz + (p + vec3(uWind.x, 0., uWind.y) * bend + bob) * iPlace.w;
}
// Where a point samples the brush texture (m): from the pose at rest, so the paint moves with the leaves.
vec2 paintAt(vec3 p) { p *= iPlace.w; return vec2(p.x + p.z * .45, p.y + p.z * .6 - p.x * .2) + iLook.z * 19.; }
// Clip position with the crown's depth squeezed toward its middle, from afar toward the middle of the grove. The order
// of the leaves stays the same, but the steps between them get too small for the outline pass, which then only draws
// the seams between masses and the silhouette.
// Near the ground the true depth is kept, so that low leaves do not sink into it.
// So it is close by, where the steps are what shows the form.
vec4 flatClip(vec3 wp) {
  float squeeze = .7 * smoothstep(.12, .5, (wp.y - iPlace.y) / iPlace.w) * smoothstep(1.2, 2.6, distance(uCamPos.xyz, iGrove.xyz) / iPlace.w);
  vec4 clip = uViewProj * vec4(wp, 1.), near = uViewProj * vec4(wp - uCamFwd.xyz * dot(wp - iGrove.xyz, uCamFwd.xyz) * squeeze, 1.);
  // Points beside or behind the eye keep their depth: there is nothing to divide by.
  if (min(near.w, clip.w) > uLens.x) clip.z = near.z / near.w * clip.w;
  return clip;
}
// One soft shadow value per card or core vertex: whole leaf masses fall into shade together.
float massShadow(vec3 wp, vec3 n) {
  float r = iPlace.w * .05, s = 0.;
  vec3 q = wp + (n + uSun.xyz) * r * 1.5;
  vec3 a = unit(cross(uSun.xyz, vec3(.3, .1, .9))) * r, b = unit(cross(uSun.xyz, a)) * r;
  const int TAPS = FINE == 1 ? 3 : 5; // there are many small cards, and their neighbours blend them
  for (int i = 0; i < TAPS; i++) {
    vec4 c = uShadowMat * vec4(q + a * SHADOW_TAPS[i].x * 1.6 + b * SHADOW_TAPS[i].y * 1.6, 1.);
    s += any(greaterThan(abs(c.xy - .5), vec2(.495))) ? 1. : shadowTap(vec3(c.xy, c.z - .0004));
  }
  return s / float(TAPS);
}
`;

const FOLIAGE = /* glsl */ `
#include <paint>
#include <gbuffer>
#define HEX(h) (vec3((h >> 16) & 255, (h >> 8) & 255, h & 255) / 255.)
${PAINTER_SUN}
// How far a leaf is turned to the light, -1..1. Its place in the crown counts most: a tree has one light and one shade side.
// own: share of its own direction in that.
float sunSide(vec3 n, vec3 crown, float own) { return dot(mix(crown, n, own), painterSun()); }
// Light on a leaf: sun wrapped round the crown, sky from above, closed in by the neighbouring masses.
float leafLight(float side, vec3 n, float open, float sun) {
  float wrap = side * .5 + .5;
  return (wrap * wrap * mix(.7, .95, sun) + .13 * (n.y * .5 + .5) + .03) * mix(.6, 1.05, smoothstep(.12, .7, open));
}
vec3 green(float hue, vec3 olive, vec3 deep, vec3 sage) { return hue < .5 ? mix(olive, deep, hue * 2.) : mix(deep, sage, hue * 2. - 1.); }
// Blend fixed brush scales. Changing the UV divisor slides the paint across the crown.
vec4 leafDabs(vec2 p) { return mix(dabsAt(p, 2.6), dabsAt(p, 11.6), uPaint.w); }
// Planes of green from deep shade to light; wob breaks the borders between them.
// d: brush dabs at the place.
vec3 leafPaint(float v, float wob, float hue, float side, float open, vec4 d) {
  v += wob - .1 * uPaint.w;
  // The sunward edges of every tree turn a little toward yellow.
  hue = sat(hue + (d.g - .5) * .5 - .18 * smoothstep(.5, .85, v));
  vec3 light = green(hue, HEX(0xc4bf6f), HEX(0xa9b86b), HEX(0xb1bd8a));
  vec3 mid = mix(green(hue, HEX(0x7c9546), HEX(0x55874a), HEX(0x668f70)), green(hue, HEX(0xa2ae55), HEX(0x7ba354), HEX(0x8aaa78)), smoothstep(.46, .54, v + (d.g - .5) * .4));
  vec3 shade = green(hue, HEX(0x5a7d46), HEX(0x417350), HEX(0x50806e)) * (1. + (d.g - .5) * .24);
  vec3 deep = green(hue, HEX(0x375b3b), HEX(0x2a5646), HEX(0x305e5b));
  vec3 c = washes(shade, mid, light, v, (d.r - .5) * 2.);
  // Open parts that face away from the sun catch the blue of sky and sea instead of going dark.
  float cool = smoothstep(.12, -.42, side + (d.r - .5) * .6) * smoothstep(.25, .55, open);
  c = mix(c, HEX(0x659a90), cool * .65);
  c = mix(deep, c, smoothstep(.1, .17, v + (d.g - .5) * .24 + cool * .14));
  return c * (1. + (d.r - .5) * .13);
}
`;

const CARD_VS = /* glsl */ `
#include <noise>
${INSTANCE}
${CLEARANCE}
layout(location = 0) in vec4 aCentre; // centre, size
layout(location = 1) in vec4 aOut;    // smooth normal, cell
layout(location = 2) in vec4 aInfo;   // roll, rank, openness, mass phase
layout(location = 3) in vec3 aMore;   // radius of the lumps, mass id, hash
layout(location = 4) in vec4 aCrown;  // place in the whole crown, moment of the exchange
uniform vec4 uFace;   // xyz: fixed direction the cards turn to, w 1 to use it instead of the eye
uniform float uThin;  // multiplies the share
out vec2 vCard; // -.5 .. .5
out vec2 vPaint;
flat out vec3 vN, vNx, vNy, vCrown;
flat out vec4 vTone; // hue, openness, sun, hash
flat out vec3 vMark; // id, cell, how much is left of the card
flat out vec4 vLight; // sun in the plane of the card, light that comes through the leaves, size in metres
void main() {
  float share = max(iLook.w * uThin, .01), cell = aOut.w, grown = 1., left = 1.;
  bool bloom = cell > (FINE == 1 ? 4.5 : 6.5), twig = FINE == 1 && cell == ${SPRAY_CELLS.twig}.;
  vec3 n = turn(aOut.xyz), at = pose(aCentre.xyz);
  vec3 centre = toWorld(at, aInfo.w, 1.);
  vec3 face = mix(unit(uCamPos.xyz - centre), uFace.xyz, uFace.w);
#ifndef DEPTH_ONLY
  // Clump by clump the large cards give way to sprays: first the sprays grow, then the card goes.
  float px = iNear.z * 441. / (max(distance(uCamPos.xyz, centre), .01) * uCamFwd.w), due = mix(${SWAP_PX.map((v) => v.toFixed(1)).join(', ')}, aCrown.w);
  grown = FINE == 1 ? smoothstep(0., ${SWAP_SPAN / 2}, px - due) : smoothstep(${SWAP_SPAN}.0, ${SWAP_SPAN / 2}, px - due);
  // The far side only shows as scribbles above the outline, unless the eye is inside the crown.
  grown *= max(smoothstep(-.22, -.02, dot(n, face)), FINE == 1 && cell > 3.5 ? 0. : iNear.y);
  left = clearance(centre, iNear.x, aMore.z);
  if (twig) {
    // A twig goes when any part of it comes close.
    vec3 along = n * aCentre.w * iPlace.w * .5, off = uCamPos.xyz - centre;
    left = min(left, nearby(length(off - along * clamp(dot(off, along) / max(dot(along, along), 1e-6), -1., 1.))));
  }
#endif
  if (bloom) centre += face * aCentre.w * iPlace.w * .4; // clear of the leaves around it
  float size = aCentre.w * iPlace.w * (bloom ? grown : 1.) * left;
#if FINE == 0
  size *= bloom ? min(inversesqrt(min(iLook.w, 1.)), 1.25) : inversesqrt(min(share, 1.));
  size *= clamp((share - aInfo.y) / (.14 * share), 0., 1.);
#endif

  vec3 q = unit(n + face * (bloom ? .7 : FINE == 1 ? 1.5 : 2.2));
  // Local +y points away from the mass, so sprigs and paddles grow outward at the silhouette.
  vec3 side = q.y > -.99 ? vec3(1. - q.x * q.x / (1. + q.y), -q.x, -q.x * q.z / (1. + q.y)) : vec3(1., 0., 0.);
  vec3 up = unit(n - q * dot(n, q) + vec3(0., .25, 0.) - q * q.y * .25 + cross(side, q) * .08);
  float roll = aInfo.x + uWind.z * .07 * sin(uTime * 3.1 + aMore.z * 40. + aInfo.w);
  if (twig) {
    // Twigs keep to their line from the wood to the leaves and only turn round it.
    q = unit(face - n * dot(face, n));
    up = n;
    roll = 0.;
  }
  side = cross(up, q);
  float c = cos(roll), s = sin(roll);
  vec3 ax = side * c + up * s, ay = up * c - side * s;
  vec2 corner = vec2(gl_VertexID & 1, (gl_VertexID >> 1) & 1) - .5;
  vec3 wp = centre + (ax * corner.x + ay * corner.y) * size;
  gl_Position = PROJECT;
  vMark = vec3(fract(iGrove.w + (iLook.w > ${GROUP_SHARE} ? aMore.y : 0.)), cell, grown);
#ifndef DEPTH_ONLY
  float bulge = .62 * size / max(aMore.x * iPlace.w, .01), sun = massShadow(centre, n);
  vN = n; vNx = ax * bulge; vNy = ay * bulge; vCrown = turn(aCrown.xyz);
  vTone = vec4(iLook.y, aInfo.z, sun, fract(aMore.z + iLook.z * 7.));
  // Paint follows the card as it turns toward the eye and bends in the wind.
  vPaint = paintAt(at) + corner * (aCentre.w * iPlace.w);
  vec3 lit = painterSun();
  vLight = vec4(dot(lit, ax), dot(lit, ay), sun * smoothstep(.1, -.7, dot(face, uSun.xyz) + min(dot(n, face), 0.)), size);
#endif
  vCard = corner;
  // Write every varying before clipping. An early return here loses the flat growth
  // factor on desktop GL and discards the entire outer leaf layer at medium distance.
  if (size * grown <= 0.) gl_Position = vec4(2., 2., 2., 1.);
}`;

const CARD_FS = /* glsl */ `
flat in vec3 vMark;
in vec2 vCard;
uniform sampler2D uLeafTex;
vec2 atlasAt(float cell) { return (vec2(mod(cell, 4.), floor(cell * .25)) + clamp(vCard + .5, .004, .996)) * vec2(.25, .5); }
#ifdef DEPTH_ONLY
void main() { if (texture(uLeafTex, atlasAt(vMark.y)).a < .5) discard; }
#else
${FOLIAGE}
in vec2 vPaint;
flat in vec3 vN, vNx, vNy, vCrown;
flat in vec4 vTone;
void main() {
  vec4 t = texture(uLeafTex, atlasAt(vMark.y)), dabs = leafDabs(vPaint);
  // Leaves shrink one after the other while their card is being exchanged.
  float left = vMark.y > 6.5 ? 1. : sat(vMark.z * 1.7 - .7 * fract(t.b * 7.3 + vTone.w));
  float px = max(fwidth(t.a), .002), inPx = (t.a - .5 - .5 * (1. - left)) / px;
  if (inPx < 0.) discard;
  vec2 mid = t.rg - .5;
  vec3 n = unit(vN + vNx * mid.x + vNy * mid.y);
  float h = fract(t.b * 5.7 + vTone.w), h2 = fract(t.b * 17.3 + vTone.w * 9.1);
  float side = sunSide(n, vCrown, .4), v = leafLight(side, n, vTone.y, vTone.z);
  // Line drawing on single leaves fades out before the leaves get too small to carry it.
  float fine = smoothstep(.09, .04, px);
  vec3 c;
  if (vMark.y > 6.5) {
    float r = length(vCard);
    c = washes(HEX(0xc96a60), HEX(0xe48a74), HEX(0xf2ab93), v + (t.b - .5) * .3, h - .5);
    c = mix(c, HEX(0xbd544d), smoothstep(.14, .07, r + (h2 - .5) * .04));
    // Coral sinks into dusty rose with the distance.
    c = mix(c, HEX(0xc99a88), .75 * smoothstep(.1, .5, uPaint.w));
    c = mix(c, HEX(0x5a2a26), .4 * fine * smoothstep(1.4, .6, inPx));
  } else {
    bool sprig = vMark.y > 4.5;
    float wob = (h - .5) * .07 + (h2 < .1 ? -.2 : h2 > .95 ? .16 : 0.) + (sprig ? .08 : 0.);
    c = leafPaint(v, wob, vTone.x, side, vTone.y, dabs);
    // Pigment pools at the edge of the odd leaf.
    c *= 1. - .13 * step(.62, h) * smoothstep(.62, .5, t.a);
    c = mix(c, HEX(0x3a3b26), .35 * (sprig ? 1. : step(.93, h) * .8) * fine * smoothstep(1.4, .6, inPx));
  }
  writeSurface(sunTint(c, mix(.75, 1., vTone.z)), unit(vN + vNx * vCard.x + vNy * vCard.y), vMark.x, ${INK.toFixed(2)});
}
#endif`;

const SPRAY_FS = /* glsl */ `
${FOLIAGE}
#include <fractal>
${BLADES}
uniform sampler2D uSprayTex; // index map: the three uppermost leaves
in vec2 vCard;
in vec2 vPaint;
flat in vec3 vN, vNx, vNy, vCrown, vMark;
flat in vec4 vTone, vLight;

// Leaves have edges that are not quite whole: some were nibbled.
float bitten(Blade b, float h) {
  float w = max(b.w, .004);
  vec2 q = vec2((b.t - .35 - h * .4) * b.len, abs(b.y) - w * 1.05);
  return length(q + .15 * w * sin(q.yx * 9. / w)) - w * (.3 + .5 * fract(h * 31.));
}

// calm: less contrast where the crown lies in shade.
vec3 leafSkin(Blade b, float h, float px, Patch s, vec3 c, float calm) {
  float half_ = b.y < 0. ? -1. : 1., across = abs(b.y) / max(b.w, 1e-3), inLeaf = b.len / px;
  float lit = half_ * dot(vLight.xy, vec2(-b.axis.y, b.axis.x));
  // One half of the blade is turned to the sun, the other away from it.
  float fold = smoothstep(12., 34., inLeaf) * calm;
  c *= mix(vec3(1.), lit > 0. ? vec3(1.13, 1.11, .96) : vec3(.83, .9, .94), fold * sat(abs(lit) * 2.6 + .25));
  // Side veins leave the midrib in pairs and bow toward the tip; the blade swells between them.
  float count = 6. + floor(h * 3.), k = b.t * count - across * (.9 - .25 * across) + (half_ > 0. ? .5 : 0.), rib = fract(k) - .5;
  float gap = b.len / (count * px), ribs = smoothstep(7., 18., gap) * smoothstep(.02, .1, b.t);
  float swell = smoothstep(-1.5 / gap, 1.5 / gap, rib * .9 + .12 * sin(across * 5. + h * 40.));
  c *= 1. + ribs * (swell - .5) * .11;
  // Washes inside the leaf, then the net of the finest veins.
  vec4 wash = fineDabs(s, .3), net = fineCells(s, .011, 1.);
  c *= 1. + smoothstep(.02, .1, wash.x) * .09 - smoothstep(.02, .1, wash.y) * .08;
  c *= 1. + clamp(dot(net.zw, vLight.xy), -.5, .5) * .22 + net.y * .05;
  vec3 pale = mix(c, HEX(0xdfe0a0), .55);
  c = mix(c, pale, net.x * .22);
  float width = max(.7 / gap, .035 * (1. - across));
  c = mix(c, pale, ribs * .6 * smoothstep(width + .8 / gap, width, .5 - abs(rib)));
  float midrib = max(b.len * .013 * (1.1 - b.t), px * .45);
  c = mix(c, pale, .9 * smoothstep(9., 20., inLeaf) * smoothstep(midrib + px * .7, midrib - px * .3, abs(b.y)) * smoothstep(1.02, .8, b.t));
  return c;
}

void main() {
  Patch s = patchOf(vCard * vLight.w + vTone.w * 7.);
  vec4 dabs = leafDabs(vPaint);
  int cell = int(vMark.y + .5);
  float px = s.px / vLight.w, under = 0.;
  vec3 three = texelFetch(uSprayTex, ivec2(clamp((vCard + .5) * ${SPRAY}., 0., ${SPRAY - 1}.)) + ivec2(cell * ${SPRAY}, 0), 0).rgb;
  Blade b = Blade(-1., 0., 0., 0., vec2(1., 0.), vec2(0.), 1., 0.);
  float h = 0.;
  for (int k = 0; k < 3; k++) {
    int i = int(three.x * 255. + .5) - 1;
    three = three.yzx;
    if (i < 0) break;
    float own = hash12(vec2(float(i) * 3.7 + .5, vTone.w * 91.)), left = sat(vMark.z * 1.7 - .7 * own);
    Blade a = bladeAt(cell, i, vCard, .74 + .26 * fract(own * 13.));
    if (a.kind < 1.5) {
      a.d -= (1. - left) * .1;
      if (fract(own * 7.) < .22) a.d = min(a.d, bitten(a, own));
      if (own < .07) a.d = -1.;
    } else {
      // Right before the eye a twig stays a line and never turns into a board.
      float board = a.kind > 2.5 ? 0. : max(a.w - 5. * px, 0.);
      a.w -= board;
      a.d -= board + (1. - left) * (a.kind > 2.5 ? .2 : .012);
    }
    if (a.d > b.d) { b = a; h = own; }
    if (a.d > 0.) break;
    // Leaves throw a crisp little shadow on what lies below them.
    vec2 off = vec2(-a.axis.y, a.axis.x) * (a.y > 0. ? -1. : 1.);
    under = max(under, smoothstep(-px, px, a.d + dot(off, vLight.xy) * .03) * smoothstep(-.2, .0, a.t) * smoothstep(1.2, 1., a.t));
  }
  float inPx = b.d / px;
  if (inPx < 0.) discard;

  vec3 n = unit(vN + vNx * b.mid.x + vNy * b.mid.y), c;
  float side = sunSide(n, vCrown, .36), v = leafLight(side, n, vTone.y, vTone.z), h2 = fract(h * 17.3);
  if (b.kind > 2.5) {
    c = washes(HEX(0xc96a60), HEX(0xe48a74), HEX(0xf2ab93), v + (h - .5) * .24 + .1 * dabs.r, h2 - .5);
    // Veins fan out over the petal and run into a dark heart.
    float r = b.t * b.len, across = b.y / max(b.w, 1e-3), fan = abs(fract(across * 4.5 + .5) - .5) * b.w / (4.5 * px);
    vec4 wash = fineDabs(s, .3);
    c *= 1. + smoothstep(.02, .1, wash.x) * .08 - smoothstep(.02, .1, wash.y) * .07;
    c *= b.y * dot(vLight.xy, vec2(-b.axis.y, b.axis.x)) > 0. ? vec3(1.05, 1.06, 1.04) : vec3(.95, .92, .95);
    c = mix(c, HEX(0xc4605c), .55 * smoothstep(1.3, .5, fan) * smoothstep(3., 8., b.w / (4.5 * px)) * smoothstep(.95, .4, b.t));
    c = mix(c, HEX(0xf9cdb4), .5 * smoothstep(.75, 1., b.t + .1 * sin(across * 9. + h * 30.)));
    c = mix(c, HEX(0xa53a45), smoothstep(px, -px, r - .1 - .035 * cos(across * 7.)));
  } else if (b.kind > 1.5) {
    float turned = b.y / max(b.w, 1e-3) * dot(vLight.xy, vec2(-b.axis.y, b.axis.x));
    c = mix(HEX(0x5d5a3c), HEX(0x9d8f58), smoothstep(-.2, .2, turned + (v - .45) + fineDabs(s, .4).x));
    // The foot of a twig lies in the dark of the crown.
    c *= mix(.75, 1., smoothstep(0., .5, b.t));
  } else {
    float wob = ((h - .5) * .1 + (h2 < .1 ? -.16 : h2 > .95 ? .14 : 0.)) * smoothstep(.1, .4, v) * smoothstep(8., 40., b.len / px);
    c = leafPaint(v, wob, vTone.x, side, vTone.y, dabs);
    // Thin leaves let the sun through where it stands behind them.
    c = mix(c, HEX(0xb9c65a) * (.8 + .3 * h2), vLight.z * mix(.1, .55, smoothstep(.6, .8, h)));
    c = leafSkin(b, h, px, s, c, mix(.55, 1., smoothstep(.15, .5, v)));
    if (h2 > .93) {
      // Dry spots with a dark rim.
      vec2 q = vec2((b.t - .3 - .5 * h) * b.len, b.y - b.w * (h - .5));
      float r = length(q + .006 * sin(q.yx * 160. + h * 20.)) - .008 - .012 * fract(h * 53.);
      c = mix(c, r < -.004 ? HEX(0xb98d55) : HEX(0x7a5a35), .8 * smoothstep(px, -px, r));
    }
    c = mix(c, HEX(0xa98f4e), step(.95, fract(h * 29.)) * .7 * smoothstep(.78, .95, b.t + .08 * dabs.g));
  }
  c *= mix(vec3(1.), vec3(.66, .76, .8), under);
  // A fine edge parts leaf from leaf.
  c = mix(c, c * vec3(.55, .6, .55), .55 * smoothstep(1.2, .3, inPx) * smoothstep(8., 20., b.len / px));
  if (b.kind > 2.5) {
    // The pillar of stamens, dotted with pollen.
    vec2 q = vCard * rot2(vTone.w * 6.28);
    float pillar = max(abs(q.x) - .008, max(-q.y, q.y - .17));
    c = mix(c, HEX(0xf3b48f), smoothstep(px, -px, pillar));
    vec2 g = vec2(q.x / .022, (q.y - .06) / .022), id = floor(g);
    float grain = length(fract(g) - .5 - .25 * (hash22(id + vTone.w * 50.) - .5)) * .022 - .007;
    if (id.y >= 0. && id.y < 6. && abs(id.x + .5) < 2.) c = mix(c, HEX(0xf5cf5e), smoothstep(px, -px, grain));
  }
  writeSurface(sunTint(c, mix(.75, 1., vTone.z)), unit(vN + vNx * vCard.x + vNy * vCard.y), vMark.x, ${SPRAY_INK.toFixed(2)});
}`;

const SOLID_VS = /* glsl */ `
#include <noise>
${INSTANCE}
${CLEARANCE}
layout(location = 0) in vec4 aPos;  // position, kind: 1 leaf core, below .5 bark, half of how far it is buried in leaves
layout(location = 1) in vec4 aNrm;  // normal; bark: radius, core: mass id
layout(location = 2) in vec4 aInfo; // bark: angle, length along, phase, looseness; core: openness, -, phase, looseness
layout(location = 3) in vec3 aFrom; // bark: start of the limb it goes with, core: place in the whole crown
layout(location = 4) in vec3 aVia;  // bark: what the limb bends toward
layout(location = 5) in vec3 aTip;  // bark: end of the limb
out vec3 vWorld;
out vec2 vPaint;
out vec3 vN;
out vec3 vCrown;     // bark: how far it is buried in leaves; core: place in the whole crown
out vec4 vInfo;      // bark: angle, length along, light under the leaves, height; core: openness, -, sun, hue
flat out vec4 vMark; // id, height in metres, kind, veil
flat out float vInside; // the eye is in the crown
#ifndef DEPTH_ONLY
// How thick the wood still is. A limb goes with all its twigs, the trunk with its roots, so nothing is ever cut off: they
// thin out where the eye comes close to any part of them, and early on in a plant that makes way.
float limbLeft() {
  vec3 a = pose(aFrom), b = pose(aVia), c = pose(aTip), eye = (uCamPos.xyz - iPlace.xyz) / iPlace.w, from = a;
  float away = 1e3;
  for (int i = 1; i <= 4; i++) {
    float t = float(i) * .25;
    vec3 to = mix(mix(a, b, t), mix(b, c, t), t), along = to - from, off = eye - from;
    away = min(away, length(off - along * clamp(dot(off, along) / max(dot(along, along), 1e-6), 0., 1.)));
    from = to;
  }
  return nearby(away * iPlace.w) * smoothstep(.22, .05, iNear.x);
}
#endif
void main() {
  bool leafy = aPos.w > .5;
  vec3 rest = aPos.xyz;
#ifndef DEPTH_ONLY
  float left = leafy ? 1. : limbLeft();
  rest -= aNrm.xyz * aNrm.w * (1. - left);
#endif
  vec3 at = pose(rest), wp = toWorld(at, aInfo.z, aInfo.w);
  gl_Position = PROJECT;
#ifndef DEPTH_ONLY
  if (left < .04) gl_Position = vec4(2., 2., 2., 1.);
  vWorld = wp;
  vPaint = paintAt(at);
  vN = turn(aNrm.xyz);
  vCrown = leafy ? turn(aFrom) : vec3(aPos.w * 2.);
  vInfo = vec4(aInfo.xy, leafy ? massShadow(wp, vN) : mix(.68, 1., tallness()), leafy ? iLook.y : aPos.y);
  vMark = vec4(fract(iGrove.w + (!leafy ? .95 : iLook.w > ${GROUP_SHARE} ? aNrm.w : 0.)), iPlace.w, aPos.w, iNear.x);
  vInside = iNear.y;
#endif
}`;

const SOLID_FS = /* glsl */ `
#ifdef DEPTH_ONLY
void main() {}
#else
${FOLIAGE}
#include <shadow>
#include <fractal>
${CLEARANCE}
in vec3 vWorld;
in vec2 vPaint;
in vec3 vN;
in vec3 vCrown;
in vec4 vInfo;
flat in vec4 vMark;
flat in float vInside;
uniform sampler2D uLeafTex;

// Bark is made of long plates with furrows between them, plates inside plates. q: turns round the trunk, and length along
// it in the same measure; every copy closes up after a full turn. x: light on the plates, y: furrows, z: tone.
vec3 barkAt(vec2 q, vec2 dx, vec2 dy, float lx) {
  vec4 bent = textureGrad(uNoiseTex, q, dx, dy) - .5;
  q += vec2(bent.r * .035, bent.g * .3);
  vec3 sum = vec3(0.);
  float turn = max(length(vec2(dx.x, dy.x)), 1e-6);
  vec2 k = vec2(1., .2);
  for (int i = 0; i < 4; i++) {
    float wide = 1. / (24. * k.x * turn), seen = smoothstep(4., 12., wide);
    if (seen <= 0.) break;
    vec4 t = textureGrad(uCellTex, q * k + float(i) * .37, dx * k, dy * k);
    float part = i == 0 ? 1. : .72 - .1 * float(i);
    sum.x += (t.b - .5) * lx * smoothstep(0., .3, t.r) * seen * part;
    sum.y = max(sum.y, smoothstep(i == 0 ? .3 : .22, .04, t.r) * seen * part);
    sum.z += (t.g - .5) * seen * part;
    k *= vec2(3., 2.6);
  }
  return sum;
}

// Leaves painted on the cores, from the clusters of the atlas: x > .5 inside a leaf, y its hash.
vec2 darkLeaf(Patch s, float shift) {
  vec2 p = s.p / .42 + shift, id = floor(p), k = vec2(.25, .5) / .42;
  vec4 t = textureGrad(uLeafTex, (clamp(fract(p), .01, .99) + vec2(floor(hash12(id + shift) * 3.), 0.)) * vec2(.25, .5), s.dx * k, s.dy * k);
  return vec2(t.a, fract(t.b * 7.7 + hash12(id + 3.)));
}

void main() {
  vec3 n = unit(vN), c;
  bool leafy = vMark.z > .5;
  vec2 q = vec2(vInfo.x, vInfo.y * 3.2), dx = dFdx(q), dy = dFdy(q);
  Patch s = patchOf(vPaint);
  vec4 d = leafy ? leafDabs(vPaint) : texture(uDabTex, vec2(vInfo.x * 1.2 + vInfo.y * .35, vInfo.y * 1.7) * vMark.y * .5 / 2.2);
  float grain = dabsAt(vec2(vInfo.y * .55, vInfo.x * .11) * vMark.y * .3 + .3, 1.).a, sun = vInfo.z;
  float shaded = sunShadow(vWorld, n);
  // The dark cores go before the leaves around them do. Seen from within, a crown is open.
  if (leafy && sat(clearance(vWorld, vMark.w, 0.) * 2. - 1.) * (1. - vInside) < d.r * .8 + .1) discard;
  float near = smoothstep(.012, .004, s.px), ink = ${INK.toFixed(2)};
  if (leafy) {
    // Between the sprays one looks into the dark of the crown.
    float side = sunSide(n, vCrown, .4), v = (leafLight(side, n, vInfo.x, sun) - .04) * (1. - .6 * near);
    vec2 a = darkLeaf(s, 0.), b = darkLeaf(s, .5), leaf = b.x > .5 ? b : a;
    c = leafPaint(v + near * (leaf.y - .5) * .22, 0., vInfo.w, side, vInfo.x, d);
    c *= 1. - near * mix(.42, .3 * leaf.y, smoothstep(.5, .6, leaf.x));
  } else {
    sun = shaded;
    // Trunks stand upright, so only the sideways part of the light models them.
    vec3 l = painterSun();
    float v = (dot(n, unit(vec3(l.x, l.y * .25, l.z))) * .5 + .5) * mix(.84, 1., sun);
    // Here and there an old branch left a knot, and the bark flows round it.
    vec2 g = q * vec2(3., 1.4), id = floor(g);
    vec3 pick = hash32(vec2(mod(id.x, 3.), id.y) + floor(vMark.x * 97.));
    vec2 k = (g - id - .5 - (pick.xy - .5) * .4) * vec2(1., 1.5);
    vec4 pad = fineCells(s, .05, .8), tuft = fineDabs(s, .5);
    float ring = length(k) / (.13 + .1 * pick.y), knot = pick.z < .3 ? smoothstep(1.9, .9, ring) : 0.;
    vec3 bark = barkAt(q + vec2(0., .1) * knot * k.y, dx, dy, dot(l, unit(vec3(n.z, 0., -n.x) + 1e-4)));
    v += bark.x * .85 + bark.z * .16;
    c = washes(HEX(0x6d5850), HEX(0x9a7856), HEX(0xcda76f), v + .02, (d.r - .5) * 1.2 + (grain - .5) * 1.2);
    c = mix(c, HEX(0x6d6470), .5 * smoothstep(.45, .2, v) * d.g);
    // Lichen and weathering, which also mark the stems that are too thin for plates.
    c *= 1. + near * (smoothstep(.01, .07, tuft.x) * .16 - smoothstep(.01, .07, tuft.y) * .2 + pad.y * .12);
    c = mix(c, HEX(0x3d2c26), .6 * smoothstep(.77, .84, grain) * (1. - uPaint.w) * (1. - near));
    c = mix(c, c * vec3(.5, .46, .5), bark.y * .8);
    float rings = smoothstep(.25, .6, abs(fract(ring * 3.2 + .2 * bark.z) - .5) * 2.);
    c = mix(c, mix(HEX(0x5a4036), HEX(0xb08a5e), rings) * (.7 + .4 * v), near * smoothstep(1.05, .9, ring) * step(pick.z, .3));
    c = mix(c, HEX(0x33241f), near * smoothstep(.36, .24, ring) * step(pick.z, .3));
    // Moss keeps to the shaded side and thins out upward.
    float moss = smoothstep(-.02, .06, dot(n.xz, -l.xz) * .3 + .02 - vInfo.w * .6 + (d.g - .5) * .5 + pad.y * .16 + tuft.x * .3 - bark.y * .1);
    vec3 green_ = mix(HEX(0x5d7440), HEX(0x98a552), smoothstep(.35, .65, v + tuft.y * .5 + clamp(pad.z + pad.w, -.5, .5) * .5));
    c = mix(c, green_ * (1. + .3 * pad.y), moss * near * .85);
    // Wood sinks into cool shade on its way up into the leaves. From above one looks past the rim of the crown and sees little
    // but that shade, or the foot of the trunk would stand there like a stump; from afar all of it lies in the shade of the grove.
    float shade = smoothstep(.08, .45, vInfo.w + .6 * max(-uCamFwd.y, 0.));
    c *= mix(vec3(1.), vec3(.55, .63, .66), shade) * vInfo.z;
    // Where it enters the leaves it takes on their dark in ragged dabs, so that no limb shows a cut end.
    float lost = smoothstep(.3, .6, vCrown.x + (d.r - .5) * .5);
    c = mix(c, HEX(0x2f5a4b), max(lost * .9, shade * .3));
    ink *= 1. - .8 * lost;
    c = mix(c, HEX(0x5a5540), .6 * uPaint.w);
  }
  writeSurface(sunTint(c, mix(leafy ? .75 : .62, 1., sun)), n, vMark.x, ink);
}
#endif`;

// ---------------------------------------------------------------- module

export default function create(ctx) {
  const { gl, frame, camera, shared } = ctx;
  shared.uLeafTex = bakeAtlas(ctx);
  const sprays = bakeSprays(ctx);
  shared.uSprayTex = sprays.map;
  shared.uSprayTable = sprays.table;
  const view = { FINE: 0, PROJECT: 'flatClip(wp)' };
  const depth = { FINE: 0, DEPTH_ONLY: 1, PROJECT: 'vec4((uShadowMat * vec4(wp, 1.)).xyz * 2. - 1., 1.)' };
  const programs = {
    cards: ctx.program('trees-cards', CARD_VS, CARD_FS, view),
    sprays: ctx.program('trees-sprays', CARD_VS, SPRAY_FS, { ...view, FINE: 1 }),
    solid: ctx.program('trees-solid', SOLID_VS, SOLID_FS, view),
    cardsShadow: ctx.program('trees-cards', CARD_VS, CARD_FS, depth),
    solidShadow: ctx.program('trees-solid', SOLID_VS, SOLID_FS, depth),
  };
  const kinds = {
    tree: TREES.map((spec, i) => buildVariant(gl, spec, 71 + i * 13)),
    bush: BUSHES.map((spec, i) => buildVariant(gl, spec, 401 + i * 17)),
  };
  const all = [...kinds.tree, ...kinds.bush];

  // Every plant to draw sits in one instance buffer, sorted into runs: view and shadow by variant and band, then the sprays by variant.
  const SHADOWS = all.length * BANDS.length, NEAR = 2 * SHADOWS, RUNS = NEAR + all.length;
  const runs = { start: new Uint32Array(RUNS), count: new Uint32Array(RUNS), share: new Float32Array(RUNS) };
  const instances = new InstanceStream(gl, [8, 9, 10, 11]);

  /** Plants that stand close together form a grove: they share a hue and, from afar, their outline. */
  let plants = [], easing = false; // whether a plant is on its way out of the view or back
  function findGroves() {
    const groves = [], veils = new Map(plants.map((plant) => [plant.item, plant.veil]));
    plants = [];
    for (const type in kinds)
      for (const item of ctx.scatter.items[type]) {
        if (item.hidden) continue;
        const list = kinds[type], variant = (item.variant ? item.variant - 1 : Math.floor(item.seed * 9973)) % list.length;
        const size = item.scale * (type === 'tree' ? lerp(SMALLEST, LARGEST, (item.seed * 211.3) % 1) : 1), mid = item.y + size * 0.55;
        let grove = groves.find((g) => (g.x - item.x) ** 2 + (g.z - item.z) ** 2 < GROVE_RADIUS ** 2);
        if (!grove) groves.push((grove = { x: item.x, z: item.z, mid: [0, 0, 0], n: 0, seed: item.seed }));
        grove.n++;
        grove.mid = mix3(grove.mid, [item.x, mid, item.z], 1 / grove.n);
        // Half from the grove, half its own, stretched so that olive and sage are as common as deep green.
        const own = (item.seed * 57.31) % 1, hue = clamp(item.tint === undefined ? (((grove.seed * 31.7) % 1) + own - 1) * 0.9 + 0.5 : item.tint + (own - 0.5) * 0.64);
        plants.push({ item, size, grove, hue, mid, mesh: list[variant], kind: all.indexOf(list[variant]), away: 0, share: 0, veil: veils.get(item) ?? -1, inside: 0, runs: [] });
      }
  }

  const planes = [0, 1, 2, 3].map(() => new Float32Array(4));
  /** Side planes of the view frustum, pointing inward. */
  function setPlanes(m) {
    planes.forEach((p, i) => {
      const axis = i >> 1, sign = i & 1 ? -1 : 1;
      for (let k = 0; k < 4; k++) p[k] = m[3 + 4 * k] + sign * m[axis + 4 * k];
      const l = Math.hypot(p[0], p[1], p[2]);
      for (let k = 0; k < 4; k++) p[k] /= l;
    });
  }

  // Keep the density of leaf cards tied to the displayed picture when shading at reduced resolution.
  const detailHeight = () => Math.max(ctx.targets.gbuffer.h, ctx.canvas.detailHeight || ctx.canvas.outputHeight || 0);

  /** Finds what is in view or throws a shadow into it, and how many cards each plant needs. */
  function cull(shade) {
    const pxAtOne = detailHeight() / (2 * camera.tanHalf), [ex, ey, ez] = camera.eye, [sx, sy, sz] = ctx.sun, focus = camera.pose.target;
    const shadeScale = Math.hypot(shade[0], shade[4], shade[8]);
    setPlanes(camera.viewProj);
    runs.count.fill(0);
    runs.share.fill(0);
    easing = false;
    for (const plant of plants) {
      const { item, mesh, kind, size: s } = plant, x = item.x, y = item.y + s * 0.5, z = item.z, r = s * Math.max(0.6, mesh.reach) + 0.3;
      // The shadow may land a few metres below the foot.
      const fall = (s + 4) / Math.max(sy, 0.15);
      let seen = true, thrown = true;
      for (const p of planes) {
        const d = p[0] * x + p[1] * y + p[2] * z + p[3] + r;
        seen &&= d > 0;
        thrown &&= d > 0 || d - (p[0] * sx + p[1] * sy + p[2] * sz) * fall > 0;
      }
      for (let k = 0; k < 2; k++) thrown &&= Math.abs(shade[k] * x + shade[4 + k] * y + shade[8 + k] * z + shade[12 + k] - 0.5) < 0.5 + r * shadeScale;
      plant.runs.length = 0;
      if (ctx.generateAssets) {
        // Export both meshes for every tree. Native distance selection is per view.
        plant.share = 1.17;
        plant.inside = plant.veil = 0;
        note(plant, kind * BANDS.length + 1, plant.share);
        note(plant, SHADOWS + kind * BANDS.length + 1, plant.share);
        note(plant, NEAR + kind, 1);
        continue;
      }
      if (!seen && !thrown) continue;
      const away = (plant.away = Math.hypot(x - ex, y - ey, z - ez)), grow = clamp((LEAF_PX * away) / (pxAtOne * s * mesh.leaf), 1, MAX_GROW);
      // Slightly above 1 when close, so that the last cards are full size too.
      plant.share = 1.17 / (grow * grow);
      plant.inside = 0;
      // Length in px of the large leaves on the near and on the far side of the plant.
      const leafPx = (441 * s * mesh.leaf) / camera.tanHalf, most = leafPx / Math.max(away - r, 0.01), least = leafPx / (away + r);
      if (seen && most > SWAP_PX[0]) {
        openUp(plant, focus);
        if (least > SWAP_PX[1] + SWAP_SPAN) plant.share = ALL_SPRAYS;
        note(plant, NEAR + kind, clamp((most - SWAP_PX[0]) / (SWAP_PX[1] - SWAP_PX[0]), 0, 1));
      } else plant.veil = 0;
      const run = kind * BANDS.length + BANDS.findIndex((from) => plant.share > from);
      if (seen) note(plant, run, plant.share);
      if (thrown) note(plant, SHADOWS + run, plant.share);
    }
  }

  function note(plant, run, share) {
    plant.runs.push(run);
    runs.count[run]++;
    runs.share[run] = Math.max(runs.share[run], share);
  }

  /** How far the eye is inside a crown, and whether the plant stands so close before what the eye looks at that it has to make way. */
  function openUp(plant, focus) {
    const { item, mesh, size } = plant, { eye } = camera, high = size * (1 - mesh.middle) * 1.1, wide = size * mesh.reach;
    const inCrown = ([px, py, pz]) => [(px - item.x) / wide, (py - item.y - size * mesh.middle) / high, (pz - item.z) / wide];
    const from = inCrown(eye), to = inCrown(focus), ray = sub(to, from), away = length(from), reach = REACH / high;
    const pass = length(add(from, scale(ray, clamp(-dot(from, ray) / Math.max(dot(ray, ray), 1e-6), 0, 1))));
    // So early that no core shows where the leaves right before the eye are gone.
    plant.inside = smoothstep(1.05 + reach, 1 + reach * 0.75, away);
    // All or nothing, or the view could come to rest on half a tree. A crown that is itself looked at stays whole.
    const atCentre = Math.hypot(eye[0] - item.x, eye[1] - item.y - size * mesh.middle, eye[2] - item.z);
    const goal = atCentre < REACH && length(to) > 1.05 && pass < 0.65 ? 1 : 0;
    // The change takes its time, unless the clock stands still or the plant is new.
    const most = ctx.dt / EASE;
    plant.veil = most && plant.veil >= 0 ? plant.veil + clamp(goal - plant.veil, -most, most) : goal;
    easing ||= plant.veil !== goal;
  }

  function put(run, { item, size: s, grove, hue, mid, mesh, share, veil, inside }, downwind) {
    const store = instances.data, o = (runs.start[run] + runs.count[run]++) * instances.stride, { x, y, z, seed } = item;
    const yaw = mesh.windward ? downwind + (item.yaw / TAU - 0.5) * 0.7 : item.yaw;
    // The pull toward the grove stays short, or crowns would sink into the hill behind them.
    const far = smoothstep(GROUP_SHARE, GROVE_SHARE, share), f = camera.fwd;
    const pull = far * clamp((grove.mid[0] - x) * f[0] + (grove.mid[1] - mid) * f[1] + (grove.mid[2] - z) * f[2], -0.4 * s, 0.4 * s);
    store[o] = x;
    store[o + 1] = y;
    store[o + 2] = z;
    store[o + 3] = s;
    store[o + 4] = yaw;
    store[o + 5] = hue;
    store[o + 6] = seed;
    store[o + 7] = share;
    store[o + 8] = x + f[0] * pull;
    store[o + 9] = mid + f[1] * pull;
    store[o + 10] = z + f[2] * pull;
    store[o + 11] = ((share > GROVE_SHARE ? seed : grove.seed) * 13.7) % 1;
    store[o + 12] = veil;
    store[o + 13] = inside;
    store[o + 14] = s * mesh.leaf;
  }

  // Everything the instance buffer depends on. The wind only turns in its direction; gusts live in the shader.
  const versions = { tree: -1, bush: -1 }, key = new Float32Array(35);
  function update() {
    const wind = frame.get('uWind'), shade = frame.offsets.uShadowMat;
    let stale = false;
    for (const type in versions) {
      stale ||= versions[type] !== ctx.scatter.version[type];
      versions[type] = ctx.scatter.version[type];
    }
    if (stale) findGroves();
    stale ||= easing;
    const watch = (i, value) => {
      const old = key[i];
      key[i] = value;
      stale ||= key[i] !== old;
    };
    for (let i = 0; i < 16; i++) {
      watch(i, camera.viewProj[i]);
      watch(16 + i, frame.data[shade + i]);
    }
    watch(32, detailHeight());
    watch(33, wind[0]);
    watch(34, wind[1]);
    if (!stale) return;

    cull(key.subarray(16, 32));
    let total = 0;
    for (let k = 0; k < RUNS; k++) {
      runs.start[k] = total;
      total += runs.count[k];
    }
    runs.count.fill(0);
    instances.clear();
    instances.reserve(total);
    const downwind = Math.atan2(-wind[1], wind[0]);
    // Near ones first: they hide the others.
    plants.sort((a, b) => a.away - b.away);
    for (const plant of plants) for (const run of plant.runs) put(run, plant, downwind);
    instances.upload();
  }

  const drawRun = (mesh, run) => instances.draw(mesh, runs.start[run], runs.count[run]);

  function drawSolids(shadows) {
    all.forEach((v, i) => BANDS.forEach((_, band) => {
      const run = i * BANDS.length + band;
      if (shadows) drawRun(v.solid[1], SHADOWS + run);
      else drawRun(v.solid[band > 1 ? 1 : 0], run);
    }));
  }

  /** Cards are sorted by rank, so a smaller share is just a shorter draw. */
  function drawShells(shadows) {
    all.forEach((v, i) => BANDS.forEach((_, band) => {
      if (!band && !shadows) return;
      const run = i * BANDS.length + band + (shadows ? SHADOWS : 0);
      v.shell.count = Math.min(v.cards, Math.ceil(v.cards * runs.share[run] * (shadows ? SHADOW_SHARE : 1))) * 6;
      drawRun(v.shell, run);
    }));
  }

  /** Sprays are sorted by the moment of their exchange. */
  function drawSprays() {
    all.forEach((v, i) => {
      v.clumps.count = Math.ceil(v.sprays * runs.share[NEAR + i]) * 6;
      drawRun(v.clumps, NEAR + i);
    });
  }

  return {
    name: 'trees',
    update,
    drawShadow() {
      programs.solidShadow.use();
      drawSolids(true);
      programs.cardsShadow.use().set({ uFace: [...ctx.sun, 1], uThin: SHADOW_SHARE });
      drawShells(true);
    },
    drawOpaque() {
      setState(gl);
      programs.solid.use();
      drawSolids(false);
      programs.sprays.use().set({ uFace: [0, 0, 0, 0], uThin: 1 });
      drawSprays();
      programs.cards.use().set({ uFace: [0, 0, 0, 0], uThin: 1 });
      drawShells(false);
    },
  };
}
