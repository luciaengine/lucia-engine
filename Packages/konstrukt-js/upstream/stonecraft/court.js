import { Color, Vector3 } from 'three';
import { clamp, dimension, hash, swatch } from './solid.js';

const sandstone = [0xa85d46, 0xb16b50, 0xa35743, 0xb87558, 0xa8614b, 0x99533f];
const trim = [0xb87859, 0xb26950, 0xbf7a5a, 0xac654d];
const clay = [0x954b33, 0xb05a3b, 0xad6045, 0xc07753, 0xa15136, 0xa6533d, 0x984932, 0x874737];
const fired = [0x755344, 0x765a4a, 0x865b43, 0x7d6050, 0x785246];
const buff = [0xb69b7a, 0xbdab8c, 0xbca484, 0xc0ad8e, 0xb6a084, 0xb49b7c];
const dressed = [0xc6b28f, 0xbba889, 0xc2af91, 0xbca58a];
const sides = [['left', -1], ['right', 1]];

// All panels, plinth joints, piers and caps use one piecewise-linear offset
// frame. An exposed cap may project beyond either end of the authored path.
function framing(site) {
  const { plan, at } = site;
  const n = plan.anchors.length > 2 ? Math.ceil(plan.length / 0.18) : 1;
  const pitch = plan.length / n;
  const frames = Array.from({ length: n + 1 }, (_, i) => {
    const p = at(i * pitch), q = at(i * pitch, 1);
    return { ...p, nx: q.x - p.x, nz: q.z - p.z };
  });
  function sample(s, t = 0) {
    if (plan.closed) s = ((s % plan.length) + plan.length) % plan.length;
    if (s < 0 || s > plan.length) {
      const p = s < 0 ? frames[0] : frames[n], extra = s < 0 ? s : s - plan.length;
      return { x: p.x + p.nx * t + p.nz * extra, z: p.z + p.nz * t - p.nx * extra };
    }
    const i = Math.min(n - 1, Math.floor(s / pitch));
    const a = frames[i], b = frames[i + 1], f = s / pitch - i;
    return {
      x: a.x + (b.x - a.x) * f + t * (a.nx + (b.nx - a.nx) * f),
      z: a.z + (b.z - a.z) * f + t * (a.nz + (b.nz - a.nz) * f),
    };
  }
  return { ...site, at: sample, pitch };
}

function surveySection(site, index, from, to, faceOffset) {
  const section = { index, fromStation: from, toStation: to };
  const n = 2 * Math.max(1, Math.ceil((to - from) / 0.28));
  for (const [side, sign] of sides) {
    const samples = [];
    for (let i = 0; i <= n; i++) {
      const station = from + (to - from) * i / n;
      const p = site.at(station, sign * faceOffset);
      samples.push({ station, ...p, groundY: site.ground(p) });
    }
    section[side] = {
      samples, groundY: samples[n / 2].groundY,
      groundMin: Math.min(...samples.map(p => p.groundY)),
      groundMax: Math.max(...samples.map(p => p.groundY)),
    };
  }
  return section;
}

function finishSurvey(section, topY) {
  section.topY = topY;
  for (const [side] of sides) {
    const face = section[side];
    face.exposedHeight = topY - face.groundY;
    for (const p of face.samples) p.exposedHeight = topY - p.groundY;
  }
}

