import { createArcTable, resamplePolyline, sampleArc } from './path-layout.js';
import { section, walkPlate } from './walkways.js';
import { tragstuetzenStaerke } from './holzbau.js';

const finite = (value, fallback) => (Number.isFinite(Number(value)) ? Number(value) : fallback);
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

export const MAX_AUFSTAENDERUNG = 3;

// Project each corner onto the opposite cut normal. This measures the shorter
// run on a bend and also catches a fold on the inside of a tight turn.
function plateRun(a, b, width) {
  const project = ([l, r], p) => ((r.z - l.z) * (p.x - l.x) - (r.x - l.x) * (p.z - l.z)) / width;
  return Math.min(project(a, b[0]), project(a, b[1]), -project(b, a[0]), -project(b, a[1]));
}

// A joint inside a plank span lies on the same ruled patch as the walk
// collider. Re-sampling the bend tangent at the joint can turn the inside
// edge backwards, especially at staggered splices on a tight curve.
function between(a, b, t) {
  const at = (p, q) => ({
    x: p.x + (q.x - p.x) * t, y: p.y + (q.y - p.y) * t, z: p.z + (q.z - p.z) * t
  });
  return [at(a[0], b[0]), at(a[1], b[1])];
}

// The two envelopes are independent. The bed controls post lengths and the
// minimum dry-land stand-off. Water can only raise the walking surface.
function shoreProfile(plan, table, cuts, width, deckRise, groundAt, gap, boardLanes, boardRun) {
  const { waterAt, freeboard = 0.45, maxGrade = 0.14 } = plan;
  for (const [key, value] of Object.entries({ freeboard, maxGrade })) {
    if (!Number.isFinite(value) || value < 0) throw new RangeError(key + ' must be finite and non-negative.');
  }
  if (!waterAt && plan.maxGrade === undefined) return null;

  const n = cuts.length - 1, pitch = table.totalLength / n;
  const lanes = 2 * Math.ceil(width / 0.6); // both edges and centre, at most 30 cm apart
  const offsets = Array.from({ length: lanes + 1 }, (_, j) => j / lanes);
  const ends = new Set(offsets);
  for (let j = 0; j < boardLanes; j++) {
    ends.add(j / boardLanes + gap / (2 * width));
    ends.add((j + 1) / boardLanes - gap / (2 * width));
  }
  const edges = [...ends];
  let wet = false;
  function floor([left, right], samples) {
    let high = -Infinity;
    for (const t of samples) {
      const x = left.x + (right.x - left.x) * t;
      const z = left.z + (right.z - left.z) * t;
      high = Math.max(high, groundAt({ x, z }) + deckRise);
      const water = waterAt ? waterAt(x, z) : null;
      if (water !== null) {
        wet = true;
        high = Math.max(high, water + freeboard);
      }
    }
    return high;
  }
  const floors = cuts.map(cut => floor(cut, edges));
  const heights = floors.slice();
  // A board can straddle the water mask even when both ends are on land.
  // Solve the chord inequality at interior probes and at the real board ends
  // around each gap. Raising the high end as well as the low one by the same
  // amount would produce a hump proportional to the depth of a masked river.
  const count = Math.max(2, Math.ceil(pitch / 0.12));
  const probes = Array.from({ length: count - 1 }, (_, j) => (j + 1) / count);
  if (gap && !boardLanes) probes.push(gap / (2 * pitch), 1 - gap / (2 * pitch));
  const protect = (i, f, samples) => {
    const target = floor(between(cuts[i], cuts[i + 1], f), samples);
    const a = floors[i], b = floors[i + 1];
    const shortfall = target - (a + f * (b - a));
    if (shortfall <= 1e-10) return;
    heights[i] = Math.max(heights[i], Math.min(target, a + shortfall / (1 - f)));
    heights[i + 1] = Math.max(heights[i + 1], Math.min(target, b + shortfall / f));
  };
  for (let i = 0; i < n; i++) {
    for (const f of probes) protect(i, f, offsets);
  }
  if (boardLanes) {
    // Three staggered runs. Survey the actual cut edges as well as the
    // standard stations, e.g. when only one plank corner enters a water mask.
    for (let s = 0; s <= table.totalLength + gap; s += boardRun / 3) {
      for (const d of gap ? [-gap / 2, gap / 2] : [0]) {
        const t = (s + d) / pitch, i = Math.floor(t);
        if (i >= 0 && i < n && t > i) protect(i, t - i, edges);
      }
    }
  }
  if (!wet && plan.maxGrade === undefined) return null;
  const runs = cuts.slice(1).map((b, i) => plateRun(cuts[i], b, width));
  // Least grade-limited majorant. A second pass propagates the winning shore
  // elevation around the shared seam of a closed boardwalk.
  for (let pass = 0; pass < (table.closed ? 2 : 1); pass++) {
    if (table.closed) heights[0] = heights[n] = Math.max(heights[0], heights[n]);
    for (let i = 1; i <= n; i++) heights[i] = Math.max(heights[i], heights[i - 1] - maxGrade * runs[i - 1]);
    for (let i = n - 1; i >= 0; i--) heights[i] = Math.max(heights[i], heights[i + 1] - maxGrade * runs[i]);
  }
  return heights;
}

