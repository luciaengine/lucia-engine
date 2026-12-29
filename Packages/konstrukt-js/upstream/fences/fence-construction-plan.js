import { createArcTable, resamplePolyline, sampleArc } from '../timber/path-layout.js';

const finite = (value, fallback) => (Number.isFinite(Number(value)) ? Number(value) : fallback);
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

export const FENCE_MAX_RAKE_M = 0.18;
export const FENCE_MIN_FIELD_M = 0.7;

export function createFenceConstructionPlan(plan, {
  supportAtPoint = () => finite(plan?.startY, 0),
  fenceTypes = []
} = {}) {
  const points = resamplePolyline(plan?.adapted?.points || [], 0.12);
  if (points.length < 2) return null;
  const arcTable = createArcTable(points);
  const totalLength = arcTable.totalLength;
  if (!(totalLength > 0.2)) return null;

  const settings = plan?.settings || {};
  const height = clamp(finite(settings.height, 1.1), 0.3, 2.4);
  const postStrength = clamp(finite(settings.width, 0.1), 0.06, 0.16);
  const targetPostSpacing = clamp(finite(settings.postSpacing, 1.8), 0.8, 3.0);
  const foundationDepth = Math.max(0.05, finite(settings.foundationDepth, 0.25));
  const fenceType = fenceTypes.includes(settings.fenceType) ? settings.fenceType : 'latte';
  let railCount = clamp(Math.round(finite(settings.railCount, 2)), 0, 4);
  if (fenceType === 'sichtschutz' || fenceType === 'seil') railCount = 0;
  if (fenceType === 'querstab') railCount = clamp(railCount * 3, 4, 12);

  const picketGap = fenceType === 'staket'
    ? clamp(finite(settings.picketGap, 0.075) * 0.55, 0.02, 0.4)
    : clamp(finite(settings.picketGap, 0.075), 0, 0.4);
  const picketWidth = fenceType === 'staket'
    ? clamp(finite(settings.picketWidth, 0.075) * 0.62, 0.03, 0.18)
    : clamp(finite(settings.picketWidth, 0.075), 0.04, 0.18);

  const gates = planFenceGates(settings.openings, totalLength);
  // A leaf spans the chord between its jambs. Intermediate bend posts would
  // block the opening and split it into smaller, non-rendered panels.
  const cornerStations = findCornerStations(points).filter(s =>
    !gates.some(g => s > g.from - postStrength && s < g.to + postStrength));
  const postStations = densifyFenceStationsOnTerrain(
    rasterFenceStations(totalLength, cornerStations, targetPostSpacing, gates),
    arcTable,
    supportAtPoint,
    gates
  );
  const fields = postStations.slice(0, -1).map((from, index) => {
    const to = postStations[index + 1];
    return {
      index,
      from,
      to,
      length: to - from,
      isGate: gates.some(gate => (from + to) * 0.5 > gate.from + 1e-6 && (from + to) * 0.5 < gate.to - 1e-6)
    };
  });

  return {
    points,
    arcTable,
    totalLength,
    height,
    postStrength,
    targetPostSpacing,
    foundationDepth,
    fenceType,
    railCount,
    picketGap,
    picketWidth,
    seed: finite(settings.seed, 1),
    cornerStations,
    gates,
    postStations,
    fields,
    postSpacing: totalLength / Math.max(1, fields.length)
  };
}

export function planFenceGates(source, totalLength) {
  if (!Array.isArray(source) || !source.length) return [];
  const result = [];
  for (const entry of source) {
    const width = clamp(finite(entry?.widthM, 1), 0.6, 6);
    const half = width * 0.5;
    if (!(totalLength > width + 0.4)) continue;
    const center = clamp(finite(entry?.atM, totalLength * 0.5), half + 0.15, totalLength - half - 0.15);
    result.push({
      center,
      width,
      from: center - half,
      to: center + half,
      leafMode: ['none', 'closed', 'open'].includes(entry?.leafMode) ? entry.leafMode : 'none',
      swingDeg: clamp(finite(entry?.swingDeg, 68), -110, 110)
    });
  }
  result.sort((a, b) => a.from - b.from);
  const accepted = [];
  for (const entry of result) {
    if (!accepted.length || entry.from > accepted.at(-1).to + 0.05) accepted.push(entry);
  }
  return accepted;
}