// A clockwise (offset, elevation) profile gives a positive end cap. The
// opposite cap is wound in reverse so a free end is an actual closed solid.
function sweep(site, role, start, end, profile, fields, color, bevel = 0, plaster = false) {
  const low = site.plan.detail === 'low';
  const e = low || site.compact ? 0 : Math.min(bevel, (end - start) * 0.12);
  const left = Math.min(...profile.map(p => p[0])), right = Math.max(...profile.map(p => p[0]));
  const bottomY = Math.min(...profile.map(p => p[1])), topY = Math.max(...profile.map(p => p[1]));
  const tm = (left + right) / 2, ym = (bottomY + topY) / 2;
  const batch = site.member(role, { stationStart: start, stationEnd: end, bottomY, topY, ...fields },
    color, plaster ? 'plaster' : 'stone');
  const stations = [];
  if (e) stations.push(start + e, end - e);
  for (let i = Math.floor(start / site.pitch) + 1; i * site.pitch < end; i++) stations.push(i * site.pitch);
  if (role === 'plaster' && !low) {
    const n = Math.ceil((end - start) / 0.19);
    for (let i = 1; i < n; i++) stations.push(start + (end - start) * i / n);
  }
  const cuts = [start];
  for (const s of stations.sort((a, b) => a - b)) {
    if (s - cuts.at(-1) > 0.00015 && end - s > 0.00015) cuts.push(s);
  }
  cuts.push(end);
  const vertex = (s, t, y) => {
    const p = site.at(s, t);
    return new Vector3(p.x, y, p.z);
  };
  let prev;
  for (const [i, s] of cuts.entries()) {
    const boundary = !i || i === cuts.length - 1;
    const ring = profile.map(([offset, elevation]) => {
      const t = boundary ? offset + (tm - offset) * Math.min(0.35, 2 * e / (right - left)) : offset;
      const y = boundary ? elevation + (ym - elevation) * Math.min(0.35, 2 * e / (topY - bottomY)) : elevation;
      const p = vertex(s, t, y);
      if (plaster) {
        const margin = Math.min(y - bottomY, topY - y, s - start, end - s);
        const wash = Math.sin(s * 5 + y * 1.8) * 0.016 + Math.cos(s * 11 - y * 8) * 0.010;
        p.tone = 1 + wash - 0.15 * Math.exp(-margin / 0.05);
      } else p.tone = boundary && e ? 0.82 : 1;
      return p;
    });
    const center = boundary ? vertex(s, tm, ym) : null;
    for (let j = 0; j < ring.length; j++) {
      const k = (j + 1) % ring.length;
      if (prev) batch.quad(prev[j], prev[k], ring[k], ring[j]);
      if (!i) batch.tri(center, ring[k], ring[j]);
      else if (boundary) batch.tri(center, ring[j], ring[k]);
    }
    prev = ring;
  }
}

function box(left, right, bottom, top, cut = 0, ridge = 0) {
  const e = Math.min(cut, (right - left) * 0.2, (top - bottom) * 0.18);
  if (!e && !ridge) return [[left, bottom], [left, top], [right, top], [right, bottom]];
  const crown = top - ridge;
  const points = [
    [left + e, bottom], [left, bottom + e], [left, crown - e], [left + e, crown],
    [right - e, crown], [right, crown - e], [right, bottom + e], [right - e, bottom],
  ];
  if (ridge) points.splice(4, 0, [(left + right) / 2, top]);
  return points;
}

// A closed loft with four or six vertices per station. The middle seam of
// a six-sided section divides the folded tile or bevel into two convex faces.
function loft(site, role, fields, color, rings) {
  const batch = site.member(role, fields, color);
  for (let i = 1; i < rings.length; i++) {
    const prev = rings[i - 1], ring = rings[i];
    for (let j = 0; j < ring.length; j++) {
      const k = (j + 1) % ring.length;
      batch.quad(prev[j], prev[k], ring[k], ring[j]);
    }
  }
  function cap(ring, reverse) {
    const [a, b, c, d, e, f] = ring;
    const quad = (p, q, r, s) => reverse ? batch.quad(s, r, q, p) : batch.quad(p, q, r, s);
    quad(a, b, c, f ?? d);
    if (f) quad(f, c, d, e);
  }
  cap(rings[0], true);
  cap(rings.at(-1), false);
}

function vertex(site, s, t, y) {
  const p = site.at(s, t);
  return new Vector3(p.x, y, p.z);
}

