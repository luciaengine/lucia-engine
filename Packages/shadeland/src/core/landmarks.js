// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { clamp } from './math.js';

const DEG = 180 / Math.PI;

// Points where the land meets the sea: position, unit normal n pointing out to sea, and what lies behind.
function coast(terrain) {
  const points = [], step = 2, half = terrain.size / 2 - 12, h = (x, z) => terrain.heightAt(x, z);
  for (let x = -half; x < half; x += step)
    for (let z = -half; z < half; z += step) {
      const here = h(x, z) > 0;
      if (here === h(x + step, z) > 0 && here === h(x, z + step) > 0) continue;
      const gx = h(x + 3, z) - h(x - 3, z), gz = h(x, z + 3) - h(x, z - 3), l = Math.hypot(gx, gz) || 1;
      const nx = -gx / l, nz = -gz / l;
      let sand = 0, wall = 0;
      while (sand < 20 && h(x - nx * sand, z - nz * sand) < 1.7) sand++;
      for (let d = 1; d <= 11; d += 2) wall = Math.max(wall, h(x - nx * d, z - nz * d));
      const open = h(x + nx * 26, z + nz * 26) < -1.4 && h(x + nx * 14, z + nz * 14) < -0.3;
      points.push({ x, z, nx, nz, sand, wall, open });
    }
  return points;
}

// Highest-scoring coast point, where a point also counts its neighbours: long stretches beat lucky spots.
function best(points, score, reach) {
  let top = null, most = -Infinity;
  for (const p of points) {
    const own = score(p);
    if (own <= 0) continue;
    let sum = 0;
    for (const q of points) if ((q.x - p.x) ** 2 + (q.z - p.z) ** 2 < reach * reach && q.nx * p.nx + q.nz * p.nz > 0.75) sum += Math.max(score(q), 0);
    if (own * 4 + sum > most) (most = own * 4 + sum), (top = p);
  }
  return top;
}

/**
 * Camera poses for the named views on an island without authored ones. Shore views stand so that the sea
 * lies to the right; `hero` repeats the angle of the traced beach. Missing entries mean no fitting coast.
 */
export function landmarkViews(terrain) {
  const points = coast(terrain), views = {};
  const beach = best(points, (p) => (p.open && p.wall < 5 ? clamp(p.sand, 0, 14) - 5 : 0), 24);
  if (beach) {
    const { x, z, nx, nz } = beach, yaw = Math.atan2(-nz, nx) * DEG;
    const at = (along, inland, y) => [x + nz * along - nx * inland, y, z - nx * along - nz * inland];
    views.beach = { target: at(8, 1, 1), yaw: yaw + 8, pitch: 23, dist: 30, fov: 46 };
    views.low = { target: at(12, 4, 2.2), yaw: yaw + 4, pitch: 6, dist: 20, fov: 50 };
    views.hero = { target: at(0, -1.9, 0), yaw: yaw - 27, pitch: 55, dist: 16.06, fov: 35 };
  }
  const cliff = best(points, (p) => (p.open ? p.wall - 5 : 0), 14);
  if (cliff) {
    const { x, z, nx, nz, wall } = cliff;
    views.cliffs = { target: [x, wall * 0.35, z], yaw: Math.atan2(nx, nz) * DEG - 32, pitch: 27, dist: clamp(wall * 4.6, 42, 78), fov: 38 };
  }
  return views;
}
