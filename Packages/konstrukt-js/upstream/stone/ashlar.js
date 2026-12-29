import { BufferAttribute, BufferGeometry, Group, Mesh, MeshStandardMaterial, Vector3 } from 'three';

// A stone is defined by eight surveyed corners. Bit 0 advances along the
// route, bit 1 moves from bed to crown, bit 2 crosses the route. An arch stone
// uses the very same convention with angular and radial coordinates.
export function addStone(plan, role, corners, bevel, fields) {
  if (plan.parts.length >= 6400) throw new RangeError('This layout exceeds 6,400 stones. Shorten the path or use larger blocks.');
  const min = new Vector3(Infinity, Infinity, Infinity), max = new Vector3(-Infinity, -Infinity, -Infinity);
  function check(ends) {
    const a = new Vector3(), b = new Vector3(), c = new Vector3();
    for (let i = 0; i < 8; i++) {
      min.min(ends[i]);
      max.max(ends[i]);
      // Check each corner. The centerline can look regular even while the
      // inner edge of a wide slab has turned inside out.
      a.subVectors(ends[i | 1], ends[i & ~1]);
      b.subVectors(ends[i | 2], ends[i & ~2]);
      c.subVectors(ends[i | 4], ends[i & ~4]);
      if (!(a.cross(b).dot(c) > 1e-10)) {
        throw new RangeError('A block would fold over on this bend. Widen the turn or use a narrower path.');
      }
    }
  }
  if (fields.middle) {
    check(corners.map((p, i) => i & 1 ? fields.middle[i >> 1] : p));
    check(corners.map((p, i) => i & 1 ? p : fields.middle[i >> 1]));
  } else check(corners);
  plan.parts.push({
    name: role + '-' + plan.parts.length, role, corners, bevel,
    bounds: { min, max }, ...fields,
  });
}

// Build the template once. Each old corner becomes three vertices, one on
// each adjacent face. Reverse every shared edge to form the bevel strip.
function bevelTemplate(split = false) {
  const edges = new Map(), triangles = [];
  function face(a, b, c, d, shade) {
    triangles.push([a, b, c, shade], [a, c, d, shade]);
  }
  const across = (a, b) => ((Math.floor(a / 3) ^ Math.floor(b / 3)) & 1) !== 0;
  const mid = i => 24 + Math.floor(i / 6) * 2 + i % 3 - 1;
  function quad(a, b, c, d, shade) {
    // At a running bond, one long side meets two shorter ones. Preserve the
    // common section on a curve, without cutting a joint through the block.
    if (split && across(b, c)) [a, b, c, d] = [b, c, d, a];
    if (split && across(a, b)) {
      face(a, mid(a), mid(d), d, shade);
      face(mid(a), b, c, mid(d), shade);
    } else face(a, b, c, d, shade);
  }
  for (let axis = 0; axis < 3; axis++) {
    const u = 1 << ((axis + 1) % 3), v = 1 << ((axis + 2) % 3);
    for (let side = 0; side < 2; side++) {
      const start = side << axis;
      const ring = [start, start | u, start | u | v, start | v];
      if (!side) ring.reverse();
      const verts = ring.map(i => i * 3 + axis);
      quad(...verts, 1);
      for (let j = 0; j < 4; j++) {
        const k = (j + 1) % 4;
        const key = Math.min(ring[j], ring[k]) * 8 + Math.max(ring[j], ring[k]);
        const edge = edges.get(key);
        if (edge) quad(edge[1], edge[0], verts[k], verts[j], 0.88);
        else edges.set(key, [verts[j], verts[k]]);
      }
    }
  }
  for (let i = 0; i < 8; i++) {
    const j = i * 3;
    const positive = ((i ^ (i >> 1) ^ (i >> 2)) & 1) !== 0;
    triangles.push(positive ? [j, j + 1, j + 2, 0.80] : [j, j + 2, j + 1, 0.80]);
  }
  return triangles;
}

const template = bevelTemplate();
const bentTemplate = bevelTemplate(true);
// Square-cut stones share the face template. Skip every strip and corner
// triangle when the bevel has zero width, even at a bend in a raking course.
const square = template.filter(t => t[3] === 1);
const bentSquare = bentTemplate.filter(t => t[3] === 1);
const facetsOf = p => p.bevel === 0 ? (p.middle ? bentSquare : square) : (p.middle ? bentTemplate : template);

