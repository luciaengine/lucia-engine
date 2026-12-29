import { Vector3 } from 'three';
import { threshold } from '../apertures.js';
import { addStone, compileStone } from './ashlar.js';
import { preparePath } from './path.js';
import { routeSections, terrainAt } from './route.js';
import { planParapet } from './parapet.js';

const clamp = (value, min, max) => Math.min(max, Math.max(min, value));
const option = (value, fallback, min, max) => clamp(Number.isFinite(value) ? value : fallback, min, max);
const elevation = (surface, i) => typeof surface === 'number' ? surface : surface[i];

function block(site, role, start, end, left, right, bed, crown, bevel, fields) {
  const corners = [];
  for (let i = 0; i < 8; i++) {
    const p = site.at(i & 1 ? end : start, i & 4 ? right : left);
    const y = elevation(i & 2 ? crown : bed, (i & 1) + ((i & 4) >> 1));
    corners.push(new Vector3(p.x, y, p.z));
  }
  const { midBed = bed, midCrown = crown, midStation = (start + end) / 2, split = false, ...rest } = fields;
  const details = { stationStart: start, stationEnd: end, ...rest };
  if (site.section) {
    details.section = site.section.index;
    details.profileId = site.section.profileId;
  }
  if (split) {
    const middle = [];
    for (let i = 0; i < 4; i++) {
      const p = site.at(midStation, i & 2 ? right : left);
      middle.push(new Vector3(p.x, elevation(i & 1 ? midCrown : midBed, i >> 1), p.z));
    }
    const fraction = (midStation - start) / (end - start);
    if (middle.some((p, i) => p.distanceTo(corners[i * 2].clone().lerp(corners[i * 2 + 1], fraction)) > 1e-5)) {
      details.middle = middle;
    }
  }
  addStone(site.plan, role, corners, bevel, details);
  if (role === 'tread' || role === 'slab' || role === 'ramp-slab' || role === 'landing') {
    const surfaces = site.plan.surfaces ??= [];
    const id = site.plan.parts.at(-1).name;
    const surface = points => surfaces.push({ id, role, points: points.map(({x,y,z}) => ({x,y,z})) });
    if (details.middle) {
      const m = details.middle;
      surface([corners[2],m[1],m[3],corners[6]]);
      surface([m[1],corners[3],corners[7],m[3]]);
    } else surface([corners[2],corners[3],corners[7],corners[6]]);
  }
}

function survey(site, start, end, halfWidth) {
  let low = Infinity, high = -Infinity;
  const count = 2 * Math.max(1, Math.ceil((end - start) / 0.6));
  for (let i = 0; i <= count; i++) {
    const sample = terrainAt(site, start + (end - start) * i / count, 2 * halfWidth);
    low = Math.min(low, sample.low);
    high = Math.max(high, sample.high);
  }
  return { low, high };
}

// Half-length cells permit alternating stretcher bonds, including half blocks
// at the two ends. No tiny remainder is ever left at the end of the run.
function runs(length, target, stagger, visit, closed = false) {
  const count = 2 * Math.max(1, Math.round(length / target));
  const first = closed && stagger ? 1 : 0;
  for (let i = first; i < count + first;) {
    const next = Math.min(count + first, i + ((i === 0 && stagger) ? 1 : 2));
    visit(length * i / count, length * next / count, next - i === 2);
    i = next;
  }
}

