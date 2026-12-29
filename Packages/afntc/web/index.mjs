// Lucia Engine pure ESM codec and CPU reference evaluator for AF-NTC (.afntc).
// Adapted from https://github.com/maxliebscher/afntc (MIT License, Copyright (c) 2026 wrong-nebula).
// For Three.js WebGPU/TSL runtime integration, see ../upstream/AFNTCLoader.ts,
// ../upstream/AFNTCNodeMaterial.ts, and ../upstream/PatchUpscalerNode.ts.

export const AFNTC_MAGIC = 'AFNC';
export const AFNTC_VERSION = 1;

/** Decode IEEE-754 binary16 (uint16) to JS float32 number. */
export function float16ToFloat32(h) {
  const bits = h & 0xffff;
  const s = (bits & 0x8000) >> 15;
  const e = (bits & 0x7c00) >> 10;
  const f = bits & 0x03ff;
  if (e === 0) {
    return (s ? -1 : 1) * Math.pow(2, -14) * (f / 1024);
  }
  if (e === 31) {
    return f ? Number.NaN : (s ? -Infinity : Infinity);
  }
  return (s ? -1 : 1) * Math.pow(2, e - 15) * (1 + f / 1024);
}

const _f32Buf = new ArrayBuffer(4);
const _f32View = new Float32Array(_f32Buf);
const _u32View = new Uint32Array(_f32Buf);

/** Encode JS float32 number to IEEE-754 binary16 (uint16) with round-to-nearest-even. */
export function float32ToFloat16(value) {
  _f32View[0] = value;
  const x = _u32View[0];
  const sign = (x >>> 16) & 0x8000;
  const exp = (x >>> 23) & 0xff;
  const mant = x & 0x7fffff;

  if (exp === 0xff) {
    // NaN or Inf
    if (mant !== 0) {
      return sign | 0x7e00 | (mant >>> 13);
    }
    return sign | 0x7c00;
  }

  let halfExp = exp - 127 + 15;
  if (halfExp >= 31) {
    return sign | 0x7c00;
  }
  if (halfExp <= 0) {
    if (halfExp < -10) {
      return sign;
    }
    const subMant = mant | 0x800000;
    const shift = 14 - halfExp;
    const roundBit = 1 << (shift - 1);
    const sticky = subMant & ((1 << (shift - 1)) - 1);
    let out = subMant >>> shift;
    if ((subMant & roundBit) !== 0 && (sticky !== 0 || (out & 1) !== 0)) {
      out += 1;
    }
    return sign | out;
  }

  let outMant = mant >>> 13;
  const rem = mant & 0x1fff;
  if (rem > 0x1000 || (rem === 0x1000 && (outMant & 1) !== 0)) {
    outMant += 1;
    if (outMant === 0x400) {
      outMant = 0;
      halfExp += 1;
      if (halfExp >= 31) {
        return sign | 0x7c00;
      }
    }
  }
  return sign | (halfExp << 10) | outMant;
}

/** Decompress RFC-1950 zlib stream using Web Compression Streams API. */
export async function inflateZlib(compressed) {
  const ds = new DecompressionStream('deflate');
  const writer = ds.writable.getWriter();
  const copy = new Uint8Array(compressed.byteLength);
  copy.set(compressed);
  const writePromise = writer.write(copy).then(() => writer.close());
  const reader = ds.readable.getReader();
  const chunks = [];
  let total = 0;
  while (true) {
    const { value, done } = await reader.read();
    if (done) break;
    chunks.push(value);
    total += value.byteLength;
  }
  await writePromise;
  const out = new Uint8Array(total);
  let off = 0;
  for (const c of chunks) {
    out.set(c, off);
    off += c.byteLength;
  }
  return out;
}

/** Compress bytes to RFC-1950 zlib stream using Web Compression Streams API. */
export async function deflateZlib(raw) {
  const cs = new CompressionStream('deflate');
  const writer = cs.writable.getWriter();
  const copy = new Uint8Array(raw.byteLength);
  copy.set(raw);
  const writePromise = writer.write(copy).then(() => writer.close());
  const reader = cs.readable.getReader();
  const chunks = [];
  let total = 0;
  while (true) {
    const { value, done } = await reader.read();
    if (done) break;
    chunks.push(value);
    total += value.byteLength;
  }
  await writePromise;
  const out = new Uint8Array(total);
  let off = 0;
  for (const c of chunks) {
    out.set(c, off);
    off += c.byteLength;
  }
  return out;
}

/** Tightly pack uint8 values in [0, 2^bits - 1] matching Python `pack_bits_u8`. */
export function packBitsU8(values, bits) {
  const n = values.length;
  if (bits === 8) {
    return Uint8Array.from(values);
  }
  if (bits < 1 || bits > 7) {
    throw new RangeError(`bits must be in [1, 8], got ${bits}`);
  }
  const outLen = Math.floor((n * bits + 7) / 8);
  const out = new Uint8Array(outLen);
  const groups = Math.ceil(n / 8);
  const mask = BigInt((1 << bits) - 1);
  const bBig = BigInt(bits);

  for (let g = 0; g < groups; g++) {
    let acc = 0n;
    const baseIn = g * 8;
    for (let i = 0; i < 8; i++) {
      const idx = baseIn + i;
      const v = idx < n ? BigInt(values[idx]) & mask : 0n;
      acc |= v << (BigInt(i) * bBig);
    }
    const baseOut = g * bits;
    for (let b = 0; b < bits; b++) {
      const oi = baseOut + b;
      if (oi >= outLen) break;
      out[oi] = Number((acc >> BigInt(b * 8)) & 0xffn);
    }
  }
  return out;
}

