import { lithologies, stream } from './geology.js';
import { drumPiece } from './formations/index.js';
import { fragment } from './fragment.js'
import { cleavageHull } from './cleavage.js'

const PHI = (1 + Math.sqrt(5)) / 2;
const BASE_DIRECTIONS = [
  [-1, PHI, 0], [1, PHI, 0], [-1, -PHI, 0], [1, -PHI, 0],
  [0, -1, PHI], [0, 1, PHI], [0, -1, -PHI], [0, 1, -PHI],
  [PHI, 0, -1], [PHI, 0, 1], [-PHI, 0, -1], [-PHI, 0, 1]
];
const BASE_FACES = [
  [0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11],
  [1, 5, 9], [5, 11, 4], [11, 10, 2], [10, 7, 6], [7, 1, 8],
  [3, 9, 4], [3, 4, 2], [3, 2, 6], [3, 6, 8], [3, 8, 9],
  [4, 9, 5], [2, 4, 11], [6, 2, 10], [8, 6, 7], [9, 8, 1]
];
const KINDS = new Set(['field', 'boulder', 'slab', 'talus', 'pebble', 'chip', 'menhir', 'capstone']);
const ROCKS = new Set(Object.keys(lithologies));

const clamp = (x, lo, hi) => Math.max(lo, Math.min(hi, x));
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const length = (v) => Math.hypot(v[0], v[1], v[2]);
const unit = (v) => {
  const l = length(v) || 1;
  return [v[0] / l, v[1] / l, v[2] / l];
};
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0]
];

function randomUnit(random) {
  const y = random() * 2 - 1;
  const a = random() * Math.PI * 2;
  const r = Math.sqrt(Math.max(0, 1 - y * y));
  return [r * Math.cos(a), y, r * Math.sin(a)];
}

function triangleAreaSquared(a, b, c) {
  const ab = [b[0] - a[0], b[1] - a[1], b[2] - a[2]];
  const ac = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
  return dot(cross(ab, ac), cross(ab, ac));
}

function makeBaseTopology() {
  const directions = BASE_DIRECTIONS.map(unit);
  const edgeMap = new Map();
  for (const face of BASE_FACES) {
    for (let i = 0; i < 3; i++) {
      const a = face[i];
      const b = face[(i + 1) % 3];
      const key = a < b ? `${a}:${b}` : `${b}:${a}`;
      if (!edgeMap.has(key)) edgeMap.set(key, a < b ? [a, b] : [b, a]);
    }
  }
  const candidates = [...edgeMap.entries()].map(([key, [a, b]]) => ({
    key,
    direction: unit([directions[a][0] + directions[b][0], directions[a][1] + directions[b][1], directions[a][2] + directions[b][2]])
  }));
  const selected = [];
  while (selected.length < 11) {
    let best = null;
    let bestSeparation = -Infinity;
    for (const candidate of candidates) {
      if (selected.includes(candidate)) continue;
      const separation = selected.length
        ? -Math.max(...selected.map((chosen) => dot(candidate.direction, chosen.direction)))
        : candidate.direction[1];
      if (separation > bestSeparation) {
        best = candidate;
        bestSeparation = separation;
      }
    }
    selected.push(best);
  }

  let faces = BASE_FACES.map((face) => [...face]);
  for (const edge of selected) {
    const [a, b] = edge.key.split(':').map(Number);
    const midpoint = directions.length;
    directions.push(edge.direction);
    const updated = [];
    for (const face of faces) {
      let splitAt = -1;
      for (let i = 0; i < 3; i++) {
        const from = face[i];
        const to = face[(i + 1) % 3];
        if ((from === a && to === b) || (from === b && to === a)) {
          splitAt = i;
          break;
        }
      }
      if (splitAt < 0) {
        updated.push(face);
      } else {
        const from = face[splitAt];
        const to = face[(splitAt + 1) % 3];
        const opposite = face[(splitAt + 2) % 3];
        updated.push([from, midpoint, opposite], [midpoint, to, opposite]);
      }
    }
    faces = updated;
  }
  return { directions, faces };
}