function planWall(site, options) {
  if (options.profile === 'parapet') return planParapet(site, options, block);
  if (options.profile !== undefined && options.profile !== 'coursed')
    throw new RangeError('Choose a coursed or parapet wall.');
  const { plan, length } = site;
  const half = plan.width / 2;
  const height = option(options.height, 1.15, 0.35, 4);
  const target = option(options.blockLength, 0.56, 0.30, 1.2);
  const course = option(options.courseHeight, 0.16, 0.10, 0.40);
  const cap = options.coping === false ? 0 : Math.min(0.13, course * 0.58);
  const count = Math.max(1, Math.round((height - cap) / course));
  const pitch = (height - cap) / count;
  const origin = site.ground(site.at(0));
  const depth = Math.max(0.145, Math.min(0.275, pitch * 1.15));
  const requested = option(options.openingWidth, 0, 0, 2.8);
  const maxRadius = Math.min((length - 0.5) / 2, (height - cap) * 0.68) - depth;
  const radius = requested && maxRadius >= 0.3 ? clamp(requested / 2, 0.3, maxRadius) : 0;
  const outer = radius ? radius + depth : 0;
  const mid = length / 2;
  const gateStart = mid - outer, gateEnd = mid + outer;
  Object.assign(plan, { height, courseHeight: pitch, blockLength: target, coping: cap > 0 });

  function wallRun(start, end) {
    const n = Math.max(1, Math.round((end - start) / target)) * 2;
    let level = 0;
    const cells = Array.from({ length: n }, (_, i) => {
      const a = start + (end - start) * i / n, b = start + (end - start) * (i + 1) / n;
      const { low } = survey(site, a, b, half);
      const midpoint = site.ground(site.at((a + b) / 2));
      // Three-quarter-course hysteresis prevents repeated up/down transitions
      // on rolling ground near a quantization threshold.
      const error = (midpoint - origin) / pitch - level;
      if (Math.abs(error) > 0.75) level += Math.sign(error) * Math.ceil(Math.abs(error) - 0.75);
      return { a, b, first: Math.floor((low - origin - 0.025) / pitch), last: level + count, low };
    });
    const active = (cell, row) => cell && row >= cell.first && row < cell.last;
    for (let i = 0; i < n; i++) {
      const cell = cells[i];
      for (let row = cell.first; row < cell.last; row++) {
        const second = (row + i) & 1;
        const periodic = plan.closed && !outer;
        if (second && active(cells[i - 1] ?? (periodic && cells.at(-1)), row)) continue;
        const neighbor = cells[i + 1] ?? (periodic && cells[0]);
        const next = !second && active(neighbor, row) ? neighbor : cell;
        const y = origin + row * pitch;
        block(site, 'block', cell.a, next.b + (next.b < cell.b ? length : 0), -half, half, y, y + pitch, 0.009,
          { course: row, topY: y + pitch, bottomY: y, groundMin: Math.min(cell.low, next.low), split: next !== cell });
      }
      if (!cap || ((i & 1) && cells[i - 1].last === cell.last)) continue;
      const next = !(i & 1) && cells[i + 1]?.last === cell.last ? cells[i + 1] : cell;
      const y = origin + cell.last * pitch;
      block(site, 'coping', cell.a, next.b, -half - 0.035, half + 0.035,
        y, y + cap, 0.012, { topY: y + cap, bottomY: y, split: next !== cell });
    }
  }

  if (!outer) {
    wallRun(0, length);
    return;
  }
  wallRun(0, gateStart);
  wallRun(gateEnd, length);
  const { low, high } = survey(site, gateStart, gateEnd, half);
  const top = origin + pitch * (count + Math.round((high - origin) / pitch));
  const spring = top - outer;
  const p = site.at(mid), q = site.at(mid, 1);
  plan.opening = {
    width: 2 * radius, center: mid, springY: spring, crownY: spring + radius,
    ...threshold(p, { x: q.x - p.x, z: q.z - p.z }, site.ground(p))
  };
  for (const side of [-1, 1]) {
    const a = side < 0 ? gateStart : mid + radius;
    const b = side < 0 ? mid - radius : gateEnd;
    for (let y = spring; y > low - 0.025; y -= pitch) {
      block(site, 'jamb', a, b, -half - 0.016, half + 0.016, y - pitch, y, 0.009,
        { topY: y, bottomY: y - pitch });
    }
  }

  // Radial voussoirs meet the rectangular spandrel exactly. Including both
  // diagonals in the stations gives a true corner at each top of the arch.
  const angles = [];
  for (const [from, to, n] of [[1, 0.75, 4], [0.75, 0.25, 7], [0.25, 0, 4]]) {
    for (let i = 0; i < n; i++) angles.push(Math.PI * (from + (to - from) * i / n));
  }
  angles.push(0);
  for (let i = 0; i < angles.length - 1; i++) {
    const keystone = i === 7;
    const corners = [];
    let stationStart = Infinity, stationEnd = -Infinity;
    for (let j = 0; j < 8; j++) {
      const theta = angles[i + (j & 1)];
      const dx = Math.cos(theta), dy = Math.sin(theta);
      const r = (j & 2) ? outer / Math.max(Math.abs(dx), dy) : radius;
      const station = mid + r * dx;
      stationStart = Math.min(stationStart, station);
      stationEnd = Math.max(stationEnd, station);
      const p = site.at(station, (j & 4 ? 1 : -1) * (half + (keystone ? 0.041 : 0.016)));
      corners.push(new Vector3(p.x, spring + r * dy, p.z));
    }
    addStone(plan, keystone ? 'keystone' : 'voussoir', corners, 0.008, { index: i, stationStart, stationEnd });
  }
  if (cap) runs(2 * outer, target, false, (a, b) =>
    block(site, 'coping', gateStart + a, gateStart + b, -half - 0.035, half + 0.035,
      top, top + cap, 0.012, { topY: top + cap, bottomY: top, split: true }));
}