/** Exact bit-for-bit inverse of `packBitsU8`. */
export function unpackBitsU8(data, count, bits) {
  if (bits === 8) {
    return data.slice(0, count);
  }
  if (bits < 1 || bits > 7) {
    throw new RangeError(`bits must be in [1, 8], got ${bits}`);
  }
  const out = new Uint8Array(count);
  const groups = Math.ceil(count / 8);
  const mask = BigInt((1 << bits) - 1);
  const bBig = BigInt(bits);

  for (let g = 0; g < groups; g++) {
    let acc = 0n;
    const baseByte = g * bits;
    for (let b = 0; b < bits; b++) {
      const idx = baseByte + b;
      const v = idx < data.length ? data[idx] : 0;
      acc |= BigInt(v) << BigInt(b * 8);
    }
    const baseOut = g * 8;
    for (let i = 0; i < 8; i++) {
      const oi = baseOut + i;
      if (oi >= count) break;
      out[oi] = Number((acc >> (BigInt(i) * bBig)) & mask);
    }
  }
  return out;
}

/** Lossless planar 2D Avg-predictor + zigzag residual encoding matching `encode_planar_avg_u8`. */
export function encodePlanarAvgU8(hwc, h, w, c, bits) {
  const mask = (1 << bits) - 1;
  const half = 1 << (bits - 1);
  const planeSize = h * w;
  const out = new Uint8Array(planeSize * c);

  for (let ch = 0; ch < c; ch++) {
    const chBase = ch * planeSize;
    for (let y = 0; y < h; y++) {
      const rowDst = chBase + y * w;
      for (let x = 0; x < w; x++) {
        const cur = hwc[(y * w + x) * c + ch] & mask;
        let pred = 0;
        if (y === 0 && x > 0) {
          pred = hwc[(x - 1) * c + ch] & mask;
        } else if (y > 0 && x === 0) {
          pred = hwc[((y - 1) * w) * c + ch] & mask;
        } else if (y > 0 && x > 0) {
          const left = hwc[(y * w + (x - 1)) * c + ch] & mask;
          const up = hwc[((y - 1) * w + x) * c + ch] & mask;
          pred = (left + up) >> 1;
        }
        const d = (cur - pred) & mask;
        const s = d >= half ? d - (mask + 1) : d;
        out[rowDst + x] = s >= 0 ? 2 * s : -2 * s - 1;
      }
    }
  }
  return out;
}

/** Exact bit-for-bit inverse of `encodePlanarAvgU8`. */
export function decodePlanarAvgU8(data, h, w, c, bits) {
  const mask = (1 << bits) - 1;
  const out = new Uint8Array(h * w * c);
  const planeSize = h * w;
  const prevRow = new Int32Array(w);
  const curRow = new Int32Array(w);

  for (let ch = 0; ch < c; ch++) {
    const chBase = ch * planeSize;
    let left = 0;
    for (let x = 0; x < w; x++) {
      const zz = data[chBase + x];
      const s = (zz & 1) === 0 ? zz >> 1 : -((zz + 1) >> 1);
      left = (left + s) & mask;
      prevRow[x] = left;
      out[x * c + ch] = left;
    }
    for (let y = 1; y < h; y++) {
      const rowSrc = chBase + y * w;
      const rowDst = y * w * c + ch;
      const zz0 = data[rowSrc];
      const s0 = (zz0 & 1) === 0 ? zz0 >> 1 : -((zz0 + 1) >> 1);
      let v = (prevRow[0] + s0) & mask;
      curRow[0] = v;
      out[rowDst] = v;
      for (let x = 1; x < w; x++) {
        const zz = data[rowSrc + x];
        const s = (zz & 1) === 0 ? zz >> 1 : -((zz + 1) >> 1);
        v = (((v + prevRow[x]) >> 1) + s) & mask;
        curRow[x] = v;
        out[rowDst + x * c] = v;
      }
      prevRow.set(curRow);
    }
  }
  return out;
}

/** Lossless planar LOCO-I Median Edge Detector (MED) predictor + zigzag encoding. */
export function encodePlanarMedU8(hwc, h, w, c, channelBits) {
  const planeSize = h * w;
  const out = new Uint8Array(planeSize * c);

  for (let ch = 0; ch < c; ch++) {
    const bits = channelBits[ch];
    const mask = (1 << bits) - 1;
    const half = 1 << (bits - 1);
    const chBase = ch * planeSize;
    for (let y = 0; y < h; y++) {
      const rowDst = chBase + y * w;
      for (let x = 0; x < w; x++) {
        const cur = hwc[(y * w + x) * c + ch] & mask;
        let pred = 0;
        if (y === 0 && x > 0) {
          pred = hwc[(x - 1) * c + ch] & mask;
        } else if (y > 0 && x === 0) {
          pred = hwc[((y - 1) * w) * c + ch] & mask;
        } else if (y > 0 && x > 0) {
          const a = hwc[(y * w + (x - 1)) * c + ch] & mask;
          const up = hwc[((y - 1) * w + x) * c + ch] & mask;
          const tl = hwc[((y - 1) * w + (x - 1)) * c + ch] & mask;
          const mn = a < up ? a : up;
          const mx = a < up ? up : a;
          pred = tl >= mx ? mn : tl <= mn ? mx : a + up - tl;
        }
        const d = (cur - pred) & mask;
        const s = d >= half ? d - (mask + 1) : d;
        out[rowDst + x] = s >= 0 ? 2 * s : -2 * s - 1;
      }
    }
  }
  return out;
}

