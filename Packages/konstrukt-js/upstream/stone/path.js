import { CatmullRomCurve3, Vector3 } from 'three';

// Construction centerline, adapted from the Garden Designer path layout solver.
// The first and last authored anchors must survive the pointer noise filter.
const EPSILON = 1e-6;

export function simplifyPaintStroke(points, width = 0.72) {
  const result = [];
  let removedPoints = 0;
  for (const point of points) {
    if (result.length && distance(point, result.at(-1)) < Math.max(0.025, width * 0.045)) {
      removedPoints += 1;
      continue;
    }
    result.push({ x: point.x, z: point.z });
  }
  if (result.length > 1) result[result.length - 1] = { ...points.at(-1) };
  return { points: result, removedPoints };
}

export function simplifyPolylineRdp(points, tolerance = 0.04) {
  if (!Array.isArray(points) || points.length <= 2) return (points || []).map(point => ({ ...point }));
  let maximumDistance = 0;
  let splitIndex = 0;
  for (let index = 1; index < points.length - 1; index += 1) {
    const distanceToSegment = pointSegmentDistance(points[index], points[0], points[points.length - 1]);
    if (distanceToSegment > maximumDistance) {
      maximumDistance = distanceToSegment;
      splitIndex = index;
    }
  }
  if (maximumDistance <= tolerance) return [{ ...points[0] }, { ...points[points.length - 1] }];
  const left = simplifyPolylineRdp(points.slice(0, splitIndex + 1), tolerance);
  const right = simplifyPolylineRdp(points.slice(splitIndex), tolerance);
  return [...left.slice(0, -1), ...right];
}

export function adaptPathToProfile(points, options = {}) {
  const width = options.width ?? 0.72;
  const strength = clamp(options.strength ?? 0.78, 0, 1);
  const iterations = Math.round(2 + strength * 7);
  const targetRadius = width * (0.52 + strength * 0.34);
  const maxOffset = width * (0.28 + strength * 0.42);
  const original = points.map(point => ({ ...point }));
  let adapted = original.map(point => ({ ...point }));
  let adjustedSamples = 0;
  for (let pass = 0; pass < iterations; pass += 1) {
    const next = adapted.map(point => ({ ...point }));
    for (let index = 2; index < adapted.length - 2; index += 1) {
      const a = adapted[index - 2]; const b = adapted[index]; const c = adapted[index + 2];
      const radius = circumradius(a, b, c);
      if (radius >= targetRadius) continue;
      const average = mix(adapted[index - 1], adapted[index + 1], 0.5);
      const pressure = clamp(1 - radius / targetRadius, 0, 1) * strength * 0.62;
      let candidate = mix(adapted[index], average, pressure);
      const offset = subtract(candidate, original[index]);
      const offsetLength = Math.hypot(offset.x, offset.z);
      if (offsetLength > maxOffset) candidate = add(original[index], scale(offset, maxOffset / offsetLength));
      next[index] = candidate;
      adjustedSamples += 1;
    }
    adapted = next;
  }
  let maximumOffset = 0;
  for (let index = 0; index < adapted.length; index += 1) maximumOffset = Math.max(maximumOffset, distance(adapted[index], original[index]));
  return { points: adapted, original, diagnostics: { adjustedSamples, maximumOffset, targetRadius } };
}

export function createArcTable(points) {
  const clean = points.filter((point, index) => index === 0 || distance(point, points[index - 1]) > EPSILON);
  const lengths = [0];
  for (let index = 1; index < clean.length; index += 1) lengths.push(lengths[index - 1] + distance(clean[index], clean[index - 1]));
  return { points: clean, lengths, totalLength: lengths.at(-1) || 0 };
}

function circumradius(a, b, c) {
  const twice = Math.abs(cross(subtract(b, a), subtract(c, a)));
  return twice < EPSILON ? Infinity : distance(a, b) * distance(b, c) * distance(c, a) / (2 * twice);
}
function pointSegmentDistance(point, a, b) {
  const ab = subtract(b, a), lengthSquared = ab.x * ab.x + ab.z * ab.z;
  if (lengthSquared < EPSILON) return distance(point, a);
  const t = clamp(((point.x - a.x) * ab.x + (point.z - a.z) * ab.z) / lengthSquared, 0, 1);
  return distance(point, add(a, scale(ab, t)));
}
function distance(a, b) { return Math.hypot(a.x - b.x, a.z - b.z); }
function add(a, b) { return { x: a.x + b.x, z: a.z + b.z }; }
function subtract(a, b) { return { x: a.x - b.x, z: a.z - b.z }; }
function scale(a, amount) { return { x: a.x * amount, z: a.z * amount }; }
function mix(a, b, t) { return { x: a.x + (b.x - a.x) * t, z: a.z + (b.z - a.z) * t }; }
function normalize(v) { const length = Math.hypot(v.x, v.z) || 1; return { x: v.x / length, z: v.z / length }; }
function cross(a, b) { return a.x * b.z - a.z * b.x; }
function clamp(value, min, max) { return Math.max(min, Math.min(max, value)); }