// Newell's polygon normal gives a stable slab plane on a cambered path.
// The samples are slightly inside the slab, avoiding ambiguous terrain seams.
function fitSlab(site, corners, midpoints) {
  const center = corners.reduce((sum, p) => ({ x: sum.x + p.x / 4, z: sum.z + p.z / 4 }), { x: 0, z: 0 });
  const probes = [0, 1, 3, 2].map(i => {
    const x = center.x + 0.8 * (corners[i].x - center.x);
    const z = center.z + 0.8 * (corners[i].z - center.z);
    return { x, z, y: site.ground({ x, z }) };
  });
  let nx = 0, ny = 0, nz = 0;
  for (let i = 0; i < 4; i++) {
    const a = probes[i], b = probes[(i + 1) % 4];
    nx += (a.y - b.y) * (a.z + b.z);
    ny += (a.z - b.z) * (a.x + b.x);
    nz += (a.x - b.x) * (a.y + b.y);
  }
  if (Math.abs(ny) < 1e-8) throw new RangeError('This slab is too narrow on the inside of the bend.');
  const centerY = site.ground(center);
  const all = [...corners, ...midpoints, ...probes];
  const n = Math.ceil(Math.hypot(corners[0].x - corners[2].x, corners[0].z - corners[2].z) / 0.3);
  for (let i = 1; i < n; i++) {
    for (const [a, b] of [[corners[0], corners[2]], midpoints, [corners[1], corners[3]]]) {
      all.push({ x: a.x + (b.x - a.x) * i / n, z: a.z + (b.z - a.z) * i / n });
    }
  }
  const plane = all.map(p => centerY - (nx * (p.x - center.x) + nz * (p.z - center.z)) / ny);
  const residuals = all.map((p, i) => (p.y ?? site.ground(p)) - plane[i]);
  const lift = 0.028 + Math.max(0, ...residuals);
  const embed = Math.max(0.052, 0.025 - Math.min(...residuals));
  return {
    crown: plane.slice(0, 4).map(h => h + lift), bed: plane.slice(0, 4).map(h => h - embed),
    midCrown: plane.slice(4, 6).map(h => h + lift), midBed: plane.slice(4, 6).map(h => h - embed),
    topY: centerY + lift
  };
}

