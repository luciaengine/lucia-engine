import * as THREE from 'three';
import { prepareConstructionCenterline } from '../timber/construction-centerline.js';
import { closestSegmentApproach, resamplePolyline } from '../timber/path-layout.js';
import { compileFence, compileHedge } from './barrier-compiler.js';
import { planePalisadenreihe } from './palisaden-planer.js';
import { kompilierePalisadenreihe } from './palisaden-compiler.js';
import { planeStaketenzaun } from './staketenzaun-planer.js';
import { kompiliereStaketenzaun } from './staketenzaun-compiler.js';
import { compileFence as compileSplitRail } from './zaun-gesamt.js';
import { prepareFencePath } from './zaun-pfad.js';
import { bounds } from './anschluss-flaechen.js';
import { fitSection } from './section.js';
import { readSite } from '../terrain/site.js';

const splitRail = { worm: 'wurm', stake: 'stake', 'post-rail': 'pfosten', skigard: 'skigard', hybrid: 'hybrid' };
const panels = { picket: 'latte', pointed: 'staket', ranch: 'koppel', privacy: 'sichtschutz', rope: 'seil', cross: 'kreuz', horizontal: 'querstab' };
const profiles = { border: 'beeteinfassung', retaining: 'hangstuetze', pointed: 'wehrpalisade', roll: 'rollborder', split: 'limes' };
const sections = { split: 'spaltkeil', half: 'halbholz', square: 'kantholz', round: 'rundling' };
const bindings = { wire: 'draht', rope: 'seil', wood: 'querholz' };
const distance = (a, b) => Math.hypot(a.x - b.x, a.z - b.z);
const flat = () => 0;

function select(map, key) {
  if (!Object.hasOwn(map, key)) throw new RangeError('Choose one of ' + Object.keys(map).join(', '));
  return map[key];
}

function within(value, min, max, integer = false) {
  if (!Number.isFinite(value) || value < min || value > max || (integer && !Number.isInteger(value))) {
    throw new RangeError('Expected ' + (integer ? 'an integer' : 'a value') + ' between ' + min + ' and ' + max + '.');
  }
  return value;
}

function checkPath(points) {
  if (!Array.isArray(points) || points.length < 2 || points.length > 3000 ||
      points.some(p => !Number.isFinite(p?.x) || !Number.isFinite(p?.z))) {
    throw new TypeError('Supply two or more finite {x, z} path points.');
  }
  let length = 0;
  for (let i = 1; i < points.length; i++) length += distance(points[i - 1], points[i]);
  if (length < 0.3 || length > 100) throw new RangeError('Use a path between 0.3 and 100 metres long.');
}

function checkTurns(anchors, closed) {
  const end = anchors.length - 1;
  for (let i = 0; i < end; i++) {
    const a = anchors[i], b = anchors[i + 1], c = anchors[i + 2] ?? (closed ? anchors[1] : null);
    if (c && (a.x - b.x) * (c.x - b.x) + (a.z - b.z) * (c.z - b.z) > .94 * distance(a, b) * distance(b, c)) {
      throw new RangeError('The fence folds back on itself. Widen the turn.');
    }
    for (let j = i + 2; j < end; j++) {
      if (closed && i === 0 && j === end - 1) continue;
      if (closestSegmentApproach(a, b, anchors[j], anchors[j + 1]).distance < .065) {
        throw new RangeError('Fence sections cross. Open the loop or move its anchors.');
      }
    }
  }
}

function add(group, geometry, name, color = 0xffffff) {
  if (!geometry) return;
  // Convert the garden editor’s baked wood palette to subtle value variation.
  // A host can now change the timber finish without multiplying two albedos.
  if (name === 'wood' && geometry.attributes.color) {
    const colors = geometry.attributes.color;
    let sum = 0;
    for (let i = 0; i < colors.count; i++) sum += colors.getY(i);
    const mean = sum / colors.count || 1;
    for (let i = 0; i < colors.count; i++) {
      const t = Math.min(1.05, Math.max(.56, .91 * Math.sqrt(colors.getY(i) / mean)));
      colors.setXYZ(i, t, t, t);
    }
    color = 0xb48b5d;
  }
  // Legacy sweeps provide metric UVs on their sides. Map shoulders, cut
  // ends and stone caps on their own planes when that projection collapses.
  if (!geometry.index && geometry.attributes.uv) {
    const { position, normal, uv } = geometry.attributes;
    for (let i = 0; i < uv.count; i += 3) {
      const area = (uv.getX(i+1) - uv.getX(i)) * (uv.getY(i+2) - uv.getY(i))
        - (uv.getX(i+2) - uv.getX(i)) * (uv.getY(i+1) - uv.getY(i));
      if (Math.abs(area) > 1e-10) continue;
      const x = Math.abs(normal.getX(i)), y = Math.abs(normal.getY(i)), z = Math.abs(normal.getZ(i));
      for (let j = i; j < i + 3; j++) {
        if (y >= x && y >= z) uv.setXY(j, position.getX(j), position.getZ(j));
        else uv.setXY(j, position.getY(j), x > z ? position.getZ(j) : position.getX(j));
      }
    }
  }
  const material = new THREE.MeshStandardMaterial({
    name, color, vertexColors: !!geometry.attributes.color,
    roughness: name === 'metal' ? .61 : .86, metalness: name === 'metal' ? .55 : 0
  });
  const mesh = new THREE.Mesh(geometry, material);
  mesh.name = name;
  mesh.castShadow = mesh.receiveShadow = true;
  group.add(mesh);
}

