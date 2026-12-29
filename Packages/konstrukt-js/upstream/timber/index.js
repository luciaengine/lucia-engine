import * as THREE from 'three';
import { prepareConstructionCenterline } from './construction-centerline.js';
import { createArcTable, resamplePolyline } from './path-layout.js';
import { planePergola } from './pergola-planer.js';
import { kompilierePergola } from './pergola-compiler.js';
import { compileBoardwalk } from './boardwalk-compiler.js';
import { deckClearance, distance } from '../terrain/site.js';
import { compileTimberStairs } from './timber-stairs-compiler.js';
import { verschmelze } from './holzbau.js';
import { walkAccess } from './walkways.js';

const sides = { none: 'ohne', both: 'beidseitig', left: 'links', right: 'rechts' };
// The old frame planner measures its positive side towards +Z. Unify all
// public side options with the walkways: left of +X is -Z in a Y-up view.
const frameSide = { ...sides, left: 'rechts', right: 'links' };
const braces = { none: 'ohne', ends: 'enden', alternate: 'wechselnd', all: 'alle' };
const rails = { rail: 'koppel', cross: 'kreuz', rope: 'seil', picket: 'latte', horizontal: 'querstab' };
const clamp = THREE.MathUtils.clamp;

function densify(anchors) {
  const { totalLength } = createArcTable(anchors);
  if (anchors.length < 2 || totalLength < 0.01) return anchors;
  if (anchors.length === 2) return resamplePolyline(anchors, 0.12);
  const closed = anchors[0].x === anchors.at(-1).x && anchors[0].z === anchors.at(-1).z;
  const knots = (closed ? anchors.slice(0, -1) : anchors).map(p => new THREE.Vector3(p.x, 0, p.z));
  if (knots.length < 3) throw new RangeError('This path folds back over itself.');
  const curve = new THREE.CatmullRomCurve3(knots, closed, 'centripetal');
  curve.arcLengthDivisions = Math.max(100, knots.length * 12);
  return curve.getSpacedPoints(Math.ceil(totalLength / 0.12)).map(({ x, z }) => ({ x, z }));
}

// If a painted bend would invert the inner boards, round it over a
// construction-scale window. A broad curve or straight run is left alone.
function roundBends(path, width) {
  const { closed, compilerReadyPoints: original } = path;
  const last = original.length - 1;
  if (last < 4) return;
  const step = createArcTable(original).totalLength / last;
  const radius = Math.max(2, Math.ceil(width / step));
  const get = (points, i) => points[closed ? (i % last + last) % last : clamp(i, 0, last)];
  const tooTight = points => points.some((b, i) => {
    if (!closed && (i === 0 || i === last)) return false;
    const a = get(points, i - 1), c = get(points, i + 1);
    const dx = b.x - a.x, dz = b.z - a.z, ex = c.x - b.x, ez = c.z - b.z;
    const chords = Math.hypot(dx, dz) * Math.hypot(ex, ez) * Math.hypot(dx + ex, dz + ez);
    return chords < 1e-10 || 2 * Math.abs(dx * ez - dz * ex) * width * 0.72 > chords;
  });
  let points = original;
  for (let pass = 0; pass < 4 && tooTight(points); pass++) {
    points = points.map((p, i) => {
      if (!closed && (i === 0 || i === last)) return p;
      const window = closed ? radius : Math.min(radius, i, last - i);
      let x = 0, z = 0;
      for (let j = -window; j <= window; j++) {
        const q = get(points, i + j), w = window + 1 - Math.abs(j);
        x += q.x * w;
        z += q.z * w;
      }
      const divisor = (window + 1) ** 2;
      return { x: x / divisor, z: z / divisor };
    });
  }
  if (points === original) return;
  const offset = Math.max(...points.map((p, i) => Math.hypot(p.x - original[i].x, p.z - original[i].z)));
  if (offset > width * 0.70 || tooTight(points)) throw new RangeError('This curve is too tight. Widen it or use a narrower structure.');
  path.diagnostics.maximumOffsetM = Math.max(path.diagnostics.maximumOffsetM, offset);
  path.compilerReadyPoints = resamplePolyline(points, 0.12);
}