// A straight fitted approach has one plane through both terminal cuts.
// The fixed edge, including its cross slope, is never lifted to clear a
// high spot. Solve for the free end or reject two incompatible bearings.
function pavingDatum(site, options) {
  const {plan, at, length, ground} = site;
  const {startY, endY, crossSlope = 0} = options;
  if (startY === undefined && endY === undefined && options.crossSlope === undefined) return null;
  if (plan.closed || plan.anchors.length !== 2)
    throw new RangeError('Fit paving between two straight endpoints.');
  if (![startY, endY, crossSlope].every(n => n === undefined || Number.isFinite(n) && Math.abs(n) <= 1e5))
    throw new TypeError('Give finite paving levels and crossSlope.');
  const n = Math.ceil(length / .14), m = 2 * Math.ceil(plan.width / .28);
  const levels = [];
  let depth = .08;
  for (let i = 0; i <= n; i++) {
    let high = -Infinity, low = Infinity;
    for (let j = 0; j <= m; j++) {
      const t = plan.width * (j / m - .5);
      const y = ground(at(length * i / n, t)) - crossSlope * t;
      high = Math.max(high, y);
      low = Math.min(low, y);
    }
    levels.push({high, low});
  }
  let a = startY ?? levels[0].high + .028, b = endY ?? levels[n].high + .028;
  for (const [i, row] of levels.entries()) {
    const f = i / n, deficit = row.high + .01 - (a + f * (b - a));
    if (deficit < 1e-8) continue;
    if (startY === undefined && endY === undefined) { a += deficit; b += deficit; }
    else if (startY === undefined && i < n) a += deficit / (1 - f);
    else if (endY === undefined && i > 0) b += deficit / f;
    else throw new RangeError('The ground obstructs the fixed paving level.');
  }
  const grade = (b - a) / length;
  if (Math.hypot(grade, crossSlope) > .5 + 1e-8 || Math.max(Math.abs(a), Math.abs(b)) > 1e5)
    throw new RangeError('The required paving grade is too steep. Adjust the survey or socket.');
  for (const [i, row] of levels.entries()) depth = Math.max(depth, a + (b - a) * i / n - row.low + .052);
  if (depth > 6) throw new RangeError('The paving would require more than six metres of fill.');
  const y = (s, t) => a + grade * s + crossSlope * t;
  const point = (s, t) => ({...at(s, t), y: y(s, t)});
  const [p, q] = plan.anchors;
  const direction = sign => ({x: sign * (q.x - p.x) / length, y: 0, z: sign * (q.z - p.z) / length});
  plan.connectors = [-1, 1].map(sign => ({
    id: sign < 0 ? 'start' : 'end', position: point(sign < 0 ? 0 : length, 0), direction: direction(sign),
    width: plan.width, paving: {crossSlope: sign * crossSlope}
  }));
  return {point, depth, cut(start, end, left, right) {
    const crown = [y(start, left), y(end, left), y(start, right), y(end, right)];
    const midCrown = [y((start + end) / 2, left), y((start + end) / 2, right)];
    const bed = h => h - depth;
    return {crown, bed: crown.map(bed), midCrown, midBed: midCrown.map(bed),
      topY: y((start + end) / 2, (left + right) / 2)};
  }};
}

function planPaving(site, options) {
  const fixed = pavingDatum(site, options);
  const { plan, length } = site;
  const rows = Math.round(option(options.rows, 3, 1, Math.min(8, Math.floor(plan.width / 0.14))));
  const gap = option(options.gap, 0.014, 0.002, 0.06);
  const target = option(options.slabLength, 0.62, 0.24, 1.4);
  const pitch = (plan.width + gap) / rows;
  Object.assign(plan, { rows, gap, slabLength: target });
  const divisions = Math.max(1, Math.round(length / target)) * 2;
  const stride = length / divisions;
  // Lay out every row against the same half-stations. Simply staggering
  // independent chords would leave conspicuous crescent gaps on curves.
  const grid = {
    ...site,
    at(s, t) {
      if (plan.closed && s >= length) s -= length;
      const i = Math.min(divisions - 1, Math.floor(s / stride)), f = s / stride - i;
      const a = site.at(i * stride, t), b = site.at((i + 1) * stride, t);
      return { x: a.x + f * (b.x - a.x), z: a.z + f * (b.z - a.z) };
    }
  };
  for (let row = 0; row < rows; row++) {
    const left = -plan.width / 2 + row * pitch, right = left + pitch - gap;
    runs(length, target, row & 1, (a, b, whole) => {
      const start = a + (a || plan.closed ? gap / 2 : 0);
      const end = b - (b < length || plan.closed ? gap / 2 : 0);
      const corners = [grid.at(start, left), grid.at(end, left), grid.at(start, right), grid.at(end, right)];
      const center = (a + b) / 2;
      const middle = [grid.at(center, left), grid.at(center, right)];
      const { bed, crown, midBed, midCrown, topY } = fixed
        ? fixed.cut(start, end, left, right) : fitSlab(site, corners, middle);
      block(grid, 'slab', start, end, left, right, bed, crown, 0.011,
        { row, topY, midBed, midCrown, split: whole, midStation: center });
      if (fixed) {
        // Carry travel across the small mortar joints. The rendered slab
        // still has its own gap and bevel, just like ordinary paving.
        const lo = left - (row ? gap / 2 : 0), hi = right + (row < rows - 1 ? gap / 2 : 0);
        const surface = plan.surfaces.at(-1);
        surface.points = [fixed.point(a, lo), fixed.point(b, lo), fixed.point(b, hi), fixed.point(a, hi)];
        surface.below = fixed.depth;
      }
    }, plan.closed);
  }
}