// The split-rail contact solver intersects bottom faces against actual ground
// triangles. Sample a local grid once, including the offset feet of the riders.
function snapshot(points, heightAt, margin = 3) {
  const step = .32;
  const xs = points.map(p => p.x), zs = points.map(p => p.z);
  const x = Math.min(...xs) - margin, z = Math.min(...zs) - margin;
  const columns = 1 + Math.ceil((Math.max(...xs) + margin - x) / step);
  const rows = 1 + Math.ceil((Math.max(...zs) + margin - z) / step);
  const heights = new Float64Array(columns * rows);
  let planar = true;
  for (let j = 0; j < rows; j++) for (let i = 0; i < columns; i++) {
    const h = heightAt(x + i * step, z + j * step);
    heights[j * columns + i] = h;
    if (h !== 0) planar = false;
  }
  return planar ? null : { x, z, step, columns, rows, heights };
}

const roles = {
  pfosten: 'post', pfostenkopf: 'post-cap', tragpfosten: 'post', latte: 'picket', stakete: 'pale',
  lattenspitze: 'picket-tip', riegel: 'rail', querholz: 'rail', bohle: 'board', seil: 'rope',
  kreuzstrebe: 'brace', draht: 'wire', palisade: 'pile', 'torfluegel-stiel': 'gate-stile',
  'torfluegel-riegel': 'gate-rail', 'torfluegel-strebe': 'gate-brace'
};

// Capture each member while it is still distinct, before material batching.
function recorder(parts) {
  return (part, positions, vertexStart, triangleStart, triangleCount) => {
    const min = { x: Infinity, y: Infinity, z: Infinity }, max = { x: -Infinity, y: -Infinity, z: -Infinity };
    for (let i = vertexStart; i < positions.length; i += 3) {
      min.x = Math.min(min.x, positions[i]); max.x = Math.max(max.x, positions[i]);
      min.y = Math.min(min.y, positions[i+1]); max.y = Math.max(max.y, positions[i+1]);
      min.z = Math.min(min.z, positions[i+2]); max.z = Math.max(max.z, positions[i+2]);
    }
    const role = roles[part.rolle];
    const material = role === 'wire' ? 'metal' : role === 'rope' ? 'binding' : 'wood';
    parts.push({ ...part, role, material, triangleStart, triangleCount, bounds: { min, max } });
  };
}

