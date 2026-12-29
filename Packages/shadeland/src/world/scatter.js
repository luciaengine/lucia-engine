// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { clamp, lerp, noise2, rng, TAU } from '../core/math.js';
import { dressCliffs } from './cliffs.js';
import { HERO, heroRocks } from './hero.js';
import { blur, REEFS } from './island.js';

// What can be placed on the island. Prop modules draw from these lists; the editor changes them.
export const TYPES = ['rock', 'stack', 'slab', 'palm', 'tree', 'bush', 'plant', 'shell', 'pebble', 'driftwood'];
const PLANTS = new Set(['palm', 'tree', 'bush', 'plant']);

// Seed 1. Sea stacks: [x, z, height]; those over 6 m carry a green cap.
const STACKS = [[-94, 49, 11], [-88, 59, 5.6], [-97, 35, 4.4], [-60, 76, 3.8], [-78, -47, 5.8], [68, -55, 5.2]];
// Boulder families closing off the beaches: [x, z, width of the largest].
const POINTS = [[89, 27, 3.6], [91.5, 21, 2.4], [83, 36, 2.2], [-62, 53, 1.7]];
// Meadow kept open from the beach to the saddle and across the western hills: [x, z] along the middle, 7 m to either side.
const GLADES = [[[38, 45], [26, 32], [10, 13], [-2, -10], [2, -40]], [[-14, 52], [-26, 30], [-36, 8], [-44, -20], [-40, -40]]];
// Trees gathered over shrubs, with the meadow open between them: half lengths `long` (toward `turn`, radians from +x to +z) and `wide`.
const GROVES = [
  { x: -4, z: 29, turn: 0.1, long: 13, wide: 4.5, trees: 13 },
  { x: 22, z: -5, turn: -0.1, long: 12, wide: 4, trees: 11 },
  { x: 60, z: 17, turn: 0.75, long: 9, wide: 4, trees: 7 },
  { x: 43.5, z: -35, turn: 1.4, long: 7, wide: 2, trees: 0 },
];
// Palm families that frame the beach views: [x, z] of the tallest.
const PALMS = [[65.3, 6.4], [48, 32], [25.6, 38.5]];
// Woods that join the groves into larger masses along the hollows and shaded slopes; the crests and the glades stay light.
const WOODS = [
  { x: 9, z: -27, turn: -0.75, long: 14, wide: 5.5, trees: 13 },
  { x: 22, z: -36, turn: 0.35, long: 9, wide: 4.5, trees: 7 },
  { x: -21, z: -6, turn: 0.15, long: 12, wide: 4.5, trees: 9 },
  { x: 10, z: 33, turn: 0.25, long: 9, wide: 5, trees: 6 },
  { x: -16, z: 35, turn: 0.1, long: 9, wide: 4, trees: 6 },
  { x: 48, z: 20, turn: -0.35, long: 10, wide: 4.5, trees: 7 },
  { x: -45, z: 57, turn: -1.1, long: 9, wide: 4, trees: 5 },
  { x: -68, z: 38, turn: 0.9, long: 9, wide: 4, trees: 5 },
  { x: -32, z: -56, turn: 0, long: 13, wide: 4.5, trees: 7 },
];
const WOOD_PALMS = [[20, -49], [-14, 43], [-44, 48]];
// Everything above water in the framing of the reference painting was traced from it; the camera also sees this much of the sea floor.
const FRAME = { x0: 48.5, x1: 80, z0: -33, z1: -7.5 };
// Ground the woods leave alone: the backdrop of the beach views, the middle of the island and the rise above the western bay.
const QUIET = [[33, -70, 90, 8], [17, -11, 45, 16], [-70, -38, -36, 22]];

const WET = 0.35; // metres above the tide where plants grow by themselves
const LOWEST = 0.15; // and where those the user sets can still stand
const everywhere = { x0: -Infinity, z0: -Infinity, x1: Infinity, z1: Infinity };
const round = (v) => Math.round(v * 1e3) / 1e3;

/** Runs a generator to its end and returns its result. */
function drain(steps) {
  let step;
  do step = steps.next(); while (!step.done);
  return step.value;
}

/** Map of 2 m cells with height, slope and distances to water, land and rock walls; decides what grows where. */
class Habitats {
  /** Only cells touching `within` (metres) are offered as `points`. Call `survey` before use. */
  constructor(terrain, within = everywhere) {
    const n = (this.n = 128), c = (this.c = terrain.size / n), cell = (v) => clamp(Math.floor(v / c + n / 2), 0, n - 1);
    this.terrain = terrain;
    this.cells = [cell(within.x0), cell(within.z0), cell(within.x1), cell(within.z1)];
  }