// The original garden stair solver balances riser height and the step-length
// rule. Keep the requested count authoritative; expose the resulting dimensions.
function stairCount(rise, run) {
  let best = Infinity, selected = 2;
  for (let n = 2; n <= 40; n++) {
    const h = Math.abs(rise) / n, d = Math.min(run / n, 0.30);
    const score = 4 * ((h - 0.16) / 0.03) ** 2 + 2 * ((2 * h + d - 0.62) / 0.03) ** 2 +
      (h >= 0.14 && h <= 0.17 && 2 * h + d >= 0.59 && 2 * h + d <= 0.65 ? 0 : 50);
    if (score < best) { best = score; selected = n; }
  }
  return selected;
}

function planStairs(site, options) {
  const { plan, section } = site;
  const start = section?.fromStation ?? 0;
  const length = section ? section.toStation - start : site.length;
  if (plan.closed && !section) throw new RangeError('Stairs need an open path with two distinct landings.');
  const half = plan.width / 2;
  const grade = site.ground(site.at(start + length)) - site.ground(site.at(start));
  const fallback = (grade < 0 ? -1 : 1) * Math.min(length * 0.38, 1.25);
  const endY = section ? undefined : options.endY;
  const fit = endY !== undefined;
  if (fit && (Math.abs(endY) > 1e5 || options.rise !== undefined))
    throw new RangeError('Choose an absolute upper endY or a relative rise for the flight.');
  let rise = section ? section.endY - section.startY : fit ? endY - site.ground(site.at(start)) - .022
    : option(options.rise, Math.abs(grade) >= 0.24 ? grade : fallback, -6, 6);
  const steps = section?.steps ?? Math.round(option(options.steps, stairCount(rise, length), 2, 40));
  const going = length / steps;
  if (going < 0.06) throw new RangeError('The steps are too shallow. Reduce the count or extend the run.');
  const ranges = Array.from({ length: steps }, (_, i) => {
    const a = start + i * going, b = start + (i + 1) * going;
    return { a, b, ...survey(site, a, b, half) };
  });
  if (fit) {
    // Work back from the socket. Each surveyed tread limits how far we can
    // descend before it is buried. The lowest bed still sets the foundation.
    for (let i=0; i<steps-1; i++)
      rise = Math.min(rise, (endY-ranges[i].high-.022)*steps/(steps-i-1));
    if (rise < .02*steps || rise > 6 || ranges.at(-1).high > endY-.022+1e-8)
      throw new RangeError('The upper socket cannot clear this stair flight. Raise endY or change the approach.');
  }
  const riser = Math.abs(rise) / steps;
  const treadDepth = clamp(riser * 0.79, 0.065, 0.15);
  const course = clamp(riser, 0.10, 0.26);
  ranges.forEach((range,i)=>{ range.offset=(rise >= 0 ? i + 1 : i) * rise / steps; });
  // The lower landing is one riser below its tread, at either end of the run.
  // Including both landings keeps a descending flight symmetric on level soil.
  const origin = fit ? endY-rise : section?.startY ?? Math.max(site.ground(site.at(0)), site.ground(site.at(length)) - rise,
    ...ranges.map(r => r.high - r.offset)) + 0.022;
  if (!section) Object.assign(plan, { rise, steps, riser, going, startY: origin, endY: origin + rise });
  const bodies = new Map();
  const cellsPerStep = 2 * Math.max(1, Math.round(going / 0.55));
  const nosing = riser > treadDepth ? Math.min(0.026, going * 0.08) : 0;
  for (let i = 0; i < steps; i++) {
    const { a, b, low, offset } = ranges[i];
    const top = origin + offset, bed = top - treadDepth;
    const layers = Math.max(1, Math.ceil((bed - low + 0.035) / course));
    if (layers > 128) throw new RangeError('This stair foundation is too deep. Reduce the terrain height difference.');
    for (let j = 0; j < layers; j++) {
      const y = bed - j * course;
      const key = Math.round(y * 1e6);
      if (!bodies.has(key)) bodies.set(key, { y, cells: [] });
      const { cells } = bodies.get(key);
      for (let k = 0; k < cellsPerStep; k++) cells.push(i * cellsPerStep + k);
    }
    const front = rise > 0 && i > 0 ? a - nosing : a;
    const back = rise < 0 && i < steps - 1 ? b + nosing : b;
    runs(plan.width, 1.15, i & 1, (left, right) =>
      block(site, 'tread', front, back, left - half, right - half, bed, top, 0.011,
        { step: i, topY: top, bottomY: bed, groundMin: low, split: true }));
  }
  // Carry the bond through the support of the next tread. Independent stacks
  // below each tread would leave vertical seams from crown to footing.
  const stride = going / cellsPerStep;
  for (const { y, cells } of bodies.values()) {
    const row = Math.round((y - origin + treadDepth) / course);
    for (let i = 0; i < cells.length;) {
      const k = cells[i];
      const span = !((k + row) & 1) && cells[i + 1] === k + 1 ? 2 : 1;
      const step = Math.floor(k / cellsPerStep);
      runs(plan.width - 0.06, 0.62, row & 1, (left, right) =>
        block(site, 'riser', start + k * stride, start + (k + span) * stride,
          left - half + 0.03, right - half + 0.03, y - course, y, 0.007,
          { step, course: row, bottomY: y - course, topY: y, split: span === 2 }));
      i += span;
    }
  }
}

