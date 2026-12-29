// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { InstanceStream, Mesh, setState } from '../core/gl.js';
import { add, clamp, cross, dot, lerp, mix3, normalize, rad, rng, scale, smoothstep, sub, TAU } from '../core/math.js';

// Coconut palms and big-leaved plants. Every variant is one mesh of height 1 (root at the origin, leaning
// toward local +X) in four levels of detail: single leaflets, blades of three leaflets, groups of blades, and a coarse
// one for afar. Each level can fold into the next one: vertices carry the place they take there, so nothing pops.
// Below the last level plants fold once more, into a rosette of a few broad leaves that still reads at a few pixels each.

const KIND = { trunk: 0, frond: 1, rib: 2, nut: 3, blade: 4, scaly: 5, boot: 6, mat: 7, bloom: 8 };
const PART = { root: 1, heap: 2 }; // stroke of what lies around the foot of a trunk; these follow the ground
const ROOTS = 26;
const LODS = 4;
// Height on screen, as a share of the picture, over which a level folds into the next; it is swapped at the lower end.
const FOLD = [[0.6, 0.95], [0.19, 0.33], [0.1, 0.16], [0.045, 0.1]];
const ROSETTE = LODS; // what the last level folds into

/** Collects vertices; the part fields below are copied into each vertex until changed. */
class Builder {
  constructor() {
    this.pos = [];
    this.normal = [];
    this.uv = [];
    this.part = [];
    this.flex = [];
    this.goal = [];
    this.goalUv = [];
    this.middle = [];
    this.end = [];
    this.index = [];
    this.kind = 0;
    this.id = 0; // hash per frond, trunk or leaf: ink lines appear where it changes
    this.stroke = 0; // hash per brush stroke
    this.age = 0; // 0 fresh, 1 old
    this.azimuth = 0;
    this.sink = null; // parts that the next level leaves out shrink into this point
    this.rise = null; // parts that only the next level has grow out of this point
    this.leaf = [[0, 0, 0], [0, 0, 0]]; // middle and tip of the current leaf or trunk: it gives way when they block the view
  }

  /** `t` runs along the frond, `bob` and `flutter` scale the wind motion, `goal` is { p, uv } in the next level. */
  vert(p, n, uv, t = 0, bob = 0, flutter = 0, goal = null) {
    const to = this.sink || (goal ? goal.p : p), [middle, end] = this.leaf;
    if (this.rise) p = this.rise;
    this.pos.push(p[0], p[1], p[2]);
    this.normal.push(n[0], n[1], n[2]);
    this.uv.push(uv[0], uv[1]);
    this.part.push(this.kind, this.id, this.stroke, this.age);
    this.flex.push(t, bob, flutter, this.azimuth);
    this.goal.push(to[0] - p[0], to[1] - p[1], to[2] - p[2]);
    this.goalUv.push(goal ? goal.uv[0] - uv[0] : 0, goal ? goal.uv[1] - uv[1] : 0);
    this.middle.push(middle[0], middle[1], middle[2]);
    this.end.push(end[0], end[1], end[2]);
    return this.pos.length / 3 - 1;
  }

  tri(a, b, c) {
    this.index.push(a, b, c);
  }

  quad(a, b, c, d) {
    this.index.push(a, b, c, c, b, d);
  }

  /** Radius around the middle of the plant that holds every vertex, folded or not. */
  reach() {
    const { pos, goal } = this;
    let r = 0;
    for (let i = 0; i < pos.length; i += 3) {
      const x = pos[i], y = pos[i + 1] - 0.5, z = pos[i + 2];
      r = Math.max(r, Math.hypot(x, y, z), Math.hypot(x + goal[i], y + goal[i + 1], z + goal[i + 2]));
    }
    return r;
  }

  mesh(gl) {
    const f = (loc, size, data) => ({ loc, size, data: new Float32Array(data) });
    return new Mesh(gl, {
      attrs: [f(0, 3, this.pos), f(1, 3, this.normal), f(2, 2, this.uv), f(3, 4, this.part), f(4, 4, this.flex), f(5, 3, this.goal), f(6, 2, this.goalUv), f(7, 3, this.middle), f(12, 3, this.end)],
      index: new Uint32Array(this.index),
    });
  }
}

const mad = (p, d, k) => [p[0] + d[0] * k, p[1] + d[1] * k, p[2] + d[2] * k];
const side = (plane, x, y, z) => plane[0] * x + plane[1] * y + plane[2] * z + plane[3];

/**
 * Arching midrib. `elev` is the starting elevation, `bend` how far it has turned down at the tip (degrees).
 * Returns `at(t)` -> { p, dir, side, up } with an interpolated frame.
 */
function ribCurve({ base, az, elev, bend, len, sweep = 0, roll = 0 }, n = 16) {
  const pts = [base];
  let p = base;
  for (let i = 0; i < n; i++) {
    const t = (i + 0.5) / n, e = rad(elev - bend * t ** 1.3), a = az + sweep * t;
    p = mad(p, [Math.cos(e) * Math.cos(a), Math.sin(e), Math.cos(e) * Math.sin(a)], len / n);
    pts.push(p);
  }
  return (t) => {
    const x = clamp(t) * n, i = Math.min(n - 1, x | 0), f = x - i;
    const e = rad(elev - bend * clamp(t) ** 1.3), a = az + sweep * t;
    const dir = [Math.cos(e) * Math.cos(a), Math.sin(e), Math.cos(e) * Math.sin(a)];
    const flat = [-Math.sin(a), 0, Math.cos(a)], top = cross(flat, dir);
    const c = Math.cos(roll), s = Math.sin(roll);
    return { p: mix3(pts[i], pts[i + 1], f), dir, side: add(scale(flat, c), scale(top, s)), up: add(scale(top, c), scale(flat, -s)) };
  };
}

/**
 * Stalk through the rib positions `ts`, tapering from r0 to r1, `flat` times as thick as wide. `chord(t)` is the rib of
 * the next level, `along(t)` what the paint takes for the position along the plant.
 */
function stalk(b, at, r0, r1, ts, bobAt, { chord = null, sides = 3, flat = 1, along = (t) => t } = {}) {
  const end = ts[ts.length - 1];
  let prev = null;
  for (const t of ts) {
    const { p, side, up } = at(t), r = lerp(r0, r1, (t / end) ** 0.55), row = [];
    for (let k = 0; k <= sides; k++) {
      const a = (k / sides) * TAU + Math.PI / 6, c = Math.cos(a), s = Math.sin(a), uv = [t, k / sides];
      const out = add(scale(side, c * r), scale(up, s * r * flat)), n = normalize(add(scale(side, c * flat), scale(up, s)));
      row.push(b.vert(add(p, out), n, uv, along(t), bobAt(t), 0, chord && { p: add(chord(t), out), uv }));
    }
    if (prev) for (let k = 0; k < sides; k++) b.quad(prev[k], prev[k + 1], row[k], row[k + 1]);
    prev = row;
  }
}

const still = () => 0;
const evenly = (t0, t1, n) => Array.from({ length: n + 1 }, (_, i) => lerp(t0, t1, i / n));
const bobPalm = (t) => t ** 1.5;

/**
 * One leaf half: solid from the rib to about its middle, then `groups` pointed blades with deep cuts between them.
 * Closer each blade splits into two or three, and close up each of those into three leaflets, joined in unequal pairs
 * and triples. Blades gather toward their tips, some tightly: irregular wedges of sky open beside those.
 * `spot(c, x, level)` -> { p, up, t } is the leaf surface at blade c (0..groups), a share x of the way out, as that level
 * draws it. The first uv counts fine blades at every level, so brush strokes stay where they are.
 */