  /** Reads the terrain in steps of a millisecond or two. */
  *survey() {
    const { n, c, terrain } = this, N = n * n;
    this.h = new Float32Array(N);
    this.slope = new Float32Array(N);
    const steep = new Float32Array(N);
    for (let j = 0, o = 0; j < n; j++) {
      if (j % 16 === 15) yield;
      for (let i = 0; i < n; i++, o++) {
        const x = (i + 0.5) * c - terrain.size / 2, z = (j + 0.5) * c - terrain.size / 2;
        this.h[o] = terrain.heightAt(x, z);
        this.slope[o] = terrain.slopeAt(x, z, 1);
        steep[o] = this.h[o] > -1.5 && this.slope[o] > 1.3 ? 1 : 0;
      }
    }
    this.toSea = this.spread((o) => this.h[o] < 0);
    yield;
    this.toLand = this.spread((o) => this.h[o] > 0);
    yield;
    this.toWall = this.spread((o) => steep[o]);
    yield;
    // Lie of the land within about 12 m: positive in hollows, negative on crests and reefs.
    this.hollow = blur(this.h.slice(), n, n, 3, new Float32Array(N)).map((mean, o) => mean - this.h[o]);
    this.area = this.h.reduce((sum, h) => sum + (h > 0 ? c * c : 0), 0);
    return this;
  }

  spread(from) {
    const { n, c } = this, d = new Float32Array(n * n);
    for (let o = 0; o < d.length; o++) d[o] = from(o) ? 0 : 1e4;
    const relax = (o, i, j, s) => {
      const back = i - s >= 0 && i - s < n, ahead = i + s >= 0 && i + s < n, row = o - s * n;
      if (back) d[o] = Math.min(d[o], d[o - s] + c);
      if (j - s < 0 || j - s >= n) return;
      d[o] = Math.min(d[o], d[row] + c);
      if (back) d[o] = Math.min(d[o], d[row - s] + c * 1.414);
      if (ahead) d[o] = Math.min(d[o], d[row + s] + c * 1.414);
    };
    for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) relax(j * n + i, i, j, 1);
    for (let j = n - 1; j >= 0; j--) for (let i = n - 1; i >= 0; i--) relax(j * n + i, i, j, -1);
    return d;
  }

  /** Random points of the cells that pass `test(height, slope, toSea, toWall, toLand, hollow)`, in random order. */
  *points(rand, test) {
    const { n, c, h, slope, toSea, toWall, toLand, hollow } = this, [i0, j0, i1, j1] = this.cells, cells = [];
    for (let j = j0; j <= j1; j++)
      for (let o = j * n + i0; o <= j * n + i1; o++) if (test(h[o], slope[o], toSea[o], toWall[o], toLand[o], hollow[o])) cells.push(o);
    for (let k = cells.length; k > 0; k--) {
      const q = Math.floor(rand() * k), o = cells[q];
      cells[q] = cells[k - 1];
      yield [((o % n) + rand()) * c - (n * c) / 2, (Math.floor(o / n) + rand()) * c - (n * c) / 2];
    }
  }

  hollowAt(x, z) {
    const { n, c } = this, at = (v) => clamp(Math.floor(v / c + n / 2), 0, n - 1);
    return this.hollow[at(z) * n + at(x)];
  }

  /** Direction toward the nearest water. */
  seaward(x, z) {
    const { n, c, toSea } = this, i = clamp(Math.floor(x / c + n / 2), 2, n - 3), j = clamp(Math.floor(z / c + n / 2), 2, n - 3), o = j * n + i;
    const dx = toSea[o - 2] - toSea[o + 2], dz = toSea[o - 2 * n] - toSea[o + 2 * n], l = Math.hypot(dx, dz) || 1;
    return [dx / l, dz / l];
  }
}

/**
 * Item: { x, y, z, scale, yaw, seed, variant, hidden, tint?, traced?, squash?, lean?, nx?, ny?, nz?, cell?, free? }.
 * `scale` is width in metres for rocks, slabs and beach finds, height in metres for plants and stacks. Hidden items stay in the list
 * but are not drawn. `traced` is the index of a rock in the reference painting, `squash` is height over width, `lean` the yaw a palm bends
 * toward, `nx ny nz` the ground normal under a slab and `cell` its grid cell, `free` marks a plant the user set on bare rock or low sand.
 * `y` and `hidden` always follow from the terrain.
 */
class Scatter {
  constructor(ctx) {
    this.ctx = ctx;
    this.items = Object.fromEntries(TYPES.map((t) => [t, []]));
    this.version = Object.fromEntries(TYPES.map((t) => [t, 0]));
    this.items.bare = []; // cliff cells the user cleared: they stay bare
    this.populate(ctx.terrain.seed);
    ctx.terrain.onChange((rect) => this.reseat(rect));
    ctx.params.on((key) => key === 'tide' && this.settle(everywhere));
  }