function batchParts(group, parts, seed, origin) {
  const batches = new Map();
  const triangles = role => (batches.get(role)?.positions.length ?? 0) / 9;
  const colors = { stone: 0x9f9e91, binding: 0x705238, metal: 0x454846, wood: 0xb48b5d, endgrain: 0xd0a776 };
  for (const [index, part] of parts.entries()) {
    part.bounds = bounds(part.surface);
    const vertical = part.buried || part.id.includes('gate-stile');
    const shade = .91 + .09 * Math.cos(seed * 3.71 + index * 8.717);
    const base = Object.hasOwn(colors, part.kind) ? part.kind : 'wood';
    const [name, component] = part.id.replace(/^[LRG]-/, '').split('-');
    part.material = base;
    part.role = name === 'gate' ? 'gate-' + component
      : ({ staur: 'post', ski: 'rail', hybrid: 'transition-post', mortise: 'rail', stone: 'footing', return: 'return-rail' }[name] ?? name);
    part.triangleStart = triangles(base);
    const cutStart = triangles('endgrain');
    const a = new THREE.Vector3(), b = new THREE.Vector3();
    for (const triangle of part.surface) {
      const role = triangle.endGrain && base !== 'metal' ? 'endgrain' : base;
      if (!batches.has(role)) batches.set(role, { positions: [], uvs: [], colors: [] });
      const batch = batches.get(role);
      const p = triangle.points;
      const n = a.subVectors(p[1], p[0]).cross(b.subVectors(p[2], p[0]));
      const horizontalAxis = Math.abs(n.x) > Math.abs(n.z) ? 'z' : 'x';
      for (let k = 0; k < 3; k++) {
        const v = p[k];
        if (origin) batch.positions.push(v.x-origin.x,v.y-origin.y,v.z-origin.z);
        else batch.positions.push(v.x,v.y,v.z);
        batch.colors.push(shade, shade, shade);
        if (role === 'endgrain') batch.uvs.push(v[horizontalAxis], v.y);
        else if (vertical) batch.uvs.push(v.y, v[horizontalAxis] + index * .173);
        else batch.uvs.push(triangle.uv[k][1] + index * .173, triangle.uv[k][0] + index * .317);
      }
    }
    part.triangleCount = triangles(base) - part.triangleStart;
    const cutCount = triangles('endgrain') - cutStart;
    if (cutCount) {
      part.cutStart = cutStart;
      part.cutCount = cutCount;
    }
  }
  for (const [role, batch] of batches) {
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(batch.positions, 3));
    geometry.setAttribute('uv', new THREE.Float32BufferAttribute(batch.uvs, 2));
    geometry.setAttribute('color', new THREE.Float32BufferAttribute(batch.colors, 3));
    geometry.computeVertexNormals();
    geometry.computeBoundingBox();
    geometry.computeBoundingSphere();
    add(group, geometry, role, colors[role]);
    if (origin) group.children.at(-1).position.copy(origin);
  }
}

function measured(points, o, heightAt) {
  if (!o || typeof o !== 'object' || Array.isArray(o)) throw new TypeError('Expected fence section options.');
  checkPath(points);
  if (points.length !== 2 || points.some(p => Math.max(Math.abs(p.x), Math.abs(p.z)) > 1e5))
    throw new RangeError('Supply exactly two bearing centres within 100 km of the origin.');
  if (o.gate || o.gateWidth !== undefined || o.bay !== undefined)
    throw new RangeError('Use layout and two bearing centres to size a measured fence section.');
  const form = select(sections, o.section ?? 'square');
  const rows = within(o.rows ?? 2, 2, 4, true);
  const height = within(o.height ?? 1.04, .65, 1.5);
  const seed = within(o.seed ?? 7, 0, 0xffffffff, true);
  const margin = o.layout === 'gate' ? Math.min(4, Math.max(3, distance(...points))) : 3;
  return fitSection(points.map(({x,z})=>({x,z})), o.layout ?? 'bay', o.posts ?? 'both',
    { form, rows, height, seed, slope:0, measured:true, terrain:heightAt === flat ? null : snapshot(points, heightAt,margin) });
}

/** Reuse the audited contact geometry without creating any Three.js resources. */
export function planFenceSection(points, options = {}, terrain) {
  return measured(points, options, terrain === undefined ? flat : readSite(terrain).ground).joinery;
}

function split(group, kind, points, o, heightAt) {
  if (kind === 'post-rail' && (o.layout !== undefined || o.posts !== undefined)) {
    const plan = measured(points, o, heightAt);
    if (!plan.joinery.diagnostics.valid) throw new RangeError('The measured supports do not seat the fence section.');
    const base=plan.joinery.bearings[0].position;
    const far=Math.max(Math.abs(base.x),Math.abs(base.y),Math.abs(base.z))>=1000;
    batchParts(group, plan.parts, o.seed ?? 7, far ? base : undefined);
    return plan;
  }
  const type = splitRail[kind];
  const settings = {
    type, seed: o.seed ?? 7, slope: 0, form: select(sections, o.section ?? 'split'),
    layers: within(o.layers ?? 6, 3, 8, true), height: within(o.height ?? 1.25, 1, 1.5),
    bay: within(o.bay ?? (type === 'pfosten' ? 2.5 : 2.25), 2, 3),
    rows: within(o.rows ?? 3, 2, 4, true), spacing: within(o.spacing ?? .85, .7, 1),
    density: within(o.density ?? 2, 1, 3, true), direction: o.direction === -1 ? -1 : 1,
    binding: 'weide', gate: o.gate === true, gateWidth: within(o.gateWidth ?? 1.8, .9, 2.6),
    transition: within(o.transition ?? 50, 20, 80), spread: within(o.spread ?? .625, .45, .85)
  };
  const path = prepareFencePath(points, {
    layout: kind === 'worm' || kind === 'stake' ? 'worm' : 'plain',
    bay: settings.bay, spread: settings.spread
  });
  checkTurns(path.authoredPoints, path.closed);
  settings.terrain = heightAt === flat ? null : snapshot(points, heightAt);
  const plan = compileSplitRail(path, settings);
  const d = plan.diagnostics;
  if (!d.valid) throw new RangeError(d.constructionErrors[0] || 'The joint or terrain check failed. Try a gentler slope or wider bend.');
  delete plan.heightAt;
  batchParts(group, plan.parts, settings.seed);
  return { ...plan, closed: path.closed, runningM: path.length, anchors: path.authoredPoints };
}

