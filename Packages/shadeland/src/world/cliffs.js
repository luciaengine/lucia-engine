// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { clamp, hash2, lerp, TAU } from '../core/math.js';

// Rock that dresses steep ground: a few tall buttresses per wall, fallen stones at their feet, and half-buried boulders
// where the steep patch is too small for a wall. Everything depends only on the terrain nearby and on what stood there before, so an edit can redo any part.
export const CELL = 6; // metres; each cell offers at most one buttress
const TRIES = 16; // fixed spots per cell from which a wall's rim is looked for
const REACH = 10; // how far from its rim point a buttress reads the terrain
const SPAN = 13; // the same with the width of the widest one
const DROP = 1.7; // lowest wall that gets a buttress
const SLIM = 2; // tallest a buttress may be for its width; slimmer ones would look like blades
const SUNK = -2; // rock whose top lies deeper than this is left out
const TURF = 0.15; // how far a top may stand above the turf behind it

/** Foot of the wall below the rim at (x, z): [run, height], the horizontal way out and the level where the fall ends. */
function footOf(terrain, x, z, nx, nz) {
  const at = (d) => terrain.heightAt(x + nx * d, z + nz * d);
  let d = 0.75, h = at(d);
  // A narrow ledge on the way down does not end the wall.
  while (d < REACH - 2.5 && h > -2.5 && h - Math.min(at(d + 0.5), at(d + 1), at(d + 2)) > 0.35) h = at((d += 0.5));
  return [d, h];
}

/** How far the front of a buttress of width 1 stands before its axis, at `u` across and `t` of the way up. */
const front = (u, t) => 0.27 - 0.28 * Math.abs(u) - 0.1 * t;

/**
 * Fits a buttress of width `w` and height `high` to the wall at a site: moves it out until it stands proud of the rock from
 * its foot to its top, or cuts it down to where it does, and keeps its corners out of the turf. `level(u, v)` is the ground
 * `u` metres along the wall and `v` metres out from the rim. Null when most of it would stay buried or hang free of the wall.
 */
function seat(level, { w, run, foot, high, skew }, proud) {
  const lines = [-0.42, -0.25, -0.08, 0.08, 0.25, 0.42], marks = [0.15, 0.3, 0.45, 0.6, 0.7, 0.8, 0.88, 0.95], step = Math.min(0.3, w * 0.08);
  // The wall in front of each line: how far out the ground still reaches every mark.
  const reach = lines.map((u) => {
    const out = [];
    let d = run + 2.5;
    for (const t of marks) {
      while (d > -1.5 && level(u * w, d) < foot + t * high + skew * u * w) d -= step;
      out.push(d);
    }
    return out;
  });
  const push = (k) => Math.max(...lines.map((u, i) => reach[i][k] - run * (1 - marks[k]) - front(u, marks[k]) * w));
  const limit = 0.4 + 0.22 * w;
  let shift = -0.35 * w, top = 0;
  for (let k = 0; k < marks.length; k++) {
    const need = push(k) + proud;
    if (need > limit && marks[k] > 0.4) break;
    shift = Math.max(shift, Math.min(need, limit));
    top = marks[k];
  }
  const kept = Math.min(top < marks.at(-1) ? top : 1, (SLIM * w) / high), lean = run * kept, axis = run + shift;
  high *= kept;
  // Whatever part of the top lies behind the rim must stay under the turf there.
  for (const u of [-0.48, -0.36, -0.12, 0.12, 0.36, 0.48])
    for (const v of [-0.12, 0, 0.12]) {
      const turf = level(u * w, axis - lean + v * w);
      if (turf > foot + 0.45 * high && turf - level(u * w, axis - lean + v * w + 0.6) < 0.5) high = Math.min(high, turf + TURF - foot - skew * u * w);
    }
  let seen = 0, loose = 0;
  for (const u of lines)
    for (const t of [0.12, 0.35, 0.58, 0.8, 0.96]) {
      const y = foot + t * high + skew * u * w, v = axis - lean * t;
      seen += level(u * w, v + front(u, t) * w) < y;
      loose += level(u * w, v - 0.25 * w) < y - 0.5;
    }
  const all = lines.length * 5;
  return seen < 0.45 * all || loose > 0.15 * all || foot + high < SUNK ? null : { high, run: lean, out: axis };
}