  /** Fills every list from the terrain; same seed and terrain give the same result. */
  populate(seed) {
    const { terrain } = this.ctx, rand = rng(seed * 977 + 5), land = drain(new Habitats(terrain).survey()), { items } = this;
    const between = (a, b) => lerp(a, b, rand()), k = clamp(land.area / 17000, 0.3, 1.25), amount = (n) => Math.round(n * k);
    for (const t in items) items[t] = [];
    const framed = (x, z, m) => seed === 1 && x > FRAME.x0 - m && x < FRAME.x1 && z > FRAME.z0 - m && z < FRAME.z1;
    if (seed === 1) {
      heroRocks((x, z) => terrain.heightAt(x, z)).forEach(([x, z, w, h, tint], i) => this.add('rock', x, z, { scale: w, squash: h / w, tint, traced: i, yaw: rand() * TAU }));
      for (const [x, z, size, kind] of HERO.shells) this.add(kind === 'pebble' ? 'pebble' : 'shell', x, z, { scale: size, yaw: rand() * TAU });
    }
    const authored = seed === 1 ? { glades: GLADES, palms: PALMS, groves: GROVES } : {};
    drain(this.plant(rand, land, { palm: amount(60), tree: amount(55), bush: amount(190), plant: amount(140) }, (x, z, tall) => !framed(x, z, tall ? 13 : 1), authored));
    // Palms right below the frame step aside, or the tips of their shadows would show in its corner.
    for (const p of items.palm)
      if (framed(p.x, p.z - 1, 13)) {
        p.x -= 1.5;
        p.z += 0.5;
      }
    // The woods have their own random stream, so everything else keeps its place whatever is changed about them.
    const lush = seed === 1 ? { glades: GLADES, palms: WOOD_PALMS, groves: WOODS } : {};
    const wooded = (x, z) => seed !== 1 || QUIET.every(([x0, z0, x1, z1]) => x < x0 || x > x1 || z < z0 || z > z1);
    drain(this.plant(rng(seed * 613 + 29), land, { palm: amount(20), tree: amount(56), bush: amount(112), plant: amount(6) }, wooded, { ...lush, broad: 1.5 }));

    // Sea stacks, then boulder families: one big, a few medium, many small around them.
    const { clear, around, ...tools } = this.tools(rand, land), fill = (...task) => drain(tools.fill(...task));
    const stack = (x, z, scale) => this.add('stack', x, z, { scale, yaw: rand() * TAU });
    if (seed === 1) STACKS.forEach((s) => stack(...s));
    else
      for (const [x, z] of land.points(rand, (h, s, sea, wall, shore) => h > -4.5 && h < -1.2 && s < 1 && wall > 5 && wall < 14 && shore > 5)) {
        if (items.stack.length >= 6) break;
        if (clear('stack', x, z, items.stack.length ? 9 : 0)) stack(x, z, items.stack.length ? between(3.4, 5.9) : between(8, 11));
      }
    const boulder = (x, z, scale, props) => {
      if (framed(x, z, 1) || terrain.heightAt(x, z) < -6 || terrain.slopeAt(x, z) > 1.6 || !clear('stack', x, z, 1.5)) return;
      if (items.rock.every((i) => Math.hypot(i.x - x, i.z - z) > 0.37 * (i.scale + scale))) return this.add('rock', x, z, { scale, yaw: rand() * TAU, ...props });
    };
    // Submerged stones are low and broad, so they read as dark shapes through the water.
    const flat = (x, z, scale) => boulder(x, z, scale, { squash: Math.min(-0.6 * terrain.heightAt(x, z) / scale, between(0.2, 0.38)), tint: rand() < 0.7 ? 'dark' : 'sage' });
    const wash = (x, z, big) => {
      flat(x, z, big);
      for (let i = 2 + Math.floor(rand() * 3); i > 0; i--) flat(...around(x, z, big * 0.6, big * 1.5 + 0.5), big * between(0.42, 0.75));
      for (let i = Math.floor(rand() * 4); i > 0; i--) flat(...around(x, z, big, big * 2.2 + 1), between(0.4, 1));
    };
    const family = (x, z, big) => {
      boulder(x, z, big);
      for (let i = 1 + Math.floor(rand() * 3); i > 0; i--) boulder(...around(x, z, big * 0.7, big * 1.6 + 1), big * between(0.32, 0.55));
      for (let i = 3 + Math.floor(rand() * 5); i > 0; i--) boulder(...around(x, z, big * 0.7, big * 2.2 + 1.5), big * between(0.1, 0.24) + 0.1);
    };
    if (seed === 1) POINTS.forEach((p) => family(...p));
    // Fields of flat stones on the reefs; those of generated islands are the most prominent mounds away from the edge of the shelf.
    const fields = seed === 1 ? REEFS : [];
    if (seed !== 1) {
      const shelf = [...land.points(rand, (h, s, sea, wall, shore) => h < -1 && h > -2.6 && shore > 13 && shore < 48)]
        .filter(([x, z]) => [0, 1, 2, 3, 4, 5].every((k) => terrain.heightAt(x + 11 * Math.cos(k * TAU / 6), z + 11 * Math.sin(k * TAU / 6)) > -3.3));
      for (const [x, z] of shelf.sort(([a, b], [c, d]) => land.hollowAt(a, b) - land.hollowAt(c, d))) {
        if (fields.length >= amount(13)) break;
        if (fields.some(([a, b]) => Math.hypot(a - x, b - z) < 21)) continue;
        const long = between(5, 10);
        fields.push([x, z, long, long * between(0.35, 0.7), rand() * TAU]);
      }
    }
    for (const [x, z, long, wide, turn] of fields) {
      const c = Math.cos(turn), s = Math.sin(turn);
      const lay = (n, reach, size) => {
        for (let tries = n * 4; n > 0 && tries > 0; tries--) {
          const a = rand() * TAU, r = Math.sqrt(rand()) * reach, u = Math.cos(a) * r * long, v = Math.sin(a) * r * wide;
          if (flat(x + u * c - v * s, z + u * s + v * c, size())) n--;
        }
      };
      lay(Math.round(long / 5), 0.6, () => between(4.6, 7.4));
      lay(Math.round(((long * wide) / 8) * between(0.8, 1.2)), 1, () => between(1.7, 3.8));
      lay(Math.round(long * between(0.4, 0.8)), 1.35, () => between(0.5, 1.4));
    }
    // Rubble under the walls, loose washes on the shelf.
    fill('rock', amount(55), (h, s, sea, wall) => h > -3.2 && h < 0.7 && wall > 1 && wall < 9, (x, z) => rand() < 0.35 && family(x, z, between(1.4, 4)));
    fill('rock', amount(30), (h, s, sea, wall, shore) => h > -3.2 && h < -0.8 && s < 0.5 && wall > 9 && shore > 5, (x, z) => noise2(x / 22, z / 22, seed + 93) > 0.12 && wash(x, z, between(1, 2.6)));
    fill('rock', amount(14), (h, s) => h > 0.2 && h < 1.6 && s < 0.3, (x, z) => boulder(x, z, between(0.4, 1.1)));

    this.settle(everywhere);
    this.items.slab = this.dressed();
    this.strew(rand, land, amount, (x, z) => framed(x, z, 0));
    for (const t of TYPES) this.version[t]++;
  }