/** Exact bit-for-bit inverse of `encodePlanarMedU8`. */
export function decodePlanarMedU8(data, h, w, c, channelBits) {
  const out = new Uint8Array(h * w * c);
  const planeSize = h * w;
  const prevRow = new Int32Array(w);
  const curRow = new Int32Array(w);

  for (let ch = 0; ch < c; ch++) {
    const mask = (1 << channelBits[ch]) - 1;
    const chBase = ch * planeSize;
    let left = 0;
    for (let x = 0; x < w; x++) {
      const zz = data[chBase + x];
      const s = (zz & 1) === 0 ? zz >> 1 : -((zz + 1) >> 1);
      left = (left + s) & mask;
      prevRow[x] = left;
      out[x * c + ch] = left;
    }
    for (let y = 1; y < h; y++) {
      const rowSrc = chBase + y * w;
      const rowDst = y * w * c + ch;
      const zz0 = data[rowSrc];
      const s0 = (zz0 & 1) === 0 ? zz0 >> 1 : -((zz0 + 1) >> 1);
      let v = (prevRow[0] + s0) & mask;
      curRow[0] = v;
      out[rowDst] = v;
      for (let x = 1; x < w; x++) {
        const a = v;
        const up = prevRow[x];
        const tl = prevRow[x - 1];
        const mn = a < up ? a : up;
        const mx = a < up ? up : a;
        const p = tl >= mx ? mn : tl <= mn ? mx : a + up - tl;
        const zz = data[rowSrc + x];
        const s = (zz & 1) === 0 ? zz >> 1 : -((zz + 1) >> 1);
        v = (p + s) & mask;
        curRow[x] = v;
        out[rowDst + x * c] = v;
      }
      prevRow.set(curRow);
    }
  }
  return out;
}

/** Deterministic box mip chain reconstruction matching AFNTCLoader.ts bit-for-bit. */
export function buildDeterministicBoxMips(qBase, h, w, c, channelBits, mipU8Full = false) {
  const chLevels = channelBits.map((b) => (1 << b) - 1);
  const chScale = chLevels.map((lv) => 255.0 / lv);

  const u8Base = new Uint8Array(h * w * c);
  const npix = h * w;
  for (let p = 0; p < npix; p++) {
    const base = p * c;
    for (let ch = 0; ch < c; ch++) {
      u8Base[base + ch] = Math.floor(qBase[base + ch] * chScale[ch] + 0.5);
    }
  }

  const levels = [{ data: u8Base, width: w, height: h, channels: c }];
  let curU8 = u8Base;
  let curH = h;
  let curW = w;
  while (curH > 1 || curW > 1) {
    const nh = Math.max(1, curH >> 1);
    const nw = Math.max(1, curW >> 1);
    const nextU8 = new Uint8Array(nh * nw * c);
    for (let y = 0; y < nh; y++) {
      const y0 = Math.min(2 * y, curH - 1);
      const y1 = Math.min(2 * y + 1, curH - 1);
      for (let x = 0; x < nw; x++) {
        const x0 = Math.min(2 * x, curW - 1);
        const x1 = Math.min(2 * x + 1, curW - 1);
        const p00 = (y0 * curW + x0) * c;
        const p01 = (y0 * curW + x1) * c;
        const p10 = (y1 * curW + x0) * c;
        const p11 = (y1 * curW + x1) * c;
        const dst = (y * nw + x) * c;
        for (let ch = 0; ch < c; ch++) {
          const avg =
            (curU8[p00 + ch] + curU8[p01 + ch] + curU8[p10 + ch] + curU8[p11 + ch]) /
            (4.0 * 255.0);
          const clamped = Math.min(1.0, Math.max(0.0, avg));
          if (mipU8Full) {
            nextU8[dst + ch] = Math.floor(clamped * 255.0 + 0.5);
          } else {
            const qn = Math.floor(clamped * chLevels[ch] + 0.5);
            nextU8[dst + ch] = Math.floor(qn * chScale[ch] + 0.5);
          }
        }
      }
    }
    levels.push({ data: nextU8, width: nw, height: nh, channels: c });
    curU8 = nextU8;
    curH = nh;
    curW = nw;
  }
  return levels;
}

/** Deterministic tap offsets and weights along major axis. */
export function getTapOffsetsAndWeights(tapCount, scheme = 'uniform') {
  if (tapCount <= 1) {
    return { offsets: [0.0], weights: [1.0] };
  }
  if (scheme === 'gauss_legendre') {
    const known = {
      2: {
        pts: [-1 / Math.sqrt(3), 1 / Math.sqrt(3)],
        wts: [1.0, 1.0],
      },
      3: {
        pts: [-Math.sqrt(3 / 5), 0.0, Math.sqrt(3 / 5)],
        wts: [5 / 9, 8 / 9, 5 / 9],
      },
      4: {
        pts: [
          -Math.sqrt((3 + 2 * Math.sqrt(6 / 5)) / 7),
          -Math.sqrt((3 - 2 * Math.sqrt(6 / 5)) / 7),
          Math.sqrt((3 - 2 * Math.sqrt(6 / 5)) / 7),
          Math.sqrt((3 + 2 * Math.sqrt(6 / 5)) / 7),
        ],
        wts: [
          (18 - Math.sqrt(30)) / 36,
          (18 + Math.sqrt(30)) / 36,
          (18 + Math.sqrt(30)) / 36,
          (18 - Math.sqrt(30)) / 36,
        ],
      },
    };
    const entry = known[tapCount];
    if (entry) {
      const sum = entry.wts.reduce((a, b) => a + b, 0);
      return {
        offsets: entry.pts.map((p) => p * 0.5),
        weights: entry.wts.map((w) => w / sum),
      };
    }
  }
  if (scheme === 'gaussian') {
    const offsets = [];
    const raw = [];
    for (let i = 0; i < tapCount; i++) {
      const p = -0.5 + i / (tapCount - 1);
      offsets.push(p);
      raw.push(Math.exp(-0.5 * (p / 0.35) ** 2));
    }
    const sum = raw.reduce((a, b) => a + b, 0);
    return { offsets, weights: raw.map((w) => w / sum) };
  }
  const scale = 1.0 - 1.0 / Math.max(tapCount, 2);
  const offsets = [];
  const weights = [];
  for (let i = 0; i < tapCount; i++) {
    offsets.push((-0.5 + i / (tapCount - 1)) * scale);
    weights.push(1.0 / tapCount);
  }
  return { offsets, weights };
}