// Level and sloped approaches share a common cut line with the adjoining
// flight. The top flags have a constant depth; tapered sill stones transfer
// their weight onto horizontal courses instead of tilting the whole wall.
function planApproach(site) {
  const { plan, section } = site;
  const { fromStation: start, toStation: end, startY, endY, profileId } = section;
  const length = end - start, half = plan.width / 2, depth = 0.105;
  const yAt = s => startY + (endY - startY) * (s - start) / length;
  const thickness = 0.17, datum = Math.min(startY, endY) - depth;
  const inclined = Math.abs(startY - endY) > 1e-8;
  const periodic = plan.closed && plan.sections.length === 1;
  const across = (a, b) => [a, b, a, b];
  for (let row = 0; row < plan.rows; row++) {
    const left = -half + plan.width * row / plan.rows;
    const right = -half + plan.width * (row + 1) / plan.rows;
    runs(length, plan.slabLength, row & 1, (a, b, whole) => {
      const topA = yAt(start + a), topB = yAt(start + b), mid = (topA + topB) / 2;
      block(site, profileId === 'platform' ? 'landing' : 'ramp-slab', start + a, start + b,
        left, right, across(topA - depth, topB - depth), across(topA, topB), 0.010,
        { row, startY: topA, endY: topB, topY: mid, split: whole, midBed: mid - depth, midCrown: mid });
    }, periodic);
  }
  const cells = [];
  runs(length, plan.slabLength, false, (from, to) => {
    const a = start + from, b = start + to, mid = (a + b) / 2;
    const y0 = yAt(a) - depth, y1 = yAt(b) - depth;
    const last = inclined ? Math.floor((Math.min(y0, y1) - 0.07 - datum) / thickness) : 0;
    const bottomY = datum + last * thickness;
    const first = (s, t) => {
      const { low } = survey(site, s, t, half);
      cells.push({ a: s, b: t, first: Math.floor((low - 0.04 - datum) / thickness), last });
    };
    first(a, mid);
    first(mid, b);
    if (inclined) {
      runs(plan.width - 0.06, 0.62, false, (left, right) =>
        block(site, 'sill', a, b, left - half + 0.03, right - half + 0.03, bottomY, across(y0, y1), 0.006,
          { bottomY, startY: y0, endY: y1, split: true, midCrown: (y0 + y1) / 2 }));
    }
  });
  const active = (c, row) => c && c.first <= row && c.last > row;
  for (const [i, cell] of cells.entries()) {
    for (let row = cell.first; row < cell.last; row++) {
      const second = (row + i) & 1;
      if (second && active(cells[i - 1], row)) continue;
      const next = !second && active(cells[i + 1], row) ? cells[i + 1] : cell;
      const y = datum + row * thickness;
      runs(plan.width - 0.06, 0.62, row & 1, (left, right) =>
        block(site, 'foundation', cell.a, next.b, left - half + 0.03, right - half + 0.03,
          y, y + thickness, 0.008, { course: row, bottomY: y, topY: y + thickness, split: next !== cell }));
    }
  }
}