  /** Small finds where a walker looks: pebble families at the foot of rocks, shells and wood along the high-water line. */
  strew(rand, land, amount, taken) {
    const { items, ctx: { terrain } } = this, { around, ...tools } = this.tools(rand, land), fill = (...task) => drain(tools.fill(...task)), between = (a, b) => lerp(a, b, rand());
    const lay = (type, x, z, scale) => taken(x, z) || this.add(type, x, z, { scale, yaw: rand() * TAU });
    const pebble = (x, z) => lay('pebble', x, z, 0.05 + 0.2 * rand() ** 2);
    const dry = (x, z) => { const h = terrain.heightAt(x, z); return h > -0.4 && h < 2 && terrain.slopeAt(x, z) < 0.5; };
    for (const { x, z, scale, high } of [...items.rock, ...items.stack, ...items.slab]) {
      if (high || scale < 0.7 || !dry(x, z)) continue;
      const side = rand() * TAU;
      for (let i = 3 + Math.floor(rand() * 7); i > 0; i--) {
        const a = side + between(-1, 1), d = scale * 0.5 + 0.1 + 0.7 * rand() ** 2, px = x + Math.cos(a) * d, pz = z + Math.sin(a) * d;
        if (dry(px, pz)) pebble(px, pz);
      }
    }
    // The line the last tide left: small drifts, a branch here and there.
    const tideline = (x, z) => {
      const level = between(0.36, 0.52);
      for (let i = 0; i < 4; i++) {
        const [nx, ny, nz] = terrain.normalAt(x, z), k = clamp(((terrain.heightAt(x, z) - level) * ny) / Math.max(nx * nx + nz * nz, 1e-3), -8, 8);
        x += nx * k;
        z += nz * k;
      }
      return [x, z];
    };
    const wet = (h, s) => h > 0.15 && h < 0.75 && s < 0.3, sand = (h, s) => h > 0.4 && h < 1.35 && s < 0.25;
    fill('driftwood', amount(22), wet, (x, z) => {
      const [a, b] = tideline(x, z);
      lay('driftwood', a, b, between(0.8, 2.3));
      for (let i = Math.floor(rand() * 5); i > 0; i--) (rand() < 0.4 ? (u, v) => lay('shell', u, v, between(0.08, 0.2)) : pebble)(...around(a, b, 0.4, 1.3));
    });
    fill('shell', amount(80), wet, (x, z) => {
      for (let i = 1 + Math.floor(rand() * 4); i > 0; i--) lay('shell', ...tideline(...around(x, z, 0, 1.4)), between(0.08, 0.24));
    });
    fill('shell', amount(25), sand, (x, z) => lay('shell', x, z, between(0.13, 0.27)));
    fill('pebble', amount(60), sand, pebble);
  }

  /** Helpers for composing with one random stream over one map of the land. */
  tools(rand, land) {
    const { items } = this;
    return {
      clear: (type, x, z, gap) => items[type].every((i) => (i.x - x) ** 2 + (i.z - z) ** 2 > gap * gap),
      around(x, z, r0, r1) {
        const a = rand() * TAU, r = lerp(r0, r1, rand());
        return [x + Math.cos(a) * r, z + Math.sin(a) * r];
      },
      *fill(type, share, test, plantAt) {
        const end = items[type].length + share;
        let n = 0;
        for (const [x, z] of land.points(rand, test)) {
          if (items[type].length >= end) break;
          plantAt(x, z);
          if (++n % 32 === 0) yield;
        }
      },
    };
  }