// Exposed stretchers are individually seated in a recessed mortar bed.
// On a tight bend keep the same construction cut as the backing at each
// change of tangent. Straight units only need two cross sections.
function stretcher(site, meta, sign, half, color, relief) {
  const { stationStart: a, stationEnd: b, bottomY, topY } = meta;
  const e = site.plan.detail === 'low' || site.compact ? 0 : Math.min(0.0025, (b - a) * 0.08);
  const stations = [a];
  if (site.pitch < site.plan.length) {
    const t = half * sign, p = site.at(a, t), q = site.at(b, t);
    for (let i = Math.floor(a / site.pitch) + 1; i * site.pitch < b; i++) {
      const s = i * site.pitch;
      if (s - a < 0.006 || b - s < 0.006) continue;
      const u = (s - a) / (b - a), v = site.at(s, t);
      if (Math.hypot(v.x - p.x - u * (q.x - p.x), v.z - p.z - u * (q.z - p.z)) > 0.002)
        stations.push(s);
    }
  }
  stations.push(b);
  if (sign < 0) stations.reverse();
  const rings = stations.map(s => {
    const x = s === a ? s + e : s === b ? s - e : s;
    const back = sign * (half - 0.03), face = sign * (half + relief);
    const ring = [vertex(site, s, back, bottomY), vertex(site, s, back, topY)];
    if (e) ring.push(vertex(site, s, face - sign * e, topY));
    ring.push(vertex(site, x, face, topY - e), vertex(site, x, face, bottomY + e));
    if (e) ring.push(vertex(site, s, face - sign * e, bottomY));
    return ring;
  });
  loft(site, 'brick', meta, color, rings);
}

function brickField(site, section, side, sign, core, half, seed) {
  const { fromStation: a, toStation: b, fieldTopY: top, index } = section;
  const face = section[side], base = face.plinthTopY;
  const meta = { section: index, side };
  const exposed = half - 0.007;
  const bed = sign < 0 ? box(-exposed, -core, base, top) : box(core, exposed, base, top);
  sweep(site, 'mortar', a, b, bed, meta, new Color(0xb69e80), 0, true);
  const count = Math.max(1, Math.round((b - a) / 0.30));
  const rows = Math.max(1, Math.round((top - base) / 0.10));
  const dy = (top - base) / rows, dx = (b - a) / count;
  face.brickCourses = rows;
  face.brickHeight = dy;
  for (let row = 0; row < rows; row++) {
    const offset = (row & 1) && count > 1 ? 0.5 : 0;
    const bottomY = base + row * dy + 0.005, topY = base + (row + 1) * dy - 0.005;
    for (let i = 0; i < count + offset; i++) {
      const stationStart = Math.max(a, a + (i - offset) * dx) + 0.005;
      const stationEnd = Math.min(b, a + (i + 1 - offset) * dx) - 0.005;
      const key = seed + row * 257 + i * 41 + sign * 317;
      const tone = swatch(clay, key, row === 0 || row === rows - 1 ? 0.9 : 1);
      stretcher(site, { ...meta, course: row, stationStart, stationEnd, bottomY, topY },
        sign, half, tone, (hash(key) % 5 - 2) * 0.0007);
    }
  }
}

// Corrugated clay saddles bridge a continuous double-pitched bed. Both
// eaves have the same overhang and terminate below the centre ridge.
function tileCoping(site, section, seed) {
  const { plan } = site;
  const { fromStation: a, toStation: b, fieldTopY: y, topY, index } = section;
  const half = plan.width / 2, w = half + plan.capOverhang, h = topY - y;
  const shoulder = y + h * (0.52 - 0.4 * half / w) + 0.003;
  const bed = [[-half, y], [-half, shoulder], [0, y + h * 0.52 + 0.003], [half, shoulder], [half, y]];
  sweep(site, 'tile-bed', a, b, bed, { section: index }, new Color(0x887565));
  const n = Math.max(1, Math.round((b - a) / 0.22));
  const pitch = (b - a) / n, cuts = plan.detail === 'low' ? 4 : 8;
  for (let i = 0; i < n; i++) {
    const stationStart = a + pitch * i + 0.0008, stationEnd = a + pitch * (i + 1) - 0.0008;
    const rings = Array.from({ length: cuts + 1 }, (_, j) => {
      const u = j / cuts, s = stationStart + (stationEnd - stationStart) * u;
      const eave = y + h * (0.12 + 0.15 * (1 - Math.cos(2 * Math.PI * u)));
      const crown = eave + 0.4 * h, t = 0.18 * h;
      return [vertex(site, s, -w, eave), vertex(site, s, -w, eave + t),
        vertex(site, s, 0, crown + t), vertex(site, s, w, eave + t),
        vertex(site, s, w, eave), vertex(site, s, 0, crown)];
    });
    loft(site, 'coping', { section: index, capStyle: 'tile', stationStart, stationEnd,
      bottomY: y + 0.12 * h, topY }, swatch(fired, seed + i * 47), rings);
  }
}