function comb(b, r, lod, sgn, groups, spot, bobAt) {
  const far = lod === 3, own = rng(Math.floor(b.id * 1e6) + 5 * sgn), tuft = rng(Math.floor(b.id * 1e6) + 5 * sgn + 2);
  let heart = 0, hold = 0;
  const point = (c, x, i) => {
    const near = lerp(c, heart, hold * clamp((x - 0.3) / 0.7));
    return { c: near, x, p: spot(near, x, lod).p, uv: [i, sgn * x] };
  };
  // About every fourth tip stays short.
  const length = (q, lo, hi) => (q() < 0.25 ? lerp(0.7, 0.85, q()) : lerp(lo, hi, q()));
  const mix = (a, z, f) => ({ p: mix3(a.p, z.p, f), uv: [lerp(a.uv[0], z.uv[0], f), lerp(a.uv[1], z.uv[1], f)] });
  // Leaflets hang and lean a little, each in its own way: `bow` holds the shares of its length and of the blade width.
  const put = ({ c, x, p, uv }, goal = null, bow = null) => {
    if (lod > 1) goal = { p: spot(c, x, lod + 1).p, uv };
    const e = 0.05, y = Math.max(x, e), c0 = Math.max(0, c - e), c1 = Math.min(groups, c + e), { up, t } = spot(c, x);
    const wide = sub(spot(c1, y).p, spot(c0, y).p), long = sub(spot(c, y + e).p, spot(c, y - e).p), n = normalize(cross(wide, long));
    if (bow) p = mad(mad(p, up, (bow[0] * x * x * Math.hypot(...long)) / (2 * e)), wide, (bow[1] * x * x) / (c1 - c0));
    return b.vert(p, dot(n, up) < 0 ? scale(n, -1) : n, uv, t, bobAt(t), x, goal);
  };
  // Outline of one blade: cut, flank, tip, flank, cut. A short tip still reaches past its cuts.
  const outline = (c0, x0, c1, x1, reach, i0, i1) => {
    const c = lerp(c0, c1, 0.68), i = (i0 + i1) / 2, tip = Math.max(reach, x0 + 0.12, x1 + 0.12);
    return [
      point(c0, x0, i0),
      point(lerp(c0, c, 0.4), lerp(x0, tip, 0.6), lerp(i0, i, 0.4)),
      point(c, tip, i),
      point(lerp(c1, c, 0.4), lerp(x1, tip, 0.6), lerp(i1, i, 0.4)),
      point(c1, x1, i1),
    ];
  };
  // Where point k of part j goes when `n` parts close up along the back edge of `line`; only the last keeps its front edge.
  const onto = (line, n, j) => (k) => {
    const s = (4 * j + k) / (4 * n - 2);
    if (j === n - 1 && k > 2) return line[k];
    return s < 0.5 ? mix(line[0], line[1], s * 2) : mix(line[1], line[2], s * 2 - 1);
  };
  const column = (cut, rib, goal) => {
    const inner = far ? [0] : [0, 0.5];
    return [...inner.map((f) => put(point(cut.c, cut.x * f, cut.uv[0]), goal && mix(rib, goal, f))), put(cut, goal)];
  };
  let first = 0, cut = lerp(0.25, 0.4, r()), prev = column(point(0, cut, 0)), free = cut;
  const blade = (line, rib = null, goal = () => null, bow = null) => {
    const row = column(line[4], rib, goal(4)), tip = put(line[2], goal(2), bow);
    for (let k = 1; k < row.length; k++) b.quad(prev[k - 1], row[k - 1], prev[k], row[k]);
    const a = prev[prev.length - 1], z = row[row.length - 1];
    if (far) b.tri(a, z, tip);
    else {
      const back = put(line[1], goal(1), bow), front = put(line[3], goal(3), bow);
      b.quad(a, z, back, front);
      b.tri(back, front, tip);
    }
    prev = row;
  };
  for (let g = 0; g < groups; g++) {
    const m = r() < 0.5 ? 2 : 3, next = g === groups - 1 ? 0.25 : lerp(0.18, 0.4, r());
    // Toward the end of a frond blades are narrow: there they stay joined, or they would end in needles.
    const narrow = g > groups - 3, joint = r() < 0.5 ? 1 : 2, joined = lerp(0.58, 0.8, r()), parted = narrow ? 0.6 : lerp(0.28, 0.5, r());
    const cuts = [cut, joint === 1 ? joined : parted, joint === 2 ? joined : parted].slice(0, m).concat(next);
    // A tight tuft leans to one side and leaves the other open; the last blade keeps to the tip of the rib.
    const tight = tuft() < 0.4;
    heart = g + (g === groups - 1 ? 1 : tight ? Math.round(tuft()) : lerp(0.3, 0.7, tuft()));
    hold = tight ? lerp(0.6, 0.85, tuft()) : lerp(0.05, 0.25, tuft());
    const tips = [length(tuft, 0.88, 1), length(tuft, 0.92, 1.04), length(tuft, 0.94, 1.06)];
    const whole = outline(g, cut, g + 1, next, lerp(0.88, 1.06, r()), first, first + m);
    if (lod > 1) blade(whole);
    else
      for (let j = 0; j < m; j++) {
        const c = g + j / m, i = first + j, line = outline(c, cuts[j], c + 1 / m, cuts[j + 1], tips[j], i, i + 1);
        if (lod) {
          blade(line, mix(point(g, 0, first), point(g + 1, 0, first + m), (j + 1) / m), onto(whole, m, j));
          continue;
        }
        const ribs = [point(c, 0, i), point(c + 1 / m, 0, i + 1)], loose = narrow ? 2 : Math.floor(own() * 3);
        for (let k = 0; k < 3; k++) {
          // Two leaflets and one, one and two, or all three together.
          const cut = k === 2 ? cuts[j + 1] * lerp(0.5, 0.8, own()) : k === loose ? lerp(0.1, 0.3, own()) : narrow ? 0.78 : lerp(0.45, 0.72, own());
          const tip = tips[j] * length(own, 0.9, 1.06);
          const leaflet = outline(c + k / (3 * m), free, c + (k + 1) / (3 * m), cut, tip, i + k / 3, i + (k + 1) / 3);
          blade(leaflet, mix(ribs[0], ribs[1], (k + 1) / 3), onto(line, 3, k), [-0.16 * own(), 0.35 * (own() - 0.5)]);
          free = cut;
        }
      }
    first += m;
    cut = next;
  }
}

const BLADES = 7;

/** Feather leaf: a midrib with a folded half on either side. */
function frond(b, r, o, lod) {
  const at = ribCurve(o), t0 = o.bare;
  const knots = Array.from({ length: BLADES + 1 }, (_, g) => lerp(t0, 1, (g + (g % BLADES ? (r() - 0.5) * 0.35 : 0)) / BLADES));
  const along = (c) => {
    const g = clamp(Math.floor(c), 0, BLADES - 1);
    return lerp(knots[g], knots[g + 1], c - g);
  };
  const chord = (t) => {
    const g = knots.findIndex((k, i) => i && t <= k + 1e-6);
    return t <= t0 ? at(t).p : mix3(at(knots[g - 1]).p, at(knots[g]).p, (t - knots[g - 1]) / (knots[g] - knots[g - 1]));
  };
  b.leaf = [at(0.5).p, at(1).p];
  b.kind = KIND.rib;
  b.stroke = r();
  // From afar the rib is only painted on the leaf, its bare foot stays.
  const ts = [0, t0 * 0.5, ...(lod < 2 ? evenly(0, BLADES, BLADES * 2).map(along) : lod === 2 ? knots : knots.slice(0, 2))];
  stalk(b, at, o.thick, lod === 3 ? o.thick * 0.6 : o.thick * 0.12, ts, bobPalm, { chord: lod === 1 ? chord : null, sides: lod ? 3 : 6, flat: 0.8 });
  b.kind = KIND.frond;
  // Weight folds the halves of a level frond down on both sides of its rib, so its upper edge is one clean arc;
  // steep fronds stay open. Young leaves are stiff.
  const lift = lerp(0.3, 0, o.age), weight = lerp(0.45, 0.95, smoothstep(0, 0.35, o.age));
  for (const sgn of [-1, 1]) {
    // Neighbouring vertices ask for the same places on the rib again and again.
    const places = new Map();
    const place = (c) => {
      const t = along(c), k = (t - t0) / (1 - t0), { p, dir, side, up } = at(t), a = rad(lerp(66, 20, k ** 0.9));
      const full = o.leaf * (0.5 + 0.5 * smoothstep(-0.05, 0.3, k)) * (1 - 0.6 * smoothstep(0.35, 1, k));
      const out = add(add(scale(dir, Math.cos(a)), scale(side, sgn * Math.sin(a))), scale(up, lift * (1 - 0.6 * k)));
      const found = { t, p, up, out, full };
      places.set(c, found);
      return found;
    };
    comb(b, r, lod, sgn, BLADES, (c, x, level) => {
      const { t, p, up, out, full } = places.get(c) || place(c), len = (level > 2 ? 0.75 : 1) * full, q = mad(p, out, len * x);
      return { p: [q[0], q[1] - weight * len * x * (0.5 + 0.5 * x), q[2]], up, t };
    }, bobPalm);
  }
}

/** Trunk centre line from the lean profile (degrees from vertical at foot and top), scaled to end at `height`. */
function trunkCurve({ height, foot, top, ease = 1, wave = 0 }) {
  const n = 40, pts = [[0, 0, 0]];
  for (let i = 0; i < n; i++) {
    const s = (i + 0.5) / n, a = rad(lerp(foot, top, s ** ease) + wave * Math.sin(s * TAU));
    pts.push(mad(pts[i], [Math.sin(a), Math.cos(a), 0], 1));
  }
  const k = height / pts[n][1];
  return (s) => {
    const x = clamp(s) * n, i = Math.min(n - 1, x | 0), step = sub(pts[i + 1], pts[i]);
    return { p: scale(mad(pts[i], step, x - i), k), dir: step };
  };
}

function trunk(b, r, o, lod) {
  const at = trunkCurve(o), sides = [20, 12, 8, 6][lod], rows = [36, 26, 13, 8][lod];
  b.kind = o.scaly ? KIND.scaly : KIND.trunk;
  b.id = 0.5;
  b.stroke = 0;
  b.azimuth = 0;
  b.leaf = [at(0.5).p, at(1).p];
  const turn = r() * TAU, own = rng(o.seed * 7 + 3);
  // A ragged skirt of short roots all round, a strong one here and there.
  const roots = o.scaly ? [] : Array.from({ length: ROOTS }, (_, i) => ({ az: turn + ((i + 0.8 * (own() - 0.5)) / ROOTS) * TAU, size: i % 5 ? lerp(0.12, 0.6, own()) : lerp(0.65, 1, own()) }));
  let prev = null;
  // The first row sits deep below ground so slopes never show a gap.
  for (let i = -1; i <= rows; i++) {
    const s = Math.max(0, i / rows) ** 1.4, { p, dir } = at(s), row = [];
    // Leaning trunks still meet the ground with a level ring, which bends into the trunk like a root ball.
    const upright = smoothstep(0.16, 0, s), side = normalize([lerp(dir[1], 1, upright), -dir[0] * (1 - upright), 0]);
    const crown = o.scaly ? 0 : 0.4 * smoothstep(0.93, 0.985, s);
    const belly = o.scaly ? Math.sin(Math.min(1, s * 1.15 + 0.12) * Math.PI) * 0.55 : 0;
    const radius = o.radius * (1 - 0.36 * s + crown + belly + o.flare * (0.55 * Math.exp(-s * 12) + (o.scaly ? 0 : 0.35 * Math.exp(-s * 45))));
    const q = i < 0 ? [p[0], -0.13, 0] : p;
    for (let k = 0; k <= sides; k++) {
      const a = (k / sides) * TAU, n = add(scale(side, Math.cos(a)), [0, 0, Math.sin(a)]);
      // The trunk swells where a strong root leaves it.
      const root = radius * (1 + Math.exp(-s * 34) * roots.reduce((sum, { az, size }) => sum + 0.6 * Math.max(0, size - 0.55) * Math.max(0, Math.cos(a - az)) ** 5, 0));
      row.push(b.vert(mad(q, n, root), n, [s * o.rings, k / sides], s, 0, root));
    }
    if (prev) for (let k = 0; k < sides; k++) b.quad(prev[k], prev[k + 1], row[k], row[k + 1]);
    prev = row;
  }
  if (lod < 3 && roots.length) {
    const r0 = o.radius * (1 + 0.5 * o.flare);
    b.stroke = PART.root;
    b.sink = lod === 2 ? [0, 0, 0] : null;
    roots.forEach(({ az, size }, i) => {
      const high = r0 * lerp(0.28, 0.6, own()), sweep = 1.8 * (own() - 0.5);
      if (lod === 2 && i % 2) return;
      // They arch out of the trunk and dive into the ground.
      const root = ribCurve({ base: [Math.cos(az) * r0 * 0.95, high, Math.sin(az) * r0 * 0.95], az, elev: -14, bend: 40, len: r0 * lerp(0.7, 2.2, size), sweep });
      stalk(b, root, r0 * lerp(0.08, 0.26, size), r0 * 0.02, evenly(0, 1, [6, 3, 2][lod]), still, { sides: [6, 4, 3][lod], along: still });
    });
    if (lod < 2) heap(b, r0, own, lod);
    b.sink = null;
    b.stroke = 0;
  }
  return at;
}