  /**
   * Composes vegetation: families of palms where sand meets grass with a low thicket behind them, groves in the hollows, open
   * meadow on crests and slopes. Adds up to `count[type]` items where `allowed(x, z, tall)`, palms at least `shore` metres from the water.
   * `palms` and `groves` are places to start with, `glades` lines to keep open. On `young` ground uneven thickets stand in for the
   * groves. The shrubs of the groves are `broad` times as wide, and fewer. Works in steps of a millisecond or two.
   */
  *plant(rand, land, count, allowed, { glades = [], palms = [], groves = [], shore = 5, young = false, broad = 1 } = {}) {
    const { items, ctx: { terrain } } = this, { clear, around, fill } = this.tools(rand, land), between = (a, b) => lerp(a, b, rand());
    const room = Object.fromEntries(Object.entries(count).map(([t, n]) => [t, items[t].length + n])), full = (type) => items[type].length >= room[type];
    const grow = (type, x, z, gap, props) => {
      const tall = type === 'palm' || type === 'tree';
      if (full(type) || terrain.heightAt(x, z) < (type === 'plant' ? 0.95 : 1.15) || !allowed(x, z, tall) || terrain.slopeAt(x, z) > (!young ? 0.8 : tall ? 0.95 : 1.3) || !clear(type, x, z, gap) || terrain.rockAt(x, z) > 0.25) return null;
      return this.add(type, x, z, { yaw: rand() * TAU, ...props });
    };
    const open = (x, z, r) => glades.some((line) => line.some(([bx, bz], i) => {
      if (!i) return false;
      const [ax, az] = line[i - 1], ex = bx - ax, ez = bz - az, t = clamp(((x - ax) * ex + (z - az) * ez) / (ex * ex + ez * ez));
      return Math.hypot(x - ax - ex * t, z - az - ez * t) < r;
    }));
    // Red-flowering bushes (variant 3) stay rare accents near the beach.
    const LOW = [2, 4, 2, 5], ROUND = [1, 5, 4, 1];
    const bush = (x, z, size, shapes = ROUND, tint) => grow('bush', x, z, 1.15, { scale: size, tint, variant: shapes === LOW && rand() < 0.07 ? 3 : shapes[Math.floor(rand() * 4)] });

    // Palms: families of two to five along the beach edge, the tallest first, most of them bending toward the light over the water.
    const hubs = [];
    let looks = 0;
    const edge = (low, high) => land.points(rand, (h, s, sea, wall) => h > low && h < high && s < 0.4 && sea > shore && sea < 32 && wall > 6);
    for (const [x, z] of [...palms, ...edge(1.2, 2), ...edge(2, 3.2)]) {
      if (full('palm')) break;
      if (++looks % 32 === 0) yield;
      if (!clear('palm', x, z, 11) || hubs.some(([a, b]) => Math.hypot(a - x, b - z) < 16) || open(x, z, 4)) continue;
      const [sx, sz] = land.seaward(x, z), n = 2 + Math.floor(4 * rand() ** 0.35), tall = between(9.6, 11);
      for (let i = 0, tries = 0; i < n && tries < n * 6; tries++) {
        const [px, pz] = i ? around(x, z, 2, 2 + n * 0.75) : [x, z];
        const lean = rand() < 0.65 ? { lean: Math.atan2(sz, sx) + between(-0.5, 0.5), variant: 1 + Math.floor(rand() * 3) } : {};
        if (grow('palm', px, pz, 2, { scale: Math.max(8, tall * (i ? between(0.72, 0.98) : 1)), ...lean })) i++;
        else if (!i) break;
      }
      if (clear('palm', x, z, 0.1)) continue;
      hubs.push([x, z]);
      // The thicket runs along the shore just inland of the trunks and closes the view between them.
      const side = between(-2, 2), long = between(6, 9);
      for (let i = 0, m = 8 + Math.floor(rand() * 4); i < m; i++) {
        const u = side + long * ((2 * (i + rand())) / m - 1), v = 0.6 + 3 * rand();
        bush(x - sx * v - sz * u, z - sz * v + sx * u, between(1.1, 1.7), LOW);
      }
      yield;
    }

    // Thickets: anything from one tree to half a dozen, the tallest in the middle, shrubs and big leaves at their feet, and wide gaps.
    const thickets = [], places = young ? land.points(rand, (h, s, sea) => h > 1.6 && s < 1.2 && sea > 3) : [];
    for (const [x, z] of places) {
      if (full('bush') || (full('tree') && thickets.length > 2)) break;
      if (++looks % 32 === 0) yield;
      const trees = full('tree') ? 0 : Math.round(6 * rand() ** 1.5), reach = 1.4 + 0.6 * trees;
      if (!allowed(x, z, trees > 0) || thickets.some((t) => Math.hypot(t.x - x, t.z - z) < reach + t.reach + t.gap)) continue;
      thickets.push({ x, z, reach, gap: between(3, 15) });
      const turn = rand() * TAU, c = Math.cos(turn), s = Math.sin(turn), flat = between(0.4, 0.8);
      const near = (r0, r1) => {
        const [u, v] = around(0, 0, r0, r1);
        return [x + u * c - v * flat * s, z + u * s + v * flat * c];
      };
      for (let i = 0, tries = 0; i < trees && tries < trees * 5; tries++) {
        const size = i ? between(3.7, 6.2) : between(3.8, 5.6 + 0.4 * trees);
        if (grow('tree', ...(i ? near(1.5, reach) : [x, z]), 2.2, { scale: size, tint: clamp(between(0.25, 0.95)), variant: size < 4.6 ? 3 : 0 })) i++;
      }
      for (let i = 2 + Math.round(trees * between(0.8, 1.8)); i > 0; i--) bush(...near(0.4, reach + 1.2), between(0.7, 2.2), LOW, between(0.5, 1));
      for (let i = Math.floor(rand() * 4); i > 0; i--) grow('plant', ...near(0.6, reach + 1.6), 0.7, { scale: between(0.6, 1.4) });
    }

    // Groves: the authored ones, then the deepest hollows, each drawn out along the valley. Blue-green shrubs join the crowns at their
    // feet; a few yellow crowns stand on the sunny edge.
    const sun = (this.ctx.params.sunAzimuth * TAU) / 360, sunny = [Math.sin(sun), -Math.cos(sun)], grown = [];
    const shaded = (x, z) => {
      const [sx, sz] = land.seaward(x, z);
      return items.palm.some((p) => {
        const dx = x - p.x, dz = z - p.z, d = Math.hypot(dx, dz);
        return d < 5 || (d < 7 && dx * sx + dz * sz > 0);
      });
    };
    const tree = (x, z, size, tint) => !shaded(x, z) && !open(x, z, 6) && grow('tree', x, z, 3, { scale: size, tint: clamp(tint) });
    const grove = ({ x, z, turn, long, wide, trees }) => {
      const c = Math.cos(turn), s = Math.sin(turn), at = (u, v) => [x + c * u - s * v, z + s * u + c * v], before = items.tree.length;
      for (let i = 0, tries = 0; i < trees && tries < trees * 6; tries++) {
        const u = i ? between(-1, 1) : 0, v = i ? between(-1, 1) : 0, edge = Math.hypot(u, v), [px, pz] = at(u * long, v * wide);
        if (edge > 1) continue;
        const light = ((px - x) * sunny[0] + (pz - z) * sunny[1]) / 5;
        if (tree(px, pz, between(6, 7.8) * (1 - 0.3 * edge), 0.78 - 0.4 * clamp(light) - (rand() < 0.12 ? 0.35 : 0) + between(-0.1, 0.12))) i++;
      }
      if (trees && items.tree.length === before) return;
      grown.push([x, z]);
      for (let i = Math.round((long + wide) / broad); i > 0; i--) {
        const a = rand() * TAU, r = 1.1 * Math.sqrt(between(0.15, 1));
        bush(...at(Math.cos(a) * r * long, Math.sin(a) * r * wide), between(1.3, 2.4) * broad, LOW, between(0.65, 1));
      }
    };
    for (const g of groves) {
      grove(g);
      yield;
    }
    const hollows = [...land.points(rand, (h, s, sea, wall, shore, hollow) => h > 2.4 && s < 0.65 && sea > 12 && hollow > 0.25)]
      .map(([x, z]) => [x, z, land.hollowAt(x, z) + 0.7 * noise2(x / 26, z / 26, 91)]).sort((a, b) => b[2] - a[2]);
    for (const [x, z] of hollows) {
      if (young || items.tree.length >= room.tree - Math.round(count.tree * 0.12)) break;
      if (grown.some(([a, b]) => Math.hypot(a - x, b - z) < 19)) continue;
      // Unequal: one large grove, then smaller and smaller ones.
      const trees = Math.max(3, Math.round(between(9, 12) - 2.5 * grown.length)), [nx, , nz] = terrain.normalAt(x, z, 4);
      grove({ x, z, turn: Math.atan2(nx, -nz), long: 1.5 + trees * 0.9, wide: 2.5 + trees * 0.15, trees });
      yield;
    }
    // A few crowns stand alone on the meadow.
    for (const [x, z] of land.points(rand, (h, s, sea) => h > 2.6 && s < 0.55 && sea > 12)) {
      if (young || full('tree')) break;
      if (++looks % 32 === 0) yield;
      if (clear('tree', x, z, 9)) tree(x, z, between(4.6, 6.2), between(0.2, 0.6));
    }

    // The rest of the bushes: tufts on cliff tops, broken runs along the sand border, single ones on the slopes.
    const left = room.bush - items.bush.length;
    if (!young) yield* fill('bush', Math.round(left * 0.35), (h, s, sea, wall) => h > 4 && s < 0.7 && wall < 5, (x, z) => bush(x, z, between(0.8, 1.6)));
    yield* fill('bush', Math.round(left * (young ? 0.3 : 0.5)), (h, s, sea) => h > 1.5 && h < 2.6 && s < 0.5 && sea < 30, (x, z) => {
      if (noise2(x / 15, z / 15, 92) < (young ? 0.15 : 0) || open(x, z, 6)) return;
      const [sx, sz] = land.seaward(x, z);
      for (let i = 0, m = 3 + Math.floor(rand() * 4); i < m; i++) bush(x - sz * (i - m / 2) * 1.5 + between(-0.6, 0.6), z + sx * (i - m / 2) * 1.5 + between(-0.6, 0.6), between(1, 1.6), LOW);
    });
    yield* fill('bush', left, (h, s) => h > 3 && s < (young ? 1.2 : 0.7), (x, z) => open(x, z, 7) || bush(x, z, between(0.7, 1.5)));

    // Big leaves grow at the edge of shade, few in the open.
    const leaves = (x, z, r0, r1) => grow('plant', ...around(x, z, r0, r1), 0.7, { scale: between(0.6, 1.4) });
    for (const p of items.palm) if (rand() < 0.75) leaves(p.x, p.z, 0.5, 2);
    yield;
    for (const t of items.tree) if (rand() < 0.6) leaves(t.x, t.z, 1.6, 3.4);
    yield;
    for (const b of items.bush) if (rand() < 0.3) leaves(b.x, b.z, 0.7, 1.7);
    yield;
    yield* fill('plant', count.plant, (h, s, sea) => h > 1.1 && h < 3.2 && s < 0.5 && sea < 26, (x, z) => rand() < 0.4 && leaves(x, z, 0, 1));
  }

