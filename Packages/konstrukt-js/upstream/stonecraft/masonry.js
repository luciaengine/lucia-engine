import { Vector3 } from 'three';
import { clamp, dimension, hash, random, survey, swatch } from './solid.js';

const fieldstone = [0x807361, 0x7d8074, 0x9d937f, 0xb19c80, 0x8e8477, 0xb0a895, 0x958975, 0x736b60];
const limestone = [0xc1aa87, 0xbca885, 0xd1bea0, 0xa99982, 0xb9a892, 0x9f907c, 0xd5c4aa];
const point = (s, y) => ({ s, y });
const mix = (a, b, t) => point(a.s + (b.s - a.s) * t, a.y + (b.y - a.y) * t);

function strip(from, to, target, rng, variance, closed) {
  const count = Math.max(1, Math.round((to - from) / target));
  const spans = Array.from({ length: count }, () => 1 + (rng() * 2 - 1) * variance);
  const scale = (to - from) / spans.reduce((sum, n) => sum + n, 0);
  const cuts = [from + (closed ? rng() * spans[0] * scale : 0)];
  for (const span of spans) cuts.push(cuts.at(-1) + span * scale);
  return cuts;
}

// Each stone has a dimensioned bearing core. On either side of that core,
// break the silhouette with a second, independently chipped shoulder. Both
// detail tiers use the same beds, stations, cap profiles and contact faces.
function dressed(site, role, polygon, width, seed, fields, finish) {
  const { plan, at, member } = site;
  const rough = finish.rough;
  const low = plan.detail === 'low';
  const center = polygon.reduce((p, q) => point(p.s + q.s / polygon.length, p.y + q.y / polygon.length), point(0, 0));
  const stationStart = Math.min(...polygon.map(p => p.s)), stationEnd = Math.max(...polygon.map(p => p.s));
  const bottomY = Math.min(...polygon.map(p => p.y)), topY = Math.max(...polygon.map(p => p.y));
  const batch = member(role, { stationStart, stationEnd, bottomY, topY, polygon, ...fields },
    swatch(finish.palette, seed, finish.scale ?? 1));
  const shared = plan.kind === 'dryStone' && plan.copingStyle === 'flat';
  const detailed = [];
  if (!low || shared) for (const [i, p] of polygon.entries()) {
    detailed.push(p, mix(p, polygon[(i + 1) % polygon.length], 0.30 + random(seed + i * 41)() * 0.4));
  }
  const ring = (side, simple, bounds) => {
    const outline = simple ? polygon : detailed;
    const rng = random(hash(seed + side * 111));
    const core = [], shoulder = [], face = [];
    const depth = 1 - rng() * rough * 0.13;
    const sample = bounds && new Vector3();
    function stonePoint(points, p, t, tone) {
      const { x, z } = at(p.s, side * width * t / 2);
      if (bounds) return bounds.expandByPoint(sample.set(x, p.y, z));
      const v = new Vector3(x, p.y, z);
      v.tone = tone;
      if (points) points.push(v);
      return v;
    }
    for (const [i, p] of outline.entries()) {
      const distance = Math.hypot(center.s - p.s, center.y - p.y);
      const corner = simple || !(i & 1);
      const retreat = Math.min(0.35, (finish.gap / 2 + (corner ? 0.004 : 0.001)) / Math.max(distance, 0.01));
      const chip = (corner ? 0.075 + rng() * 0.19 : rng() * 0.09) * rough;
      const cut = Math.min(0.48, retreat + chip);
      stonePoint(core, p, 0.60, 0.29);
      if (!simple) {
        stonePoint(shoulder, mix(p, center, cut * 0.49), depth * (0.87 + rng() * 0.045), 0.72 + rng() * 0.10);
      }
      stonePoint(face, mix(p, center, cut), depth * (0.98 + (rng() - 0.5) * 0.095 * rough), 0.96 + rng() * 0.08);
    }
    const peak = stonePoint(null, center, depth * (1.005 + rng() * rough * 0.048), 1.04);
    if (bounds) return;
    // Soften the broad face inside each individual bevel only. A shared
    // center normal avoids a conspicuous star of triangular highlights.
    peak.normal = new Vector3();
    const normals = face.map((p, i) => {
      const n = new Vector3().subVectors(p, peak)
        .cross(new Vector3().subVectors(face[(i + 1) % face.length], peak)).multiplyScalar(side);
      peak.normal.add(n);
      return n;
    });
    peak.normal.normalize();
    for (let i = 0; i < face.length; i++) {
      face[i].normal = new Vector3().addVectors(normals[i], normals[(i + face.length - 1) % face.length]).normalize();
    }
    const rings = simple ? [core, face] : [core, shoulder, face];
    for (let k = 0; k < outline.length; k++) {
      const j = (k + 1) % outline.length;
      const a = side > 0 ? k : j, b = side > 0 ? j : k;
      for (let l = 1; l < rings.length; l++) {
        const inner = rings[l - 1], outer = rings[l];
        batch.quad(inner[a], inner[b], outer[b], outer[a], 0.96);
      }
      batch.tri(peak, face[a], face[b], 1, 0.72);
    }
    return core;
  };
  const back = ring(-1, low), front = ring(1, low);
  for (let i = 0; i < back.length; i++) {
    const j = (i + 1) % back.length;
    batch.quad(back[i], back[j], front[j], front[i]);
  }
  // Chipped faces can move a broad-phase box by centimetres on a return.
  // Include the other detail's profile without building its mesh or normals.
  if (shared) {
    const box = batch.part.bounds.clone();
    ring(-1, !low, box);
    ring(1, !low, box);
    batch.part.colliderBounds = box;
  }
}