export function interpolateConstructionProfile(points, profile, point, fallback) {
  if (!profile?.length || !points?.length || points.length !== profile.length) return fallback;
  let nearest = 0;
  let nearestDistance = Infinity;
  for (let index = 0; index < points.length; index += 1) {
    const distance = (points[index].x - point.x) ** 2 + (points[index].z - point.z) ** 2;
    if (distance < nearestDistance) {
      nearestDistance = distance;
      nearest = index;
    }
  }
  if (points.length < 2) return finite(profile[0], fallback);
  const neighbour = nearest === 0 ? 1
    : nearest === points.length - 1 ? points.length - 2
      : ((points[nearest - 1].x - point.x) ** 2 + (points[nearest - 1].z - point.z) ** 2)
        < ((points[nearest + 1].x - point.x) ** 2 + (points[nearest + 1].z - point.z) ** 2)
        ? nearest - 1 : nearest + 1;
  const a = points[nearest];
  const b = points[neighbour];
  const dx = b.x - a.x;
  const dz = b.z - a.z;
  const lengthSquared = dx * dx + dz * dz;
  if (!(lengthSquared > 1e-9)) return finite(profile[nearest], fallback);
  const fraction = clamp(((point.x - a.x) * dx + (point.z - a.z) * dz) / lengthSquared, 0, 1);
  return finite(profile[nearest], fallback) + (finite(profile[neighbour], fallback) - finite(profile[nearest], fallback)) * fraction;
}