function sampleArc(table, s) {
  let low = 0, high = table.lengths.length - 1;
  while (low + 1 < high) {
    const mid = (low + high) >>> 1;
    if (table.lengths[mid] > s) high = mid;
    else low = mid;
  }
  const t = (s - table.lengths[low]) / (table.lengths[high] - table.lengths[low]);
  return mix(table.points[low], table.points[high], t);
}

export function preparePath(points, width) {
  if (!Array.isArray(points) || points.length < 2 || points.length > 8192 ||
    points.some(p => !Number.isFinite(p?.x) || !Number.isFinite(p?.z))) {
    throw new TypeError('Expected 2–8192 finite path points in the XZ plane.');
  }
  const cleaned = simplifyPaintStroke(points, width).points;
  const rawLength = createArcTable(cleaned).totalLength;
  if (rawLength < 0.18 || rawLength > 240) throw new RangeError('Use a path between 0.18 and 240 metres.');
  const closed = rawLength > width * 5 && distance(cleaned[0], cleaned.at(-1)) < Math.min(width * 0.25, 0.25);
  if (closed) cleaned[cleaned.length - 1] = { ...cleaned[0] };
  const anchors = simplifyPolylineRdp(cleaned, clamp(width * 0.055, 0.032, 0.14));
  const invalid = () => { throw new RangeError('The path folds into itself. Widen the turn or reduce the structure width.'); };
  if (closed && anchors.length < 4) invalid();
  if (anchors.length === 2) {
    const [a, b] = anchors, length = distance(a, b);
    if (length < 0.18) invalid();
    const dx = (b.x - a.x) / length, dz = (b.z - a.z) / length;
    return {
      anchors, closed, length,
      at(s, t = 0) { return { x: a.x + s * dx - t * dz, z: a.z + s * dz + t * dx }; }
    };
  }
  for (let i = 1; i + 1 < anchors.length; i++) {
    const a = normalize(subtract(anchors[i - 1], anchors[i]));
    const b = normalize(subtract(anchors[i + 1], anchors[i]));
    if (a.x * b.x + a.z * b.z > 0.94) invalid();
  }

  const knots = closed ? anchors.slice(0, -1) : anchors;
  const curve = new CatmullRomCurve3(knots.map(p => new Vector3(p.x, 0, p.z)), closed, 'centripetal');
  const segments = Math.max(12, Math.ceil(rawLength / Math.min(width * 0.14, 0.12)));
  curve.arcLengthDivisions = Math.max(200, segments);
  const dense = curve.getSpacedPoints(segments).map(({ x, z }) => ({ x, z }));
  const adapted = adaptPathToProfile(dense, { width, strength: 0.65 });
  const table = createArcTable(adapted.points);
  const length = table.totalLength;
  if (length < 0.18) invalid();
  const sample = s => sampleArc(table, closed ? ((s % length) + length) % length : clamp(s, 0, length));
  const probe = Math.min(length * 0.23, Math.max(0.18, width * 0.41));
  function at(s, offset = 0) {
    const center = sample(s);
    if (!offset) return center;
    const tangent = normalize(subtract(sample(s + probe), sample(s - probe)));
    return { x: center.x - offset * tangent.z, z: center.z + offset * tangent.x };
  }

  // A local kink is recoverable. A second, non-adjacent run inside the same
  // footprint cannot be tiled without overlapping the earlier work.
  const n = Math.ceil(length / (width * 0.36));
  const cells = new Map();
  for (let i = 0; i <= n; i++) {
    const point = at(length * i / n);
    const x = Math.floor(point.x / width), z = Math.floor(point.z / width);
    // A one-width grid bounds local comparisons even on very long runs.
    for (let dx = -1; dx <= 1; dx++) for (let dz = -1; dz <= 1; dz++) {
      const nearby = cells.get((x + dx) + ',' + (z + dz));
      if (!nearby) continue;
      for (const other of nearby) {
        const gap = (i - other.i) * length / n;
        if (gap < 1.65 * width || (closed && length - gap < 1.65 * width)) continue;
        if (distance(point, other.point) < width * 0.96) invalid();
      }
    }
    const key = x + ',' + z;
    if (!cells.has(key)) cells.set(key, []);
    cells.get(key).push({ point, i });
  }
  return { anchors, closed, length, at };
}