/** Exact WGSL MAC and texture-tap accounting matching `compute_wgsl_cost`. */
export function computeWgslCost(header) {
  const tapsPrimary = header.level_blend === 'learned_2lvl' ? header.tap_count * 2 : header.tap_count;
  const hasAux = header.aux_res > 0 && header.aux_channels > 0;
  const tapsAux = hasAux
    ? (header.aux_tap_count > 0 ? header.aux_tap_count : Math.min(2, header.tap_count))
    : 0;
  const totalTaps = tapsPrimary + tapsAux;

  const spreadMul = header.agg_mode === 'mean_spread' ? 2 : 1;
  let featDim = header.pyr_channels * spreadMul;
  if (hasAux) featDim += header.aux_channels * spreadMul;

  const condDim = header.cond_mode === 'raw3' ? 3 : header.cond_mode === 'trig6' ? 6 : 4;
  const inDim = featDim + condDim;
  const dims = [inDim];
  for (let i = 0; i < header.mlp_layers; i++) dims.push(header.mlp_hidden);
  dims.push(8);

  let macs = 0;
  for (let i = 0; i < dims.length - 1; i++) {
    macs += dims[i] * dims[i + 1];
  }
  if (header.use_film) {
    const filmLayers = Math.max(1, header.mlp_layers);
    macs += filmLayers * (condDim * 2 * header.mlp_hidden + 2 * header.mlp_hidden);
  }
  if (header.direct_skip) {
    macs += featDim * 8;
  }
  if (header.level_blend === 'learned_2lvl') {
    macs += condDim * 4 + 4;
  }
  return { macs, taps: totalTaps };
}

/** Closed-form 2x2 SVD anisotropic ellipse from screen-space UV derivatives. */
export function computeAnisotropicFootprint(duvdx, duvdy, baseRes) {
  const jxx = duvdx[0] * baseRes;
  const jxy = duvdx[1] * baseRes;
  const jyx = duvdy[0] * baseRes;
  const jyy = duvdy[1] * baseRes;

  const a = jxx * jxx + jyx * jyx;
  const c = jxy * jxy + jyy * jyy;
  const b = jxx * jxy + jyx * jyy;

  const trace = a + c;
  const diff = a - c;
  const disc = Math.sqrt(diff * diff + 4.0 * b * b + 1e-10);
  const eigMax = Math.max((trace + disc) * 0.5, 1e-6);
  const eigMin = Math.max((trace - disc) * 0.5, 1e-6);

  const minorLod = Math.min(6.0, Math.max(0.0, Math.log2(eigMin) * 0.5));
  const aspect = Math.min(16.0, Math.max(1.0, Math.sqrt(eigMax / eigMin)));
  const theta = Math.atan2(2.0 * b, diff) * 0.5;
  return { minorLod, aspect, theta };
}

/** Footprint encoding matching `encode_footprint` in `afntc_codec.py`. */
export function encodeFootprint(minorLod, aspect, theta, mode) {
  const lodN = Math.min(6.0, Math.max(0.0, minorLod)) / 4.0;
  const aspC = Math.min(16.0, Math.max(1.0, aspect));
  const logA = Math.log2(aspC) / 4.0;

  if (mode === 'raw3') {
    const thWrap = ((theta % Math.PI) + Math.PI) % Math.PI;
    return [lodN, logA, thWrap / Math.PI];
  }
  if (mode === 'trig4') {
    return [lodN, logA, Math.cos(2.0 * theta), Math.sin(2.0 * theta)];
  }
  if (mode === 'trig6') {
    const excess = Math.sqrt(Math.max(aspC * aspC - 1.0, 0.0)) / 12.0;
    return [lodN, logA, Math.cos(2.0 * theta), Math.sin(2.0 * theta), lodN * logA, excess];
  }
  if (mode === 'jacobian4') {
    const ecc = (aspC - 1.0) / (aspC + 1.0);
    const c2 = Math.cos(2.0 * theta);
    const s2 = Math.sin(2.0 * theta);
    return [lodN, 0.5 * (1.0 + ecc * c2), 0.5 * ecc * s2, 0.5 * (1.0 - ecc * c2)];
  }
  throw new Error(`Unknown cond_mode: ${mode}`);
}

export function sigmoid(x) {
  if (x >= 0) {
    const e = Math.exp(-x);
    return 1.0 / (1.0 + e);
  }
  const e = Math.exp(x);
  return e / (1.0 + e);
}

/** Activation matching `apply_activation` in `afntc_codec.py`. */
export function applyActivation(x, name) {
  if (name === 'relu') return x > 0 ? x : 0;
  if (name === 'silu') return x * sigmoid(x);
  if (name === 'relu2') {
    const r = x > 0 ? x : 0;
    return r * r;
  }
  if (name === 'gelu') return x * sigmoid(1.702 * x);
  if (name === 'sin') return Math.sin(x);
  throw new Error(`Unknown activation: ${name}`);
}