function panel(site, section) {
  const { plan } = site;
  const { fromStation: a, toStation: b, index, fieldTopY } = section;
  const half = plan.width / 2, core = half - 0.033;
  const low = plan.detail === 'low';
  const seed = hash(plan.seed + index * 1901);
  const lime = new Color(0xe8dbc1).multiplyScalar(0.97 + (seed % 31) / 600);
  const backing = box(-core, core, section.baseY, fieldTopY);
  sweep(site, 'core', a, b, backing, { section: index }, lime, 0, true);

  for (const [side, sign] of sides) {
    const meta = { section: index, side }, face = section[side];
    const interval = (l, r) => sign < 0 ? [-r, -l] : [l, r];
    const y0 = face.plinthTopY, y1 = fieldTopY;
    if (plan.field === 'brick') brickField(site, section, side, sign, core, half, seed);
    else {
      const [left, right] = interval(core, half);
      const profile = [[left, y0]];
      if (!low && sign < 0) profile.push([left, y0 + 0.048], [left, (y0 + y1) / 2], [left, y1 - 0.048]);
      profile.push([left, y1], [right, y1]);
      if (!low && sign > 0) profile.push([right, y1 - 0.048], [right, (y0 + y1) / 2], [right, y0 + 0.048]);
      profile.push([right, y0]);
      sweep(site, 'plaster', a, b, profile, meta, lime, 0, true);
    }

    // Independent courses on the two sides let one face retain a terrace
    // while the other descends to the lane. The core fills the level change.
    const divisions = Math.max(1, Math.round((b - a) / 0.52)) * 2;
    for (let row = 0; row < face.courses; row++) {
      const top = y0 - plan.sillHeight - row * plan.courseHeight;
      const base = top - plan.courseHeight;
      for (let i = 0; i < divisions;) {
        const j = Math.min(divisions, i + (!i && (row & 1) ? 1 : 2));
        const stone = box(...interval(core, half + plan.projection), base, top, low ? 0 : 0.006);
        const tone = swatch(site.blocks, seed + sign * 317 + row * 193 + i * 41);
        sweep(site, 'sandstone-plinth', a + (b - a) * i / divisions, a + (b - a) * j / divisions,
          stone, { ...meta, course: row }, tone, 0.007);
        i = j;
      }
    }
    const table = box(...interval(core, half + plan.projection + 0.013), y0 - plan.sillHeight, y0, low ? 0 : 0.008);
    sweep(site, 'water-table', a, b, table, meta, swatch(site.trim, seed + sign * 31, 1.05), 0.004);
  }

  if (plan.coping && plan.capStyle === 'tile') tileCoping(site, section, seed);
  else if (plan.coping) {
    const n = Math.max(1, Math.round((b - a) / 0.74));
    const w = half + plan.capOverhang;
    for (let i = 0; i < n; i++) {
      const profile = box(-w, w, fieldTopY, section.topY, low ? 0 : 0.009, low ? 0 : 0.018);
      sweep(site, 'coping', a + (b - a) * i / n, a + (b - a) * (i + 1) / n,
        profile, { section: index }, swatch(site.trim, seed + i * 47), 0.0065);
    }
  }
}

function pier(site, support, capExtension) {
  const { plan } = site;
  const { fromStation: a, toStation: b, index, end, baseY, shaftTopY } = support;
  const low = plan.detail === 'low';
  const half = plan.width / 2 + plan.projection + 0.018;
  const n = Math.max(1, Math.round((shaftTopY - baseY) / 0.22));
  const pitch = (shaftTopY - baseY) / n;
  const key = hash(plan.seed + index * 1079);
  for (let i = 0; i < n; i++) {
    const profile = box(-half, half, baseY + i * pitch, baseY + (i + 1) * pitch, low ? 0 : 0.006);
    sweep(site, 'pier', a, b, profile, { pier: index, end, course: i }, swatch(site.blocks, key + i * 79), 0.006);
  }
  if (plan.coping) {
    const w = half + plan.capOverhang;
    const profile = box(-w, w, shaftTopY, support.topY, low ? 0 : 0.011, low ? 0 : 0.023);
    sweep(site, 'pier-cap', a - capExtension, b + capExtension, profile, { pier: index, end },
      swatch(site.trim, key + 167, 1.06), 0.011);
  }
}