/**
 * What cell (i, j) offers: a `buttress` or null, and `steep`, its first steep spot, if any. The rim point it `held` before
 * goes first, unmoved and with looser limits, so growing ground does not make a buttress come and go. */
function offer(terrain, i, j, held) {
  const half = terrain.size / 2, x0 = i * CELL - half, z0 = j * CELL - half, found = { buttress: null, steep: null };
  let grassy = 0;
  for (let q = held ? -1 : 0; q < TRIES; q++) {
    const old = q < 0, ease = old ? 1.4 : 1;
    let x = old ? held.x : x0 + (((q * 7) % 4) + hash2(i * TRIES + q, j, 51)) * (CELL / 4), z = old ? held.z : z0 + ((((q * 7) % TRIES) >> 2) + hash2(i * TRIES + q, j, 52)) * (CELL / 4);
    if (terrain.heightAt(x, z) < -1 || terrain.slopeAt(x, z, 1) * ease < 0.9) continue;
    const [ax, , az] = old ? [Math.sin(held.yaw), 0, Math.cos(held.yaw)] : terrain.normalAt(x, z, 2.2), l = Math.hypot(ax, az);
    if (l < 1e-3) continue;
    const nx = ax / l, nz = az / l, tx = nz, tz = -nx;
    const level = (u, v) => terrain.heightAt(x + tx * u + nx * v, z + tz * u + nz * v);
    found.steep ||= [x, z, level(0, 0)];
    // Up to the rim, where the ground behind turns level.
    for (let up = 0; !old && up < 9 && level(0, -1.2) - level(0, -0.4) > 0.65; up++) {
      x -= nx * 0.6;
      z -= nz * 0.6;
    }
    // On a small landform the rim is near.
    const [run, foot] = footOf(terrain, x, z, nx, nz), back = clamp(run * 0.35, 0.3, 0.9), crest = level(0, -back), drop = crest - foot;
    if (crest < 1.2 || drop * ease < DROP || run > 0.66 * ease * drop || crest - level(0, 0) > 1.6 * ease || level(0, -2.4) - crest > 1.3 * ease) continue;
    if (terrain.rockAt(x + nx * run * 0.35, z + nz * run * 0.35) < 0.5) {
      if (++grassy > 2) break; // a steep meadow, not worth more looks
      continue;
    }
    // As wide as the wall allows: both shoulders need a crest of similar height with most of the drop below it.
    const widest = Math.min(Math.max(lerp(6.2, 9.4, hash2(i, j, 53)), Math.min(0.6 * drop, 12)), 1.9 * drop);
    for (let w = old ? held.scale : widest; w > 1; w *= 0.84) {
      const a = level(-0.4 * w, -back), b = level(0.4 * w, -back), low = crest - 0.3 * ease * drop, least = (0.5 / ease) * drop;
      if (a < low || b < low || a - level(-0.4 * w, run * 0.8) < least || b - level(0.4 * w, run * 0.8) < least) continue;
      // One connected face of rock, not a bump on a meadow.
      let face = 0;
      for (const u of [-0.4, 0, 0.4]) for (const v of [0.2, 0.55, 0.9]) face += terrain.rockAt(x + tx * u * w + nx * v * run, z + tz * u * w + nz * v * run) > 0.5;
      if (face * ease < 6) continue;
      const skew = clamp((b - a) / (0.8 * w), -0.22, 0.22);
      // The top stays under the turf all along the wall.
      let brow = crest;
      for (const u of [-0.5, -0.4, -0.2, 0.2, 0.4, 0.5]) brow = Math.min(brow, level(u * w, -back) - skew * u * w);
      if (crest - brow > 0.3 * ease * drop) continue;
      // Neighbours stand out by different amounts, so their feet do not line up.
      const fit = seat(level, { w, run, foot, high: brow + TURF - foot, skew }, 0.06 * w + 0.07 * w * hash2(i, j, 55));
      if (!fit || fit.high < DROP * 0.7 / ease) continue;
      found.buttress = { x, z, nx, nz, foot, width: w, skew, rank: hash2(i, j, 54), ...fit };
      return found;
    }
  }
  return found;
}

