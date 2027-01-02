import * as THREE from 'three';
import { painted, paint, cutoutMips } from './fibres.js';

const TAU = Math.PI * 2;
const noiseCache = new Map();
const patternSeeds = {
  wood: 0x31a7d2,
  zinc: 0x5c4d93,
  steel: 0x17a0bc,
  brass: 0xba5501,
  rubber: 0x8e119f,
  paint: 0x42c66d,
  cloth: 0x6ab185,
  clay: 0x2d98e3,
  earth: 0x9a8b43,
  plaster: 0x9b7361,
  stone: 0x7142cd,
};

function hash32(a, b, seed) {
  let n = Math.imul((a ^ seed) | 0, 0x45d9f3b);
  n = Math.imul((n ^ Math.imul(b | 0, 0x27d4eb2d)) | 0, 0x45d9f3b);
  n = Math.imul(n ^ (n >>> 16), 0x7feb352d);
  n = Math.imul(n ^ (n >>> 15), 0x846ca68b);
  return (n ^ (n >>> 16)) >>> 0;
}

function hash01(a, b, seed) {
  return hash32(a, b, seed) / 4294967296;
}

function mulberry32(seed) {
  let state = seed >>> 0;
  return () => {
    state = (state + 0x6d2b79f5) | 0;
    let t = state;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function getNoise(seed, nx, ny) {
  const key = `${seed}:${nx}:${ny}`;
  let field = noiseCache.get(key);
  if (field) return field;

  const values = new Float32Array(nx * ny);
  for (let y = 0; y < ny; y++) {
    for (let x = 0; x < nx; x++) {
      values[y * nx + x] = hash01(x, y, seed);
    }
  }
  field = { values, nx, ny };
  noiseCache.set(key, field);
  return field;
}

function fract(value) {
  return value - Math.floor(value);
}

function smooth(a, b, value) {
  const t = Math.max(0, Math.min(1, (value - a) / (b - a)));
  return t * t * (3 - 2 * t);
}

function noise2(field, u, v) {
  const x = fract(u) * field.nx;
  const y = fract(v) * field.ny;
  const ix = Math.floor(x);
  const iy = Math.floor(y);
  const tx = x - ix;
  const ty = y - iy;
  const sx = tx * tx * (3 - 2 * tx);
  const sy = ty * ty * (3 - 2 * ty);
  const x1 = ix + 1 === field.nx ? 0 : ix + 1;
  const y1 = iy + 1 === field.ny ? 0 : iy + 1;
  const row0 = iy * field.nx;
  const row1 = y1 * field.nx;
  const a = field.values[row0 + ix] * (1 - sx) + field.values[row0 + x1] * sx;
  const b = field.values[row1 + ix] * (1 - sx) + field.values[row1 + x1] * sx;
  return a * (1 - sy) + b * sy;
}

function wrapDelta(value) {
  return value - Math.floor(value + 0.5);
}

// Returns nearest and second-nearest jittered cell distances, in cell units.
function cellular2(u, v, nx, ny, seed, out) {
  const x = fract(u) * nx;
  const y = fract(v) * ny;
  const ix = Math.floor(x);
  const iy = Math.floor(y);
  let first = Infinity;
  let second = Infinity;
  let nearest = 0;

  for (let oy = -1; oy <= 1; oy++) {
    const cy = (iy + oy + ny) % ny;
    for (let ox = -1; ox <= 1; ox++) {
      const cx = (ix + ox + nx) % nx;
      const h = hash32(cx, cy, seed);
      const fx = ((h & 0xffff) / 65536) * 0.82 + 0.09;
      const fy = ((h >>> 16) / 65536) * 0.82 + 0.09;
      const dx = wrapDelta(u - (cx + fx) / nx) * nx;
      const dy = wrapDelta(v - (cy + fy) / ny) * ny;
      const distance = Math.sqrt(dx * dx + dy * dy);
      if (distance < first) {
        second = first;
        first = distance;
        nearest = (h >>> 0) / 4294967295;
      } else if (distance < second) {
        second = distance;
      }
    }
  }

  out[0] = first;
  out[1] = second;
  out[2] = nearest;
}

function makeDiscs(seed, count, radiusMin, radiusMax, oval = false) {
  const random = mulberry32(seed);
  const features = new Array(count);
  for (let i = 0; i < count; i++) {
    const radius = radiusMin + random() * (radiusMax - radiusMin);
    features[i] = {
      u: random(),
      v: random(),
      ru: oval ? radius * (1.4 + random() * 1.2) : radius,
      rv: oval ? radius * (0.55 + random() * 0.45) : radius,
      value: random(),
    };
  }
  return features;
}

function discField(u, v, features, out) {
  let best = Infinity;
  let value = 0;
  for (let i = 0; i < features.length; i++) {
    const feature = features[i];
    const dx = wrapDelta(u - feature.u) / feature.ru;
    const dy = wrapDelta(v - feature.v) / feature.rv;
    const d = dx * dx + dy * dy;
    if (d < best) {
      best = d;
      value = feature.value;
    }
  }
  out[0] = Math.sqrt(best);
  out[1] = value;
}

function makeStrokes(seed, count, lengthMin, lengthMax, angleMax) {
  const random = mulberry32(seed);
  const strokes = new Array(count);
  for (let i = 0; i < count; i++) {
    const length = lengthMin + random() * (lengthMax - lengthMin);
    const angle = (random() * 2 - 1) * angleMax;
    const du = Math.cos(angle) * length;
    const dv = Math.sin(angle) * length;
    strokes[i] = {
      u: random(),
      v: random(),
      du,
      dv,
      invLengthSq: 1 / (du * du + dv * dv),
      value: random(),
    };
  }
  return strokes;
}

function strokeField(u, v, strokes, out) {
  let best = Infinity;
  let value = 0;
  for (let i = 0; i < strokes.length; i++) {
    const stroke = strokes[i];
    const px = wrapDelta(u - stroke.u);
    const py = wrapDelta(v - stroke.v);
    const along = Math.max(0, Math.min(1, (px * stroke.du + py * stroke.dv) * stroke.invLengthSq));
    const dx = px - stroke.du * along;
    const dy = py - stroke.dv * along;
    const d = dx * dx + dy * dy;
    if (d < best) {
      best = d;
      value = stroke.value;
    }
  }
  out[0] = Math.sqrt(best);
  out[1] = value;
}

function createContext(kind, size) {
  const seed = patternSeeds[kind];
  const field = (x, y, salt = 0) => getNoise((seed + salt) | 0, x, y);
  const context = { seed, noise: noise2 };

  switch (kind) {
    case 'wood':
      context.warp = field(3, 10, 11);
      context.grainA = field(3, 19, 23);
      context.grainB = field(6, 47, 37);
      context.grainC = field(10, 105, 51);
      context.pores = [43, 43, (seed + 71) | 0];
      context.knots = makeDiscs(seed + 83, 9, 0.006, 0.012, true);
      break;
    case 'zinc':
      context.crystals = [70, 74, (seed + 101) | 0];
      context.oxidation = field(11, 13, 113);
      context.micro = field(64, 64, 127);
      break;
    case 'steel':
    case 'brass': {
      // Short passes in a 40 mm square. Keep at least two samples
      // per cell even in the smaller material palettes.
      const cells = n => Math.min(n, Math.floor(size / 2));
      context.finish = kind === 'brass' ? field(cells(13), cells(96), 139) : field(cells(62), cells(62), 139);
      context.micro = field(cells(121), cells(127), 157);
      break;
    }
    case 'rubber':
      context.broad = field(6, 7, 173);
      context.grit = field(27, 31, 181);
      context.micro = field(112, 128, 191);
      context.pits = [54, 54, (seed + 197) | 0];
      break;
    case 'paint':
      context.orangePeel = field(24, 24, 211);
      context.fine = field(76, 80, 223);
      context.micro = field(172, 168, 227);
      context.chips = makeDiscs(seed + 229, 22, 0.003, 0.0075);
      break;
    case 'cloth':
      context.threadA = field(7, 72, 233);
      context.threadB = field(72, 7, 239);
      context.fiber = field(96, 96, 241);
      context.micro = field(196, 196, 251);
      break;
    case 'earth':
      context.loam = field(13, 14, 421);
      context.clumps = [30, 34, seed];
      context.grit = field(82, 77, 437);
      context.fine = field(181, 178, 479);
      break;
    case 'clay':
      context.smokeA = field(5, 7, 257);
      context.smokeB = field(17, 20, 263);
      context.grit = field(63, 66, 269);
      context.soot = [36, 36, (seed + 271) | 0];
      context.micro = field(160, 160, 277);
      break;
    case 'plaster':
      context.cloudA = field(5, 7, 281);
      context.cloudB = field(18, 23, 283);
      context.grain = field(56, 68, 293);
      context.micro = field(158, 158, 307);
      context.pores = [78, 78, (seed + 311) | 0];
      context.cracks = makeStrokes(seed + 313, 24, 0.018, 0.16, Math.PI);
      break;
    case 'stone':
      context.warp = field(5, 8, 317);
      context.layers = field(9, 34, 331);
      context.grain = field(52, 86, 337);
      context.micro = field(156, 156, 347);
      context.pores = [68, 68, (seed + 349) | 0];
      break;
  }
  return context;
}

function sampleSurface(kind, context, u, v, out, scratch) {
  let albedo;
  let roughness;
  let height;
  const n = context.noise;

  switch (kind) {
    case 'wood': {
      const warp = n(context.warp, u, v) - 0.5;
      const shiftedV = v + warp * 0.035;
      const a = n(context.grainA, u, shiftedV) - 0.5;
      const b = n(context.grainB, u, shiftedV + 0.0014) - 0.5;
      const c = n(context.grainC, u, shiftedV + 0.0021) - 0.5;
      const bands = Math.sin(TAU * (22 * shiftedV + a * 0.075)) * 0.58
        + Math.sin(TAU * (51 * shiftedV + b * 0.065)) * 0.28
        + Math.sin(TAU * (97 * shiftedV + c * 0.055)) * 0.14;
      const grain = a * 0.105 + b * 0.052 + c * 0.018 + bands * 0.025;
      cellular2(u, v, context.pores[0], context.pores[1], context.pores[2], scratch);
      const pore = (1 - smooth(0.08, 0.205, scratch[0])) * smooth(0.43, 0.77, scratch[2]);
      discField(u, v, context.knots, scratch);
      const knot = 1 - smooth(0.48, 1.24, scratch[0]);
      const ring = Math.exp(-Math.pow((scratch[0] - 1.55) * 2.8, 2)) * (1 - knot);
      albedo = 0.915 + 1.65 * grain - pore * 0.042 - knot * 0.18 - ring * 0.08;
      roughness = 0.885 + Math.abs(a) * 0.045 + pore * 0.055 + knot * 0.035;
      height = 0.5 + grain * 2.0 + pore * 0.12 + knot * 0.12 + ring * 0.055;
      break;
    }
    case 'zinc': {
      cellular2(u, v, context.crystals[0], context.crystals[1], context.crystals[2], scratch);
      const d1 = scratch[0];
      const crystal = 1 - smooth(0.12, 0.78, d1);
      const oxide = smooth(0.68, 0.9, n(context.oxidation, u, v));
      const micro = n(context.micro, u, v) - 0.5;
      albedo = 0.952 + (scratch[2] - 0.5) * 0.05 + crystal * 0.008 - oxide * 0.044 + micro * 0.03;
      roughness = 0.835 + (scratch[2] - 0.5) * 0.03 + oxide * 0.12 + Math.abs(micro) * 0.045 - crystal * 0.018;
      height = 0.5 + crystal * 0.010 + oxide * 0.02 + micro * 0.014;
      break;
    }
    case 'steel':
    case 'brass': {
      // Short milling passes on brass, even ground steel. Most of the
      // variation is in the highlights, with just a trace in the colour.
      const finish = n(context.finish, u, v) - 0.5;
      const micro = n(context.micro, u, v) - 0.5;
      albedo = 0.968 + finish * 0.013 + micro * 0.009;
      roughness = 0.867 + finish * 0.072 + micro * 0.043;
      height = 0.5 + finish * 0.069 + micro * 0.030;
      break;
    }
    case 'rubber': {
      const broad = n(context.broad, u, v) - 0.5;
      const grit = n(context.grit, u, v) - 0.5;
      const micro = n(context.micro, u, v) - 0.5;
      cellular2(u, v, context.pits[0], context.pits[1], context.pits[2], scratch);
      const pit = 1 - smooth(0.08, 0.25, scratch[0]);
      albedo = 0.925 + broad * 0.045 + grit * 0.035 + micro * 0.018 - pit * 0.045;
      roughness = 0.93 + Math.abs(grit) * 0.055 + pit * 0.025;
      height = 0.5 + broad * 0.16 + grit * 0.22 + micro * 0.08 - pit * 0.13;
      break;
    }
    case 'paint': {
      const orange = n(context.orangePeel, u, v) - 0.5;
      const fine = n(context.fine, u, v) - 0.5;
      const micro = n(context.micro, u, v) - 0.5;
      discField(u, v, context.chips, scratch);
      const islands = smooth(0.29, 0.42, orange * .73 + fine * .37 - micro * .26);
      const chip = Math.max(1 - smooth(.58, 1.18, scratch[0]), islands);
      const chipRim = Math.exp(-Math.pow((scratch[0] - 1.35) * 3.2, 2)) * (1 - chip);
      albedo = 0.963 + orange * 0.035 + fine * 0.015 + micro * 0.008 - chip * 0.34 - chipRim * 0.018;
      roughness = 0.855 + Math.abs(orange) * 0.05 + chip * 0.11 + Math.abs(fine) * 0.025;
      height = 0.5 + orange * 0.24 + fine * 0.11 + micro * 0.035 - chip * 0.093 + chipRim * 0.038;
      break;
    }
    case 'cloth': {
      const threadU = n(context.threadA, u, v) - 0.5;
      const threadV = n(context.threadB, u, v) - 0.5;
      const fiber = n(context.fiber, u, v) - 0.5;
      const micro = n(context.micro, u, v) - 0.5;
      const wu = Math.cos(TAU * 52 * u + threadU * 0.34);
      const wv = Math.cos(TAU * 52 * v + threadV * 0.34);
      const weave = wu * 0.5 + wv * 0.5 + wu * wv * 0.22;
      albedo = 0.95 + weave * 0.018 + fiber * 0.025 + micro * 0.012;
      roughness = 0.96 + Math.abs(fiber) * 0.035 + (1 - Math.abs(weave)) * 0.012;
      height = 0.5 + weave * 0.19 + fiber * 0.12 + micro * 0.04;
      break;
    }
    case 'earth': {
      cellular2(u, v, ...context.clumps, scratch);
      const clod = (1 - smooth(0.13, 0.63, scratch[0])) * (0.32 + scratch[2] * 0.68);
      const grain = n(context.grit, u, v) - 0.5;
      const loam = n(context.loam, u, v) - 0.5;
      const grit = n(context.fine, u, v) - 0.5;
      albedo = 0.73 + loam * 0.28 + grain * 0.32 + grit * 0.22 + clod * 0.17;
      roughness = 0.96 - Math.abs(grain) * 0.14 - clod * 0.08;
      height = 0.35 + clod * 0.22 + loam * 0.32 + grain * 0.24 + grit * 0.15;
      break;
    }
    case 'clay': {
      const smokeA = n(context.smokeA, u, v) - 0.5;
      const smokeB = n(context.smokeB, u, v) - 0.5;
      const grit = n(context.grit, u, v) - 0.5;
      const micro = n(context.micro, u, v) - 0.5;
      cellular2(u, v, context.soot[0], context.soot[1], context.soot[2], scratch);
      const soot = (1 - smooth(0.04, 0.18, scratch[0])) * smooth(0.78, 0.94, scratch[2]);
      albedo = 0.934 + smokeA * 0.038 + smokeB * 0.027 + grit * 0.025 + micro * 0.012 - soot * 0.055;
      roughness = 0.94 + Math.abs(grit) * 0.05 + soot * 0.02;
      height = 0.5 + smokeA * 0.14 + smokeB * 0.08 + grit * 0.16 + micro * 0.04 - soot * 0.085;
      break;
    }
    case 'plaster': {
      const cloudA = n(context.cloudA, u, v) - 0.5;
      const cloudB = n(context.cloudB, u, v) - 0.5;
      const grain = n(context.grain, u, v) - 0.5;
      const micro = n(context.micro, u, v) - 0.5;
      cellular2(u, v, context.pores[0], context.pores[1], context.pores[2], scratch);
      const pore = 1 - smooth(0.075, 0.19, scratch[0]);
      strokeField(u, v, context.cracks, scratch);
      const crack = 1 - smooth(0.00045, 0.0017, scratch[0]);
      albedo = 0.95 + cloudA * 0.045 + cloudB * 0.027 + grain * 0.025 - pore * 0.034 - crack * 0.09;
      roughness = 0.94 + Math.abs(grain) * 0.045 + pore * 0.035 + crack * 0.035;
      height = 0.5 + cloudA * 0.12 + cloudB * 0.085 + grain * 0.12 - pore * 0.12 - crack * 0.09;
      break;
    }
    case 'stone': {
      const warp = n(context.warp, u, v) - 0.5;
      const layers = n(context.layers, u, v) - 0.5;
      const grain = n(context.grain, u, v) - 0.5;
      const micro = n(context.micro, u, v) - 0.5;
      const band = Math.sin(TAU * (7 * v + warp * 0.045 + layers * 0.012));
      cellular2(u, v, context.pores[0], context.pores[1], context.pores[2], scratch);
      const pore = (1 - smooth(0.065, 0.185, scratch[0])) * smooth(.59,.87,scratch[2]);
      albedo = 0.902 + band * 0.023 + layers * 0.094 + grain * 0.12 + micro * 0.074 - pore * 0.135;
      roughness = 0.91 + Math.abs(grain) * 0.045 + pore * 0.045 + Math.abs(band) * 0.012;
      height = 0.5 + band * 0.05 + layers * 0.11 + grain * 0.15 + micro * 0.078 - pore * 0.045;
      break;
    }
  }

  out[0] = Math.max(0.22, Math.min(1, albedo));
  out[1] = Math.max(0.8, Math.min(1, roughness));
  out[2] = height;
}

function makeTexture(data, size, colorSpace, levels) {
  const texture = new THREE.DataTexture(data, size, size, THREE.RGBAFormat, THREE.UnsignedByteType);
  if (levels) texture.mipmaps = levels;
  texture.wrapS = THREE.RepeatWrapping;
  texture.wrapT = THREE.RepeatWrapping;
  texture.generateMipmaps = !levels;
  texture.minFilter = THREE.LinearMipmapLinearFilter;
  texture.magFilter = THREE.LinearFilter;
  texture.colorSpace = colorSpace;
  texture.needsUpdate = true;
  return texture;
}

/**
 * Creates a deterministic, seamless, tileable PBR detail set for a garden-workshop surface.
 * One tile spans 0.64 m, except steel and brass (0.04 m), plaster and stone (1.6 m), and the painted
 * tiles: hay spans about 0.4 m, wisp and endgrain fill one tuft or one sawn end.
 * @param {'hay'|'wisp'|'timber'|'endgrain'|'wood'|'zinc'|'steel'|'brass'|'rubber'|'paint'|'cloth'|'clay'|'earth'|'plaster'|'stone'} kind
 * @param {number} size square texture resolution in pixels
 * @returns {{map: THREE.DataTexture, normalMap: THREE.DataTexture, roughnessMap: THREE.DataTexture}}
 */
export function makePattern(kind, size = 256) {
  if (!painted(kind) && !Object.hasOwn(patternSeeds, kind)) {
    throw new RangeError(`Unknown pattern kind: ${kind}`);
  }
  if (!Number.isInteger(size) || size < 8) {
    throw new RangeError('Pattern size must be an integer of at least 8 pixels.');
  }

  const length = size * size * 4;
  const colorData = new Uint8Array(length);
  const roughnessData = new Uint8Array(length);
  const normalData = new Uint8Array(length);
  const heightData = new Float32Array(size * size);
  const art = painted(kind) ? paint(kind, size) : null;
  const context = art ? null : createContext(kind, size);
  const sample = new Float32Array(3);
  const scratch = new Float32Array(3);

  for (let y = 0; y < size; y++) {
    const v = y / size;
    for (let x = 0; x < size; x++) {
      const u = x / size;
      const pixel = y * size + x;
      const offset = pixel * 4;
      if (art) {
        for (let c = 0; c < 3; c++) colorData[offset + c] = Math.min(255, art.rgb[pixel * 3 + c] * 255);
        colorData[offset + 3] = art.alpha ? art.alpha[pixel] * 255 : 255;
        roughnessData.fill(art.rough[pixel] * 255, offset, offset + 3);
        roughnessData[offset + 3] = 255;
        heightData[pixel] = art.height[pixel];
        continue;
      }
      sampleSurface(kind, context, u, v, sample, scratch);
      const gray = sample[0] * 255;
      // Tiny neutral shifts preserve the host material hue while softening digital flatness.
      colorData[offset] = Math.min(255, gray + 0.35);
      colorData[offset + 1] = Math.min(255, gray + 0.1);
      colorData[offset + 2] = Math.max(0, gray - 0.25);
      colorData[offset + 3] = 255;
      roughnessData[offset] = sample[1] * 255;
      roughnessData[offset + 1] = roughnessData[offset];
      roughnessData[offset + 2] = roughnessData[offset];
      roughnessData[offset + 3] = 255;
      heightData[pixel] = sample[2];
    }
  }

  const normalStrength = {
    wood: 0.024,
    zinc: 0.03,
    steel: 0.016,
    brass: 0.016,
    rubber: 0.021,
    paint: 0.023,
    cloth: 0.013,
    clay: 0.024,
    earth: 0.034,
    plaster: 0.022,
    stone: 0.024,
    hay: 0.03,
    wisp: 0.02,
    timber: 0.022,
    endgrain: 0.02,
  }[kind];
  for (let y = 0; y < size; y++) {
    const y0 = (y + size - 1) % size;
    const y1 = y + 1 === size ? 0 : y + 1;
    for (let x = 0; x < size; x++) {
      const x0 = (x + size - 1) % size;
      const x1 = x + 1 === size ? 0 : x + 1;
      const dx = (heightData[y * size + x1] - heightData[y * size + x0]) * size * 0.5 * normalStrength;
      const dy = (heightData[y1 * size + x] - heightData[y0 * size + x]) * size * 0.5 * normalStrength;
      const invLength = 1 / Math.sqrt(dx * dx + dy * dy + 1);
      const offset = (y * size + x) * 4;
      normalData[offset] = Math.round((0.5 - dx * invLength * 0.5) * 255);
      normalData[offset + 1] = Math.round((0.5 - dy * invLength * 0.5) * 255);
      normalData[offset + 2] = Math.round((0.5 + invLength * 0.5) * 255);
      normalData[offset + 3] = 255;
    }
  }

  const textures = {
    map: makeTexture(colorData, size, THREE.SRGBColorSpace, art?.alpha && cutoutMips(colorData, size)),
    normalMap: makeTexture(normalData, size, THREE.NoColorSpace),
    roughnessMap: makeTexture(roughnessData, size, THREE.NoColorSpace),
  };
  if (kind === 'steel' || kind === 'brass') {
    for (const texture of Object.values(textures)) texture.repeat.setScalar(.64 / .04);
  }
  // Noise fields are generation scratch; don't keep them alive between slots.
  noiseCache.clear();
  return textures;
}