/** Low ring of loose ground against the foot, higher in some places than in others; its outer edge dips below the ground. */
function heap(b, r0, own, lod) {
  const n = [24, 12][lod], lobes = [own() * TAU, own() * TAU, own() * TAU];
  b.stroke = PART.heap;
  b.sink = lod ? [0, 0, 0] : null;
  const rows = [[1, 0.44], [1.5, 0.23], [2.5, -0.06]].map(([reach, high], j) =>
    Array.from({ length: n + 1 }, (_, k) => {
      const a = (k / n) * TAU, swell = 1 + 0.2 * Math.sin(2 * a + lobes[0]) + 0.24 * Math.sin(5 * a + lobes[1]) + 0.16 * Math.sin((lod ? 3 : 9) * a + lobes[2]);
      const d = r0 * (j ? reach * lerp(0.85, 1.05, swell / 1.6) : reach);
      return b.vert([Math.cos(a) * d, r0 * (j < 2 ? high * swell : high), Math.sin(a) * d], normalize([Math.cos(a) * 0.5, 1, Math.sin(a) * 0.5]), [j, k / n]);
    }),
  );
  for (let j = 0; j < 2; j++) for (let k = 0; k < n; k++) b.quad(rows[j][k], rows[j][k + 1], rows[j + 1][k], rows[j + 1][k + 1]);
}

/** Coconut in its husk, with three soft edges from the stalk down to the point. */
function nut(b, c, size, lod) {
  const [nx, ny] = [[18, 11], [9, 5], [6, 4], [6, 4]][lod];
  b.kind = KIND.nut;
  let prev = null;
  for (let j = 0; j <= ny; j++) {
    const e = (j / ny - 0.5) * Math.PI, row = [];
    for (let i = 0; i <= nx; i++) {
      const a = (i / nx) * TAU, edge = 0.08 * Math.cos(3 * a), slope = 0.32 * Math.sin(3 * a), out = Math.cos(e);
      const n = normalize([out * (Math.cos(a) - slope * Math.sin(a)), Math.sin(e), out * (Math.sin(a) + slope * Math.cos(a))]);
      const wide = size * out * (1 + edge);
      row.push(b.vert([c[0] + Math.cos(a) * wide, c[1] + Math.sin(e) * size * 1.22, c[2] + Math.sin(a) * wide], n, [i / nx, j / ny]));
    }
    if (prev) for (let i = 0; i < nx; i++) b.quad(prev[i], prev[i + 1], row[i], row[i + 1]);
    prev = row;
  }
}

/** What only a close look finds between the fronds: feet of shed ones, woven fibre mats and flower stalks. */
function heart(b, o, at, turn) {
  const r = rng(o.seed * 53), R = o.radius, head = at(1).p;
  const on = (az, y, out) => [head[0] + Math.cos(az) * out * R, head[1] + y * R, head[2] + Math.sin(az) * out * R];
  b.sink = head;
  b.kind = KIND.boot;
  for (let i = 0; i < 11; i++) {
    const az = turn + i * 2.4 + (r() - 0.5) * 0.5, y = -0.1 - i * 0.24, base = add(at(1 + (y * R) / o.height).p, scale([Math.cos(az), 0, Math.sin(az)], 0.72 * R));
    b.id = r();
    b.stroke = r();
    stalk(b, ribCurve({ base, az, elev: 74 - 14 * r(), bend: 34, len: R * lerp(1.2, 2.1, r()) }), R * 0.62, R * 0.3, evenly(0, 1, 4), still, { sides: 6, flat: 0.34 });
  }
  b.kind = KIND.mat;
  for (let i = 0; i < 7; i++) {
    const az = turn + i * 0.9 + (r() - 0.5) * 0.4;
    b.id = r();
    b.stroke = r();
    stalk(b, ribCurve({ base: on(az, -0.5, 0.62), az, elev: 84 - 10 * r(), bend: 20, len: R * lerp(1.7, 2.8, r()) }), R * 0.95, R * 0.4, evenly(0, 1, 5), still, { sides: 6, flat: 0.12 });
  }
  for (let i = 0; i < 3; i++) {
    const az = turn + (i + 0.35) * 2.1, main = ribCurve({ base: on(az, 0.2, 0.6), az, elev: 34 - 20 * r(), bend: 96, len: R * lerp(4.6, 6, r()) });
    b.id = r();
    b.kind = KIND.rib;
    stalk(b, main, R * 0.13, R * 0.05, evenly(0, 1, 9), still, { sides: 6 });
    b.kind = KIND.bloom;
    for (let k = 0; k < 12; k++) {
      const t = lerp(0.36, 0.98, k / 11), twig = { base: main(t).p, az: az + (k % 2 ? 1 : -1) * lerp(0.9, 0.35, t), elev: lerp(10, -40, t), bend: 45, len: R * lerp(2.6, 1.2, t) * (0.8 + 0.4 * r()) };
      stalk(b, ribCurve(twig, 6), R * 0.055, R * 0.022, evenly(0, 1, 4), still);
    }
  }
  b.sink = null;
}

/** Fronds spread evenly around the head; `extra` ones hang in the gaps and are drawn only close up. */
function palm(o) {
  return (b, lod) => {
    const r = rng(o.seed), at = trunk(b, r, o, lod), { p: head, dir } = at(1);
    const lean = Math.atan2(dir[0], dir[1]), turn = r() * TAU, spread = o.fronds.length;
    const all = [...o.fronds.map((f, i) => [i, ...f]), ...(lod > 1 ? [] : o.extra)];
    all.forEach(([slot, elev, bend, len, age], i) => {
      const q = rng(o.seed * 131 + i * 17), az = turn + ((slot + (q() - 0.5) * 0.36) / spread) * TAU;
      const f = {
        az,
        // The crown tips with the trunk, but fronds turn back up toward the light.
        elev: elev + (q() - 0.5) * 12 - 0.45 * lean * (180 / Math.PI) * Math.cos(az),
        bend: bend * (0.88 + q() * 0.26),
        len: o.reach * len * (0.92 + q() * 0.16),
        sweep: (q() - 0.5) * 0.45,
        roll: (q() - 0.5) * 0.5,
        age,
        thick: o.reach * 0.02,
        bare: o.scaly ? 0.24 : 0.13,
        leaf: o.reach * (0.29 + 0.05 * age) * (0.94 + q() * 0.14),
      };
      f.base = add(head, [Math.cos(az) * o.radius * 0.4, (0.1 + elev / 110) * o.radius, Math.sin(az) * o.radius * 0.4]);
      b.id = q();
      b.age = age;
      b.azimuth = az;
      b.sink = i < spread || !lod ? null : f.base;
      frond(b, q, f, lod);
    });
    b.sink = null;
    b.age = 0;
    b.azimuth = 0;
    b.leaf = [head, head];
    const a0 = r() * TAU;
    // From afar three nuts are enough for a dark heart.
    for (let i = 0; i < (lod === 3 ? Math.min(3, o.nuts) : o.nuts); i++) {
      const a = a0 + i * (lod === 3 ? 2.1 : 1.05) + r() * 0.3, low = i % 3 === 2 ? 1 : 0, d = o.radius * (low ? 1.0 : 1.5);
      b.id = r();
      b.stroke = r();
      nut(b, add(head, [Math.cos(a) * d, -o.radius * (1.1 + low * 1.5 + r() * 0.4), Math.sin(a) * d]), o.radius * (0.78 + r() * 0.16), lod);
    }
    if (!lod && !o.scaly) heart(b, o, at, turn);
    return head;
  };
}

/** Undivided leaf on a stalk: two half blades with side veins, torn open at `splits`, `broader` in a rosette. */
function paddle(b, r, o, lod) {
  const at = ribCurve(o), bob = (t) => t ** 1.6;
  b.leaf = [at(0.6).p, at(1).p];
  b.kind = KIND.rib;
  b.stroke = r();
  // From afar only the bare foot of the rib stays.
  stalk(b, at, o.thick, o.thick * (lod === 3 ? 0.7 : 0.2), lod === 3 ? [0, o.stem] : evenly(0, 0.96, [12, 7, 4][lod]), bob, { sides: lod ? 3 : 7 });
  b.kind = KIND.blade;
  // The closest level rounds the outline between the same cuts.
  const cuts = lod === 3 ? 5 : Math.max(4, Math.round(o.veins / Math.max(1, lod))), rows = [[0, 0.25, 0.5, 0.75, 1], [0, 0.5, 1], [0, 0.5, 1], [0, 1]][lod], steps = lod ? 1 : 3;
  for (const sgn of [-1, 1]) {
    let prev = null, sag = 0;
    const column = (k, shift) => {
      const w = o.width * o.shape(k), t = lerp(o.stem, 1, k), { side, up } = at(t);
      const point = (t, w, x) => {
        const { p, dir, side, up } = at(t), out = add(scale(side, sgn * x * w), scale(dir, x * w * (o.sweepVein + shift)));
        return add(add(p, out), scale(up, (o.fold * x - (o.sag + sag) * x * x) * w));
      };
      return rows.map((x) => {
        const n = normalize(add(up, scale(side, -sgn * (o.fold - 2 * (o.sag + sag) * x)))), uv = [k * o.veins, sgn * x];
        // Blades of a rosette are a little longer and start close to the ground: thin stalks would break into dots.
        const goal = lod === 3 ? { p: scale(point(lerp(o.stem * 0.2, 1, k), w * o.broader, x), 1.18), uv } : null;
        return b.vert(point(t, w, x), n, uv, t, bob(t), x * 0.7, goal);
      });
    };
    b.stroke = r();
    for (let i = 0; i <= cuts * steps; i++) {
      const j = i / steps, k = j / cuts, torn = i % steps === 0 && j > 1 && j < cuts - 1 && r() < o.splits;
      const row = column(k, torn ? -0.16 : 0);
      if (prev) for (let x = 0; x < rows.length - 1; x++) b.quad(prev[x], prev[x + 1], row[x], row[x + 1]);
      prev = row;
      if (torn) {
        sag = (r() - 0.35) * 0.35;
        b.stroke = r();
        prev = column(k, 0.16);
      }
    }
  }
}

const bananaShape = (k) => Math.sqrt(Math.max(0, 1 - (2 * k ** 0.86 - 1) ** 4)) * (1 - 0.12 * k);
const lanceShape = (k) => 1.75 * k ** 0.6 * (1 - k) ** 0.85;