export function createBoardwalkConstructionPlan(plan) {
  const points = resamplePolyline(plan?.adapted?.points || [], 0.16);
  if (points.length < 2) return null;
  const arcTable = createArcTable(points);
  arcTable.closed = !!plan.closed;
  const totalLength = arcTable.totalLength;
  if (!(totalLength > 0.3)) return null;

  const settings = plan?.settings || {};
  const width = clamp(finite(settings.width, 1.2), 0.5, 4);
  const deckRise = clamp(finite(settings.deckRise, 0.16), 0.04, MAX_AUFSTAENDERUNG);
  const plankWidth = clamp(finite(settings.plankWidth, 0.14), 0.06, 0.35);
  const plankGap = clamp(finite(settings.plankGap, 0.012), 0, 0.06);
  const plankThickness = clamp(plankWidth * 0.28, 0.02, 0.08);
  const postSpacingTarget = clamp(finite(settings.postSpacing, 1.8), 0.8, 4);
  const bays = Math.max(1, Math.round(totalLength / postSpacingTarget));
  const supportPoints = plan.compilerReadyPoints || plan.adapted?.points || [];
  const supportProfile = plan.supportProfile || [];
  const groundProfile = plan.groundProfile || supportProfile;
  const fallbackHeight = finite(plan.startY, 0);
  const terrainAt = typeof plan.terrainAt === 'function' ? plan.terrainAt : null;
  const dryTopAt = point => interpolateConstructionProfile(supportPoints, supportProfile, point, fallbackHeight) + deckRise;
  const profileGroundAt = point => interpolateConstructionProfile(supportPoints, groundProfile, point, fallbackHeight);
  const groundAt = point => {
    if (!terrainAt) return profileGroundAt(point);
    const value = Number(terrainAt(point.x, point.z));
    return Number.isFinite(value) ? value : profileGroundAt(point);
  };

  const along = settings.deckPattern === 'laengs';
  const boardLanes = along ? Math.max(2, Math.round(width / (plankWidth + plankGap))) : 0;
  const boardRun = clamp(totalLength, 1.4, 4);
  const postSize = Math.min(tragstuetzenStaerke(), width * 0.32);
  const halfSpan = width / 2 - postSize * 0.7;
  const joistGaps = along ? 1 : Math.max(1, Math.ceil(2 * halfSpan / 0.90));
  const joistHeight = clamp(Math.max(width * 0.13, postSpacingTarget / 15), 0.13, 0.30);
  const sleeperHeight = along ? Math.max(0.10, width / 20) : 0;
  const bearerHeight = joistGaps > 1 ? Math.max(0.14, width / 20) : 0;
  const below = plankThickness + sleeperHeight + joistHeight + bearerHeight;
  const count = along ? Math.ceil(totalLength / 0.16) : Math.max(2, Math.floor(totalLength / (plankWidth + plankGap)));
  const pitch = totalLength / count;
  const sections = () => Array.from({ length: count + 1 }, (_, i) => section(arcTable, width, i * pitch, 0));
  const folded = (cut, i, all) => i > 0 && plateRun(all[i - 1], cut, width) <= 1e-6;
  let cuts = sections();
  if (cuts.some(folded)) {
    arcTable.tangentWindow = clamp(width * 0.34, 0.55, 1.10);
    cuts = sections();
    if (cuts.some(folded)) throw new RangeError('This curve folds the inside deck edge. Widen the turn.');
  }
  const heights = shoreProfile(plan, arcTable, cuts, width, deckRise, groundAt, plankGap, boardLanes, boardRun);
  const surfaces = [];
  cuts.forEach((cut, i) => {
    const y = heights ? heights[i] : dryTopAt(sampleArc(arcTable, i * pitch));
    cut[0].y = cut[1].y = y;
    // A transverse plate maps to one real board. A longitudinal plate spans
    // several staggered planks, so it has no unique part ID.
    if (i) surfaces.push({ ...walkPlate('deck', along ? undefined : 'board-' + (i - 1), cuts[i - 1], cut), below });
  });
  const lift = typeof plan.deckLift === 'function' ? plan.deckLift(surfaces, below) : plan.deckLift ?? 0;
  if (!Number.isFinite(lift) || lift < 0) throw new RangeError('Deck lift must be finite and non-negative.');
  if (lift) for (const cut of cuts) for (const p of cut) p.y += lift;
  const cutAt = heights && (station => {
    const t = clamp(station / pitch, 0, count);
    const i = Math.min(count - 1, Math.floor(t));
    return between(cuts[i], cuts[i + 1], t - i);
  });
  const deckTopAt = (point, station) => cutAt ? cutAt(station)[0].y : dryTopAt(point) + lift;
  // The outside of a loop can be much longer than its centreline. A brace
  // spans up to 1.35 m vertically and at most 18 times its 30 cm section.
  // Add a frame locally only when a real outer chord needs it.
  const postStations = [0];
  const addBay = (a, b) => {
    if (cutAt && b - a >= 1.6) {
      const start = cutAt(a), end = cutAt(b);
      if (start.some((p, i) => Math.hypot(p.x - end[i].x, p.z - end[i].z, 1.35 + Math.abs(p.y - end[i].y)) > 5.4)) {
        addBay(a, (a + b) / 2);
        addBay((a + b) / 2, b);
        return;
      }
    }
    postStations.push(b);
  };
  for (let i = 1; i <= bays; i++) addBay(postStations.at(-1), Math.min(totalLength, i * (totalLength / bays)));
  const fieldCount = postStations.length - 1;

  return {
    points,
    arcTable,
    totalLength,
    width,
    deckRise,
    plankWidth,
    plankGap,
    plankThickness,
    deckPattern: settings.deckPattern === 'laengs' ? 'laengs' : 'quer',
    postSpacingTarget,
    fieldCount,
    postSpacing: totalLength / fieldCount,
    postStations,
    supportPoints,
    supportProfile,
    groundProfile,
    fallbackHeight,
    deckTopAt,
    surfaces,
    pitch,
    boardLanes, boardRun,
    postSize, halfSpan, joistGaps, joistHeight, sleeperHeight, bearerHeight,
    cutAt,
    groundAt,
    seed: finite(settings.seed, 1),
    hueVariation: clamp(finite(settings.hueVariationDeg, 6), 0, 20) / 20
  };
}