// Folded leaf pairs grow directly out of the generated crown. Their roots are
// barycentric samples of real outer faces. Bound the total on long runs.
function leafCover(group, crown, seed) {
  const { position, normal, color } = crown.attributes;
  const ids = crown.index.array;
  const { leafScaleM, sprayBias, trim } = crown.userData.growthGrammar;
  const areas = new Float32Array(ids.length / 3);
  const positions = [], uvs = [], colors = [];
  let state = (seed ^ 0x937dd0a1) >>> 0;
  const random = () => ((state = (Math.imul(state, 1664525) + 1013904223) >>> 0) / 4294967296);
  const a = new THREE.Vector3(), b = new THREE.Vector3(), c = new THREE.Vector3();
  const axis = new THREE.Vector3(), side = new THREE.Vector3(), n = new THREE.Vector3();
  const root = new THREE.Vector3(), tip = new THREE.Vector3(), left = new THREE.Vector3(), right = new THREE.Vector3();
  // Area weighting matters on a clipped profile. Its few broad side faces
  // would otherwise be nearly bare compared with the narrow crown faces.
  let area = 0;
  for (let i = 0; i < ids.length; i += 3) {
    a.fromBufferAttribute(position, ids[i]);
    b.fromBufferAttribute(position, ids[i + 1]).sub(a);
    c.fromBufferAttribute(position, ids[i + 2]).sub(a);
    n.crossVectors(b, c);
    const size = n.length();
    if (n.y > -.42 * size) area += areas[i / 3] = size * .5;
  }
  const density = Math.min(570, 12000 / Math.max(area, .001));
  let quota = 0;
  for (let i = 0; i < ids.length; i += 3) {
    quota += density * areas[i / 3];
    if (quota < 1) continue;
    const j = ids[i], k = ids[i + 1], l = ids[i + 2];
    a.fromBufferAttribute(position, j);
    b.fromBufferAttribute(position, k);
    c.fromBufferAttribute(position, l);
    n.fromBufferAttribute(normal, j);
    while (quota >= 1) {
      quota--;
      const u = Math.sqrt(random()), v = random();
      root.copy(a).multiplyScalar(1 - u).addScaledVector(b, u * (1 - v)).addScaledVector(c, u * v);
      const length = (.045 + leafScaleM * .45) * (.64 + random() * .75);
      const width = length * (.275 - sprayBias * .16);
      axis.set(random() - .5, random() * .88 - .35, random() - .5).projectOnPlane(n);
      if (axis.lengthSq() < 1e-8) continue;
      axis.normalize();
      side.crossVectors(n, axis);
      const lift = (.10 + random() * .46) * (1.17 - trim * .46);
      tip.copy(root).addScaledVector(axis, length).addScaledVector(n, length * lift);
      left.copy(root).lerp(tip, .46).addScaledVector(n, -width * .20);
      right.copy(left).addScaledVector(side, -width);
      left.addScaledVector(side, width);
      const tone = (.62 + random() * .71) * color.getY(j);
      for (const p of [root, right, tip, root, tip, left]) {
        positions.push(p.x, p.y, p.z);
        const shade = tone * (p === root ? .60 : p === tip ? 1.12 : 1);
        colors.push(shade, shade, shade * (.85 + .15 * sprayBias));
      }
      uvs.push(0, .5, .46, 0, 1, .5, 0, .5, 1, .5, .46, 1);
    }
  }
  if (!positions.length) return;
  const leaves = new THREE.BufferGeometry();
  leaves.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  leaves.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
  leaves.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  leaves.computeVertexNormals();
  add(group, leaves, 'foliage', 0x779443);
  const mesh = group.children.at(-1);
  mesh.name = 'leaves';
  mesh.material.side = THREE.DoubleSide;
}

