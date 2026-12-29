import { BufferAttribute, BufferGeometry, Color, Group, MathUtils, Mesh, MeshStandardMaterial, Vector3 } from 'three';

const { clamp } = MathUtils;
const hash01 = seed => {
  const value = Math.sin(seed * 12.9898 + 78.233) * 43758.5453123;
  return value - Math.floor(value);
};

// The original stone-spine-placement scatter uses independent seed streams
// for lateral offset, stride jitter, dimensions, orientation and stone shape.
// Equal arc intervals keep the last stride full, including on closed paths.
function samples(plan, at) {
  const { width, length, seed, spacing, scatter, sizeVariation } = plan;
  const count = Math.max(plan.closed ? 3 : 1, Math.round(length / spacing));
  const stride = length / count;
  return Array.from({ length: count }, (_, i) => {
    const key = seed * 4099 + i * 131;
    const station = (i + 0.5 + (hash01(key + 23) - 0.5) * 0.36 * scatter) * stride;
    const center = at(station), normal = at(station, 1);
    const lateral = (hash01(key + 19) - 0.5) * Math.min(width, 1.4) * scatter;
    const pos = at(station, lateral);
    return {
      id: 'step-' + i, role: 'stepping-stone', material: 'stone', station,
      center: pos, width: clamp(width * 0.82, 0.62, 1.22) * (1 + (hash01(key + 29) - 0.5) * sizeVariation),
      depth: clamp(width * 0.5, 0.44, 0.82) * (1 + (hash01(key + 31) * 1.15 - 0.6) * sizeVariation),
      yaw: Math.atan2(normal.z - center.z, center.x - normal.x) + (hash01(key + 37) - 0.5) * 0.5,
      colorVariation: hash01(key + 41),
      hueShift: (hash01(key + 47) - 0.5) * 18,
      formSeed: key + Math.floor(hash01(key + 53) * 100000)
    };
  });
}

// Garden Designer's landscape-heptagon profile, with two shoulder points per
// broken corner. Keep every radial ray on its own side of adjacent stones'
// perpendicular bisectors. This also handles a neighbour across a bend.
function footprint(part, stones) {
  const { center, yaw, formSeed: seed, width, depth } = part;
  const cos = Math.cos(yaw), sin = Math.sin(yaw);
  const count = 7 + Math.floor(hash01(seed + 11) * 4);
  const planes = [];
  for (const other of stones) {
    if (other === part) continue;
    const dx = other.center.x - center.x, dz = other.center.z - center.z;
    const distance = Math.hypot(dx, dz);
    if (distance > Math.max(width, depth) * 1.05 + 0.05) continue;
    if (distance < 0.08) throw new RangeError('Two stepping stones coincide. Reduce scatter or open the bend.');
    planes.push({ x: dx / distance, z: dz / distance, limit: distance * 0.5 - Math.min(0.018, distance * 0.12) });
  }
  const outline = Array.from({ length: count }, (_, i) => {
    const angle = (-2 * i + (hash01(seed + i * 43) - 0.5) * 0.42) * Math.PI / count;
    const radius = 0.78 + hash01(seed + i * 79 + 17) * 0.24;
    const u = Math.cos(angle) * width * 0.5 * radius;
    const v = Math.sin(angle) * depth * 0.5 * radius;
    const x = cos * u + sin * v, z = -sin * u + cos * v;
    let scale = 1;
    for (const plane of planes) {
      const projection = plane.x * x + plane.z * z;
      if (projection > plane.limit) scale = Math.min(scale, plane.limit / projection);
    }
    return { x: center.x + x * scale, z: center.z + z * scale };
  });
  return outline.flatMap((p, i) => {
    const amount = 0.08 + hash01(seed + i * 101 + 29) * 0.08;
    return [-1, 1].map(side => {
      const q = outline[(i + side + count) % count];
      return { x: p.x + amount * (q.x - p.x), z: p.z + amount * (q.z - p.z) };
    });
  });
}