// Coalesce neighboring support samples at the same level. On a closed path
// a run may extend through station zero, avoiding a continuous vertical seam.
export function spans(cells, key, closed, length) {
  const result = [];
  for (const c of cells) {
    const value = key(c);
    const prev = result.at(-1);
    if (prev?.value === value) {
      prev.to = c.to;
      prev.low = Math.min(prev.low, c.low);
      prev.high = Math.max(prev.high, c.high);
    } else result.push({ value, from: c.from, to: c.to, low: c.low, high: c.high });
  }
  if (closed && result.length > 1 && result[0].value === result.at(-1).value) {
    const first = result.shift(), last = result.at(-1);
    last.to = first.to + length;
    last.low = Math.min(first.low, last.low);
    last.high = Math.max(first.high, last.high);
  }
  return result;
}

function wallSurvey(site, pitch, spacing) {
  const { plan } = site;
  const origin = site.ground(site.at(0));
  const n = Math.ceil(plan.length / spacing);
  let step = 0;
  const cells = Array.from({ length: n }, (_, i) => {
    const from = plan.length * i / n, to = plan.length * (i + 1) / n;
    const { low, high, center } = survey(site, from, to, plan.width / 2);
    const delta = (center - origin) / pitch - step;
    if (Math.abs(delta) > 0.72) step += Math.sign(delta) * Math.ceil(Math.abs(delta) - 0.72);
    return { from, to, low, high, step };
  });
  return { origin, cells };
}

function uprightCaps(site, run, y, height, seed) {
  const { plan } = site;
  const rng = random(seed);
  const cuts = strip(run.from, run.to, Math.max(0.095, height * 0.56), rng, 0.42, false);
  for (let i = 0; i < cuts.length - 1; i++) {
    const a = cuts[i], b = cuts[i + 1], w = b - a;
    const h = height * (0.78 + rng() * 0.40);
    const cell = [
      point(a, y), point(b, y), point(b - w * rng() * 0.14, y + h * (0.69 + 0.24 * rng())),
      point(a + w * (0.32 + 0.40 * rng()), y + h), point(a + w * rng() * 0.16, y + h * (0.65 + 0.28 * rng())),
    ];
    dressed(site, 'coping', cell, plan.width * (1 - plan.batter) + 0.06, hash(seed + i * 811),
      { bearingY: y }, { palette: fieldstone, gap: 0.003, rough: 1, scale: 1.04 });
  }
}

