import { Color, Vector3 } from 'three';
import { clamp, dimension, hash, random, survey, swatch } from './solid.js';

const rubble = [0x89887f, 0xaaa18f, 0x82776b, 0xafa89c, 0x807d72, 0x6a6d6a, 0xb19c85, 0x686260];
const frame = new Color(0x465255), wire = new Color(0x667276);
const yAxis = new Vector3(0, 1, 0), xAxis = new Vector3(1, 0, 0);
const boxFaces = [[0, 4, 6, 2], [1, 3, 7, 5], [0, 1, 5, 4], [2, 6, 7, 3], [0, 2, 3, 1], [4, 5, 7, 6]];
const rodRadius = heavy => heavy ? .0065 : .00325;

function basis(axis) {
  const u = new Vector3().crossVectors(Math.abs(axis.y) > 0.9 ? xAxis : yAxis, axis).normalize();
  return [u, new Vector3().crossVectors(axis, u)];
}

function rod(site, basket, a, b, heavy) {
  const radius = rodRadius(heavy);
  const count = site.plan.detail === 'low' ? (heavy ? 4 : 3) : 6;
  const axis = b.clone().sub(a).normalize();
  const [u, v] = basis(axis);
  const start = [], end = [];
  for (let i = 0; i < count; i++) {
    const theta = 2 * Math.PI * i / count;
    const normal = u.clone().multiplyScalar(Math.cos(theta)).addScaledVector(v, Math.sin(theta));
    const p = a.clone().addScaledVector(normal, radius), q = b.clone().addScaledVector(normal, radius);
    p.normal = q.normal = normal;
    start.push(p); end.push(q);
  }
  const batch = site.member(heavy ? 'frame' : 'wire', { basket: basket.index, from: a, to: b, radius },
    heavy ? frame : wire, 'metal');
  for (let i = 0; i < count; i++) {
    const j = (i + 1) % count;
    batch.quad(start[i], start[j], end[j], end[i], 1, 1);
    if (i > 0 && j !== 0) {
      batch.tri(start[0], start[j], start[i]);
      batch.tri(end[0], end[i], end[j]);
    }
  }
}

// Each axis contributes its perimeter strands once. At the intersections
// the two wire cylinders overlap deliberately, representing welded mesh.
function cage(site, basket, world) {
  const size = [basket.length, basket.height, basket.width];
  const divisions = size.map(v => Math.max(2, Math.ceil(v / site.plan.meshSize)));
  basket.divisions = divisions;
  for (let axis = 0; axis < 3; axis++) {
    const u = (axis + 1) % 3, v = (axis + 2) % 3, nu = divisions[u], nv = divisions[v];
    for (let i = 0; i <= nu; i++) for (let j = 0; j <= nv; j++) {
      const onU = i === 0 || i === nu, onV = j === 0 || j === nv;
      if (!onU && !onV) continue;
      const p = [0, 0, 0];
      p[u] = size[u] * i / nu;
      p[v] = size[v] * j / nv;
      const heavy = onU && onV;
      const layer = rodRadius(heavy) * .55;
      const boundaries = [];
      if (onU) boundaries.push({ dim: u, outward: i === 0 ? -1 : 1 });
      if (onV) boundaries.push({ dim: v, outward: j === 0 ? -1 : 1 });
      const lay = along => {
        const q = [...p];
        q[axis] = along;
        for (const { dim, outward } of boundaries) {
          // Wires alternate on every face. The heavier perimeter rods use
          // one consistent axis-priority lap across adjoining baskets.
          const order = heavy ? (axis < dim ? 1 : -1) : ((axis + 1) % 3 === dim ? 1 : -1);
          q[dim] += outward * order * layer;
        }
        return world(...q);
      };
      // Face strands sit on opposite sides of the mesh plane like woven
      // wire. Perimeter bars use the same axis order as a small lapped weld.
      rod(site, basket, lay(0), lay(size[axis]), heavy);
    }
  }
}

function centroid(points) {
  const p = new Vector3();
  for (const q of points) p.add(q);
  return p.divideScalar(points.length);
}

function ordered(ring, normal) {
  const center = centroid(ring);
  const [u, v] = basis(normal);
  for (const p of ring) {
    const x = p.x - center.x, y = p.y - center.y, z = p.z - center.z;
    p.angle = Math.atan2(x * v.x + y * v.y + z * v.z, x * u.x + y * u.y + z * u.z);
  }
  return ring.sort((a, b) => a.angle - b.angle);
}