export function build(kind, points, options = {}, heightAt = flat) {
  checkPath(points);
  if (options.seed !== undefined) within(options.seed, 0, 0xffffffff, true);
  if (typeof heightAt !== 'function') throw new TypeError('heightAt must be a function.');
  const sample = heightAt === flat ? flat : (x, z) => {
    const y = heightAt(x, z);
    if (!Number.isFinite(y)) throw new TypeError('heightAt must return a finite height in metres.');
    return y;
  };
  const group = new THREE.Group();
  group.name = kind;
  if (Object.hasOwn(splitRail, kind)) return { group, plan: split(group, kind, points, options, sample) };

  const path = prepareConstructionCenterline(points, {
    widthM: kind === 'hedge' ? THREE.MathUtils.clamp(options.width ?? .6, .2, 1.6) : .4, allowClosure: true,
    densify: anchors => resamplePolyline(anchors, .14)
  });
  checkTurns(path.authoredPoints, path.closed);
  const input = { centerline: path.compilerReadyPoints, heightAt: sample, closed: path.closed };
  const { height, seed = 7, bay, gap, rows } = options;
  let plan;
  const parts = [];
  if (kind === 'palisade') {
    plan = planePalisadenreihe({ ...input, settings: {
      bauart: select(profiles, options.style ?? 'border'), sichtHoeheM: height, durchmesserM: options.diameter, seed
    } });
    const result = kompilierePalisadenreihe(THREE, plan, { includeFoundation: !!options.foundation, record: recorder(parts) });
    add(group, result.woodGeometry, 'wood');
    add(group, result.foundationGeometry, 'stone');
    if (result.foundationGeometry) parts.push({
      id: 'gravel-bed', role: 'foundation', material: 'stone',
      triangleStart: 0, triangleCount: (result.foundationGeometry.index?.count ?? result.foundationGeometry.attributes.position.count) / 3,
      bounds: result.foundationGeometry.boundingBox
    });
    plan = { ...plan, parts };
  } else if (kind === 'chestnut') {
    plan = planeStaketenzaun({ ...input, settings: {
      hoeheM: height, lichteWeiteM: gap, pfostenZielabstandM: bay, verbindungsReihen: rows, seed,
      verbindung: select(bindings, options.binding ?? 'wire')
    } });
    const result = kompiliereStaketenzaun(THREE, plan, recorder(parts));
    add(group, result.woodGeometry, 'wood');
    add(group, result.connectorGeometry, options.binding === 'rope' ? 'binding' : 'metal');
    plan = { ...plan, parts };
  } else {
    const hedge = kind === 'hedge';
    const settings = hedge ? { ...options, seed } : {
      fenceType: select(panels, kind), height: height ?? 1.15, width: options.postWidth,
      postSpacing: bay ?? 2, railCount: rows ?? 2, picketGap: gap ?? .07,
      picketWidth: options.picketWidth, seed, openings: options.openings
    };
    const source = { settings, adapted: { points: input.centerline }, heightAt: sample, closed: path.closed };
    const result = (hedge ? compileHedge : compileFence)(THREE, source);
    if (!result) throw new RangeError('The fence path is too short.');
    const { geometry, bauteile, ...summary } = result;
    add(group, geometry, hedge ? 'foliage' : 'wood', hedge ? 0x4f662f : 0xd8b794);
    // At distance the seeded, closed crown carries the whole silhouette.
    if (hedge && options.detail !== 'low') leafCover(group, geometry, seed);
    if (hedge) {
      const bounds = new THREE.Box3().setFromObject(group);
      parts.push({ id: 'hedge', role: 'hedge', material: 'foliage', species: result.species, bounds });
      summary.triangles += (group.getObjectByName('leaves')?.geometry.attributes.position.count ?? 0) / 3;
    } else for (const p of bauteile) {
      parts.push({
        ...p, role: roles[p.art], material: 'wood',
        ...(p.von && p.bis && { from: p.von, to: p.bis }),
        bounds: {
          min: { x: p.x - p.spanneX / 2, y: p.untenY, z: p.z - p.spanneZ / 2 },
          max: { x: p.x + p.spanneX / 2, y: p.obenY, z: p.z + p.spanneZ / 2 }
        }
      });
    }
    plan = { ...summary, closed: path.closed, parts };
  }
  return { group, plan: { ...plan, anchors: path.authoredPoints } };
}