function leafyPlant(o) {
  return (b, lod) => {
    const r = rng(o.seed), turn = r() * TAU;
    for (let i = 0; i < o.count; i++) {
      // The far level keeps every second leaf, the rosette a selection of its own.
      const kept = i % 2 === 0, merged = i % o.every === 0;
      if (lod === 3 && !kept && !merged) continue;
      const q = rng(o.seed * 211 + i * 29), h = (i + 0.5) / o.count, az = turn + i * 2.4 + (q() - 0.5) * 0.5;
      b.id = q();
      b.age = clamp(h * 0.8 + (q() - 0.5) * 0.3);
      b.azimuth = az;
      const root = o.spread * Math.sqrt(q()), base = [Math.cos(az) * root, -0.03, Math.sin(az) * root];
      b.sink = (lod === 2 && !kept) || (lod === 3 && !merged) ? base : null;
      b.rise = lod === 3 && !kept ? base : null;
      paddle(b, q, {
        base,
        az,
        elev: lerp(o.elev[0], o.elev[1], h) + (q() - 0.5) * 10,
        bend: lerp(o.bend[0], o.bend[1], h) * (0.85 + q() * 0.3),
        len: lerp(o.len[0], o.len[1], h) * (0.9 + q() * 0.2),
        roll: (q() - 0.5) * 0.9,
        sweep: (q() - 0.5) * 0.6,
        thick: o.thick,
        stem: lerp(o.stem[0], o.stem[1], h),
        width: o.width * lerp(1, 0.72, h) * (0.9 + q() * 0.2),
        veins: o.veins,
        splits: o.splits,
        fold: 0.34,
        sag: 0.42,
        sweepVein: o.sweepVein,
        shape: o.shape,
        broader: o.broader,
      }, lod);
    }
    return [0, 0.3, 0];
  };
}

/** Small fan palm: round pleated leaves of joined blades on thin stalks. */
function fanPalm(o) {
  return (b, lod) => {
    const r = rng(o.seed), at = trunk(b, r, o, lod), head = at(1).p, turn = r() * TAU;
    for (let i = 0; i < o.count; i++) {
      const q = rng(o.seed * 97 + i * 13), h = (i + 0.5) / o.count, az = turn + i * 2.4;
      const rib = ribCurve({ base: head, az, elev: lerp(80, -4, h) + (q() - 0.5) * 12, bend: lerp(20, 45, h), len: lerp(0.42, 0.34, h) });
      const { p, dir, side, up } = rib(1), size = lerp(0.34, 0.28, h);
      b.id = q();
      b.age = h * 0.6;
      b.azimuth = az;
      b.kind = KIND.rib;
      b.stroke = q();
      b.leaf = [p, mad(p, dir, size)];
      b.sink = lod === 3 && i % 2 ? head : null;
      stalk(b, rib, 0.011, 0.007, evenly(0, 1, [9, 6, 3, 2][lod]), (t) => 0.6 * t * t, { sides: lod ? 3 : 6 });
      b.kind = KIND.frond;
      const face = normalize(add(scale(up, 0.8), scale(dir, 0.45))), ahead = normalize(cross(face, side));
      comb(b, q, lod, 1, 9, (c, x, level) => {
        const a = (c / 9 - 0.5) * 4.6, len = size * (0.78 + 0.22 * Math.cos(a)) * (level === ROSETTE ? 1.5 * Math.sqrt(x) : x);
        const d = add(add(scale(ahead, Math.cos(a)), scale(side, Math.sin(a))), scale(face, 0.16));
        const tip = mad(p, d, len);
        return { p: [tip[0], tip[1] - (0.25 + 0.4 * h) * len * x, tip[2]], up: face, t: 0.75 };
      }, () => 0.8);
    }
    return head;
  };
}

// Fronds in order around the head: starting elevation, bend (degrees), length, age.
const CROWN = [
  [64, 50, 0.92, 0.05],
  [30, 78, 1, 0.45],
  [2, 70, 0.84, 0.7],
  [42, 78, 1.02, 0.3],
  [12, 78, 1, 0.6],
  [56, 54, 0.96, 0.12],
  [22, 82, 1, 0.5],
  [-18, 58, 0.74, 1],
  [40, 80, 1.02, 0.35],
];
// Close up only: slot around the head (halves lie in the gaps), then the same columns.
const UNDER = [
  [0.5, -14, 60, 0.68, 0.8],
  [3.5, -26, 50, 0.62, 0.85],
];
const FULL = { fronds: CROWN, extra: UNDER };
const palms = [
  // straight
  { seed: 11, height: 0.7, foot: 2, top: -4, wave: 5, radius: 0.026, flare: 0.75, rings: 26, reach: 0.4, nuts: 6, ...FULL },
  // gentle lean
  { seed: 23, height: 0.7, foot: 6, top: 26, wave: -6, radius: 0.026, flare: 0.8, rings: 27, reach: 0.4, nuts: 5, ...FULL },
  // strong curves reaching for the sea
  { seed: 37, height: 0.66, foot: 62, top: 22, ease: 0.7, radius: 0.028, flare: 0.7, rings: 32, reach: 0.42, nuts: 6, ...FULL },
  { seed: 41, height: 0.68, foot: 48, top: 8, ease: 0.8, wave: 4, radius: 0.026, flare: 0.8, rings: 30, reach: 0.4, nuts: 5, ...FULL },
  // slim and tall
  { seed: 53, height: 0.78, foot: 10, top: 6, wave: 9, radius: 0.019, flare: 0.8, rings: 32, reach: 0.31, nuts: 4, ...FULL },
  // short and stout
  { seed: 67, height: 0.56, foot: 14, top: 10, wave: 5, radius: 0.036, flare: 0.7, rings: 18, reach: 0.52, nuts: 6, ...FULL },
  // young, still without a trunk
  { seed: 79, height: 0.2, foot: 0, top: 2, radius: 0.05, flare: 0.1, rings: 7, reach: 0.66, nuts: 0, scaly: true, fronds: [[74, 40, 1.05, 0.05], [34, 66, 0.95, 0.4], [58, 60, 1, 0.2], [26, 66, 0.92, 0.5], [70, 46, 1, 0.1], [30, 62, 0.95, 0.45], [54, 62, 1, 0.25], [22, 64, 0.9, 0.55]], extra: [] },
];
const banana = { count: 10, spread: 0.035, elev: [86, 56], bend: [16, 105], len: [1, 0.56], stem: [0.42, 0.46], thick: 0.022, width: 0.155, veins: 22, splits: 0.24, sweepVein: 0.22, shape: bananaShape, every: 1, broader: 1.5 };
const broad = { count: 38, spread: 0.1, elev: [86, 42], bend: [36, 150], len: [1, 0.6], stem: [0.46, 0.4], thick: 0.009, width: 0.125, veins: 9, splits: 0, sweepVein: 0.35, shape: lanceShape, every: 3, broader: 2 };
const PALMS = palms.map(palm);
const YOUNG = palms.length - 1, STOUT = YOUNG - 1;
const LEANING = [1, 3, 2, 1]; // variants for items that name a lean direction
const FAN = 2; // the plant with a trunk
const SEAWARD = 6; // how far around itself a palm looks for the way down to the sea (m)
const PLANTS = [
  leafyPlant({ ...banana, seed: 5 }),
  leafyPlant({ ...broad, seed: 9 }),
  fanPalm({ seed: 15, height: 0.26, foot: 2, top: 6, radius: 0.042, flare: 0.1, rings: 7, scaly: true, count: 13 }),
  leafyPlant({ ...banana, seed: 19, count: 7, width: 0.135, splits: 0.32 }),
  leafyPlant({ ...broad, seed: 27, count: 28, width: 0.15 }),
];

const MOTION = /* glsl */ `
#include <world>
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aPart; // kind, part hash, stroke hash, age
layout(location = 4) in vec4 aFlex; // position along the frond, bob weight, flutter weight (trunks: radius), azimuth
layout(location = 5) in vec3 aGoal; // from here to the same point in the next level of detail
layout(location = 8) in vec4 iPlace; // foot, height
layout(location = 9) in vec4 iLook;  // yaw, seed, hue, value
uniform vec3 uHead;    // where trunk and crown meet
uniform float uSupple; // how strongly leaves follow the wind
uniform vec2 uFold;    // height on screen (share of the picture) where this level has become the next one, and where it is whole
float onScreen() { return iPlace.w / (2. * uCamFwd.w * distance(uCamPos.xyz, iPlace.xyz + vec3(0., .5 * iPlace.w, 0.))); }
float folded() { return 1. - smoothstep(uFold.x, uFold.y, onScreen()); }
vec3 turn(vec3 v) { float c = cos(iLook.x), s = sin(iLook.x); return vec3(c * v.x - s * v.z, v.y, s * v.x + c * v.z); }
// \`shape\`: the vertex at rest.
vec3 swayed(vec3 shape) {
  // Gusts travel over the island along the wind.
  float gust = uWind.w - dot(iPlace.xz, uWind.xy) * .11, phase = iLook.y * TAU, own = aPart.y * TAU;
  vec3 p = shape;
  if (aFlex.y > 0.) {
    vec3 q = p - uHead;
    float a = uWind.z * uSupple * aFlex.y * (.055 * sin(gust * 1.7 + own + phase) + .03 * sin(gust * 3.1 + own * 2.3));
    vec3 axis = vec3(-sin(aFlex.w), 0., cos(aFlex.w));
    p += cross(axis, q) * a - q * a * a * .5;
  }
  // Seen from afar trunks are drawn thicker than they are.
  if (aPart.x == 0.) p += aNormal * aFlex.z * .3 * uPaint.w;
  else p += aNormal * aFlex.z * uWind.z * .0045 * sin(gust * 7.3 + aPart.z * 23. + aFlex.x * 6. + phase);
  p = turn(p);
  float h = aPart.x == 0. ? min(aPos.y, uHead.y) : uHead.y;
  float push = .022 + .02 * sin(gust * 1.05 + phase) + .007 * sin(gust * 2.3 + phase * 1.7);
  p.xz += uWind.xy * uWind.z * (h * h * push + uSupple * aFlex.y * (.022 + .02 * sin(gust * 1.4 + own * .5 + phase)));
  vec3 world = iPlace.xyz + p * iPlace.w;
  // The foot of a trunk and all around it follow the slope.
  float low = aPart.x != 0. ? 0. : aPart.z > .5 ? 1. : smoothstep(.1, .02, p.y);
  if (low > 0.) world.y += low * (heightAt(world.xz) - iPlace.y);
  return world;
}`;

const SHADOW_VS = /* glsl */ `
${MOTION}
void main() { gl_Position = vec4((uShadowMat * vec4(swayed(aPos + aGoal * folded()), 1.)).xyz * 2. - 1., 1.); }`;
const SHADOW_FS = 'void main() {}';