export function findCornerStations(points) {
  const window = 3;
  const stations = [0];
  for (let index = 1; index < points.length; index += 1) {
    stations.push(stations[index - 1] + Math.hypot(points[index].x - points[index - 1].x, points[index].z - points[index - 1].z));
  }
  const totalLength = stations.at(-1) || 0;
  const hits = [];
  for (let index = window; index < points.length - window; index += 1) {
    const a = points[index - window];
    const b = points[index];
    const c = points[index + window];
    const incoming = { x: b.x - a.x, z: b.z - a.z };
    const outgoing = { x: c.x - b.x, z: c.z - b.z };
    const incomingLength = Math.hypot(incoming.x, incoming.z);
    const outgoingLength = Math.hypot(outgoing.x, outgoing.z);
    if (!(incomingLength > 1e-6) || !(outgoingLength > 1e-6)) continue;
    const cosine = clamp((incoming.x * outgoing.x + incoming.z * outgoing.z) / (incomingLength * outgoingLength), -1, 1);
    const degrees = Math.acos(cosine) * 180 / Math.PI;
    if (degrees >= 32) hits.push({ station: stations[index], degrees });
  }
  const corners = [];
  for (const hit of hits) {
    const last = corners.at(-1);
    if (last && hit.station - last.station < 0.45) {
      if (hit.degrees > last.degrees) corners[corners.length - 1] = hit;
    } else {
      corners.push(hit);
    }
  }
  return corners.map(entry => entry.station).filter(station => station > 0.25 && station < totalLength - 0.25);
}

export function densifyFenceStationsOnTerrain(stations, arcTable, heightAt, gates = []) {
  const isGate = (from, to) => gates.some(gate => from >= gate.from - 1e-6 && to <= gate.to + 1e-6);
  let current = stations.slice();
  for (let round = 0; round < 4; round += 1) {
    const next = [current[0]];
    let split = false;
    for (let index = 1; index < current.length; index += 1) {
      const from = current[index - 1];
      const to = current[index];
      const length = to - from;
      if (length >= FENCE_MIN_FIELD_M * 2 && !isGate(from, to)) {
        const heightFrom = heightAt(sampleArc(arcTable, from));
        const heightTo = heightAt(sampleArc(arcTable, to));
        let largestDeviation = 0;
        let splitAt = (from + to) * 0.5;
        const steps = Math.max(4, Math.ceil(length / 0.25));
        for (let step = 1; step < steps; step += 1) {
          const station = from + (length * step) / steps;
          const linearHeight = heightFrom + (heightTo - heightFrom) * (step / steps);
          const deviation = Math.abs(heightAt(sampleArc(arcTable, station)) - linearHeight);
          if (deviation > largestDeviation) {
            largestDeviation = deviation;
            splitAt = station;
          }
        }
        if (largestDeviation > FENCE_MAX_RAKE_M) {
          next.push(clamp(splitAt, from + FENCE_MIN_FIELD_M, to - FENCE_MIN_FIELD_M));
          split = true;
        }
      }
      next.push(to);
    }
    current = next;
    if (!split) break;
  }
  return current;
}

export function rasterFenceStations(totalLength, corners, targetSpacing, gates = []) {
  const gateEdges = gates.flatMap(gate => [gate.from, gate.to]);
  const fixed = [0, ...corners, ...gateEdges, totalLength]
    .filter(station => station >= 0 && station <= totalLength)
    .sort((a, b) => a - b)
    .filter((station, index, all) => index === 0 || station - all[index - 1] > 0.02);
  const stations = [0];
  for (let index = 1; index < fixed.length; index += 1) {
    const length = fixed[index] - fixed[index - 1];
    if (!(length > 1e-6)) continue;
    const gateField = gates.some(gate => Math.abs(fixed[index - 1] - gate.from) < 1e-6 && Math.abs(fixed[index] - gate.to) < 1e-6);
    const fieldCount = gateField ? 1 : Math.max(1, Math.round(length / targetSpacing));
    for (let field = 1; field <= fieldCount; field += 1) {
      stations.push(fixed[index - 1] + (length * field) / fieldCount);
    }
  }
  return stations;
}