const jointTolerance = 1e-6;
const minimumSlab = 0.02 + jointTolerance; // two full 10 mm chamfers

function flatCopingDimensions(plan, options) {
  const thickness = options.capThickness === undefined ? 0.11 : options.capThickness;
  const overhang = options.capOverhang === undefined ? 0.05 : options.capOverhang;
  if (!Number.isFinite(thickness)) throw new TypeError('Expected a finite cap thickness in metres.');
  if (thickness < 0.05 || thickness > 0.24)
    throw new RangeError('Choose a flat coping thickness between 0.05 and 0.24 m.');
  if (!Number.isFinite(overhang)) throw new TypeError('Expected a finite cap overhang in metres.');
  if (overhang < 0 || overhang > Math.min(0.16, plan.width * 0.5))
    throw new RangeError('Choose a flat coping overhang between 0 and half the wall width, up to 0.16 m.');
  if (thickness > plan.height * 0.45)
    throw new RangeError('Keep flat coping thinner than 45% of the dry-stone wall height.');
  const { capStations, capLength } = options;
  if (capStations !== undefined && capLength !== undefined)
    throw new RangeError('Choose either capStations or capLength for flat coping.');
  if (capLength !== undefined && (!Number.isFinite(capLength) || capLength < 0.03))
    throw new RangeError('capLength must be a finite target length of at least 0.03 m.');
  if (capStations !== undefined) {
    if (!Array.isArray(capStations)) throw new TypeError('Expected an array of capStations in metres.');
    let last = 0;
    for (const s of capStations) {
      if (!Number.isFinite(s) || s <= last || s >= plan.length)
        throw new RangeError('capStations must be strictly increasing inside the wall length.');
      if (s - last <= minimumSlab || plan.length - s <= minimumSlab)
        throw new RangeError('Leave over 0.02 m between capStations and the ends of the wall for bevels.');
      last = s;
    }
  }
  return { thickness, overhang, width: plan.width + 2 * overhang, capStations, capLength };
}

// Bearing changes always cut the coping. A closed survey may have one
// continuous bearing across station zero, stored as a run ending past length.
function capCuts(plan, { from, to }, { capStations, capLength }) {
  const cuts = [from];
  if (capStations !== undefined) {
    const add = s => {
      if (s > from + jointTolerance && s < to - jointTolerance) cuts.push(s);
    };
    for (const s of capStations) add(s);
    if (plan.closed && to > plan.length + jointTolerance) {
      add(plan.length);
      for (const s of capStations) add(plan.length + s);
    }
  } else {
    const legacy = clamp(plan.blockLength * 2.15, 0.72, 1.22);
    const count = capLength === undefined ? Math.ceil((to - from) / legacy)
      : Math.max(1, Math.round((to - from) / capLength));
    for (let i = 1; i < count; i++) cuts.push(from + (to - from) * i / count);
  }
  cuts.push(to);
  return cuts;
}

// Check both diagonals. The top and bottom use different triangulations
// and a folded inside edge would reverse one of their faces.
function checkCapSection(points) {
  for (let i = 0; i < 4; i++) {
    const a = points[i], b = points[(i + 1) % 4], c = points[(i + 2) % 4];
    if (!((b.z - a.z) * (c.x - a.x) > (b.x - a.x) * (c.z - a.z)))
      throw new RangeError('The coping folds on the inside of the turn. Widen the curve or reduce capOverhang.');
  }
}

