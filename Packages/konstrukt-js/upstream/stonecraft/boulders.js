import { Vector3 } from 'three';
import { dimension, hash, random, swatch } from './solid.js';

const geology = {
  granite: { colors: [0x898781, 0x98989a, 0xaa9b89, 0x787777, 0x797875], power: 2.45, softness: 0.18, smooth: 0.84 },
  limestone: { colors: [0xbbae90, 0xbfb9a5, 0x988f7b, 0xb7af9b], power: 3.65, softness: 0.07, smooth: 0.55 },
  sandstone: { colors: [0xb17b53, 0xb7885f, 0xa97759, 0xc49970], power: 4.3, softness: 0.08, smooth: 0.54 },
};

// A closed radial domain for each independent stone. A single shared index
// at the cube seams prevents duplicate cuts. Low detail takes every other
// sample from exactly this domain and keeps the same surveyed envelope.
function sphere() {
  const directions = [], faces = { low: [], full: [], beddedLow: [] }, lookup = new Map();
  const divisions = 8;
  for (let axis = 0; axis < 3; axis++) for (const sign of [-1, 1]) {
    const vertex = (i, j) => {
      const p = [];
      p[axis] = sign * divisions;
      p[(axis + 1) % 3] = 2 * i - divisions;
      p[(axis + 2) % 3] = 2 * j - divisions;
      const key = p.join(',');
      if (!lookup.has(key)) {
        lookup.set(key, directions.length);
        directions.push(new Vector3(...p).normalize());
      }
      return lookup.get(key);
    };
    for (const detail of Object.keys(faces)) {
      // Sandstone keeps its vertical frequency at distance so the beds
      // remain legible instead of aliasing into a single smooth slab.
      const stride = a => detail === 'full' || (detail === 'beddedLow' && a === 1) ? 1 : 2;
      const dx = stride((axis + 1) % 3), dy = stride((axis + 2) % 3);
      for (let j = 0; j < divisions; j += dy) for (let i = 0; i < divisions; i += dx) {
        const a = vertex(i, j), b = vertex(i + dx, j), c = vertex(i + dx, j + dy), d = vertex(i, j + dy);
        if (sign > 0) faces[detail].push([a, b, c], [a, c, d]);
        else faces[detail].push([a, c, b], [a, d, c]);
      }
    }
  }
  return { directions, faces };
}
const domain = sphere();
const square = x => x * x;
function smoothMin(a, b, blend) {
  return Math.min(a, b) - 0.25 * square(Math.max(0, blend - Math.abs(a - b))) / blend;
}

function rockShape(seed, type) {
  const rng = random(seed), style = geology[type];
  const power = style.power + 0.6 * rng(), phase = 2 * Math.PI * rng();
  const sin = Math.sin(phase), cos = Math.cos(phase);
  const planes = [];
  for (let i = 0; i < 6; i++) {
    const angle = phase + (i + rng() * 0.6) * Math.PI / 3;
    const normal = new Vector3(Math.sin(angle), 0.85 * rng() - 0.19, Math.cos(angle)).normalize();
    planes.push({ normal, offset: 0.76 + 0.39 * rng() });
  }
  const lean = 0.07 + 0.24 * rng();
  planes.push({ normal: new Vector3(lean * cos, 1, lean * sin).normalize(), offset: 0.74 + 0.24 * rng() });
  const joint = rng() - 0.5;
  const min = new Vector3(Infinity, Infinity, Infinity), max = new Vector3(-Infinity, -Infinity, -Infinity);
  const shape = domain.directions.map(direction => {
    const { x, y, z } = direction;
    let radius = (Math.abs(x) ** power + Math.abs(y) ** power + Math.abs(z) ** power) ** (-1 / power);
    for (const plane of planes) {
      const dot = direction.dot(plane.normal);
      if (dot > 0.35) radius = smoothMin(radius, plane.offset / dot, style.softness);
    }
    const u = x * cos - z * sin, v = z * cos + x * sin;
    const noise = Math.sin(3.2 * u + 2.1 * y + phase) * Math.sin(3.9 * v - y + phase);
    const grain = Math.sin(9 * u - 5 * v + 3 * y) * Math.cos(9 * v + 6 * y + phase);
    let tone = 1 + grain * 0.047;
    // The same continuous cut controls relief and colour. No categorical
    // cell IDs feed displacement, even on the more angular limestone.
    if (type === 'granite') {
      const crack = Math.exp(-square((u + 0.29 * y + 0.11 * noise - joint) * 7.5));
      radius *= 1 + 0.079 * noise + 0.032 * grain - 0.085 * crack;
      tone -= 0.09 * crack;
    } else if (type === 'sandstone') {
      const bed = (y + 0.083 * v + 0.025 * noise) * 15 + phase;
      const erosion = (0.5 + 0.5 * Math.sin(bed)) ** 3;
      radius *= 1 + 0.052 * noise - 0.13 * erosion * (1 - y * y);
      tone += 0.11 * Math.cos(bed * 0.5) - 0.16 * erosion;
    } else {
      const a = Math.abs(u - joint + 0.12 * y + 0.04 * noise);
      const b = Math.abs(v + joint * 0.45 - 0.28 * y);
      const fissure = Math.exp(-square(Math.min(a, b) * 8));
      radius *= 1 + 0.051 * noise + 0.039 * grain - 0.115 * fissure;
      tone -= 0.18 * fissure;
    }
    const p = new Vector3((u + 0.15 * y) * radius, (y + 0.10 * v) * radius, v * radius);
    p.tone = tone;
    min.min(p); max.max(p);
    return p;
  });
  const extent = max.sub(min);
  for (const p of shape) {
    p.sub(min).divide(extent);
    p.x -= 0.5; p.z -= 0.5;
  }
  return shape;
}