export function courtWall(input, options) {
  const site = framing(input);
  const { plan } = site;
  const bay = dimension(options.bay, 2.2, 1, 3.2);
  const plinthHeight = Math.min(dimension(options.plinthHeight, 0.38, 0.18, 0.80), plan.height * 0.52);
  const coping = options.coping !== false;
  const field = options.field ?? 'plaster', capStyle = options.capStyle ?? 'stone';
  if (!['plaster', 'brick'].includes(field)) throw new RangeError('Choose plaster or brick fields.');
  if (!['stone', 'tile'].includes(capStyle)) throw new RangeError('Choose stone or tile coping.');
  site.blocks = field === 'brick' ? buff : sandstone;
  site.trim = field === 'brick' ? dressed : trim;
  // Keep the bond, courses and member IDs on long runs. Omit only the
  // millimetre-scale end bevels as the wall approaches the batch budget.
  site.compact = field === 'brick' && plan.length * plan.height > 145;
  const capOverhang = dimension(options.capOverhang, 0.06, 0.03, 0.13);
  const projection = 0.026;
  const capHeight = coping ? Math.min(0.115, plan.height * 0.13) : 0;
  const sillHeight = Math.min(0.064, plinthHeight * 0.26);
  const courseHeight = (plinthHeight - sillHeight) / Math.max(1, Math.round((plinthHeight - sillHeight) / 0.16));
  const nominal = clamp(plan.width + 0.035, 0.26, 0.46);
  const count = plan.closed ? Math.max(3, Math.round(plan.length / bay)) :
    Math.max(1, Math.round((plan.length - nominal) / bay));
  const pierWidth = Math.min(nominal, plan.length / (count + 1) * 0.52);
  const stride = (plan.length - (plan.closed ? 0 : pierWidth)) / count;
  const fieldLength = stride - pierWidth;
  Object.assign(plan, { bay, field, plinthHeight, coping, capStyle, capOverhang, capHeight, projection, sillHeight,
    courseHeight, pierWidth, sections: [], piers: [] });
  for (let i = 0; i < count; i++) {
    const a = i * stride + pierWidth;
    plan.sections.push(surveySection(site, i, a, a + fieldLength, plan.width / 2 + projection));
  }
  const first = plan.sections[0];
  const datum = Math.max(first.left.groundY, first.right.groundY);
  for (const section of plan.sections) {
    let level = -Infinity;
    for (const [side] of sides) {
      const face = section[side];
      const target = Math.max(face.groundY, face.groundMax - plinthHeight * 0.45);
      const reference = datum + Math.round((target - datum) / courseHeight) * courseHeight;
      level = Math.max(level, reference);
      face.plinthTopY = reference + plinthHeight;
      const bed = face.plinthTopY - sillHeight;
      face.courses = Math.max(1, Math.ceil((bed - face.groundMin + 0.06) / courseHeight));
      face.baseY = bed - face.courses * courseHeight;
    }
    section.baseY = Math.min(section.left.baseY, section.right.baseY);
    finishSurvey(section, level + plan.height);
    section.fieldTopY = section.topY - capHeight;
    panel(site, section);
  }
  for (let i = 0; i < count + (plan.closed ? 0 : 1); i++) {
    const a = i * stride;
    const p = surveySection(site, i, a, a + pierWidth, plan.width / 2 + projection + 0.018);
    p.end = plan.closed ? null : i === 0 ? 'start' : i === count ? 'end' : null;
    const prev = plan.sections[i - 1] ?? (plan.closed ? plan.sections.at(-1) : null);
    const next = plan.sections[i];
    p.baseY = Math.min(p.left.groundMin, p.right.groundMin, prev?.baseY ?? Infinity, next?.baseY ?? Infinity) - 0.045;
    p.shaftTopY = Math.max(prev?.topY ?? -Infinity, next?.topY ?? -Infinity);
    finishSurvey(p, p.shaftTopY + capHeight);
    plan.piers.push(p);
    pier(site, p, Math.min(capOverhang, fieldLength * 0.25));
  }
}