// Keep accidental returns from placing two structures on top of each other.
// Check distant stretches only. A single tight sample is not a hairpin.
function checkPath(path, width) {
  const { points, lengths, totalLength } = createArcTable(path.compilerReadyPoints);
  if (totalLength < 0.5) throw new RangeError('Draw a path at least 0.5 m long.');
  const grid = new Map();
  for (const [i, p] of points.entries()) {
    const gx = Math.floor(p.x / width), gz = Math.floor(p.z / width);
    for (let x = gx - 1; x <= gx + 1; x++) for (let z = gz - 1; z <= gz + 1; z++) {
      for (const j of grid.get(x + ',' + z) ?? []) {
        const run = lengths[i] - lengths[j];
        if (run < width * 1.65 || (path.closed && totalLength - run < width * 1.65)) continue;
        if (Math.hypot(p.x - points[j].x, p.z - points[j].z) < width * 0.97) {
          throw new RangeError('Two stretches overlap. Widen the return or reduce the structure width.');
        }
      }
    }
    const key = gx + ',' + gz;
    if (!grid.has(key)) grid.set(key, []);
    grid.get(key).push(i);
  }
}

function mesh(group, geometry, materialName) {
  if (!geometry) return;
  const material = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: materialName === 'fabric' ? 0.9 : 0.83,
    side: materialName === 'fabric' ? THREE.DoubleSide : THREE.FrontSide });
  material.name = materialName;
  const batch = new THREE.Mesh(geometry, material);
  batch.name = materialName;
  batch.castShadow = batch.receiveShadow = true;
  group.add(batch);
}

const roles = {
  pfosten: 'post', querbalken: 'crossbeam', laengstraeger: 'beam', dachlamelle: 'rafter',
  strebe: 'brace', rankgitter: 'lattice', gitterrahmen: 'panel-frame', mauer: 'block',
  mauerabdeckung: 'coping', bohle: 'board', schwelle: 'sleeper', traeger: 'joist',
  jochbalken: 'bearer', stelze: 'pile', stiel: 'upright', wange: 'stringer',
  querriegel: 'tie', riegel: 'rail', trittstufe: 'tread', setzstufe: 'riser',
  pfostenkopf: 'post-cap', kreuzstrebe: 'cross-brace', seil: 'rope', latte: 'picket', manschette: 'splice',
  steinpfeiler: 'stone-pier', pfeilerabdeckung: 'stone-pier-cap', stoffbahn: 'cloth-panel', stoffschlaufe: 'cloth-loop'
};

function nameParts(parts) {
  for (const [i, p] of parts.entries()) {
    p.role ??= roles[p.rolle ?? p.art] ?? p.art;
    if (p.role === 'railing') {
      p.id = p.side + '-' + p.id;
      p.component = roles[p.art] ?? p.art;
    }
    p.material = ['block', 'coping', 'stone-pier', 'stone-pier-cap'].includes(p.role) ? 'stone'
      : ['cloth-panel', 'cloth-loop'].includes(p.role) ? 'fabric' : 'wood';
    if (p.von && p.bis) { p.from = p.von; p.to = p.bis; }
    p.id ??= p.role + '-' + i;
    p.bounds ??= {
      min: { x: p.x - p.spanneX / 2, y: p.untenY, z: p.z - p.spanneZ / 2 },
      max: { x: p.x + p.spanneX / 2, y: p.obenY, z: p.z + p.spanneZ / 2 }
    };
  }
  return parts;
}