// Subdivide the sweep, never the member. Internal profiles share the side
// and bevel vertices, with no end faces or transverse chamfers inside a slab.
function flatCaps(site, run, section, dimensions, seed) {
  const { plan, at, member } = site;
  const { thickness, overhang, width, capStations, capLength } = dimensions;
  const measured = capStations !== undefined || capLength !== undefined;
  const curved = measured && plan.anchors.length > 2;
  const cuts = capCuts(plan, run, dimensions);
  const bottomY = run.topY, topY = bottomY + thickness;
  const bevel = Math.min(!measured && plan.detail === 'low' ? 0.006 : 0.010, thickness * 0.18, width * 0.035);
  // Measure the tangent over the wider cap, including both overhangs.
  // The tighter wall frame can turn its inner edge back on itself. Keep
  // the original end bearing where a return meets another wall.
  function edge(s, half) {
    if (!curved) return [at(s, -half), at(s, half)];
    const end = plan.closed ? Infinity : Math.min(s, plan.length - s);
    const bearing = Math.min(plan.length * .23, Math.max(.18, .41 * plan.width));
    const probe = Math.min(plan.closed ? plan.length * .23 : Infinity, .72 * width, bearing + end * .5);
    const a = at(s - probe), b = at(s + probe), p = at(s);
    const dx = b.x - a.x, dz = b.z - a.z, scale = half / Math.hypot(dx, dz);
    return [{ x: p.x + dz * scale, z: p.z - dx * scale },
      { x: p.x - dz * scale, z: p.z + dx * scale }];
  }
  function profile(s, inset) {
    const inside = edge(s + inset, width / 2 - bevel), outside = edge(s, width / 2);
    function pair(y, chamfer) {
      return (chamfer ? inside : outside).map(p => {
        const v = new Vector3(p.x, y, p.z);
        v.tone = y === bottomY ? 0.78 : y === topY ? 1.04 : 0.94;
        return v;
      });
    }
    return [pair(bottomY, true), pair(bottomY + bevel, false),
      pair(topY - bevel, false), pair(topY, true)];
  }

  for (let i = 0; i + 1 < cuts.length; i++) {
    const start = cuts[i], end = cuts[i + 1];
    if (end - start <= minimumSlab)
      throw new RangeError('Leave room for both bevels between capStations and bearing changes (over 0.02 m).');
    const stations = { stationStart: start, stationEnd: end };
    plan.crowns.push({ from: { ...at(start), y: topY }, to: { ...at(end), y: topY }, width,
      ...(measured ? stations : {}) });
    const batch = member('coping', { section, slab: i, ...stations, bottomY, topY, width,
      thickness, overhang }, swatch(fieldstone, hash(seed + i * 811), 1.04));
    const steps = curved ? Math.ceil((end - start) / 0.24) : 1;
    const loop = measured && plan.closed && end - start >= plan.length - jointTolerance;
    const origin = profile(start, loop ? 0 : bevel);
    let left = origin;
    for (let j = 1; j <= steps; j++) {
      const first = j === 1 && !loop, last = j === steps && !loop;
      const right = j < steps ? profile(start + (end - start) * j / steps, 0)
        : loop ? origin : profile(end, -bevel);
      const rings = left.map(([a, b], k) => [a, b, right[k][1], right[k][0]]);
      const bottom = rings[0], top = rings.at(-1);
      if (curved) {
        checkCapSection(top);
        checkCapSection(rings[1]);
      }
      batch.quad(bottom[3], bottom[2], bottom[1], bottom[0]);
      for (let layer = 1; layer < rings.length; layer++) {
        const lower = rings[layer - 1], upper = rings[layer];
        for (let edge = 0; edge < 4; edge++) {
          if ((edge === 0 && !first) || (edge === 2 && !last)) continue;
          const next = (edge + 1) % 4;
          batch.quad(lower[edge], lower[next], upper[next], upper[edge]);
        }
      }
      batch.quad(top[0], top[1], top[2], top[3]);
      left = right;
    }
  }
}