// A 3D Voronoi tessellation packs actual fragments into the basket. Every
// clipping edge has a single intersection vertex shared by its two faces.
function clip(cell, seed, other) {
  const nx = other.x - seed.x, ny = other.y - seed.y, nz = other.z - seed.z;
  const d2 = nx * nx + ny * ny + nz * nz;
  if (d2 >= 4 * cell.radius2) return;
  const h = (nx * (other.x + seed.x) + ny * (other.y + seed.y) + nz * (other.z + seed.z)) / 2;
  let outside = false;
  for (const p of cell.vertices) {
    p.distance = p.x * nx + p.y * ny + p.z * nz - h;
    if (p.distance > 0) outside = true;
  }
  if (!outside) return;
  const edges = new Map(), next = [];
  for (const face of cell.faces) {
    const polygon = [];
    let a = face.at(-1);
    for (const b of face) {
      if ((a.distance > 0) !== (b.distance > 0)) {
        const key = Math.min(a.id, b.id) * 65536 + Math.max(a.id, b.id);
        let p = edges.get(key);
        if (!p) {
          p = new Vector3().lerpVectors(a, b, a.distance / (a.distance - b.distance));
          p.id = cell.nextId++;
          edges.set(key, p);
        }
        polygon.push(p);
      }
      if (b.distance <= 0) polygon.push(b);
      a = b;
    }
    if (polygon.length >= 3) next.push(polygon);
  }
  const cut = [...edges.values()];
  if (cut.length >= 3) next.push(ordered(cut, new Vector3(nx, ny, nz).normalize()));
  cell.vertices = cell.vertices.filter(p => p.distance <= 0).concat(cut);
  cell.faces = next;
  cell.radius2 = 0;
  for (const p of cell.vertices) cell.radius2 = Math.max(cell.radius2, p.distanceToSquared(seed));
}

// Collapse very short intersection edges in the cell *before* face
// triangulation. Both incident faces see the same replacement point.
function cleanFaces(cell) {
  const vertices = [];
  for (const v of cell.vertices) {
    const near = vertices.find(p => v.distanceToSquared(p) < 1e-8);
    if (near) v.alias = near;
    else vertices.push(v);
  }
  if (vertices.length === cell.vertices.length) return cell.faces;
  let polygons = cell.faces.map(f => [...new Set(f.map(p => p.alias || p))]).filter(f => f.length > 2);
  // A collapsed face may leave an intermediate vertex shared by only two
  // planes. Keeping it would put opposing triangles on the same diagonal.
  while (true) {
    const degree = new Map();
    for (const f of polygons) for (const p of f) degree.set(p, (degree.get(p) ?? 0) + 1);
    if (![...degree.values()].some(n => n < 3)) return polygons;
    polygons = polygons.map(f => f.filter(p => degree.get(p) >= 3)).filter(f => f.length > 2);
  }
}

function fillStone(site, basket, world, seed, faces, key) {
  const batch = site.member('rubble', { basket: basket.index, center: world(seed.x, seed.y, seed.z),
    contacts: faces.length }, swatch(rubble, key));
  const rng = random(key);
  const inset = 0.14 + 0.16 * rng();
  for (const face of faces) {
    for (const p of face) {
      if (!p.cut) {
        const q = new Vector3().lerpVectors(p, seed, inset);
        p.cut = world(q.x, q.y, q.z);
        p.cut.tone = 0.67 + 0.20 * rng();
      }
    }
    const c = centroid(face);
    const peak = world(c.x, c.y, c.z);
    peak.tone = 1.07;
    for (let i = 0; i < face.length; i++) batch.tri(peak, face[i].cut, face[(i + 1) % face.length].cut);
  }
}

// Keep every stone and its seed, but skip Voronoi clipping in the distance.
// Opposite corners with equal global parity bear on the neighbours. Each
// interface has exactly one such point and no coincident faces.
function coarseStone(site, basket, world, seed, key, x, y, z, step, margin) {
  const batch = site.member('rubble', { basket: basket.index, center: world(seed.x, seed.y, seed.z),
    contacts: 6 }, swatch(rubble, key));
  const rng = random(key);
  const corners = Array.from({ length: 8 }, (_, id) => {
    const i = x + (id & 1), j = y + ((id >> 1) & 1), k = z + (id >> 2);
    const bearing = !(((i ^ j) | (j ^ k)) & 1);
    const p = new Vector3(margin + i * step.x, margin + j * step.y, margin + k * step.z);
    if (!bearing) p.lerp(seed, .08 + .12 * rng());
    const q = world(p.x, p.y, p.z);
    q.tone = bearing ? 1.03 : .69 + .21 * rng();
    return q;
  });
  for (const [a, b, c, d] of boxFaces) batch.quad(corners[a], corners[b], corners[c], corners[d]);
}

const neighbors = [];
for (let dz = -3; dz <= 3; dz++) for (let dy = -3; dy <= 3; dy++) for (let dx = -3; dx <= 3; dx++) {
  const d2 = dx * dx + dy * dy + dz * dz;
  if (d2 > 0 && d2 <= 12) neighbors.push({ dx, dy, dz, d2 });
}
neighbors.sort((a, b) => a.d2 - b.d2);