function randomUnit(n) {
  n = Math.imul(n ^ (n >>> 16), 0x7feb352d);
  n = Math.imul(n ^ (n >>> 15), 0x846ca68b);
  return ((n ^ (n >>> 16)) >>> 0) / 4294967296;
}

export function compileStone(plan) {
  const vertexCount = plan.parts.reduce((n, p) => n + facetsOf(p).length * 3, 0);
  const positions = new Float32Array(vertexCount * 3);
  const uv = new Float32Array(vertexCount * 2);
  const colors = new Float32Array(vertexCount * 3);
  const corners = Array.from({ length: 32 }, () => new Vector3());
  const edge = new Vector3(), normal = new Vector3();
  // Keep centimetre-scale cuts representable in Float32 even on a large
  // map. Semantic coordinates remain in world space, including the bounds.
  const offset = plan.parts[0].corners[0].clone().round();
  if (offset.lengthSq() < 1024 ** 2) offset.set(0, 0, 0);
  let vertex = 0;

  for (const [index, part] of plan.parts.entries()) {
    const seed = Math.imul(plan.seed, 73) ^ Math.imul(index + 1, 401);
    const shade = (0.77 + randomUnit(seed) * 0.27) * (part.role === 'coping' ? 1.08 : 1);
    const warmth = (randomUnit(seed + 19) - 0.5) * 0.09;
    part.triangleStart = vertex / 3;
    const facets = facetsOf(part);
    part.triangleCount = facets.length;
    for (let i = 0; i < 8; i++) {
      const origin = part.corners[i];
      const inset = part.bevel * (0.85 + 0.3 * randomUnit(seed + i + 2));
      for (let plane = 0; plane < 3; plane++) {
        const cut = corners[3 * i + plane].copy(origin);
        for (let axis = 0; axis < 3; axis++) {
          if (axis === plane) continue;
          edge.subVectors(part.corners[i ^ (1 << axis)], origin);
          cut.addScaledVector(edge, Math.min(0.18, inset / edge.length()));
        }
      }
    }
    if (part.middle) {
      for (let i = 0; i < 4; i++) {
        const origin = part.middle[i];
        for (let side = 0; side < 2; side++) {
          edge.subVectors(part.middle[i ^ (2 - side)], origin);
          corners[24 + i * 2 + side].copy(origin).addScaledVector(edge, Math.min(0.18, part.bevel / edge.length()));
        }
      }
    }
    for (const [a, b, c, tone] of facets) {
      normal.subVectors(corners[b], corners[a]).cross(edge.subVectors(corners[c], corners[a]));
      const x = Math.abs(normal.x), y = Math.abs(normal.y), z = Math.abs(normal.z);
      const top = y >= x && y >= z;
      const value = shade * tone;
      for (const id of [a, b, c]) {
        const p = corners[id];
        const px = p.x - offset.x, py = p.y - offset.y, pz = p.z - offset.z;
        positions[vertex * 3] = px;
        positions[vertex * 3 + 1] = py;
        positions[vertex * 3 + 2] = pz;
        // Dominant-plane UVs in metres keep stone grain constant on cuts.
        uv[2 * vertex] = top || z >= x ? px : pz;
        uv[2 * vertex + 1] = top ? pz : py;
        colors[3 * vertex] = value * (1 + warmth);
        colors[3 * vertex + 1] = value;
        colors[3 * vertex + 2] = value * (1 - warmth);
        vertex++;
      }
    }
  }
  const geometry = new BufferGeometry();
  geometry.setAttribute('position', new BufferAttribute(positions, 3));
  geometry.setAttribute('uv', new BufferAttribute(uv, 2));
  geometry.setAttribute('color', new BufferAttribute(colors, 3));
  geometry.computeVertexNormals(); // Unindexed faces intentionally retain their hard edges.
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  const material = new MeshStandardMaterial({ color: 0xd7c9ae, vertexColors: true, roughness: 0.89 });
  material.name = 'stone';
  const group = new Group();
  group.name = plan.kind;
  const mesh = new Mesh(geometry, material);
  mesh.name = plan.kind + '-stone';
  mesh.position.copy(offset);
  mesh.castShadow = mesh.receiveShadow = true;
  group.add(mesh);
  return { group, plan };
}