export function dryStone(site, options) {
  const { plan } = site;
  const batter = dimension(options.batter, 0.18, 0, 0.3);
  const target = dimension(options.courseHeight, 0.17, 0.10, 0.28);
  const blockLength = dimension(options.blockLength, 0.44, 0.24, 0.82);
  const coping = options.coping !== false;
  const flat = options.coping === 'flat';
  if (!flat && (options.capStations !== undefined || options.capLength !== undefined))
    throw new RangeError("capStations and capLength require dryStone with coping: 'flat'.");
  const flatDimensions = flat ? flatCopingDimensions(plan, options) : null;
  const cap = coping ? flat ? flatDimensions.thickness : Math.min(plan.height * 0.31, target * 1.36, 0.26) : 0;
  const body = plan.height - cap;
  const count = Math.max(2, Math.round(body / target)), pitch = body / count;
  const { origin, cells } = wallSurvey(site, pitch, Math.min(0.28, blockLength * 0.6));
  const beds = strip(0, body, pitch, random(plan.seed + 11), 0.24, false);
  const bed = n => origin + Math.floor(n / count) * body + beds[(n % count + count) % count];
  for (const c of cells) {
    c.first = Math.floor((c.low - origin - 0.045) / pitch);
    if (bed(c.first) > c.low - 0.045) c.first--;
    c.last = c.step + count;
  }
  const first = Math.min(...cells.map(c => c.first)), last = Math.max(...cells.map(c => c.last));
  if (last - first > 1800) throw new RangeError('This terrain change is too large for dry masonry.');
  Object.assign(plan, { batter, blockLength, courseHeight: pitch, coping, cells });
  if (flat) Object.assign(plan, { copingStyle: 'flat', capThickness: flatDimensions.thickness,
    capOverhang: flatDimensions.overhang, copingWidth: flatDimensions.width, crowns: [] });
  for (let row = first; row < last; row++) {
    const y0 = bed(row), y1 = bed(row + 1);
    const bands = spans(cells, c => row >= c.first && row < c.last, plan.closed, plan.length);
    for (const [index, run] of bands.entries()) {
      if (!run.value) continue;
      const key = hash(plan.seed + row * 7907 + index * 149);
      const rng = random(key);
      const periodic = plan.closed && bands.length === 1;
      const cuts = strip(run.from, run.to, blockLength * (0.86 + rng() * 0.28), rng, 0.48, periodic);
      const tilts = cuts.map((s, i) => i && i < cuts.length - 1
        ? (rng() - 0.5) * 0.37 * Math.min(s - cuts[i - 1], cuts[i + 1] - s) : 0);
      for (let i = 0; i < cuts.length - 1; i++) {
        const a = point(cuts[i], y0), b = point(cuts[i + 1], y0);
        const c = point(b.s + tilts[i + 1], y1), d = point(a.s + tilts[i], y1);
        const groundY = site.ground(site.at((a.s + b.s) / 2));
        const width = plan.width * (1 - batter * clamp(((y0 + y1) / 2 - groundY) / body, 0, 1));
        const seed = hash(key + i * 379);
        const lay = (polygon, offset) => dressed(site, offset ? 'packing' : 'fieldstone', polygon,
          width, hash(seed + offset), { course: row, groundY },
          { palette: fieldstone, gap: 0.004, rough: 1, scale: offset ? 0.93 : 1 });
        if (rng() < 0.27 && y1 - y0 > 0.125 && b.s - a.s > 0.24) {
          const l = mix(a, d, 0.32 + 0.36 * rng()), r = mix(b, c, 0.32 + 0.36 * rng());
          lay([a, b, r, l], 1);
          if (rng() < 0.46 && b.s - a.s > 0.38) {
            const m = mix(l, r, 0.38 + rng() * 0.24), n = mix(d, c, 0.38 + rng() * 0.24);
            lay([l, m, n, d], 2); lay([m, r, c, n], 3);
          } else lay([l, r, c, d], 2);
        } else lay([a, b, c, d], 0);
      }
    }
  }
  plan.sections = spans(cells, c => c.last, plan.closed, plan.length);
  for (const [i, run] of plan.sections.entries()) {
    run.topY = bed(run.value);
    if (flat) flatCaps(site, run, i, flatDimensions, hash(plan.seed + i * 5431));
    else if (coping) uprightCaps(site, run, run.topY, cap, hash(plan.seed + i * 5431));
  }
  if (flat && (options.capStations !== undefined || options.capLength !== undefined)) {
    plan.capStations = plan.crowns.map(c => c.stationStart % plan.length)
      .filter(s => s > jointTolerance).sort((a, b) => a - b);
    if (options.capLength !== undefined) plan.capLength = options.capLength;
  }
}