  /**
   * Lets plants settle on ground a stroke has raised from the sea, and stones, shells and driftwood on its shore: `rect` in metres,
   * `wasLand(x, z)` true where it was dry before. The slider `wild` sets how many, 0 for none. Works in steps of a millisecond or two;
   * the lists count as changed at the end. Returns the number of items added.
   */
  *colonise(rect, wasLand) {
    const { terrain, params: { wild, tide } } = this.ctx, { items } = this;
    if (!wild) return 0;
    const raised = (x, z) => x > rect.x0 && x < rect.x1 && z > rect.z0 && z < rect.z1 && !wasLand(x, z);
    const fresh = (x, z) => raised(x, z) && terrain.heightAt(x, z) > Math.max(1, tide + WET);
    let area = 0;
    for (let x = rect.x0 + 0.5, n = 1; x < rect.x1; x++, n++) {
      for (let z = rect.z0 + 0.5; z < rect.z1; z++) if (fresh(x, z)) area++;
      if (n % 16 === 0) yield;
    }
    if (area < 4) return 0;
    const rand = rng(Math.round((rect.x0 * 31 + rect.z0) * 7 + area)), before = TYPES.map((t) => items[t].length);
    // At the default setting large grounds fill like a whole island; small ones up to four times as densely, or they would stay empty.
    const share = (n) => Math.floor((n * area * wild * Math.max(2, 8 / (1 + area / 600))) / 17000 + rand());
    const land = yield* new Habitats(terrain, rect).survey();
    // Whether the ground breaks off within `r` metres.
    const brink = (x, z, r) => {
      const floor = terrain.heightAt(x, z) - 0.4 - r;
      for (let a = 0; a < TAU; a += TAU / 8) if (terrain.heightAt(x + r * Math.cos(a), z + r * Math.sin(a)) < floor) return true;
      return false;
    };
    const count = { palm: share(60), tree: share(75), bush: share(420), plant: share(220) };
    yield* this.plant(rand, land, count, (x, z, tall) => fresh(x, z) && !brink(x, z, tall ? 3.6 : 1.8), { shore: 3, young: true });
    // Now and then a tree bent by the wind holds on at the very edge.
    const { clear, fill } = this.tools(rand, land);
    yield* fill('tree', Math.round(count.tree * 0.2), (h, s, sea, wall) => h > 5 && wall < 5, (x, z) => {
      if (fresh(x, z) && brink(x, z, 2.4) && !brink(x, z, 1.2) && terrain.rockAt(x, z) < 0.25 && clear('tree', x, z, 7)) this.add('tree', x, z, { scale: lerp(3.4, 4.8, rand()), yaw: rand() * TAU, variant: 4, tint: rand() });
    });
    yield* fill('rock', share(30), (h, s) => h > 0.3 && h < 2.2 && s < 0.4, (x, z) => {
      if (raised(x, z) && clear('rock', x, z, 1.5)) this.add('rock', x, z, { scale: lerp(0.35, 1.2, rand() ** 2), yaw: rand() * TAU });
    });
    this.strew(rand, land, (n) => share(n * 1.5), (x, z) => !raised(x, z));
    return TYPES.reduce((sum, t, i) => {
      const n = items[t].length - before[i];
      if (n) this.version[t]++;
      return sum + n;
    }, 0);
  }