/** Decode octahedral (u, v) in [-1, 1]^2 to [0, 1]-encoded (nx, ny). */
export function decodeOctToNxNyEnc(u, v) {
  const nzRaw = 1.0 - Math.abs(u) - Math.abs(v);
  const t = Math.max(-nzRaw, 0.0);
  const nx = u + (u >= 0.0 ? -t : t);
  const ny = v + (v >= 0.0 ? -t : t);
  const nz = Math.max(nzRaw, 0.05);
  const inv = 1.0 / Math.sqrt(nx * nx + ny * ny + nz * nz + 1e-8);
  return [
    Math.min(1.0, Math.max(0.0, nx * inv * 0.5 + 0.5)),
    Math.min(1.0, Math.max(0.0, ny * inv * 0.5 + 0.5)),
  ];
}

/** Pack decoded weights into column-tiled vec4 layout matching `AFNTCLoader.ts`. */
export function packWeightsVec4(weightSpecs, weights) {
  const chunks = [];
  const layout = {};
  let totalVec4s = 0;

  for (const ws of weightSpecs) {
    const arr = weights[ws.name];
    if (ws.shape.length === 2) {
      const [outDim, inDim] = ws.shape;
      const inGroups = Math.ceil(inDim / 4);
      if (outDim % 4 === 0) {
        const outGroups = outDim / 4;
        const packed = new Float32Array(outGroups * inGroups * 16);
        let dst = 0;
        for (let og = 0; og < outGroups; og++) {
          const r0 = (og * 4 + 0) * inDim;
          const r1 = (og * 4 + 1) * inDim;
          const r2 = (og * 4 + 2) * inDim;
          const r3 = (og * 4 + 3) * inDim;
          for (let g = 0; g < inGroups; g++) {
            const cBase = g * 4;
            for (let k = 0; k < 4; k++) {
              const col = cBase + k;
              if (col < inDim) {
                packed[dst + 0] = arr[r0 + col];
                packed[dst + 1] = arr[r1 + col];
                packed[dst + 2] = arr[r2 + col];
                packed[dst + 3] = arr[r3 + col];
              }
              dst += 4;
            }
          }
        }
        layout[ws.name] = { offset: totalVec4s, inGroups, outDim };
        chunks.push(packed);
        totalVec4s += outGroups * inGroups * 4;
      } else {
        const packed = new Float32Array(outDim * inGroups * 4);
        for (let o = 0; o < outDim; o++) {
          const srcRow = o * inDim;
          const dstRow = o * inGroups * 4;
          for (let i = 0; i < inDim; i++) packed[dstRow + i] = arr[srcRow + i];
        }
        layout[ws.name] = { offset: totalVec4s, inGroups, outDim };
        chunks.push(packed);
        totalVec4s += outDim * inGroups;
      }
    } else {
      const outDim = ws.shape[0];
      const outGroups = Math.ceil(outDim / 4);
      const packed = new Float32Array(outGroups * 4);
      packed.set(arr, 0);
      layout[ws.name] = { offset: totalVec4s, inGroups: 1, outDim };
      chunks.push(packed);
      totalVec4s += outGroups;
    }
  }

  const data = new Float32Array(Math.max(4, totalVec4s * 4));
  let off = 0;
  for (const ch of chunks) {
    data.set(ch, off);
    off += ch.length;
  }
  return { data, count: Math.max(1, totalVec4s), layout };
}

function decodePyramidLevels(payload, cursorStart, levelsMeta, quantBits, channelBits, entropyMode, mipStorage, mipU8Full) {
  const c = levelsMeta[0].c;
  const effBits = channelBits.length === c ? channelBits : Array.from({ length: c }, () => quantBits);
  const chLevels = effBits.map((b) => (1 << b) - 1);
  const chScale = chLevels.map((lv) => 255.0 / lv);
  let cursor = cursorStart;
  const levels = [];

  for (const lm of levelsMeta) {
    const chunk = payload.subarray(cursor, cursor + lm.nbytes);
    cursor += lm.nbytes;
    const cnt = lm.h * lm.w * lm.c;
    const q =
      entropyMode === 'planar_med'
        ? decodePlanarMedU8(chunk, lm.h, lm.w, lm.c, effBits)
        : entropyMode === 'planar_avg'
          ? decodePlanarAvgU8(chunk, lm.h, lm.w, lm.c, effBits[0])
          : unpackBitsU8(chunk, cnt, effBits[0]);

    if (mipStorage === 'base_only') {
      const rebuilt = buildDeterministicBoxMips(q, lm.h, lm.w, lm.c, effBits, mipU8Full);
      for (const lv of rebuilt) levels.push(lv);
    } else {
      const u8 = new Uint8Array(cnt);
      const npix = lm.h * lm.w;
      for (let p = 0; p < npix; p++) {
        const base = p * lm.c;
        for (let ch = 0; ch < lm.c; ch++) {
          u8[base + ch] = Math.floor(q[base + ch] * chScale[ch] + 0.5);
        }
      }
      levels.push({ data: u8, width: lm.w, height: lm.h, channels: lm.c });
    }
  }
  return { levels, nextCursor: cursor };
}