// Clip against the perpendicular bisector of two sites in the wall elevation.
// The same plane belongs to both neighbors, including on a stepped section.
function clip(polygon, p, q) {
  const ds = q.s - p.s, dy = (q.y - p.y) * 1.32;
  const midS = (p.s + q.s) / 2, midY = (p.y + q.y) / 2;
  const out = [];
  let a = polygon.at(-1), da = (a.s - midS) * ds + (a.y - midY) * dy;
  for (const b of polygon) {
    const db = (b.s - midS) * ds + (b.y - midY) * dy;
    if ((da <= 0) !== (db <= 0)) out.push(mix(a, b, da / (da - db)));
    if (db <= 0) out.push(b);
    a = b; da = db;
  }
  return out;
}

export function stoneCells(left, right, base, crest, size, seed, visit) {
  const rng = random(seed);
  const nx = Math.max(1, Math.round((right - left) / size));
  const ny = Math.max(1, Math.round((crest - base) / (size * 0.79)));
  if (nx * ny > 5200) throw new RangeError('Use larger blocks or a shorter polygonal wall.');
  const dx = (right - left) / nx, dy = (crest - base) / ny;
  const sites = [];
  for (let y = 0; y < ny; y++) for (let x = 0; x < nx; x++) {
    sites.push(point(left + (x + 0.5 + 0.78 * (rng() - 0.5)) * dx,
      base + (y + 0.5 + 0.80 * (rng() - 0.5)) * dy));
  }
  const frame = [point(left, base), point(right, base), point(right, crest), point(left, crest)];
  for (const [index, p] of sites.entries()) {
    let polygon = frame;
    const x = index % nx, y = Math.floor(index / nx);
    for (let j = Math.max(0, y - 3); j <= Math.min(ny - 1, y + 3); j++) {
      for (let i = Math.max(0, x - 3); i <= Math.min(nx - 1, x + 3); i++) {
        const q = sites[j * nx + i];
        if (p !== q) polygon = clip(polygon, p, q);
      }
    }
    const clean = polygon.filter((a, i) => {
      const b = polygon[(i + 1) % polygon.length];
      return Math.hypot(a.s - b.s, a.y - b.y) > 0.00006;
    });
    visit(clean, hash(seed + index * 641));
  }
}

export function polygonal(site, options) {
  const { plan } = site;
  const size = dimension(options.stoneSize, 0.48, 0.24, 0.85);
  const gap = dimension(options.gap, 0.012, 0.002, 0.032);
  const coping = options.coping !== false;
  const cap = coping ? Math.min(0.14, size * 0.24, plan.height * 0.20) : 0;
  const pitch = clamp(size * 0.68, 0.18, 0.38);
  const { origin, cells } = wallSurvey(site, pitch, size * 0.70);
  const sections = spans(cells, c => c.step, plan.closed, plan.length);
  Object.assign(plan, { stoneSize: size, gap, coping, sections });
  for (const [i, run] of sections.entries()) {
    const key = hash(plan.seed + i * 733);
    const base = run.low - 0.08, top = origin + run.value * pitch + plan.height - cap;
    run.baseY = base; run.topY = top;
    stoneCells(run.from, run.to, base, top, size, key, (polygon, seed) => {
      dressed(site, 'polygon', polygon, plan.width, seed, { section: i }, { palette: limestone, rough: 0.44, gap });
    });
    if (!coping) continue;
    const cuts = strip(run.from, run.to, size * 1.25, random(key + 211), 0.19, false);
    for (let k = 0; k < cuts.length - 1; k++) {
      const a = cuts[k], b = cuts[k + 1];
      dressed(site, 'coping', [point(a, top), point(b, top), point(b, top + cap), point(a, top + cap)],
        plan.width + 0.075, hash(key + k * 13), { section: i, bearingY: top },
        { palette: limestone, rough: 0.22, gap: 0.004, scale: 1.10 });
    }
  }
}
