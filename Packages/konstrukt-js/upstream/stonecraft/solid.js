import { Box3, BufferAttribute, BufferGeometry, Color, Group, Mesh, MeshStandardMaterial, Vector3 } from 'three';

export const clamp = (n, low, high) => Math.max(low, Math.min(high, n));
export function dimension(value, fallback, low, high) {
  if (value === undefined) return fallback;
  if (!Number.isFinite(value)) throw new TypeError('Expected a finite stone dimension.');
  return clamp(value, low, high);
}

// Each member owns a random stream. Changing its tessellation cannot move the
// next stone or alter the pattern in another basket.
export function hash(n) {
  n = Math.imul(n ^ (n >>> 16), 0x7feb352d);
  n = Math.imul(n ^ (n >>> 15), 0x846ca68b);
  return (n ^ (n >>> 16)) >>> 0;
}
export function random(seed) {
  let state = seed | 0;
  return () => hash(state = (state + 0x9e3779b9) | 0) / 4294967296;
}
export function swatch(palette, seed, scale = 1) {
  return new Color(palette[hash(seed + 83) % palette.length])
    .multiplyScalar(scale * (0.89 + hash(seed + 33) / 4294967296 * 0.22));
}

export function survey(site, from, to, halfWidth, sample = site.at) {
  const across = Math.max(1, Math.ceil(halfWidth / 0.19));
  const along = Math.max(1, Math.ceil((to - from) / 0.34));
  let low = Infinity, high = -Infinity;
  for (let i = 0; i <= 2 * along; i++) {
    const s = from + (to - from) * i / (2 * along);
    for (let j = -across; j <= across; j++) {
      const y = site.ground(sample(s, halfWidth * j / across));
      low = Math.min(low, y);
      high = Math.max(high, y);
    }
  }
  return { low, high, center: site.ground(sample((from + to) / 2, 0)) };
}

// Separate hard faces without welding normals across broken edges. UVs are
// projected in metres; the local origin preserves small cuts on large maps.
class Batch {
  constructor(material, offset) {
    this.material = material;
    this.offset = offset;
    this.cursor = 0;
    this.normal = new Vector3();
    this.edge = new Vector3();
    this.resize(1536);
  }

  resize(capacity) {
    this.capacity = capacity;
    for (const key of ['position', 'normalData', 'color', 'uv']) {
      const next = new Float32Array(capacity * (key === 'uv' ? 2 : 3));
      if (this[key]) next.set(this[key]);
      this[key] = next;
    }
  }

  vertex(p, tint, smooth) {
    const i = this.cursor++, j = i * 3;
    const x = p.x - this.offset.x, y = p.y - this.offset.y, z = p.z - this.offset.z;
    this.position[j] = x; this.position[j + 1] = y; this.position[j + 2] = z;
    this.part.bounds.expandByPoint(p);
    const n = this.normal;
    if (smooth && p.normal) {
      // A tiny chipped edge can turn farther than the averaged shoulder
      // normal. Keep that corner on the visible side of its own triangle.
      this.edge.copy(n).lerp(p.normal, smooth).normalize();
      (this.edge.dot(n) > 1e-4 ? this.edge : n).toArray(this.normalData, j);
    } else n.toArray(this.normalData, j);
    const shade = tint * (p.tone ?? 1);
    this.color[j] = this.base.r * shade;
    this.color[j + 1] = this.base.g * shade;
    this.color[j + 2] = this.base.b * shade;
    this.uv[i * 2] = this.plane === 0 ? z : x;
    this.uv[i * 2 + 1] = this.plane === 1 ? z : y;
  }

  tri(a, b, c, tint = 1, smooth = 0) {
    if (this.cursor + 3 > this.capacity) this.resize(this.capacity * 2);
    const n = this.normal.subVectors(b, a).cross(this.edge.subVectors(c, a));
    if (!(n.lengthSq() > 1e-24)) throw new RangeError('This cut collapsed. Try a wider bend or larger stones.');
    n.normalize();
    const x = Math.abs(n.x), y = Math.abs(n.y), z = Math.abs(n.z);
    this.plane = y >= x && y >= z ? 1 : x > z ? 0 : 2;
    this.vertex(a, tint, smooth);
    this.vertex(b, tint, smooth);
    this.vertex(c, tint, smooth);
    this.part.triangleCount++;
  }

  quad(a, b, c, d, tint, smooth) {
    this.tri(a, b, c, tint, smooth);
    this.tri(a, c, d, tint, smooth);
  }

  // Keep U parallel to the grain even on a diagonal lath or sloping rail.
  // The cut faces still use the plane projection above.
  boardFace(a, b, c, d, length) {
    this.quad(a, b, c, d);
    const w = a.distanceTo(b);
    this.uv.set([0, w, 0, 0, length, 0, 0, w, length, 0, length, w], (this.cursor - 6) * 2);
  }

  mesh() {
    const g = new BufferGeometry();
    for (const name of ['position', 'normal', 'uv', 'color']) {
      const size = name === 'uv' ? 2 : 3;
      const data = this[name === 'normal' ? 'normalData' : name];
      g.setAttribute(name, new BufferAttribute(data.slice(0, this.cursor * size), size));
    }
    g.computeBoundingBox();
    g.computeBoundingSphere();
    const metal = this.material === 'metal';
    const m = new MeshStandardMaterial({
      name: this.material, vertexColors: true, roughness: metal ? 0.54 : 0.93, metalness: metal ? 0.38 : 0,
    });
    const mesh = new Mesh(g, m);
    mesh.name = this.material;
    mesh.castShadow = mesh.receiveShadow = true;
    mesh.position.copy(this.offset);
    return mesh;
  }
}

export function assembler(plan, origin, flush = false) {
  const offset = origin.clone().round();
  // Keep the Float32 rounding of oblique end cuts below the weld tolerance
  // even when a host draws the wall hundreds of metres from its origin.
  if (offset.lengthSq() < (flush ? 64 : 1024) ** 2) offset.set(0, 0, 0);
  const batches = new Map();
  return {
    member(role, fields, color, material = 'stone') {
      if (!batches.has(material)) batches.set(material, new Batch(material, offset));
      const batch = batches.get(material);
      if (batch.cursor > 1500000 || plan.parts.length > 20000) {
        throw new RangeError('This run is too dense. Use larger stones, lower detail or a shorter path.');
      }
      batch.base = color;
      batch.part = {
        id: role + '-' + plan.parts.length, role, material,
        bounds: new Box3(), triangleStart: batch.cursor / 3, triangleCount: 0, ...fields,
      };
      plan.parts.push(batch.part);
      return batch;
    },
    finish() {
      const group = new Group();
      group.name = plan.kind;
      for (const batch of batches.values()) group.add(batch.mesh());
      return { group, plan };
    },
  };
}