/** Parse a binary `.afntc` ArrayBuffer or Uint8Array into a CPU-ready asset object. */
export async function parseAFNTCBuffer(input) {
  const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
  if (bytes.byteLength < 10) {
    throw new Error('AF-NTC buffer too small');
  }
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const magic = String.fromCharCode(bytes[0], bytes[1], bytes[2], bytes[3]);
  if (magic !== AFNTC_MAGIC) {
    throw new Error(`Invalid .afntc magic header: ${magic}`);
  }
  const version = view.getUint16(4, true);
  if (version !== AFNTC_VERSION) {
    throw new Error(`Unsupported .afntc version: ${version}`);
  }
  const headerLen = view.getUint32(6, true);
  if (10 + headerLen > bytes.byteLength) {
    throw new Error('AF-NTC header length exceeds buffer size');
  }
  const headerJson = new TextDecoder('utf-8').decode(bytes.subarray(10, 10 + headerLen));
  const header = JSON.parse(headerJson);

  const rawPayloadSlice = bytes.subarray(10 + headerLen);
  const payload =
    header.compression === 'zlib' ? await inflateZlib(rawPayloadSlice) : rawPayloadSlice;

  const entropyMode = header.entropy_mode ?? 'bitpack';
  const mipStorage = header.mip_storage ?? 'all';
  const auxQuantBits = header.aux_quant_bits ?? header.quant_bits;
  const pyrChannelBits = header.pyr_channel_bits ?? [];
  const auxChannelBits = header.aux_channel_bits ?? [];
  const mipU8Full = Boolean(header.mip_u8_full);

  let cursor = 0;
  const pyr = decodePyramidLevels(
    payload,
    cursor,
    header.pyr_levels,
    header.quant_bits,
    pyrChannelBits,
    entropyMode,
    mipStorage,
    mipU8Full,
  );
  cursor = pyr.nextCursor;

  let auxLevels = [];
  if (header.aux_levels && header.aux_levels.length > 0) {
    const aux = decodePyramidLevels(
      payload,
      cursor,
      header.aux_levels,
      auxQuantBits,
      auxChannelBits,
      entropyMode,
      mipStorage,
      mipU8Full,
    );
    auxLevels = aux.levels;
    cursor = aux.nextCursor;
  }

  const weights = {};
  const weightShapes = {};
  for (const ws of header.weights) {
    const numel = ws.shape.reduce((a, b) => a * b, 1);
    const arr = new Float32Array(numel);
    const chunk = payload.subarray(cursor, cursor + ws.nbytes);
    cursor += ws.nbytes;
    if (ws.dtype === 'int8') {
      const i8 = new Int8Array(chunk.buffer, chunk.byteOffset, numel);
      for (let i = 0; i < numel; i++) arr[i] = i8[i] * ws.scale;
    } else {
      const dv = new DataView(chunk.buffer, chunk.byteOffset, chunk.byteLength);
      for (let i = 0; i < numel; i++) arr[i] = float16ToFloat32(dv.getUint16(i * 2, true));
    }
    weights[ws.name] = arr;
    weightShapes[ws.name] = ws.shape;
  }

  const vec4Packed = packWeightsVec4(header.weights, weights);

  return {
    header,
    encodedBytes: bytes.byteLength,
    pyramidLevels: pyr.levels,
    auxLevels,
    weights,
    weightShapes,
    weightVec4: vec4Packed,
  };
}

function encodePyramidLevels(levels, channelBits, entropyMode) {
  const metas = [];
  const chunks = [];
  for (const lv of levels) {
    const { data, height: h, width: w, channels: c } = lv;
    let packed;
    if (entropyMode === 'planar_med') {
      packed = encodePlanarMedU8(data, h, w, c, channelBits);
    } else if (entropyMode === 'planar_avg') {
      packed = encodePlanarAvgU8(data, h, w, c, channelBits[0]);
    } else {
      packed = packBitsU8(data, channelBits[0]);
    }
    metas.push({ h, w, c, nbytes: packed.byteLength });
    chunks.push(packed);
  }
  return { metas, chunks };
}

/**
 * Encode quantized pyramid levels and decoder weights into a binary `.afntc` Uint8Array.
 * `pyramidQuantLevels` and `auxQuantLevels` contain `{ data: Uint8Array, width, height, channels }`
 * with integer values already quantized in `[0, 2^bits[c] - 1]`.
 */