// Bisect shared edges on both incident faces in a stable order. Tiers are
// prefixes of one sequence, so the middle tier already carries the main
// chips and every coarser vertex survives with its exact coordinates.
function prepareTopology({directions,faces}) {
  const edges=[],points=directions.slice(),levels={}
  let mesh=faces.map(face=>{
    const [a,b,c]=face.map(i=>points[i])
    return dot(a,cross(b,c))<0?[face[0],face[2],face[1]]:face
  })
  const store=name=>{levels[name]={count:edges.length,indices:new Uint16Array(mesh.flat())}}
  store('far')
  function longest() {
    const list=new Map()
    for(const f of mesh)for(let k=0;k<3;k++){
      const a=Math.min(f[k],f[(k+1)%3]),b=Math.max(f[k],f[(k+1)%3])
      const key=a*points.length+b
      if(list.has(key))continue
      const d=points[a].reduce((sum,v,j)=>sum+(v-points[b][j])**2,0)
      list.set(key,{a,b,d})
    }
    return [...list.values()].sort((a,b)=>b.d-a.d)
  }
  function split({a,b}) {
    const index=points.length
    points.push(points[a].map((v,j)=>(v+points[b][j])*.5))
    edges.push([a,b])
    const next=[]
    for(const tri of mesh) {
      const first=tri.indexOf(a),second=tri.indexOf(b)
      if(first<0||second<0){next.push(tri);continue}
      const start=(first+1)%3===second?first:second
      const end=(start+1)%3,last=(start+2)%3
      next.push([tri[start],index,tri[last]],[index,tri[end],tri[last]])
    }
    mesh=next
  }
  for(const edge of longest()){
    split(edge)
    if(edges.length===34)store('mid')
  }
  for(const edge of longest().slice(0,76))split(edge)
  store('near')
  return {directions,edges,levels}
}
const BASE_MESH = prepareTopology(makeBaseTopology());
const CLEAVAGE=new Map()
function compactBlock(index) {
  if(!CLEAVAGE.has(index))CLEAVAGE.set(index,prepareTopology(cleavageHull(index)))
  return CLEAVAGE.get(index)
}
const FLAT_MESHES = new Map(['slab','capstone','menhir'].map(kind=>[kind,prepareTopology(makeFlatStoneTopology(kind))]))

function makeFlatStoneTopology(kind) {
  const profile = kind === 'slab'
    ? { top: [7, 0.94, 0.35], waist: [9, 1, 0], bottom: [7, 0.93, -0.36] }
    : kind === 'capstone'
      ? { top: [7, 0.96, 0.35], waist: [9, 1, 0], bottom: [7, 0.91, -0.43] }
      : { top: [7, 0.50, 0.91], waist: [9, 0.76, 0], bottom: [7, 0.67, -0.91] };
  const directions = [];
  const makeRing = ([count, radius, y], phase = 0) => {
    const start = directions.length;
    for (let i = 0; i < count; i++) {
      const angle = phase + 2 * Math.PI * i / count;
      directions.push([radius * Math.cos(angle), y, radius * Math.sin(angle)]);
    }
    return { start, count };
  };
  const top = makeRing(profile.top);
  const waist = makeRing(profile.waist, Math.PI / 9);
  const bottom = makeRing(profile.bottom, Math.PI / 7);
  const faces = [];
  const cap = (ring) => {
    for (let i = 1; i < ring.count - 1; i++) faces.push([ring.start, ring.start + i, ring.start + i + 1]);
  };
  const stitch = (a, b) => {
    let i = 0, j = 0;
    const at = (ring, step) => ring.start + (step % ring.count);
    while (i < a.count || j < b.count) {
      const nextA = i < a.count ? (i + 1) / a.count : Infinity;
      const nextB = j < b.count ? (j + 1) / b.count : Infinity;
      if (nextA < nextB) {
        faces.push([at(a, i), at(a, i + 1), at(b, j)]);
        i++;
      } else if (nextB < nextA) {
        faces.push([at(a, i), at(b, j + 1), at(b, j)]);
        j++;
      } else {
        faces.push([at(a, i), at(a, i + 1), at(b, j + 1)]);
        faces.push([at(a, i), at(b, j + 1), at(b, j)]);
        i++; j++;
      }
    }
  };
  cap(top);
  stitch(top, waist);
  stitch(waist, bottom);
  cap(bottom);
  return { directions, faces };
}

/**
 * Build one deterministic, closed stone. Coordinates are centered on the
 * stone's bounding box; Y is up. The result has no renderer-specific objects.
 */