/** Where buttresses crowd each other, the one of higher rank stands; one that already stood outranks newcomers, so edits do not make them swap. */
function stands(site, i, j) {
  const id = j * site.n + i;
  if (!site.standing.has(id)) {
    const a = site.offers(i, j).buttress, rank = (o, at) => o.rank + site.held.has(at);
    site.standing.set(id, [...Array(25).keys()].every((q) => {
      const u = i + (q % 5) - 2, v = j + Math.floor(q / 5) - 2, b = site.offers(u, v).buttress;
      return !b || rank(b, v * site.n + u) <= rank(a, id) || Math.hypot(b.x - a.x, b.z - a.z) > 0.42 * (a.width + b.width) || !stands(site, u, v);
    }));
  }
  return site.standing.get(id);
}

/** Every rock of cell (i, j). */
function rocksOf(terrain, make, site, i, j, out) {
  const { buttress: a, steep } = site.offers(i, j), id = j * site.n + i, chance = (k, s) => hash2(i * 32 + k, j, s);
  if (!a) {
    if (!steep || chance(0, 61) > 0.3) return;
    const [x, z, y] = steep, scale = lerp(1.2, 2.3, chance(0, 62)), round = [[3, 0], [-3, 0], [0, 3], [0, -3]].map(([u, v]) => terrain.heightAt(x + u, z + v));
    if (terrain.rockAt(x, z) > 0.5 && Math.max(...round) - Math.min(...round) < DROP) out.push(make(x, z, { scale, y: y - scale * 0.28, yaw: chance(0, 63) * TAU, cell: id }));
    return;
  }
  if (!stands(site, i, j)) return;
  const { x, z, nx, nz, run, out: reach, width } = a;
  out.push(make(x, z, { scale: width, high: a.high, run, out: reach, skew: a.skew, y: a.foot, yaw: Math.atan2(nx, nz), cell: id }));
  // Fallen stones: one or two big blocks against the foot, small ones further out.
  for (let k = 0, n = Math.round((5 + chance(0, 64) * 5) * Math.min(1, width / 5)); k < n; k++) {
    const big = k < 1 + chance(1, 64), scale = big ? lerp(0.22, 0.32, chance(k, 65)) * width : (0.35 + 0.8 * chance(k, 65) ** 2) * Math.min(1, width / 4);
    const u = (chance(k, 66) - 0.5) * width * 1.15, d = reach + 0.16 * width + (big ? 0.3 : lerp(0.2, 2.6, chance(k, 67)));
    const px = x + nx * d + nz * u, pz = z + nz * d - nx * u, y = terrain.heightAt(px, pz);
    if (y < a.foot + 2 && y + scale * 0.6 > SUNK) out.push(make(px, pz, { scale, y: y - scale * 0.12, yaw: chance(k, 68) * TAU, cell: id }));
  }
}

const surveys = new WeakMap(); // terrain -> what its cells offer, kept until the ground near them changes

/**
 * Returns `items` with every rock that `rect` (metres) can touch rebuilt, or all of them without a rect.
 * `make(x, z, props)` builds a scatter item: a buttress has `high` (metres from foot to top), `out` (how far its foot stands
 * out from the rim at x, z), `run` (how far it leans back over its height) and `skew` (rise of the top per metre along the wall); items without `high` are loose stones.
 */
export function dressCliffs(terrain, make, items = [], rect = null) {
  const n = Math.ceil(terrain.size / CELL), held = new Map();
  for (const item of items) if (item.high) held.set(item.cell, item);
  const reach = (pad) => (rect ? [rect.x0 - pad, rect.z0 - pad, rect.x1 + pad, rect.z1 + pad].map((v) => clamp(Math.floor((v + terrain.size / 2) / CELL), 0, n - 1)) : [0, 0, n - 1, n - 1]);
  if (!surveys.has(terrain)) surveys.set(terrain, new Map());
  const known = surveys.get(terrain), [a0, b0, a1, b1] = reach(SPAN), [i0, j0, i1, j1] = reach(SPAN + 2 * CELL);
  for (let j = b0; j <= b1; j++) for (let i = a0; i <= a1; i++) known.delete(j * n + i);
  const offers = (i, j) => {
    const id = j * n + i;
    if (!known.has(id)) known.set(id, offer(terrain, i, j, held.get(id)));
    return known.get(id);
  };
  const site = { n, held, offers, standing: new Map() };
  const out = items.filter(({ cell }) => cell % n < i0 || cell % n > i1 || cell < j0 * n || cell >= (j1 + 1) * n);
  for (let j = j0; j <= j1; j++) for (let i = i0; i <= i1; i++) rocksOf(terrain, make, site, i, j, out);
  return out;
}