const VS = /* glsl */ `
${MOTION}
#include <shadow>
#include <meadow>
layout(location = 6) in vec2 aGoalUv;
layout(location = 7) in vec3 aMiddle; // middle and tip of the leaf this vertex belongs to
layout(location = 12) in vec3 aEnd;
uniform vec3 uHold; // where leaves fold to
uniform float uPlant; // 1 for plants, 0 for palms
out vec3 vPos;
out vec2 vPaint;
out vec3 vGeo;   // surface normal
out vec3 vRound; // normal of the crown as one soft mass
out vec4 vUv;    // uv, position along the frond, leaf sunlight
out float vRise; // height above the ground (m)
out vec4 vGround; // colour of the ground a heap is made of, how much of it is turf
flat out vec4 vPart;
flat out vec4 vLook;
flat out float vSize;
flat out vec2 vPlain; // how far a small plant is painted in two values: under its strokes, and instead of them

vec3 placed(vec3 p) { return iPlace.xyz + turn(p) * iPlace.w; }
float apart(vec3 p, vec3 a, vec3 b) {
  vec3 d = b - a;
  return distance(p, a + d * sat(dot(p - a, d) / max(dot(d, d), 1e-6)));
}
// Only fronds within reach of the eye fold out of the center of the picture.
const float clearanceMetres = .45;
float clearOf(vec3 p) {
  vec3 q = p - uCamPos.xyz;
  float z = dot(q, uCamFwd.xyz), off = length(q - uCamFwd.xyz * z) / (max(z, .1) * uCamFwd.w), reach = clearanceMetres;
  return 1. - smoothstep(reach, .7 * reach, z) * smoothstep(.95, .55, off);
}
// An orbiting eye never runs into a leaf or a trunk: leaves fold back to where they grow, a trunk narrows to nothing.
vec3 yielding(vec3 p) {
  float reach = clearanceMetres;
  vec3 b = placed(aMiddle), c = placed(aEnd);
  if (aPart.x == 0.) {
    float gone = smoothstep(.65 * reach, .4 * reach, min(apart(uCamPos.xyz, iPlace.xyz, b), apart(uCamPos.xyz, b, c)));
    // Roots sink into the ground.
    return aPart.z > .5 ? p - vec3(0., .2 * gone, 0.) : p - aNormal * aFlex.z * gone;
  }
  vec3 a = placed(uHold);
  float open = smoothstep(.55 * reach, reach, min(apart(uCamPos.xyz, a, b), apart(uCamPos.xyz, b, c)));
  return mix(uHold, p, open * min(clearOf(b), min(clearOf(c), clearOf(.5 * (a + b)))));
}

void main() {
  float next = folded(), size = onScreen();
  vec3 shape = aPos + aGoal * next;
  vPos = swayed(yielding(shape));
  vec3 rest = placed(shape);
  vPaint = vec2(rest.x + rest.z * .6, rest.y - rest.z * .3) + iLook.y * 5.;
  vRise = aPart.x == 0. ? vPos.y - heightAt(vPos.xz) : 1.;
  vGround = vec4(0.);
  if (aPart.x == 0. && aPart.z > 1.5) {
    float bend;
    vec3 lie = meadowForm(vPos.xz, bend);
    float turf = smoothstep(.42, .58, surfAt(vPos.xz).b);
    vGround = vec4(mix(vec3(.965, .850, .670), meadowPaint(vPos.xz, lie, bend, .03).rgb, turf), turf);
  }
  vSize = iPlace.w;
  vPlain = uPlant * vec2(smoothstep(.5, .14, size), smoothstep(${FOLD[3][1]}, ${FOLD[3][0]}, size));
  vGeo = turn(aNormal);
  vRound = turn(normalize(shape - uHead + vec3(0., .05, 0.)));
  // Leaves read the shadow map a little toward the sun: masses shade each other, single leaflets do not speckle.
  vUv = vec4(aUv + aGoalUv * next, aFlex.x, 1.);
  if (aPart.x != 0.) {
    vec3 s = (uShadowMat * vec4(vPos + uSun.xyz * iPlace.w * .05, 1.)).xyz;
    vec2 off = 2.5 / vec2(textureSize(uShadowTex, 0));
    if (all(lessThan(abs(s - .5), vec3(.495)))) vUv.w = .5 * (shadowTap(s + vec3(off, 0.)) + shadowTap(s - vec3(off, 0.)));
  }
  vPart = aPart;
  vLook = iLook;
  gl_Position = uViewProj * vec4(vPos, 1.);
}`;