export function piece({
  id,
  seed = 42,
  rock = 'sandstone',
  kind = 'field',
  size = [1, 0.6, 0.8],
  age = 0.3,
  weathering = 0.3,
  transport = 0,
  toolMarks = false,
  segments,
  lod = 'near'
} = {}) {
  if(!Number.isFinite(seed))throw RangeError('seed must be finite')
  if (!Array.isArray(size) || size.length !== 3 || size.some((v) => !Number.isFinite(v) || v <= 0)) {
    throw new TypeError('size must contain three positive finite dimensions');
  }
  if (size.some((v) => !Number.isFinite(Math.fround(v)))) {
    throw new RangeError('size dimensions must fit within the finite Float32 range');
  }
  if (kind === 'drum') {
    if (!ROCKS.has(rock)) throw new RangeError(`Unsupported rock: ${rock}`);
    return drumPiece({ id: id ?? 'stone', seed, size, lod });
  }
  if (!KINDS.has(kind)) throw new RangeError(`Unsupported stone kind: ${kind}`);
  if (!ROCKS.has(rock)) throw new RangeError(`Unsupported rock: ${rock}`);

  const tier = lod === 'far' ? 'far' : (lod === 'mid' || lod === 'medium' ? 'mid' : 'near');
  const flatStone = kind === 'slab' || kind === 'capstone' || kind === 'menhir';
  const angular=kind==='field'||kind==='talus'||kind==='chip'
  const ageValue = clamp(Number.isFinite(age) ? age : 0.3, 0, 1);
  const weather = clamp(Number.isFinite(weathering) ? weathering : 0.3, 0, 1);
  const carried = clamp(Number.isFinite(transport) ? transport : 0, 0, 1);
  if(segments!==undefined)return fragment({
    seed,id:id??'stone',kind,rock,toolMarks,weathering:weather,age:ageValue,transport:carried,size
  },segments,tier,size)
  const formRandom = stream(seed, id ?? 'stone', 'piece-form');
  const fractureRandom = stream(seed, id ?? 'stone', 'piece-fractures');
  const baseMesh=angular?compactBlock(Math.floor(fractureRandom()*16)):flatStone?FLAT_MESHES.get(kind):BASE_MESH
  const toolRandom = stream(seed, id ?? 'stone', 'piece-tools');
  const yaw = formRandom() * Math.PI * 2;
  const cosYaw = Math.cos(yaw);
  const sinYaw = Math.sin(yaw);
  const canLean = ['field', 'boulder', 'talus', 'chip'].includes(kind);
  const pitch = canLean ? (formRandom() - 0.5) * 0.22 : 0;
  const roll = canLean ? (formRandom() - 0.5) * 0.20 : 0;
  const cosPitch = Math.cos(pitch), sinPitch = Math.sin(pitch);
  const cosRoll = Math.cos(roll), sinRoll = Math.sin(roll);
  const axes = [randomUnit(formRandom), randomUnit(formRandom), randomUnit(formRandom)];
  const phase = formRandom() * Math.PI * 2;

  const fractureKeep = kind === 'pebble'
    ? Math.max(0.055, (1 - 0.72 * weather - 0.8 * carried) * 0.14)
    : clamp(1 - 0.55 * weather - 0.65 * carried + 0.08 * (ageValue - 0.5), 0.12, 1);
  const cuts = [];
  const addCut = (normal, offset) => cuts.push({ normal: unit(normal), offset: 1 - (1 - offset) * fractureKeep });
  const addBevelledCut = (normal, offset, bevel = 0.07) => {
    const n = unit(normal);
    const randomAxis = randomUnit(fractureRandom);
    let tangent = [
      randomAxis[0] - n[0] * dot(randomAxis, n),
      randomAxis[1] - n[1] * dot(randomAxis, n),
      randomAxis[2] - n[2] * dot(randomAxis, n)
    ];
    if (length(tangent) < 1e-6) tangent = cross(n, Math.abs(n[1]) < 0.9 ? [0, 1, 0] : [1, 0, 0]);
    tangent = unit(tangent);
    const bevelAngle = 0.12;
    addCut(n, offset);
    addCut(unit([n[0] + tangent[0] * bevelAngle, n[1] + tangent[1] * bevelAngle, n[2] + tangent[2] * bevelAngle]), offset + bevel);
    addCut(unit([n[0] - tangent[0] * bevelAngle, n[1] - tangent[1] * bevelAngle, n[2] - tangent[2] * bevelAngle]), offset + bevel);
  };
  const sideNormal = () => {
    const n = randomUnit(fractureRandom);
    if (flatStone || kind === 'menhir') n[1] *= 0.18;
    else n[1] *= 0.72;
    return unit(n);
  };

  if (!angular&&rock === 'limestone') {
    addBevelledCut(sideNormal(), 0.61, 0.07);
    addCut(sideNormal(), 0.78);
  } else if (!angular&&(rock === 'sandstone' || rock === 'gohrisch')) {
    addBevelledCut(sideNormal(), 0.66, 0.075);
    addCut(sideNormal(), 0.82);
  } else if(!angular) {
    addBevelledCut(sideNormal(), 0.70, 0.06);
    addCut(sideNormal(), 0.84);
  }

  if (kind === 'slab' || kind === 'capstone') {
    addBevelledCut(sideNormal(), kind === 'slab' ? 0.64 : 0.70, 0.055);
  } else if (kind === 'menhir') {
    addBevelledCut(sideNormal(), 0.63, 0.06);
  } else if (kind === 'boulder') {
    addBevelledCut(sideNormal(), 0.70, 0.055);
  } else if (kind === 'pebble') {
    addCut(sideNormal(), 0.86);
  }

  const toolNormal = randomUnit(toolRandom);
  const toolOffset = 0.27 + toolRandom() * 0.22;
  const toolWidth = 0.035 + toolRandom() * 0.018;
  const roughness = kind === 'pebble' ? 0.018 : (kind === 'boulder' ? 0.08 : 0.055);
  const roughnessFactor = roughness * (1 - 0.55 * carried - 0.22 * weather);
  const projectPebble = (point,weight) => {
    const radius=Math.hypot(...point.map((v,k)=>v*2/size[k]))||1
    return point.map(v=>v*(1+weight*(1/radius-1)))
  }
  const rawBase = baseMesh.directions.map((raw) => {
    const coordinate = [raw[0] * cosYaw - raw[2] * sinYaw, raw[1], raw[0] * sinYaw + raw[2] * cosYaw];
    let d = unit(coordinate);
    if (canLean) {
      const pitched = [d[0], d[1] * cosPitch - d[2] * sinPitch, d[1] * sinPitch + d[2] * cosPitch];
      d = unit([pitched[0] * cosRoll - pitched[1] * sinRoll, pitched[0] * sinRoll + pitched[1] * cosRoll, pitched[2]]);
    }

    let radius = 1
      + roughnessFactor * (formRandom() * 2 - 1)
      + 0.085 * dot(d, axes[0])
      + 0.055 * Math.sin(3.4 * dot(d, axes[1]) + phase)
      + 0.032 * Math.sin(6.2 * dot(d, axes[2]) - phase * 0.7);

    if (rock === 'sandstone' || rock === 'gohrisch') {
      const bedding = d[1] + 0.18 * d[0] - 0.12 * d[2];
      radius += 0.035 * (1 - 0.45 * weather) * Math.sin(11 * bedding + phase);
      radius += 0.018 * Math.sin(23 * bedding + phase * 0.6);
      if (rock === 'gohrisch' && ['field', 'boulder', 'slab', 'capstone'].includes(kind)) {
        const blockScale = clamp((Math.max(...size) - 0.48) / 0.7, 0, 1);
        const worn = weather * blockScale * (1 - 0.35 * carried);
        const sideExposure = Math.pow(1 - Math.abs(d[1]), 0.65);
        const layer = 8.6 * bedding + phase * 0.72;
        const shelf = Math.sin(layer) - 0.28 * Math.sin(2 * layer + 0.35);
        const undercut = Math.max(0, 1 - Math.abs(Math.sin(layer)) * 3.4);
        radius += sideExposure * worn * (0.012 * shelf - 0.016 * undercut);
      }
    } else if (rock === 'limestone') {
      radius += 0.026 * (1 - weather) * Math.sin(8 * dot(d, axes[1]) + phase);
    } else {
      radius += 0.042 * Math.sin(3.2 * dot(d, axes[2]) + phase)
        + 0.022 * Math.sin(6.1 * dot(d, axes[0]) - phase);
    }

    if (angular) {
      const retain=clamp(1-.27*weather-.68*carried-.16*ageValue,.06,1)
      const plane=length(raw)
      radius=(1+(plane-1)*retain)*(1+(radius-1)*.52)
    }
    if (kind === 'field') radius *= 1 - 0.08 * Math.abs(d[1]);
    if (kind === 'talus') radius *= 1 + 0.12 * d[1] - 0.045 * d[0];
    if (kind === 'menhir') radius *= 1 + 0.12 * d[1] - 0.04 * Math.abs(d[0]);
    if (kind === 'chip') radius *= 1 - 0.08 * Math.max(0, d[1]);
    if (kind === 'pebble') radius = 1 + (radius - 1) * 0.62;

    for (const cut of cuts) {
      const projection = dot(d, cut.normal);
      if (projection > 1e-4) radius = Math.min(radius, cut.offset / projection);
    }

    if (toolMarks) {
      for (let mark = 0; mark < 3; mark++) {
        const offset = toolOffset + mark * 0.047;
        const distance = Math.abs(dot(d, toolNormal) - offset);
        if (distance < toolWidth) radius -= 0.035 * (1 - distance / toolWidth) * (1 - 0.4 * carried);
      }
    }

    radius = Math.max(0.55, radius);
    // A quarried bench has an offset arris, not a rotationally symmetric
    // middle ring. Both load-bearing ends remain coplanar.
    const rim = flatStone && coordinate[1]===0
      ? Math.sin(2.31*d[0]+3.7*d[2]+phase)*(kind==='menhir'?.27:.115) : coordinate[1]
    const point = flatStone
      ? [coordinate[0] * radius, rim, coordinate[2] * radius]
      : [d[0] * radius, d[1] * radius, d[2] * radius];
    return point;
  });

  const min = [Infinity, Infinity, Infinity];
  const max = [-Infinity, -Infinity, -Infinity];
  for (const p of rawBase) {
    for (let axis = 0; axis < 3; axis++) {
      min[axis] = Math.min(min[axis], p[axis]);
      max[axis] = Math.max(max[axis], p[axis]);
    }
  }
  const boundsCenter = min.map((v, axis) => (v + max[axis]) * 0.5);
  const scale = size.map((extent, axis) => extent / Math.max(1e-8, max[axis] - min[axis]));
  const transform = (p) => p.map((v, axis) => (v - boundsCenter[axis]) * scale[axis]);
  const outputPositions = rawBase.map(transform)
  const {count,indices:flatIndices} = baseMesh.levels[tier]
  const intensity=(.022+.033*ageValue)*(1-.68*carried)*(kind==='chip'?1.24:1)
  for(let i=0;i<count;i++){
    const [a,b]=baseMesh.edges[i]
    const point=outputPositions[a].map((v,k)=>(v+outputPositions[b][k])*.5)
    const fine=i>=63
    if(kind==='pebble'){
      outputPositions.push(projectPebble(point,fine?.22:.47))
      continue
    }
    if(!flatStone||Math.abs(outputPositions[a][1]-outputPositions[b][1])>1e-6){
      const x=point[0]*2/size[0],y=point[1]*2/size[1],z=point[2]*2/size[2]
      const parting=rock==='sandstone'||rock==='gohrisch'?Math.sin(11*(y-.15*x+.09*z)+phase):
        Math.sin(dot([x,y,z],axes[1])*(rock==='limestone'?8:4)+phase)
      const flake=Math.max(0,Math.sin(5.3*x+4*z+phase)*.72+.57*parting)
      const contact=kind==='field'?clamp((y-.04)*3,0,1):1
      const recess=intensity*(.16+.84*flake)*(fine?.42:1)*contact
      for(let k=0;k<3;k++)point[k]*=1-recess
    }
    outputPositions.push(point)
  }

  for (let i = 0; i < flatIndices.length; i += 3) {
    const area2 = triangleAreaSquared(outputPositions[flatIndices[i]], outputPositions[flatIndices[i + 1]], outputPositions[flatIndices[i + 2]]);
    if (area2 < 1e-18 * Math.min(1, ...size) ** 4) throw new Error('Stone geometry contains a degenerate triangle');
  }

  const positions = new Float32Array(outputPositions.length * 3);
  for (let i = 0; i < outputPositions.length; i++) {
    positions[i * 3] = outputPositions[i][0];
    positions[i * 3 + 1] = outputPositions[i][1];
    positions[i * 3 + 2] = outputPositions[i][2];
  }
  const indices = flatIndices.slice();
  return { positions, indices };
}