  item(x, z, props = {}) {
    x = round(x);
    z = round(z);
    const item = { x, z, y: this.ctx.terrain.heightAt(x, z), scale: 1, yaw: 0, seed: Math.abs(Math.sin(x * 12.9898 + z * 78.233) * 43758.5453) % 1, variant: 0, hidden: false, ...props };
    for (const key in item) {
      if (typeof item[key] === 'number') item[key] = round(item[key]);
      else if (item[key] === undefined) delete item[key];
    }
    return item;
  }

  add(type, x, z, props) {
    const item = this.item(x, z, props);
    this.items[type].push(item);
    return item;
  }

  /** Editor entry points. */
  place(type, x, z, props) {
    const { terrain, params } = this.ctx, free = PLANTS.has(type) && (terrain.heightAt(x, z) < params.tide + WET || terrain.rockAt(x, z) > 0.6);
    const item = this.add(type, x, z, free ? { ...props, free } : props);
    item.hidden = this.covered(type, item);
    this.version[type]++;
    return item;
  }

  /** Plants cannot stand in water or on bare rock. */
  covered(type, i) {
    const { terrain, params } = this.ctx;
    return PLANTS.has(type) && (i.y < params.tide + (i.free ? LOWEST : WET) || (!i.free && terrain.rockAt(i.x, i.z) > 0.6));
  }