export async function encodeAFNTCBuffer({
  header,
  pyramidQuantLevels,
  auxQuantLevels = [],
  weights,
  weightShapes,
  weightOrder,
  compress = true,
}) {
  const entropyMode = header.entropy_mode ?? 'planar_med';
  const mipStorage = header.mip_storage ?? 'base_only';
  const pyrBits = header.pyr_channel_bits ?? Array.from({ length: header.pyr_channels }, () => header.quant_bits);
  const auxBits = header.aux_channel_bits ?? (header.aux_channels > 0
    ? Array.from({ length: header.aux_channels }, () => header.aux_quant_bits ?? header.quant_bits)
    : []);

  const pyrToWrite = mipStorage === 'base_only' ? pyramidQuantLevels.slice(0, 1) : pyramidQuantLevels;
  const auxToWrite = mipStorage === 'base_only' ? auxQuantLevels.slice(0, 1) : auxQuantLevels;

  const pyrEnc = encodePyramidLevels(pyrToWrite, pyrBits, entropyMode);
  const auxEnc = auxToWrite.length > 0 ? encodePyramidLevels(auxToWrite, auxBits, entropyMode) : { metas: [], chunks: [] };

  const names = weightOrder ?? Object.keys(weights);
  const weightSpecs = [];
  const weightChunks = [];
  for (const name of names) {
    const arr = weights[name];
    const shape = weightShapes[name];
    const quantMode = header.weight_quant ?? 'fp16';
    if (quantMode === 'int8' && name.endsWith('.weight')) {
      let maxAbs = 0;
      for (let i = 0; i < arr.length; i++) maxAbs = Math.max(maxAbs, Math.abs(arr[i]));
      const scale = Math.max(maxAbs / 127.0, 1e-8);
      const q = new Int8Array(arr.length);
      for (let i = 0; i < arr.length; i++) {
        q[i] = Math.max(-127, Math.min(127, Math.round(arr[i] / scale)));
      }
      const raw = new Uint8Array(q.buffer, q.byteOffset, q.byteLength).slice();
      weightSpecs.push({ name, shape, dtype: 'int8', scale, nbytes: raw.byteLength });
      weightChunks.push(raw);
    } else {
      const raw = new Uint8Array(arr.length * 2);
      const dv = new DataView(raw.buffer);
      for (let i = 0; i < arr.length; i++) {
        dv.setUint16(i * 2, float32ToFloat16(arr[i]), true);
      }
      weightSpecs.push({ name, shape, dtype: 'fp16', scale: 1.0, nbytes: raw.byteLength });
      weightChunks.push(raw);
    }
  }

  const allChunks = [...pyrEnc.chunks, ...auxEnc.chunks, ...weightChunks];
  const rawPayloadLen = allChunks.reduce((s, ch) => s + ch.byteLength, 0);
  const rawPayload = new Uint8Array(rawPayloadLen);
  let off = 0;
  for (const ch of allChunks) {
    rawPayload.set(ch, off);
    off += ch.byteLength;
  }

  let finalPayload = rawPayload;
  let compression = 'raw';
  if (compress && typeof CompressionStream === 'function') {
    const comp = await deflateZlib(rawPayload);
    if (comp.byteLength < rawPayload.byteLength) {
      finalPayload = comp;
      compression = 'zlib';
    }
  }

  const { macs, taps } = computeWgslCost(header);
  const fullHeader = {
    ...header,
    format: 'AFNTC',
    version: AFNTC_VERSION,
    pyr_levels: pyrEnc.metas,
    aux_levels: auxEnc.metas,
    weights: weightSpecs,
    wgsl_macs_per_pixel: macs,
    wgsl_taps_per_pixel: taps,
    compression,
    raw_payload_bytes: rawPayload.byteLength,
    compressed_payload_bytes: finalPayload.byteLength,
  };

  const headerBytes = new TextEncoder().encode(JSON.stringify(fullHeader));
  const out = new Uint8Array(10 + headerBytes.byteLength + finalPayload.byteLength);
  out[0] = 0x41; // 'A'
  out[1] = 0x46; // 'F'
  out[2] = 0x4e; // 'N'
  out[3] = 0x43; // 'C'
  const dv = new DataView(out.buffer);
  dv.setUint16(4, AFNTC_VERSION, true);
  dv.setUint32(6, headerBytes.byteLength, true);
  out.set(headerBytes, 10);
  out.set(finalPayload, 10 + headerBytes.byteLength);
  return out;
}

/** Periodic bilinear sample on a single mip level matching WebGPU RepeatWrapping. */
export function samplePeriodicBilinear(level, u, v) {
  const { data, width: w, height: h, channels: c } = level;
  const uw = ((u % 1.0) + 1.0) % 1.0;
  const vw = ((v % 1.0) + 1.0) % 1.0;
  const fx = uw * w - 0.5;
  const fy = vw * h - 0.5;
  const x0 = ((Math.floor(fx) % w) + w) % w;
  const y0 = ((Math.floor(fy) % h) + h) % h;
  const x1 = (x0 + 1) % w;
  const y1 = (y0 + 1) % h;
  const tx = fx - Math.floor(fx);
  const ty = fy - Math.floor(fy);

  const p00 = (y0 * w + x0) * c;
  const p10 = (y0 * w + x1) * c;
  const p01 = (y1 * w + x0) * c;
  const p11 = (y1 * w + x1) * c;
  const out = new Array(c);
  for (let ch = 0; ch < c; ch++) {
    const v00 = data[p00 + ch] / 255.0;
    const v10 = data[p10 + ch] / 255.0;
    const v01 = data[p01 + ch] / 255.0;
    const v11 = data[p11 + ch] / 255.0;
    const top = v00 * (1.0 - tx) + v10 * tx;
    const bot = v01 * (1.0 - tx) + v11 * tx;
    out[ch] = top * (1.0 - ty) + bot * ty;
  }
  return out;
}

function samplePyramid(levels, u, v, lod, blendDelta = null) {
  const maxLvl = levels.length - 1;
  const lodC = Math.min(maxLvl, Math.max(0.0, lod));
  const l0 = Math.floor(lodC);
  const l1 = Math.min(l0 + 1, maxLvl);
  const frac = lodC - l0;
  const w = blendDelta === null ? frac : Math.min(1.0, Math.max(0.0, frac + blendDelta));
  const s0 = samplePeriodicBilinear(levels[l0], u, v);
  if (w === 0.0 || l0 === l1) return s0;
  const s1 = samplePeriodicBilinear(levels[l1], u, v);
  return s0.map((a, i) => a * (1.0 - w) + s1[i] * w);
}

function linearEval(x, weight, bias, outDim, inDim) {
  const out = new Array(outDim);
  for (let o = 0; o < outDim; o++) {
    let acc = bias ? bias[o] : 0.0;
    const row = o * inDim;
    for (let i = 0; i < inDim; i++) acc += x[i] * weight[row + i];
    out[o] = acc;
  }
  return out;
}