const FS = /* glsl */ `
#include <paint>
#include <shadow>
#include <fractal>
#include <meadow>
#include <gbuffer>
in vec3 vPos;
in vec2 vPaint;
in vec3 vGeo;
in vec3 vRound;
in vec4 vUv;
in float vRise;
in vec4 vGround;
flat in vec4 vPart;
flat in vec4 vLook;
flat in float vSize;
flat in vec2 vPlain;

const vec3 PALE = vec3(.830, .820, .520), LIGHT = vec3(.715, .740, .365), MID = vec3(.490, .605, .285), SHADE = vec3(.290, .435, .255);
const vec3 COOL = vec3(.300, .455, .350), DEEP = vec3(.165, .295, .205), GLOW = vec3(.600, .710, .310);
const vec3 OCHRE = vec3(.790, .640, .330), UMBER = vec3(.620, .455, .230), INK = vec3(.200, .165, .130);

// Long brush strokes side by side, one or more to a lane: fibres, veins, threads. \`q\`: lanes across, strokes along;
// \`w\`: how much of each a pixel covers; lanes repeat after \`wrap\`. x: tone of the stroke around 0; y: thin splits 0..1;
// z: relief, positive on the left flank of a stroke. All fade out before they get narrower than two pixels.
vec3 strands(vec2 q, vec2 w, float wrap, float seed) {
  float seen = smoothstep(.45, .16, w.x) * smoothstep(.6, .2, w.y);
  if (seen <= 0.) return vec3(0);
  float lane = mod(floor(q.x), wrap), a = hash12(vec2(lane, seed));
  float y = q.y * (.6 + .8 * a) + a * 31., e = fract(y);
  vec3 k = hash32(vec2(lane + 7. * seed, floor(y)));
  float lens = sqrt(4. * e * (1. - e)), wide = (.16 + .34 * k.x) * lens, d = fract(q.x) - .5 - (k.y - .5) * .4;
  float body = smoothstep(wide + w.x * .6, wide - w.x * .6, abs(d));
  float slit = smoothstep(w.x * .9, w.x * .2, abs(d + .3 * wide) - min(.07 * lens * k.z, .5 * w.x)) * step(.62, k.y) * smoothstep(.0, .3, lens - .4);
  return vec3(body * (k.z - .5) * 2., slit, -body * clamp(d / max(wide, .02), -1., 1.)) * seen;
}

// Strands, finer strands on them and finer ones again.
vec3 fibres(vec2 q, vec2 w, float wrap, float seed) {
  vec3 sum = vec3(0);
  float k = 1.;
  for (int i = 0; i < 3; i++) {
    vec3 s = strands(vec2(q.x, q.y * sqrt(k)) * vec2(k, 1.), vec2(w.x * k, w.y * sqrt(k)), wrap * k, seed + float(i) * 13.);
    sum = vec3(sum.x + s.x * (1. - .22 * float(i)), max(sum.y, s.y * (1. - .25 * float(i))), sum.z + s.z * (1. - .22 * float(i)));
    k *= 4.;
  }
  return sum;
}

// Threads over and under each other in two slanting directions. x: tone around 0, y: dark gaps 0..1.
vec2 weave(vec2 q, float w, float seed) {
  vec2 d = vec2(q.x + q.y, q.x - q.y), n = floor(d), f = fract(d) - .5;
  bool over = mod(n.x + n.y, 2.) < 1.;
  // The upper thread runs along the other axis of the slanted grid.
  vec2 g = over ? f : f.yx, along = over ? d : d.yx;
  float seen = smoothstep(.5, .2, w), h = hash12(vec2(over ? n.x : n.y, seed + (over ? 0. : 57.)));
  float gap = smoothstep(.33 - w, .33 + w, abs(g.x)) * smoothstep(.33 - w, .33 + w, abs(g.y));
  vec3 fine = strands(vec2(along.x * 5., along.y * .6), vec2(w * 5., w), 997., seed);
  float tone = .5 * (h - .5) - .5 * smoothstep(.18, .5, abs(g.x)) + .22 * step(g.x, 0.) + .35 * fine.x + .15 * fine.z;
  return vec2(tone, gap) * seen;
}

// Uneven torn edge: 1 beyond \`end\`, with teeth as wide as the lanes of q and smaller ones on them.
bool torn(float t, float end, float q) { return t > end - .16 * hash11(floor(q)) - .07 * hash11(floor(q * 4.) + 9.); }

vec3 matting(vec2 q, float w, float seed, float v, float wob, out float gap) {
  vec2 cloth = weave(q, w, seed);
  gap = cloth.y;
  vec3 c = washes(vec3(.370, .255, .200), vec3(.620, .440, .275), vec3(.820, .650, .425), v + .42 * cloth.x, wob * .5);
  return mix(c, vec3(.215, .150, .140), gap * .85);
}

vec3 bark(float ring, float round, float v, float wob, vec2 w, float seed, vec4 dab) {
  float px = w.x, bare = ring;
  // Ring strokes of the brush tip: crowded in some places, missing in others, each on its own part of the trunk.
  ring += .8 * sin(ring * .55 + seed * 40.) + .35 * sin(ring * 1.7 + seed * 90.);
  // Scars of shed fronds: wavy steps of uneven height, a lit lip above, its shade below, finer steps in between.
  float near = smoothstep(.09, .025, px), crease = 0., busy = mix(.45, 1.1, smoothstep(-.12, .16, dab.y));
  // Always rising along the trunk, or a scar would curl back on itself.
  float rise = bare + .5 * sin(bare * .55 + seed * 40.) + .10 * sin(bare * 1.7 + seed * 90.)
    + .12 * sin(round * TAU + bare * .9 + seed * 30.) + .04 * sin(round * 3. * TAU + bare * 2.3) + .09 * dab.x;
  for (int i = 0; i < 2; i++) {
    float r = rise * (i == 0 ? 1. : 3.7) + float(i) * .4 * sin(round * 2. * TAU + bare), n = floor(r), f = r - n, wr = px * (i == 0 ? 1. : 3.7);
    vec3 k = hash32(vec2(n, floor(seed * 97.) + float(i) * 31.));
    float part = smoothstep(-.15, .35, sin((round + k.x) * TAU) + (i == 0 ? .8 : -.1) + 2. * dab.x) * smoothstep(.4, .15, wr) * near;
    float lip = smoothstep(.10, .10 - max(wr, .02), f) * smoothstep(0., max(wr, .015), f), under = smoothstep(.86 + .08 * k.y, 1., f);
    v += part * (i == 0 ? 1. : .6) * (.16 * lip - .14 * under + .10 * (k.z - .5));
    crease = max(crease, part * smoothstep(1.6, .5, min(f, 1. - f) / max(wr, 1e-4)) * (i == 0 ? .8 : .5));
  }
  // Fibres run from scar to scar.
  vec3 hair = fibres(vec2(round * 28. + .5 * sin(bare * 1.3 + round * 2. * TAU) + .5 * dab.y, bare * 1.6), vec2(w.y * 28., px * 1.6), 28., floor(rise) * 3. + floor(seed * 60.));
  v += busy * near * (.15 * hair.x + .07 * hair.z) + .16 * dab.y * near;
  vec3 c = washes(vec3(.520, .420, .415), vec3(.735, .630, .510), vec3(.870, .785, .630), v, wob * .5);
  // Weathered grey and rosy patches.
  c = mix(c, c * vec3(.93, .97, 1.05), smoothstep(.02, .10, dab.x) * near * .8);
  c = mix(c, c * vec3(1.05, .97, .88), smoothstep(-.02, -.10, dab.x) * near * .8);
  c = mix(c, c * vec3(.56, .47, .50), max(crease * .7, hair.y * .75 * busy * near));
  // Pale lichen, larger spots and their spawn.
  for (int i = 0; i < 2; i++) {
    float k = i == 0 ? 1. : 4.;
    vec2 q = vec2(round * 13., bare * 2.1) * k + float(i) * vec2(0., .37), n = floor(q);
    vec4 h = vec4(hash32(vec2(mod(n.x, 13. * k), n.y + float(i) * 77.)), hash12(n.yy + seed * 31.));
    float wl = max(w.y * 13., px * 2.1) * k, wide = (.07 + .17 * h.z * h.z) * step(1.12, fract(h.z * 7.7 + h.x) + .26 * sin(bare * .8 + seed * 50. + round * TAU));
    float r = length((fract(q) - .3 - .4 * h.xy) * vec2(1., .7 + .6 * h.w)) + (1.7 * dab.y + 1.3 * dab.x + .5 * dab.w) * wide + .10 * dab.y;
    float spot = smoothstep(wide + wl * .5, wide - wl * .5, r) * step(.01, wide) * smoothstep(.35, .12, wl);
    vec3 pale = mix(vec3(.800, .815, .690), vec3(.880, .850, .740), h.x) * mix(.70, 1., smoothstep(.36, .62, v));
    c = mix(c, mix(pale, pale * vec3(.88, .92, .86), smoothstep(.6, .5, r / max(wide, .01)) * step(.5, h.y)), spot * .85);
  }
  float ink = 0., pen = max(px * .8, .05);
  for (int k = 0; k < 2; k++) {
    float bow = ring * (k == 1 ? .6 : 1.) + float(k) * .37 + .16 * sin(round * TAU + float(k) * 2.1), n = floor(bow);
    vec4 h = vec4(hash32(vec2(n, float(k) * 17. + 5. + floor(seed * 50.))), hash11(n * 7.7 + float(k)));
    float span = mix(.08, .34, h.y * h.y), d = abs(fract(round - h.x) - .5) / span;
    float body = (1. - smoothstep(.3, 1., d)) * (.5 + h.z), y = abs(fract(bow) - .3 - .4 * h.w);
    ink = max(ink, smoothstep(pen * 1.7, pen * .5, y / max(body, .01)) * step(.05, body) * smoothstep(.25, .8, h.z));
  }
  // Close up the scars have a form of their own and the strokes sink back into it.
  return mix(c, vec3(.330, .235, .200), ink * mix(.62, .16, near) * (1. - smoothstep(.3, .7, px)));
}

// Greens from the deepest shade to sun on a leaf; \`cool\` turns the shade toward blue.
vec3 greens(float v, float cool) {
  vec3 c = mix(DEEP, mix(SHADE, COOL, cool), smoothstep(.13, .21, v));
  c = mix(c, MID, smoothstep(.34, .42, v));
  c = mix(c, LIGHT, smoothstep(.54, .63, v));
  return mix(c, PALE, smoothstep(.80, .92, v) * .8);
}

void main() {
  int kind = int(vPart.x + .5);
  vec3 eye = normalize(uCamPos.xyz - vPos), geo = normalize(vGeo), mass = normalize(vRound);
  // Leaves have an upper face: geo points out of it, even when its underside is what we see.
  bool under = dot(geo, eye) < 0.;
  float day = dot(geo, uSun.xyz);
  if (under) geo = -geo;
  float seed = vLook.y, id = fract(vPart.y * .83 + seed * 7.31), own = fract(vPart.y * 3.7 + seed);
  float wob = mix(dabsAt(vPaint, 2.6).r, dabsAt(vPaint, 8.6).r, uPaint.w) * 2. - 1.;
  float facing = dot(geo, uSun.xyz), ink = .5;
  // Round things turn away from the light across the picture too, as a painter models them.
  vec3 right = vec3(uView[0].x, uView[1].x, uView[2].x);
  float model = dot(geo, right) * clamp(dot(uSun.xyz, right) * 4., -1., 1.);
  vec3 c, n = mass;
  // Derivatives and mipmapped reads come before the branches.
  vec2 uvx = dFdx(vUv.xy), uvy = dFdy(vUv.xy), w = abs(uvx) + abs(uvy);
  vec3 posx = dFdx(vPos), posy = dFdy(vPos);
  // Sunward slope of the direction in which vUv.x grows: which flank of a folded leaflet or a vein is lit.
  vec3 across = (posx * uvy.y - posy * uvx.y) * sign(uvx.x * uvy.y - uvy.x * uvx.y);
  float flank = clamp(1.6 * dot(across, uSun.xyz) / max(length(across), 1e-6), -1., 1.);
  // The paint of each part lies on its own unrolled surface.
  vec2 sheet = kind == 0 || kind == 5 ? vec2(vUv.y * 1.5, vUv.x * .24) : kind == 1 ? vec2(vUv.x * .021, vUv.y * .1) * vSize : kind == 4 ? vec2(vUv.x * .027, vUv.y * .13) * vSize : vec2(vUv.y, vUv.x) * .3;
  mat2 grow = kind == 0 || kind == 5 ? mat2(0., .24, 1.5, 0.) : kind == 1 ? mat2(.021, 0., 0., .1) * vSize : kind == 4 ? mat2(.027, 0., 0., .13) * vSize : mat2(0., .3, .3, 0.);
  Patch s = Patch(sheet, grow * uvx, grow * uvy, max(sqrt(length(cross(posx, posy))), 1e-5));
  vec4 dab = fineDabs(stretched(s, kind == 0 ? vec2(1., .5) : vec2(1.)), kind == 0 ? .75 : .4);
  bool gone = false;

  if (kind == 0 && vPart.z > 1.5) {
    // Heaped ground: a crisp patch of shade against the trunk, then loose crumbs that lose themselves.
    float lit = sunShadow(vPos, geo), t = vUv.x + .9 * dab.x + .25 * wob;
    c = vGround.rgb * (1. + .10 * dab.y + .12 * (facing - uSun.y));
    c = mix(c, c * vec3(.80, .76, .79), smoothstep(.95, .85, t - .5 * model));
    // Shade as cool as on the sand or the turf around it.
    c = mix(c * mix(vec3(.74, .84, 1.09), vec3(1.), lit), meadowShade(c, lit), vGround.a);
    gone = t > 1.5;
    n = geo;
    ink = 0.;
    id = fract(seed * 5.17 + .11);
  } else if (kind == 0 || kind == 5) {
    float lit = sunShadow(vPos, geo), v = (.60 + .10 * uPaint.w + .14 * facing + .40 * model) * mix(.86, 1., lit);
    float foot = smoothstep(.16, .0, vRise + .10 * wob + .12 * dab.x);
    if (kind == 0) {
      if (vPart.z > .5) {
        // Roots: fibres along them, no rings.
        vec3 hair = fibres(vec2(vUv.y * 7., vUv.x * 2.), vec2(w.y * 7., w.x * 2.), 7., floor(seed * 60.));
        v += .16 * hair.x + .08 * hair.z + .16 * dab.y;
        c = washes(vec3(.500, .400, .385), vec3(.690, .575, .465), vec3(.845, .740, .580), v, wob * .5);
        c = mix(c, c * vec3(.56, .47, .50), hair.y * .7);
      } else {
        c = bark(vUv.x, vUv.y, v, wob, w, seed, dab);
        // Fibre mats wrap the head.
        float gap;
        vec3 wrap = matting(vec2(vUv.y * 24., vUv.x * 3.), max(w.y * 24., w.x * 3.), 3., v - .12, wob, gap);
        c = mix(c, wrap, smoothstep(.915, .925, vUv.z + .02 * dab.x + .008 * sin(vUv.y * TAU * 5.)) * smoothstep(.05, .02, w.x));
      }
      // Light bounced off the sand warms the sunny edge.
      c = mix(c, vec3(.930, .740, .500), .55 * smoothstep(.55, .25, abs(dot(geo, eye))) * smoothstep(.45, .65, v));
    } else {
      // Overlapping leaf bases.
      vec2 g = vec2(vUv.y * 7. + .5 * mod(floor(vUv.x), 2.), vUv.x);
      vec2 f = fract(g);
      float edge = f.y - (1. - abs(f.x * 2. - 1.) * .75);
      c = washes(vec3(.420, .300, .230), vec3(.610, .445, .315), vec3(.790, .620, .440), v + .12 * edge, wob);
      c = mix(c, INK, .75 * smoothstep(.12, .0, abs(edge)));
    }
    c = mix(c, vec3(.300, .230, .200), mix(.8, .3, smoothstep(.06, .02, w.x)) * smoothstep(.80, .97, vUv.z));
    // Damp foot, dusted with sand: the edge gets lost in a warm wash.
    c = mix(c, c * vec3(.84, .77, .70), smoothstep(.6, .0, vRise + .2 * wob) * .8);
    c = mix(c, mix(vec3(.740, .560, .400), vec3(.900, .740, .520), smoothstep(.40, .62, v)), foot * (vPart.z > .5 ? .3 : .75) * mix(.4, 1., lit));
    c = sunTint(c, mix(.75, 1., lit));
    n = geo;
    // No pen where leaf tips hang in front: it would only dot them.
    ink = .5 * (1. - foot) * (1. - .8 * smoothstep(.55, .75, vUv.z) * (1. - uPaint.w));
    id = fract(seed * 5.17 + .11);
  } else if (kind == 3) {
    float v = .55 + .38 * facing + .24 * model;
    vec3 ripe = mix(vec3(.700, .690, .330), vec3(.740, .570, .310), step(.5, seed)) * mix(1., .6, uPaint.w);
    // Husk fibres run from the stalk to the point, scuffed brown here and there; dry leaves of the flower cap the top.
    vec3 hair = fibres(vec2(vUv.x * 22., vUv.y * 2.5), vec2(w.x * 22., w.y * 2.5), 22., floor(vPart.y * 97.));
    v += .09 * hair.x + .05 * hair.z + .22 * dab.y;
    c = washes(ripe * vec3(.52, .47, .52), ripe * .8, ripe * 1.12, v * mix(.6, 1., vUv.w), wob * .5);
    c = mix(c, c * vec3(.92, .68, .50), smoothstep(.05, .05 + 2. * w.y, dab.x + .2 * (vUv.y - .5)) * smoothstep(.02, .008, s.px) * .7);
    c = mix(c, c * vec3(.62, .50, .42), hair.y * .6);
    // Three broad bracts, each with a shaded side and a hairline of shade under its margin.
    float lobe = fract(vUv.x * 3. + .15), brim = vUv.y - .92 + .16 * pow(abs(lobe * 2. - 1.), 1.6) + .05 * dab.y, cap = smoothstep(-w.y, w.y, brim);
    c = mix(c, c * vec3(.70, .62, .62), smoothstep(-.045, -.0, brim) * (1. - cap));
    vec3 dry = fibres(vec2(vUv.x * 30., vUv.y * 6.), vec2(w.x * 30., w.y * 6.), 30., 5.);
    c = mix(c, washes(vec3(.370, .265, .210), vec3(.575, .430, .280), vec3(.780, .640, .420), v - .16 + .16 * step(lobe, .5) + .16 * dry.x, wob * .4) * (1. - .35 * dry.y), cap);
    c = mix(c, vec3(.97, .93, .74), smoothstep(.93, .97, facing) * (1. - cap) * .55 * (1. - uPaint.w));
    n = geo;
  } else if (kind >= 6) {
    float v = (.52 + .16 * facing + .30 * model) * mix(.62, 1., vUv.w), t = vUv.x;
    if (kind == 6) {
      // Foot of a shed frond: fibres along it, darker where it grows, a pale torn end.
      vec3 hair = fibres(vec2(vUv.y * 16., t * 2.), vec2(w.y * 16., w.x * 2.), 16., floor(vPart.y * 97.));
      v += .13 * hair.x + .07 * hair.z + .2 * dab.y + .16 * (t - .5);
      c = washes(vec3(.350, .250, .215), vec3(.590, .430, .290), vec3(.800, .635, .425), v, wob * .5);
      c = mix(c, vec3(.250, .175, .160), hair.y * .6);
      c = mix(c, c * vec3(1.18, 1.14, 1.05), smoothstep(.62, .66, t + .16 * hair.x + .3 * dab.x));
      gone = torn(t, 1., vUv.y * 14.);
    } else if (kind == 7) {
      // Woven sheath, loose threads and holes toward its torn edge.
      float gap;
      c = matting(vec2(vUv.y * 24., t * 11.), max(w.y * 24., w.x * 11.), floor(vPart.y * 97.), v + .22 * dab.y, wob, gap);
      gone = (gap > .5 && t + .8 * dab.x > .45) || torn(t, 1.02 - .3 * abs(sin(vUv.y * TAU * 1.5 + vPart.y * 40.)), vUv.y * 30.);
    } else {
      // Flower stalk set with small pale buds.
      vec2 q = vec2(vUv.y * 4. + .5 * mod(floor(t * 26.), 2.), t * 26.), f = fract(q) - .5;
      vec2 h = hash22(floor(q) + floor(vPart.y * 97.));
      float bud = smoothstep(.0, -.08, length(f - .2 * (h - .5)) - .24 - .2 * h.x) * smoothstep(.5, .2, w.x * 26.);
      v += .08 + bud * (.20 - .5 * f.y - .16 * smoothstep(.12, .06, length(f - vec2(.05, .12)))) + .1 * dab.y;
      c = washes(vec3(.560, .440, .260), vec3(.800, .690, .390), vec3(.950, .885, .620), v, wob * .3);
    }
    c = sunTint(c, mix(.8, 1., vUv.w));
    n = geo;
    ink = .4;
  } else {
    float age = vPart.w, along = vUv.z, u = abs(vUv.y);
    // A small plant has two values, darker and lighter than the meadow: leaves in the sun over a deep heart and shaded side.
    float plain = .5 * dot(mass, uSun.xyz) + .5 * facing + .3 * (own - .5) - .3 * smoothstep(.6, .3, kind == 1 ? u : along);
    plain = (.25 + .10 * plain + .40 * smoothstep(.36, .54, plain)) * mix(.75, 1., vUv.w);
    if (kind == 1) {
      // Two values per frond, split at the rib: the half in the sun and the half turned away; undersides stay dark.
      float v = under ? .27 + .20 * max(day, 0.) : .37 + .44 * max(day, 0.);
      v = mix(v + .10 * dot(mass, uSun.xyz) + .20 * (own - .5) - .05 * age, plain, vPlain.x);
      float calm = v * mix(.82, 1., vUv.w);
      v = calm + .05 * wob;
      // Strokes from the rib outward, one per blade: light or dark, each with a shaded edge that runs in from the cut.
      float blade = floor(vUv.x), f = fract(vUv.x), fine = 1. - smoothstep(.2, .6, w.x);
      vec2 h = hash22(vec2(blade + 40. * step(0., vUv.y), floor(vPart.y * 977.)));
      float gap = smoothstep(.42, .05, f + .25 * h.y) * smoothstep(.10 + .3 * h.x, .75, u);
      v += .20 * (smoothstep(.05, .75, u) - .5) + fine * (.30 * (h.x - .5) - .32 * gap);
      // The heart of the crown is always dark.
      v -= .16 * smoothstep(.34, .10, along);
      // Leaflets: each folded along its own rib into a light and a dark half, veins and finer veins beside it.
      float leaflet = vUv.x * 3., g = fract(leaflet) - .5, wl = w.x * 3., single = smoothstep(.34, .07, wl);
      vec2 lh = hash22(vec2(floor(leaflet) + 150. * step(0., vUv.y), floor(vPart.y * 613.)));
      vec3 vein = fibres(vec2((leaflet + .06 * dab.x) * 9., u * 3.), vec2(wl * 9., w.y * 3.), 4096., floor(vPart.y * 71.));
      float fold = smoothstep(-wl * .7, wl * .7, g) * 2. - 1., tilt = under ? -flank : flank;
      v += single * (.12 * (lh.x - .5) - .10 * fold * tilt + .13 * smoothstep(.5, .15, abs(g)) - .09 + .16 * dab.y * smoothstep(.0, .2, u)) + .07 * vein.x + .035 * vein.z * tilt;
      // In the shade many neighbours melt into one deep wash, less so close up; sunlit ones keep their divisions, fainter
      // toward the tips.
      float some = step(.4, hash22(vec2(floor(blade * .5) + 90. * step(0., vUv.y), floor(vPart.y * 389.))).x);
      float melt = some * smoothstep(.50, .38, calm) * mix(.4, 1., smoothstep(.02, .08, wl)), crisp = 1. - .65 * melt;
      v = mix(v, calm - .05, max(.75 * melt, .35 * smoothstep(.5, 1., u)));
      c = greens(v, smoothstep(.45, .8, own + .3 * age - .4 * mass.y));
      // The washes are flat, so what lies on them is glazed over.
      c *= 1. + crisp * (.20 * vein.x + .10 * vein.z * tilt - .08 * single * fold * tilt);
      c = mix(c, c * vec3(.72, .80, .74), vein.y * .5 * crisp);
      c = mix(c, mix(c, PALE, .55), single * smoothstep(1.2, .3, abs(g) / max(wl, 1e-4)) * smoothstep(1., .7, u) * .7 * crisp);
      // Sun-browned tips with a dark margin, split along the rib, and now and then a hole.
      float burnt = u + .16 * vein.x + .5 * dab.x - mix(1.05, .80, lh.y * lh.y);
      c = mix(c, mix(UMBER, OCHRE, smoothstep(.30, .50, v)), single * smoothstep(-w.y, w.y, burnt) * .85);
      c = mix(c, UMBER * .72, single * smoothstep(2. * w.y + .012, .004, abs(burnt)) * .6);
      vec2 bite = vec2(g - .25 * (lh.y - .5), (u - .35 - .4 * fract(lh.x * 17.)) * 5.);
      float hole = length(bite) + .6 * dab.x - (.17 * step(.90, fract(lh.y * 29.)) - .02) * single;
      c = mix(c, UMBER, smoothstep(.09, .03, hole) * step(.90, fract(lh.y * 29.)) * single);
      gone = hole < 0. || (fract(lh.x * 41.) > .55 && single * (u - .74) * .30 > abs(g) + wl * .5);
      c = mix(c, GLOW, .45 * float(under) * smoothstep(.3, .8, day) * vUv.w * smoothstep(.35, .8, u));
      // Far away the light half carries the frond, or the ink around it would win.
      v += uPaint.w * (.10 + .06 * smoothstep(.2, .6, day));
      c = mix(c, greens(plain, .5), vPlain.y);
      // Old leaves dry out from the tip, on some palms only.
      float dry = smoothstep(.86, .98, age) * step(.4, fract(seed * 13.7)) * smoothstep(.45, .75, along + .25 * (u - .5) + .3 * (h.y - .5) * fine);
      c = mix(c, mix(UMBER, OCHRE, smoothstep(.18, .40, v)), dry * .8);
      // Midrib: a pale line close up, a dark one from afar.
      float px = w.y;
      vec3 rib = mix(c * .62, under ? MID : PALE, fine);
      c = mix(c, rib, .8 * smoothstep(1.4, .4, u / px) * smoothstep(.98, .8, along));
      // The pen follows ribs and whole blades; among fine tips it would only leave specks.
      ink = mix(.5, mix(.10, .5, uPaint.w), smoothstep(.15, .6, u));
    } else {
      float stroke = vPart.z, through = max(0., -facing) * vUv.w;
      vec3 thread = vec3(0); // side veins, net, rim
      float glaze = 1.;
      float v = mix((.50 + .17 * dot(mass, uSun.xyz) + .26 * max(facing, 0.) + .14 * through - .05 * age) * mix(.68, 1., vUv.w), plain, vPlain.x);
      if (kind == 4) {
        // One half paler than the other, a loaded midrib, bristle marks running out along the side veins.
        float px = w.x, veins = 1. - smoothstep(.25, .7, px);
        float bristle = textureGrad(uNoiseTex, vec2(vUv.x * .16 + stroke * 7., vUv.y * .05 + stroke * 3.), uvx * vec2(.16, .05), uvy * vec2(.16, .05)).r - .5;
        v += (stroke - .5) * .30 + .24 * (smoothstep(.0, .5, u) - .75) + (under ? -.04 : .04) + .28 * bristle + .12 * (along - .7);
        v -= .16 * smoothstep(.22 + px, .05, abs(fract(vUv.x) - .5)) * step(.45, hash12(vec2(floor(vUv.x), floor(stroke * 97.)))) * veins;
        // The leaf swells between curved side veins; finer veins run beside them and a net of the finest joins those.
        float bow = vUv.x - .9 * u * u + .1 * dab.x, f = fract(bow) - .5, close = smoothstep(.16, .05, px), tilt = under ? -flank : flank;
        vec3 vein = fibres(vec2(bow * 6., u * 2.), vec2(px * 6., w.y * 2.), 4096., floor(stroke * 71.));
        vec4 net = fineCells(stretched(s, vec2(1., .6)), .011 * vSize, .8);
        float swell = close * (.5 * f * tilt - .12 * smoothstep(.30, .5, abs(f)));
        v += .4 * swell + .16 * dab.y;
        glaze = 1. + .8 * swell + .18 * vein.x + .10 * vein.z * tilt + .16 * net.y + .25 * dot(net.zw, vec2(tilt, .3));
        thread = vec3(close * smoothstep(1.2, .3, (.5 - abs(f)) / max(px, 1e-4)), net.x, smoothstep(.955 - w.y, .955 + w.y, u + .04 * dab.y) * smoothstep(.05, .02, w.y));
      }
      v += wob * .07 + uPaint.w * ((own - .5) * .22 + .18 * mass.y - .16);
      v = mix(v, plain, vPlain.y);
      c = greens(v, smoothstep(.35, .9, fract(vPart.y * 5.3 + seed) + .4 * (stroke - .5) - .35 * mass.y));
      c = mix(c, GLOW, .5 * smoothstep(.2, .7, through) * smoothstep(.3, .5, v));
      if (kind == 2) {
        c = mix(c, mix(vec3(.400, .500, .250), vec3(.860, .860, .560), smoothstep(.36, .6, v)), .85);
        c = mix(vec3(.390, .285, .200), c, smoothstep(.02, .13, along));
        // Fibres along the stalk, a brown sheath at its foot.
        vec3 hair = fibres(vec2(vUv.y * 9., vUv.x * 9.), vec2(w.y * 9., w.x * 9.), 9., floor(vPart.y * 97.));
        c *= 1. + .16 * hair.x + .10 * hair.z - .30 * hair.y;
        c = mix(c, c * vec3(1.04, .86, .66), smoothstep(.08, .14, dab.x) * .8);
      } else {
        c = mix(c * glaze, c * vec3(.80, .88, .80), thread.y * .6);
        c = mix(c, vec3(.900, .890, .610), max(thread.x * .6, thread.z * .45));
        // A dry dark stroke along the edge of some leaves.
        float px = w.y;
        float edge = smoothstep(1. - 1.6 * px, 1. - .4 * px, u) * step(.35, fract(stroke * 7.7)) * (1. - smoothstep(.35, .8, px));
        c = mix(c, DEEP, edge * .55);
      }
    }
    c *= mix(vec3(1.), vLook.z > 0. ? vec3(1.05, 1.0, .92) : vec3(.90, .98, 1.02), abs(vLook.z)) * vLook.w;
    c *= mix(vec3(.90, .97, 1.03), vec3(1.07, 1.03, .92), fract(vPart.y * 9.1 + seed * 3.));
    c = sunTint(c, mix(.8, 1., vUv.w));
  }
  if (gone) discard;
  writeSurface(c, n, id, ink);
}`;