function survey(part, plan, ground) {
  const { center, width, depth } = part;
  const { height, embed } = plan;
  const epsilon = clamp(Math.min(width, depth) * 0.35, 0.08, 0.45);
  const sample = (x, z) => ground({ x: center.x + x, z: center.z + z });
  let dx = (sample(epsilon, 0) - sample(-epsilon, 0)) / (2 * epsilon);
  let dz = (sample(0, epsilon) - sample(0, -epsilon)) / (2 * epsilon);
  const gradient = Math.hypot(dx, dz);
  const limit = Math.tan(24 * Math.PI / 180);
  if (gradient > limit) { dx *= limit / gradient; dz *= limit / gradient; }
  const difference = p => dx * (p.x - center.x) + dz * (p.z - center.z);
  const outline = footprint(part, plan.parts);
  const heights = outline.map(ground);
  // Keep the crown planar. Only the buried skirt extends on uneven ground.
  const base = ground(center);
  center.y = Math.max(base + height - embed,
    ...outline.map((p, i) => heights[i] - difference(p) + Math.min(height * 0.32, 0.012)));
  const crown = p => center.y + difference(p);
  const bevel = Math.min(0.024, height * 0.28, Math.min(width, depth) * 0.045);
  const lower = [], shoulder = [], upper = [];
  const min = new Vector3(Infinity, Infinity, Infinity), max = new Vector3(-Infinity, -Infinity, -Infinity);
  for (const [i, p] of outline.entries()) {
    const r = Math.hypot(p.x - center.x, p.z - center.z);
    const cut = bevel * (0.73 + hash01(part.formSeed + i * 11) * 0.48);
    const f = Math.min(0.16, cut / r);
    const q = { x: p.x + f * (center.x - p.x), z: p.z + f * (center.z - p.z) };
    const bottom = new Vector3(p.x, Math.min(crown(p) - height, heights[i] - embed), p.z);
    const edge = new Vector3(p.x, crown(p) - cut, p.z);
    const top = new Vector3(q.x, crown(q), q.z);
    lower.push(bottom); shoulder.push(edge); upper.push(top);
    min.min(bottom).min(top); max.max(top).max(edge).max(bottom);
  }
  const basePoint = new Vector3(center.x, Math.min(center.y - height, base - embed), center.z);
  min.min(basePoint);
  part.footprint = outline;
  part.bounds = { min, max };
  part.bevel = bevel;
  return { lower, shoulder, upper, topPoint: new Vector3().copy(center), basePoint };
}

export function buildStepping(plan, at, ground) {
  plan.embed = Math.min(0.035, plan.height * 0.54);
  plan.parts = samples(plan, at);
  const stones = plan.parts.map(part => survey(part, plan, ground));
  // Keep the actual radial fans. A convex hull bridges broken corners.
  plan.surfaces = stones.flatMap(({upper, topPoint}, i) => upper.map((p,j) => ({
    id: plan.parts[i].id, role: 'stepping-stone',
    points: [topPoint, p, upper[(j+1) % upper.length]].map(({x,y,z}) => ({x,y,z}))
  })));
  const vertices = stones.reduce((n, s) => n + s.lower.length * 18, 0);
  const positions = new Float32Array(3 * vertices), colors = new Float32Array(3 * vertices);
  const uv = new Float32Array(2 * vertices);
  const color = new Color(), normal = new Vector3(), edge = new Vector3();
  const offset = stones[0].basePoint.clone().round();
  if (offset.lengthSq() < 1024 ** 2) offset.set(0, 0, 0);
  let cursor = 0;
  function face(a, b, c, shade) {
    normal.subVectors(b, a).cross(edge.subVectors(c, a));
    const x = Math.abs(normal.x), y = Math.abs(normal.y), z = Math.abs(normal.z);
    const horizontal = y >= x && y >= z;
    for (const point of [a, b, c]) {
      const px = point.x - offset.x, py = point.y - offset.y, pz = point.z - offset.z;
      positions[cursor * 3] = px;
      positions[cursor * 3 + 1] = py;
      positions[cursor * 3 + 2] = pz;
      colors[cursor * 3] = color.r * shade;
      colors[cursor * 3 + 1] = color.g * shade;
      colors[cursor * 3 + 2] = color.b * shade;
      uv[cursor * 2] = horizontal || z >= x ? px : pz;
      uv[cursor * 2 + 1] = horizontal ? pz : py;
      cursor++;
    }
  }
  for (const [index, stone] of stones.entries()) {
    const part = plan.parts[index], { lower, shoulder, upper, topPoint, basePoint } = stone;
    const hsl = color.setHex(0x9b9073).getHSL({});
    color.setHSL(hsl.h + part.hueShift / 360, hsl.s * (0.92 + part.colorVariation * 0.16),
      hsl.l + (part.colorVariation - 0.5) * 0.12);
    part.triangleStart = cursor / 3;
    // Radial fans remain valid for concave corner breaks. Give the skirt,
    // bevel and crown separate normals while keeping all shared edges exact.
    for (let i = 0; i < lower.length; i++) {
      const j = (i + 1) % lower.length;
      const shade = 0.89 + hash01(part.formSeed + 173 * i) * 0.12;
      face(topPoint, upper[i], upper[j], 1);
      face(basePoint, lower[j], lower[i], 0.68);
      face(lower[i], lower[j], shoulder[j], shade * 0.85);
      face(lower[i], shoulder[j], shoulder[i], shade * 0.85);
      face(shoulder[i], shoulder[j], upper[j], shade);
      face(shoulder[i], upper[j], upper[i], shade);
    }
    part.triangleCount = cursor / 3 - part.triangleStart;
  }
  const geometry = new BufferGeometry();
  geometry.setAttribute('position', new BufferAttribute(positions, 3));
  geometry.setAttribute('color', new BufferAttribute(colors, 3));
  geometry.setAttribute('uv', new BufferAttribute(uv, 2));
  geometry.computeVertexNormals();
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  const material = new MeshStandardMaterial({ name: 'stone', vertexColors: true, roughness: 0.96 });
  const mesh = new Mesh(geometry, material);
  mesh.name = 'stepping-stones';
  mesh.position.copy(offset);
  mesh.castShadow = mesh.receiveShadow = true;
  const group = new Group();
  group.name = plan.kind;
  group.add(mesh);
  return { group, plan };
}