function placements(site) {
  const { plan, at } = site;
  const count = Math.max(plan.closed ? 4 : 1, Math.round(plan.length / plan.spacing));
  const rng = random(plan.seed + 23);
  const weights = Array.from({ length: count }, () => 1 + (rng() - 0.5) * 0.96 * plan.sizeVariation);
  const stride = plan.length / weights.reduce((sum, w) => sum + w, 0);
  let start = 0;
  return weights.map((weight, i) => {
    const seed = hash(plan.seed + i * 139 + 782);
    const jitter = random(seed);
    const length = weight * stride, station = start + length / 2;
    const width = plan.width * (1 - plan.sizeVariation * jitter() * 0.53);
    const span = Math.min(length * 0.97, plan.width * (1.22 + 0.65 * plan.sizeVariation * jitter()));
    const height = plan.height * (1 + plan.sizeVariation * (0.35 - jitter())) *
      (plan.geology === 'sandstone' ? 0.76 : 1);
    const offset = (jitter() - 0.5) * (plan.width - width);
    const center = at(station, offset);
    const normal = at(station, offset + 1);
    const rock = { seed, stationStart: start, stationEnd: start + length, center, span, width, height,
      nx: normal.x - center.x, nz: normal.z - center.z };
    start += length;
    return rock;
  });
}

// Weighted bisectors give each rock exclusive ground, including around a
// closed seam. Scale in the horizontal plane only, preserving the geology.
function position(site, rock, rocks, shape) {
  for (const p of shape) {
    const along = p.x * rock.span, across = p.z * rock.width;
    p.x = along * rock.nz + across * rock.nx;
    p.z = -along * rock.nx + across * rock.nz;
  }
  let scale = 1;
  for (const other of rocks) {
    if (other === rock) continue;
    const dx = other.center.x - rock.center.x, dz = other.center.z - rock.center.z;
    const distance = Math.hypot(dx, dz);
    if (distance > 2 * (rock.width + rock.span + other.span)) continue;
    if (distance < 0.05) throw new RangeError('Boulder centres coincide. Open the bend or increase the spacing.');
    const limit = distance * rock.span / (other.span + rock.span) - Math.min(0.009, distance * 0.045);
    for (const p of shape) {
      const projection = (p.x * dx + p.z * dz) / distance;
      if (projection > limit) scale = Math.min(scale, limit / projection);
    }
  }
  let low = site.ground(rock.center), high = low;
  for (const p of shape) {
    p.x = rock.center.x + p.x * scale;
    p.z = rock.center.z + p.z * scale;
    if (p.y > 0.20 && p.y < 0.53) {
      const y = site.ground(p);
      low = Math.min(low, y); high = Math.max(high, y);
    }
  }
  const base = low - rock.height * 0.36;
  const crown = Math.max(site.ground(rock.center) + rock.height, high + rock.height * 0.22);
  for (const p of shape) {
    p.tone *= 0.63 + 0.42 * Math.min(1, p.y * 1.33);
    p.y = base + (crown - base) * p.y;
    p.normal = new Vector3();
  }
  return { groundMin: low, groundMax: high, baseY: base, topY: crown, horizontalScale: scale };
}

export function boulders(site, options) {
  const { plan } = site;
  const type = options.geology ?? 'granite';
  if (!Object.hasOwn(geology, type)) throw new RangeError('Choose granite, sandstone or limestone.');
  Object.assign(plan, { geology: type, spacing: dimension(options.spacing, 0.82, 0.30, 1.8),
    sizeVariation: dimension(options.sizeVariation, 0.74, 0, 1) });
  const rocks = placements(site);
  const tier = plan.detail === 'low' && type === 'sandstone' ? 'beddedLow' : plan.detail;
  const faces = domain.faces[tier], style = geology[type];
  const edge = new Vector3(), normal = new Vector3();
  for (const rock of rocks) {
    const shape = rockShape(rock.seed, type);
    const support = position(site, rock, rocks, shape);
    const batch = site.member('boulder', { ...rock, ...support, geology: type }, swatch(style.colors, rock.seed));
    for (const [a, b, c] of faces) {
      normal.subVectors(shape[b], shape[a]).cross(edge.subVectors(shape[c], shape[a]));
      shape[a].normal.add(normal); shape[b].normal.add(normal); shape[c].normal.add(normal);
    }
    for (const p of shape) p.normal.normalize();
    for (const [a, b, c] of faces) batch.tri(shape[a], shape[b], shape[c], 1, style.smooth);
  }
}