  /** Removes items; cliff cells that lose a rock mass are cleared whole and stay bare. */
  erase(x, z, radius, types = TYPES) {
    const { items } = this;
    if (types.includes('slab')) {
      const hit = items.slab.filter((i) => Math.hypot(i.x - x, i.z - z) <= radius).map((i) => i.cell);
      if (hit.length) items.bare = [...new Set([...items.bare, ...hit])];
    }
    let n = 0;
    for (const t of types) {
      const kept = items[t].filter((i) => (t === 'slab' ? !items.bare.includes(i.cell) : Math.hypot(i.x - x, i.z - z) > radius));
      if (kept.length === items[t].length) continue;
      n += items[t].length - kept.length;
      items[t] = kept;
      this.version[t]++;
    }
    return n;
  }

  /** Follows a terrain edit: everything stays on the ground and steep new faces get rock chunks. */
  reseat(rect) {
    // Height and rock cover are read between samples, so they change a little way beyond the edited cells.
    const pad = rect.height ? 0.625 : 0.25;
    this.settle({ x0: rect.x0 - pad, z0: rect.z0 - pad, x1: rect.x1 + pad, z1: rect.z1 + pad });
    const { items } = this, had = new Set(items.slab), slabs = this.dressed(rect);
    if (slabs.length === items.slab.length && slabs.every((i) => had.has(i))) return;
    items.slab = slabs;
    this.version.slab++;
  }

  /** Rock masses for the present terrain. Those whose ground did not change stay the same objects; cleared cells get none. */
  dressed(rect) {
    const { terrain } = this.ctx, { slab, bare } = this.items, old = new Map(slab.map((i) => [`${i.x},${i.z}`, i])), cleared = new Set(bare);
    return dressCliffs(terrain, (x, z, props) => {
      const item = this.item(x, z, props), was = old.get(`${item.x},${item.z}`);
      return was && Object.keys(item).every((k) => was[k] === item[k]) ? was : item;
    }, slab, rect).filter((i) => !cleared.has(i.cell));
  }

  /** Puts items inside `rect` back on the ground. Plants under water or on bare rock hide until their ground returns. */
  settle({ x0, z0, x1, z1 }) {
    const { terrain } = this.ctx;
    for (const t of TYPES) {
      if (t === 'slab') continue;
      let changed = false;
      for (const i of this.items[t]) {
        if (i.x < x0 || i.x > x1 || i.z < z0 || i.z > z1) continue;
        const { y, hidden } = i;
        i.y = round(terrain.heightAt(i.x, i.z));
        i.hidden = this.covered(t, i);
        changed ||= y !== i.y || hidden !== i.hidden;
      }
      if (changed) this.version[t]++;
    }
  }

  /** Lists as they are now; cheap, because items are only ever moved by the terrain. */
  snapshot() {
    return Object.fromEntries(Object.entries(this.items).map(([t, list]) => [t, list.slice()]));
  }

  restore(lists) {
    for (const t in this.items) this.items[t] = lists[t].slice();
    for (const t of TYPES) this.version[t]++;
    this.settle(everywhere);
  }

  /** Compact JSON-safe tables, one per type: { keys, rows }, and the list of cleared cliff cells. */
  save() {
    const tables = Object.fromEntries(TYPES.map((t) => {
      const keys = [...new Set(this.items[t].flatMap(Object.keys))].filter((k) => k !== 'hidden');
      return [t, { keys, rows: this.items[t].map((i) => keys.map((k) => i[k] ?? null)) }];
    }));
    return { ...tables, bare: this.items.bare.slice() };
  }

  load(tables) {
    const lists = Object.fromEntries(TYPES.map((t) => {
      const { keys, rows } = tables[t];
      return [t, rows.map((row) => {
        const item = { hidden: false };
        keys.forEach((k, i) => { if (row[i] !== null) item[k] = row[i]; });
        return item;
      })];
    }));
    this.restore({ ...lists, bare: (tables.bare ?? []).filter(Number.isInteger) });
  }
}

export default function create(ctx) {
  ctx.scatter = new Scatter(ctx);
  return { name: 'scatter' };
}