/** Build a terrain-aware timber assembly without a renderer or a DOM. */
export function build(kind, points, options = {}, heightAt = () => 0, site) {
  const pergola = kind === 'pergola', trellis = kind === 'trellis', stairs = kind === 'stairs';
  if (!pergola && !trellis && !stairs && kind !== 'boardwalk') throw new RangeError('Unknown timber kind: ' + kind);
  const width = trellis ? 0.4 : pergola ? clamp(options.width ?? 2.2, 1.8, 5)
    : stairs ? clamp(options.width ?? 1.4, 0.5, 3) : clamp(options.width ?? 1.6, 0.5, 4);
  if (!Number.isFinite(width)) throw new TypeError('Expected a finite structure width.');
  const supportWidth = pergola ? options.supportWidth ?? width : width;
  if (pergola && (!Number.isFinite(supportWidth) || supportWidth < .8 || supportWidth > 5))
    throw new RangeError('Choose a supportWidth from 0.8 to 5 m.');
  if (pergola && options.postWidth !== undefined &&
      (!Number.isFinite(options.postWidth) || options.postWidth < .12 || options.postWidth > .26))
    throw new RangeError('Choose a postWidth from 0.12 to 0.26 m.');
  if (options.canopy !== undefined && !['none', 'cloth'].includes(options.canopy))
    throw new RangeError('Choose none or cloth for the canopy.')
  if (options.fabricColor !== undefined && !['terracotta', 'sand', 'ivory', 'sage'].includes(options.fabricColor))
    throw new RangeError('Choose terracotta, sand, ivory or sage for fabricColor.')
  if (options.clothSagM !== undefined && (!Number.isFinite(options.clothSagM) || options.clothSagM < .08 || options.clothSagM > .38))
    throw new RangeError('Choose clothSagM between 0.08 and 0.38 m.')
  if (options.stonePiers !== undefined && typeof options.stonePiers !== 'boolean')
    throw new TypeError('Expected a boolean for stonePiers.')
  if ((options.canopy === 'cloth' || options.stonePiers) && !pergola)
    throw new RangeError('Cloth and stone piers are available on pergolas.')
  const pathWidth = Math.max(width, supportWidth);
  const path = prepareConstructionCenterline(points, { widthM: pathWidth, allowClosure: true, densify });
  checkPath(path, pathWidth);
  roundBends(path, pathWidth);
  if (stairs && path.closed) throw new RangeError('Stairs need distinct start and end points.');
  const centerline = path.compilerReadyPoints;
  const terrainAt = (x, z) => {
    const h = heightAt(x, z);
    if (!Number.isFinite(h) || Math.abs(h) > 1e5) throw new TypeError('heightAt must return a finite, local height in metres.');
    return h;
  };
  const group = new THREE.Group();
  group.name = kind;
  const plan = { kind, closed: path.closed, anchors: path.authoredPoints, centerline, diagnostics: path.diagnostics };
  if (pergola || trellis) {
    const settings = {
      breiteM: width,
      supportWidthM: supportWidth,
      pfostenM: options.postWidth,
      lichteHoeheM: trellis ? 3.4 : options.height ?? 2.5,
      zielJochM: options.bay ?? (trellis ? 2.4 : 2.6),
      dachRasterM: options.spacing ?? 0.7,
      fachwerkModus: trellis ? 'ohne' : braces[options.braces] ?? 'alle',
      spalierSeite: trellis ? 'links' : frameSide[options.trellis] ?? 'rechts',
      spalierHoeheM: options.trellisHeight ?? (trellis ? 1.35 : 1),
      gitterRasterM: options.lattice ?? 0.30,
      mauerSeite: trellis && options.plinth !== 'none' ? 'links'
        : options.plinth !== undefined ? frameSide[options.plinth] ?? 'rechts'
          : options.stonePiers ? 'ohne' : 'rechts',
      mauerHoeheM: options.plinthHeight ?? 0.5,
      canopyMode: options.canopy ?? 'none', fabricColor: options.fabricColor ?? 'terracotta',
      clothSagM: options.clothSagM ?? .22, stonePiers: options.stonePiers ?? false,
      seed: options.seed
    };
    const frame = planePergola({ centerline, settings, heightAt: terrainAt, trellis, closed: path.closed });
    const result = kompilierePergola(THREE, frame);
    mesh(group, result.holzGeometry, 'wood');
    mesh(group, result.mauerGeometry, 'stone');
    mesh(group, result.stoffGeometry, 'fabric');
    return { group, plan: { ...plan, frame, parts: nameParts(result.bauteile), bays: frame.jochAnzahl,
      ...(frame.stoffbahnen?.length ? { cloth: { mode: 'draped', color: frame.settings.fabricColor,
        sagM: frame.settings.clothSagM, panels: frame.stoffbahnen.map(p=>({
          id:p.id, stationStart:p.stationStart, stationEnd:p.stationEnd, supportIds:p.supportIds,
          from:p.von, to:p.bis, sagM:p.sagM, folds:p.folds
        })), attachments: frame.stoffschlaufen } } : {}),
      ...(pergola ? { supportWidth, clearWidth:frame.clearWidthM, supportAxes:frame.supportAxes } : {}) } };
  }

  const supportProfile = centerline.map(p => terrainAt(p.x, p.z));
  const change = supportProfile.at(-1) - supportProfile[0];
  const settings = {
    width, seed: options.seed, color: '#56351c',
    postSpacing: options.bay ?? 1.8, railingMode: sides[options.railing] ?? 'beidseitig',
    railingHeight: options.railingHeight, fenceType: rails[options.railStyle] ?? 'koppel',
    railCount: options.railCount ?? 2,
    deckRise: options.deckRise ?? 0.85, plankWidth: options.plankWidth ?? 0.16,
    plankGap: options.plankGap, deckPattern: options.pattern === 'along' ? 'laengs' : 'quer',
    rise: options.rise ?? (Math.abs(change) < 0.3 ? 1.8 : 0), targetRiser: options.targetRiser
  };
  // The stair solver works uphill. Reversing its assembly direction avoids
  // burying descending treads in the stringer and preserves the authored side.
  const descending = stairs && change + settings.rise < 0;
  const line = descending ? centerline.slice().reverse() : centerline;
  if (descending) {
    supportProfile.reverse();
    settings.rise *= -1;
    if (settings.railingMode === 'links') settings.railingMode = 'rechts';
    else if (settings.railingMode === 'rechts') settings.railingMode = 'links';
  }
  const compile = stairs ? compileTimberStairs : compileBoardwalk;
  if (!stairs && options.headroom !== undefined) distance(options.headroom, 'headroom');
  // A dry cliff edge needs the same grade envelope as a riverbank.
  const maxGrade = options.maxGrade === undefined && site?.meshes.length ? .14 : options.maxGrade;
  const deckLift = site && !stairs ? (surfaces, below) => {
    plan.clearance = deckClearance(site, surfaces, options, below);
    return plan.clearance.lift;
  } : undefined;
  const result = compile(THREE, {
    adapted: { points: line }, compilerReadyPoints: line, closed: path.closed,
    settings, supportProfile, terrainAt, waterAt:site?.water, deckLift,
    freeboard: options.freeboard, maxGrade
  });
  if (!result) throw new RangeError('The path is too short to build this structure.');
  const wood = result.railings?.length ? verschmelze(THREE, [result.geometry, ...result.railings]) : result.geometry;
  mesh(group, wood, 'wood');
  const surface = result.laufFlaeche().profil;
  if (descending) {
    surface.reverse();
    result.stairPlan.riser *= -1;
    for (const part of result.bauteile) if (part.role === 'railing') part.side = part.side === 'left' ? 'right' : 'left';
  }
  const parts = nameParts(result.bauteile);
  return { group, plan: {
    ...plan, parts, frame: result.fachwerkPlan, surface,
    ...walkAccess(result.surfaces, parts, path.closed, descending),
    ...(stairs ? { stairs: result.stairPlan } : { deckRise: result.heightM, width: result.widthM })
  } };
}
