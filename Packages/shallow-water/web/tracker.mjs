// Pure Three-free body tracker for automatic shallow-water deformation/splash/wake interaction.
export function createShallowWaterBodyTracker({
  center = { x: 0, y: 0, z: 0 },
  halfExtents = [4.5, 4.5],
  shape = 'ellipse',
  interactionHeightBand = 1.25,
  defaultRadius = 0.245,
} = {}) {
  const prevPositions = new Map();
  const minHalf = Math.min(Math.abs(halfExtents[0]), Math.abs(halfExtents[1]));

  function estimateRadius(obj) {
    if (typeof obj.userData?.shallowWaterRadius === 'number') {
      return obj.userData.shallowWaterRadius;
    }
    const geo = obj.geometry;
    if (geo) {
      if (!geo.boundingSphere && typeof geo.computeBoundingSphere === 'function') {
        geo.computeBoundingSphere();
      }
      const s = obj.scale ?? { x: 1, y: 1, z: 1 };
      const maxScale = Math.max(Math.abs(s.x), Math.abs(s.z));
      if (geo.boundingSphere) {
        return Math.max(0.05, geo.boundingSphere.radius * maxScale);
      }
    }
    return defaultRadius;
  }

  function insideFootprint(lx, lz, radius) {
    const hx = Math.max(0.5, Math.abs(halfExtents[0]));
    const hz = Math.max(0.5, Math.abs(halfExtents[1]));
    if (shape === 'rectangle') {
      return Math.abs(lx) <= hx + radius && Math.abs(lz) <= hz + radius;
    }
    const nx = lx / (hx + radius);
    const nz = lz / (hz + radius);
    return nx * nx + nz * nz <= 1.0;
  }

  function step(objects, dt, { onEnter, onMove } = {}) {
    const invDt = dt > 1e-4 ? 1 / dt : 60;
    const seen = new Set();
    let primaryBody = null;
    let bestDistSq = Infinity;

    for (const obj of objects) {
      if (!obj || obj.visible === false || obj.userData?.ignoreShallowWater) continue;
      const key = obj.uuid ?? obj.id ?? obj.name;
      if (key == null) continue;
      seen.add(key);

      const radius = estimateRadius(obj);
      if (radius > minHalf * 0.85) continue;

      const p = obj.position ?? { x: 0, y: 0, z: 0 };
      const lx = p.x - center.x;
      const ly = p.y - center.y;
      const lz = p.z - center.z;
      const inBand = insideFootprint(lx, lz, radius) && Math.abs(ly) <= interactionHeightBand + radius;

      const prev = prevPositions.get(key);
      if (!prev) {
        prevPositions.set(key, { x: p.x, y: p.y, z: p.z });
        if (inBand) {
          const distSq = lx * lx + ly * ly + lz * lz;
          if (distSq < bestDistSq) {
            bestDistSq = distSq;
            primaryBody = { x: lx, y: ly, z: lz, worldX: p.x, worldY: p.y, worldZ: p.z, radius };
          }
        }
        continue;
      }

      const vx = (p.x - prev.x) * invDt;
      const vy = (p.y - prev.y) * invDt;
      const vz = (p.z - prev.z) * invDt;
      const entered = prev.y > center.y + 0.02 && p.y <= center.y + radius * 0.5 && vy < -0.15;
      prev.x = p.x;
      prev.y = p.y;
      prev.z = p.z;

      if (!inBand) continue;
      const distSq = lx * lx + ly * ly + lz * lz;
      if (distSq < bestDistSq) {
        bestDistSq = distSq;
        primaryBody = { x: lx, y: ly, z: lz, worldX: p.x, worldY: p.y, worldZ: p.z, radius };
      }

      if (entered && onEnter) {
        const power = Math.min(1.25, Math.max(0.35, Math.abs(vy) * 0.35 + Math.hypot(vx, vz) * 0.2));
        onEnter({ lx, ly, lz, vx, vy, vz, radius, power });
      }
      if (onMove) {
        onMove({ lx, ly, lz, vx, vy, vz, radius, entered });
      }
    }

    for (const key of prevPositions.keys()) {
      if (!seen.has(key)) prevPositions.delete(key);
    }
    return primaryBody;
  }

  return { step };
}