export default function create(ctx) {
  const { gl, scatter, terrain, camera, frame } = ctx;
  const paint = ctx.program('palms', VS, FS);
  const cast = ctx.program('palms-shadow', SHADOW_VS, SHADOW_FS);
  const shadowMat = frame.data.subarray(frame.offsets.uShadowMat, frame.offsets.uShadowMat + 16);

  /** One mesh per level of detail; leaves grow from the crown or, on plants without a trunk, from the ground. */
  const build = (recipe, supple, plant, rooted = false) => {
    const levels = [];
    let head, reach = 0;
    for (let lod = 0; lod < LODS; lod++) {
      const b = new Builder();
      head = recipe(b, lod);
      reach = Math.max(reach, b.reach());
      levels.push({ mesh: b.mesh(gl), fold: FOLD[lod], picked: [] });
    }
    // The wind carries tips a little farther out.
    return { levels, reach: reach + 0.06, uniforms: { uHead: head, uSupple: supple, uPlant: plant, uHold: rooted ? [0, 0, 0] : head } };
  };
  const groups = {
    palm: { variants: PALMS.map((p) => build(p, 1, 0)), items: [], version: -1 },
    plant: { variants: PLANTS.map((p, i) => build(p, 1.5, 1, i !== FAN)), items: [], version: -1 },
  };

  /** Downhill from a palm is where the sea is. */
  function seaYaw(i) {
    const e = SEAWARD, dx = terrain.heightAt(i.x - e, i.z) - terrain.heightAt(i.x + e, i.z), dz = terrain.heightAt(i.x, i.z - e) - terrain.heightAt(i.x, i.z + e);
    return Math.hypot(dx, dz) < 0.3 ? i.yaw : Math.atan2(dz, dx) + (i.seed - 0.5) * 0.9;
  }
  // The ground that decides a lean can change while the ground under the palm stays as it is.
  terrain.onChange(({ x0, z0, x1, z1, height }) => {
    const e = SEAWARD, { palm } = groups;
    if (height && palm.items.some(({ place: [x, , z] }) => x > x0 - e && x < x1 + e && z > z0 - e && z < z1 + e)) palm.version = -1;
  });

  function collect(type, group) {
    group.version = scatter.version[type];
    group.items = scatter.items[type].filter((i) => !i.hidden).map((i) => {
      const leaning = i.lean !== undefined && type === 'palm';
      const pick = (i.variant | 0) + Math.floor(i.seed * 997);
      let variant = leaning ? LEANING[pick % LEANING.length] : pick % group.variants.length;
      // A trunkless palm of full height would have giant leaves.
      if (type === 'palm' && variant === YOUNG && i.scale > 6) variant = STOUT;
      const yaw = leaning ? i.lean : type === 'palm' && LEANING.includes(variant) ? seaYaw(i) : i.yaw;
      const h = (i.seed * 61.7) % 1, v = (i.seed * 23.9) % 1;
      return { variant: group.variants[variant], place: [i.x, i.y, i.z, i.scale], look: [yaw, i.seed, h * 2 - 1, 0.92 + 0.14 * v] };
    });
  }

  /** Side planes of a view, pointing inward; `low` is the left and bottom end of its range, -1 or 0. */
  function sidePlanes(m, low) {
    const row = (i) => [m[i], m[4 + i], m[8 + i], m[12 + i]], w = row(3);
    return [row(0), row(1)].flatMap((r) => [r.map((v, k) => v - low * w[k]), r.map((v, k) => w[k] - v)]).map((p) => p.map((v) => v / Math.hypot(p[0], p[1], p[2])));
  }

  /**
   * Packs the items that `seen(x, y, z, radius)` lets through into runs of equal meshes, none finer than level `finest`.
   * The nearest come first, so they hide the leaves behind them before those are painted.
   */
  function select(finest, seen) {
    const [ex, ey, ez] = camera.eye, runs = [];
    for (const { variants, items } of Object.values(groups)) {
      for (const item of items) {
        const [x, foot, z, s] = item.place, y = foot + s / 2;
        if (!ctx.generateAssets && !seen(x, y, z, s * item.variant.reach)) continue;
        const size = s / (2 * camera.tanHalf * Math.hypot(x - ex, y - ey, z - ez));
        item.size = size;
        let lod = finest;
        while (!ctx.generateAssets && lod < LODS - 1 && size <= FOLD[lod][0]) lod++;
        item.variant.levels[lod].picked.push(item);
      }
      for (const { levels, uniforms } of variants)
        for (const { mesh, fold, picked } of levels) {
          if (!picked.length) continue;
          picked.sort((a, b) => b.size - a.size);
          const first = stream.reserve(picked.length);
          picked.forEach(({ place, look }, i) => {
            stream.data.set(place, (first + i) * stream.stride);
            stream.data.set(look, (first + i) * stream.stride + 4);
          });
          runs.push({ mesh, first, count: picked.length, size: picked[0].size, uniforms: { ...uniforms, uFold: fold } });
          picked.length = 0;
        }
    }
    return runs.sort((a, b) => b.size - a.size);
  }

  const stream = new InstanceStream(gl, [8, 9]);
  const chosenFor = new Float32Array(32).fill(NaN); // view and shadow matrices the current runs were made for
  let shadows = [], views = [];

  function choose() {
    if (chosenFor.every((v, i) => v === (i < 16 ? camera.viewProj[i] : shadowMat[i - 16]))) return;
    chosenFor.set(camera.viewProj);
    chosenFor.set(shadowMat, 16);
    const view = sidePlanes(camera.viewProj, -1), box = sidePlanes(shadowMat, 0), [sx, sy, sz] = ctx.sun;
    stream.clear();
    shadows = select(2, (x, y, z, r) => {
      // A plant counts when it or the shadow it throws down to the sea is in view.
      const fall = Math.max(0, y + r) / Math.max(sy, 0.1);
      return box.every((p) => side(p, x, y, z) > -r) && view.every((p) => side(p, x, y, z) + Math.max(0, -fall * (p[0] * sx + p[1] * sy + p[2] * sz)) > -r);
    });
    views = select(0, (x, y, z, r) => view.every((p) => side(p, x, y, z) > -r));
    stream.upload();
  }

  function draw(program, runs) {
    program.use();
    for (const { mesh, first, count, uniforms } of runs) {
      program.set(uniforms);
      stream.draw(mesh, first, count);
    }
  }

  return {
    name: 'palms',
    update() {
      for (const type in groups) {
        if (groups[type].version === scatter.version[type]) continue;
        collect(type, groups[type]);
        chosenFor.fill(NaN);
      }
      choose();
    },
    drawShadow() {
      setState(gl, { offset: [1.6, 3] });
      draw(cast, shadows);
    },
    drawOpaque() {
      setState(gl);
      draw(paint, views);
    },
  };
}
