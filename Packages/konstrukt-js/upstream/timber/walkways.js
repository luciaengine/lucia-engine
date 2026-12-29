import { sampleArc, tangentArc } from './path-layout.js';

// Each end of a walking plate is the same cut used by the timber compiler.
// Adjacent plates meet at the centre of a drainage joint. A character can cross
// the joint even if a downward ray would pass between the two boards.
export function section(table, width, station, y) {
  const c = sampleArc(table, station);
  const t = tangentArc(table, station);
  return [-width / 2, width / 2].map(d => ({ x: c.x - t.z * d, y, z: c.z + t.x * d }));
}

export function walkPlate(role, id, a, b) {
  return { id, role, points: [a[0], b[0], b[1], a[1]] };
}

export function walkAccess(surfaces, parts, closed, descending) {
  if (descending) {
    surfaces.reverse();
    for (const plate of surfaces) {
      const [a, b, c, d] = plate.points;
      plate.points = [c, d, a, b];
    }
  }
  const connectors = [];
  if (!closed) {
    const socket = (id, left, right, sign) => {
      const x = right.z - left.z, z = left.x - right.x;
      const width = Math.hypot(x, z);
      connectors.push({
        id, width, direction: { x: sign * x / width, y: 0, z: sign * z / width },
        position: { x: (left.x + right.x) / 2, y: left.y, z: (left.z + right.z) / 2 }
      });
    };
    const start = surfaces[0].points, end = surfaces.at(-1).points;
    socket('start', start[0], start[3], -1);
    socket('end', end[1], end[2], 1);
  }
  const footings = [];
  for (const p of parts) {
    if ((p.role !== 'pile' && p.role !== 'upright') || p.groundY === undefined) continue;
    footings.push({ id: p.id, position: { ...p.from, y: p.groundY }, embed: p.groundY - p.from.y });
  }
  return { surfaces, connectors, footings };
}