function planRoute(site, options) {
  const { plan } = site;
  const height = option(options.height, 0.24, 0.03, 2);
  const rise = option(options.rise, 0.45, -6, 6);
  const targetRiser = option(options.targetRiser, 0.16, 0.1, 0.22);
  const rows = Math.round(option(options.rows, plan.kind === 'platform' ? 4 : 2, 1, Math.min(8, Math.floor(plan.width / 0.14))));
  const slabLength = option(options.slabLength, 0.74, 0.24, 1.4);
  const sections = routeSections(site, { height, rise, targetRiser });
  const startY = sections[0].startY, endY = sections.at(-1).endY;
  Object.assign(plan, { rows, slabLength, sections, startY, endY, rise: endY - startY });
  if (plan.kind === 'platform') plan.height = height;
  if (plan.kind === 'hillside') plan.targetRiser = targetRiser;
  for (const [index, section] of sections.entries()) {
    section.index = index;
    if (section.profileId === 'stairs') planStairs({ ...site, section }, options);
    else planApproach({ ...site, section });
  }
}

const builders = {
  wall: [planWall, 0.36, 0.16, 1.2],
  paving: [planPaving, 1.65, 0.45, 6],
  stoneStairs: [planStairs, 1.8, 0.6, 5],
  ramp: [planRoute, 1.55, 0.6, 6],
  platform: [planRoute, 2.6, 0.6, 6],
  hillside: [planRoute, 1.55, 0.6, 6],
};

export function build(kind, points, options = {}, heightAt = () => 0, site) {
  if (!Object.hasOwn(builders, kind)) throw new TypeError('Unknown stone structure: ' + kind);
  const [planner, defaultWidth, minWidth, maxWidth] = builders[kind];
  const fitted = kind === 'paving' && (options.startY !== undefined || options.endY !== undefined || options.crossSlope !== undefined);
  const width = option(options.width, defaultWidth, fitted ? .22 : minWidth, maxWidth);
  if (fitted && options.width !== undefined && options.width !== width)
    throw new RangeError('Fitted paving needs a width from 0.22 to 6 m.');
  const { anchors, closed, length, at } = preparePath(points, width);
  const plan = { kind, width, length, closed, anchors, seed: Number.isFinite(options.seed) ? options.seed : 1, parts: [] };
  function ground({ x, z }) {
    const y = heightAt(x, z);
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return a finite height in metres.');
    return y;
  }
  planner({ plan, at, length, ground }, options);
  if (fitted) for (const mesh of site?.meshes ?? []) for (const s of plan.surfaces) {
    if (mesh.lift(s.points, {above: 1.9}) > 0)
      throw new RangeError('A rock intersects the paving or its headroom.');
  }
  return compileStone(plan);
}