function fill(site, basket, world) {
  const { plan } = site;
  const margin = 0.007;
  const [sx, sy, sz] = [basket.length, basket.height, basket.width].map(v => v - 2 * margin);
  const [nx, ny, nz] = [sx, sy, sz].map(v => Math.max(1, Math.round(v / plan.stoneSize)));
  const step = new Vector3(sx / nx, sy / ny, sz / nz);
  const rng = random(hash(plan.seed + basket.index * 593));
  const seeds = [];
  basket.stones = nx * ny * nz;
  const sample = (i, length, n) => margin + length * (i + 0.5 + (rng() - 0.5) * 0.72) / n;
  for (let z = 0; z < nz; z++) for (let y = 0; y < ny; y++) for (let x = 0; x < nx; x++) {
    seeds.push(new Vector3(sample(x, sx, nx), sample(y, sy, ny), sample(z, sz, nz)));
  }
  for (let z = 0; z < nz; z++) for (let y = 0; y < ny; y++) for (let x = 0; x < nx; x++) {
    const index = x + nx * (y + ny * z);
    const seed = seeds[index];
    const key = hash(plan.seed + basket.index * 953 + index * 1597);
    if (plan.detail === 'low') {
      coarseStone(site, basket, world, seed, key, x, y, z, step, margin);
      continue;
    }
    const vertices = Array.from({ length: 8 }, (_, id) => {
      const p = new Vector3(margin + (id & 1 ? sx : 0), margin + (id & 2 ? sy : 0), margin + (id & 4 ? sz : 0));
      p.id = id;
      return p;
    });
    const cell = { vertices, faces: boxFaces.map(f => f.map(i => vertices[i])), nextId: 8, radius2: Infinity };
    for (const n of neighbors) {
      const i = x + n.dx, j = y + n.dy, k = z + n.dz;
      if (i < 0 || i >= nx || j < 0 || j >= ny || k < 0 || k >= nz) continue;
      clip(cell, seed, seeds[i + nx * (j + ny * k)]);
    }
    fillStone(site, basket, world, seed, cleanFaces(cell), key);
  }
}

function endFrame(site, station, inset) {
  const a = site.at(station), b = site.at(station, 1);
  const nx = b.x - a.x, nz = b.z - a.z;
  return { x: a.x + nz * inset, z: a.z - nx * inset, nx, nz };
}

function basketSegment(site, start, end) {
  const { plan } = site;
  const a = endFrame(site, start, 0.0075), b = endFrame(site, end, -0.0075);
  const m = endFrame(site, (start + end) / 2, 0);
  const angle = (p, q) => Math.acos(clamp(p.nx * q.nx + p.nz * q.nz, -1, 1));
  if (angle(a, m) + angle(m, b) > 0.41 && end - start > 0.84) {
    basketSegment(site, start, (start + end) / 2);
    basketSegment(site, (start + end) / 2, end);
    return;
  }
  const width = plan.width, length = Math.hypot(b.x - a.x, b.z - a.z);
  function sample(f, lateral) {
    return {
      x: a.x + (b.x - a.x) * f + (a.nx + (b.nx - a.nx) * f) * lateral,
      z: a.z + (b.z - a.z) * f + (a.nz + (b.nz - a.nz) * f) * lateral,
    };
  }
  for (const t of [-width / 2, width / 2]) {
    const p = sample(0, t), q = sample(1, t);
    if (Math.min((q.x - p.x) * a.nz - (q.z - p.z) * a.nx, (q.x - p.x) * b.nz - (q.z - p.z) * b.nx) < 0.12) {
      throw new RangeError('This basket folds over. Increase the bend radius or reduce its width.');
    }
  }
  const terrain = survey(site, start, end, width / 2, (s, t) => sample((s - start) / (end - start), t));
  const baseY = terrain.low - 0.035, topY = Math.max(terrain.center + plan.height, terrain.high + 0.12);
  const height = topY - baseY;
  if (height > 6) throw new RangeError('The ground changes too quickly across a basket. Shorten the bay.');
  const basket = { index: plan.baskets.length, stationStart: start, stationEnd: end,
    length, width, height, baseY, topY, groundMin: terrain.low, groundMax: terrain.high };
  plan.baskets.push(basket);
  function world(x, y, z) {
    const p = sample(x / length, z - width / 2);
    return new Vector3(p.x, baseY + y, p.z);
  }
  cage(site, basket, world);
  fill(site, basket, world);
}

export function gabion(site, options) {
  const { plan } = site;
  const bay = dimension(options.bay, 1.8, 0.8, 2.6);
  const stoneSize = dimension(options.stoneSize, 0.18, 0.12, 0.30);
  const meshSize = Math.min(stoneSize * 0.8, dimension(options.meshSize, 0.10, 0.06, 0.16));
  Object.assign(plan, { bay, stoneSize, meshSize, baskets: [] });
  const n = Math.max(plan.closed ? 4 : 1, Math.round(plan.length / bay));
  for (let i = 0; i < n; i++) basketSegment(site, plan.length * i / n, plan.length * (i + 1) / n);
}