/** CPU reference evaluation of a parsed AF-NTC asset at (u, v) and footprint. */
export function evaluateAFNTC(asset, u, v, minorLod, aspect, theta) {
  const hdr = asset.header;
  const aspC = Math.min(16.0, Math.max(1.0, aspect));
  const cond = encodeFootprint(minorLod, aspC, theta, hdr.cond_mode);
  const condDim = cond.length;

  let blendDelta = null;
  if (hdr.level_blend === 'learned_2lvl' && asset.weights['blend.0.weight']) {
    const bh = linearEval(cond, asset.weights['blend.0.weight'], asset.weights['blend.0.bias'], 4, condDim)
      .map((x) => (x > 0 ? x : 0));
    const bo = linearEval(bh, asset.weights['blend.1.weight'], asset.weights['blend.1.bias'], 1, 4)[0];
    blendDelta = Math.tanh(bo) * 0.35;
  }

  const spanMode = hdr.span_mode ?? 'linear';
  const aspEff =
    spanMode === 'excess_sqrt'
      ? Math.sqrt(Math.max(aspC * aspC - 1.0, 0.0))
      : spanMode === 'excess_blend'
        ? Math.sqrt(Math.max(aspC * aspC - 0.75, 0.0))
        : aspC;
  const lodBiasShift = hdr.lod_bias_shift ?? 0.0;

  const sampleAniso = (levels, channels, pyrRes, offsets, weights, useBlend, spanScale) => {
    const lodBias = Math.log2(hdr.base_res / pyrRes);
    const span = Math.pow(2.0, minorLod) * aspEff * (spanScale / hdr.base_res);
    const dx = Math.cos(theta) * span;
    const dy = Math.sin(theta) * span;
    const lodPyr = minorLod - lodBias + lodBiasShift;

    const taps = [];
    for (let k = 0; k < offsets.length; k++) {
      const s = samplePyramid(levels, u + dx * offsets[k], v + dy * offsets[k], lodPyr, useBlend ? blendDelta : null);
      taps.push(s.map((val) => val * 2.0 - 1.0));
    }

    const mean = new Array(channels).fill(0.0);
    for (let c = 0; c < channels; c++) {
      for (let k = 0; k < offsets.length; k++) mean[c] += taps[k][c] * weights[k];
    }
    if (hdr.agg_mode === 'mean_spread') {
      const spread = new Array(channels).fill(0.0);
      for (let c = 0; c < channels; c++) {
        let varAcc = 1e-4;
        for (let k = 0; k < offsets.length; k++) {
          const d = taps[k][c] - mean[c];
          varAcc += d * d * weights[k];
        }
        spread[c] = Math.sqrt(varAcc);
      }
      return [...mean, ...spread];
    }
    return mean;
  };

  let allFeats = sampleAniso(
    asset.pyramidLevels,
    hdr.pyr_channels,
    hdr.pyr_res,
    hdr.tap_offsets,
    hdr.tap_weights,
    hdr.level_blend === 'learned_2lvl',
    hdr.span_scale,
  );
  if (asset.auxLevels.length > 0 && hdr.aux_res > 0 && hdr.aux_channels > 0) {
    const auxSpan = hdr.aux_span_scale > 0 ? hdr.aux_span_scale : hdr.span_scale;
    const auxFeats = sampleAniso(
      asset.auxLevels,
      hdr.aux_channels,
      hdr.aux_res,
      hdr.aux_offsets,
      hdr.aux_weights,
      false,
      auxSpan,
    );
    allFeats = [...allFeats, ...auxFeats];
  }

  let h = [...allFeats, ...cond];
  for (let layer = 0; layer < hdr.mlp_layers; layer++) {
    const prev = h;
    const [outDim, inDim] = asset.weightShapes[`hidden.${layer}.weight`];
    h = linearEval(h, asset.weights[`hidden.${layer}.weight`], asset.weights[`hidden.${layer}.bias`], outDim, inDim);
    if (hdr.use_film && asset.weights[`film.${layer}.weight`]) {
      const gb = linearEval(cond, asset.weights[`film.${layer}.weight`], asset.weights[`film.${layer}.bias`], 2 * outDim, condDim);
      for (let i = 0; i < outDim; i++) {
        h[i] = h[i] * gb[i] + gb[outDim + i];
      }
    }
    h = h.map((x) => applyActivation(x, hdr.activation));
    if (hdr.use_skip && layer > 0 && prev.length === h.length) {
      for (let i = 0; i < outDim; i++) h[i] += prev[i];
    }
  }

  const [, lastInDim] = asset.weightShapes['out.weight'];
  const raw = linearEval(h, asset.weights['out.weight'], asset.weights['out.bias'], 8, lastInDim);
  if (hdr.direct_skip && asset.weights['direct.weight']) {
    const [, dirInDim] = asset.weightShapes['direct.weight'];
    const direct = linearEval(allFeats, asset.weights['direct.weight'], null, 8, dirInDim);
    for (let i = 0; i < 8; i++) raw[i] += direct[i];
  }

  const albedo = [sigmoid(raw[0]), sigmoid(raw[1]), sigmoid(raw[2])];
  const roughness = sigmoid(raw[3]);
  const metallic = sigmoid(raw[4]);
  const aoHeight = sigmoid(raw[7]);
  let normalEnc;
  if (hdr.normal_mode === 'oct') {
    normalEnc = decodeOctToNxNyEnc(Math.tanh(raw[5]), Math.tanh(raw[6]));
  } else {
    normalEnc = [sigmoid(raw[5]), sigmoid(raw[6])];
  }
  const nxU = Math.min(1.0, Math.max(-1.0, normalEnc[0] * 2.0 - 1.0));
  const nyU = Math.min(1.0, Math.max(-1.0, normalEnc[1] * 2.0 - 1.0));
  const nzU = Math.sqrt(Math.max(1.0 - nxU * nxU - nyU * nyU, 1e-4));
  const normalRGB = [normalEnc[0], normalEnc[1], nzU * 0.5 + 0.5];

  return { albedo, roughness, metallic, normalEnc, normalRGB, aoHeight };
}
