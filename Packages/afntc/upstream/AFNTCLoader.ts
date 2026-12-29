/**
 * AFNTCLoader.ts — Pure TypeScript binary `.afntc` parser & WebGPU DataTexture builder
 * for Three.js 0.187.0 (`three/webgpu`). Zero external runtime dependencies.
 */

import {
  DataTexture,
  LinearFilter,
  LinearMipmapLinearFilter,
  RGBAFormat,
  RedFormat,
  RGFormat,
  RepeatWrapping,
  StorageBufferAttribute,
  UnsignedByteType,
  NoColorSpace,
} from "three/webgpu";

export interface AFNTCLevelMeta {
  h: number;
  w: number;
  c: number;
  nbytes: number;
}

export interface AFNTCWeightSpec {
  name: string;
  shape: number[];
  dtype: "fp16" | "int8";
  scale: number;
  nbytes: number;
}

export interface AFNTCHeader {
  format: "AFNTC";
  version: number;
  material_id: string;
  gen_id: string;
  base_res: number;
  pyr_res: number;
  pyr_channels: number;
  aux_res: number;
  aux_channels: number;
  learnable_mips: boolean;
  mip_mode?: "box" | "independent" | "residual";
  quant_bits: number;
  aux_quant_bits?: number;
  pyr_channel_bits?: number[];
  aux_channel_bits?: number[];
  mip_u8_full?: boolean;
  entropy_mode?: "bitpack" | "planar_avg" | "planar_med";
  mip_storage?: "all" | "base_only";
  pyr_num_mips?: number;
  aux_num_mips?: number;
  tap_count: number;
  aux_tap_count?: number;
  tap_scheme: string;
  tap_offsets: number[];
  tap_weights: number[];
  aux_offsets: number[];
  aux_weights: number[];
  span_scale: number;
  aux_span_scale?: number;
  span_mode?: "linear" | "excess_sqrt" | "excess_blend";
  lod_bias_shift?: number;
  level_blend: "trilinear" | "learned_2lvl";
  agg_mode: "mean" | "mean_spread";
  cond_mode: "raw3" | "trig4" | "jacobian4" | "trig6";
  mlp_hidden: number;
  mlp_layers: number;
  activation: "relu" | "silu" | "relu2" | "gelu" | "sin";
  use_skip: boolean;
  use_film: boolean;
  direct_skip?: boolean;
  normal_mode: "xy_direct" | "oct";
  weight_quant: "fp16" | "int8";
  wgsl_macs_per_pixel: number;
  wgsl_taps_per_pixel: number;
  pyr_levels: AFNTCLevelMeta[];
  aux_levels: AFNTCLevelMeta[];
  weights: AFNTCWeightSpec[];
  compression: "zlib" | "raw";
  raw_payload_bytes: number;
  compressed_payload_bytes: number;
}

export interface AFNTCVec4Layout {
  offset: number; // offset in vec4 elements inside weightVec4Buffer
  inGroups: number; // ceil(inDim / 4) for 2D matrices, 1 for 1D biases
  outDim: number;
}

export interface AFNTCAsset {
  header: AFNTCHeader;
  encodedBytes: number;
  pyramidTexture: DataTexture;
  auxTexture: DataTexture | null;
  weights: Record<string, Float32Array>;
  weightBuffer: StorageBufferAttribute;
  weightOffsets: Record<string, number>; // offset in floats
  weightShapes: Record<string, number[]>;
  weightVec4Buffer: StorageBufferAttribute;
  weightVec4Count: number;
  weightVec4Layout: Record<string, AFNTCVec4Layout>;
}

/** Decode IEEE-754 binary16 (uint16) to JS float32 number. */
function float16ToFloat32(h: number): number {
  const s = (h & 0x8000) >> 15;
  const e = (h & 0x7c00) >> 10;
  const f = h & 0x03ff;
  if (e === 0) {
    return (s ? -1 : 1) * Math.pow(2, -14) * (f / 1024);
  }
  if (e === 31) {
    return f ? NaN : (s ? -Infinity : Infinity);
  }
  return (s ? -1 : 1) * Math.pow(2, e - 15) * (1 + f / 1024);
}

/** Decompress RFC-1950 zlib stream using native Web Compression Streams API. */
async function inflateZlib(compressed: Uint8Array): Promise<Uint8Array> {
  const ds = new DecompressionStream("deflate");
  const writer = ds.writable.getWriter();
  const copy = new Uint8Array(compressed.byteLength);
  copy.set(compressed);
  writer.write(copy);
  writer.close();
  const reader = ds.readable.getReader();
  const chunks: Uint8Array[] = [];
  let total = 0;
  while (true) {
    const { value, done } = await reader.read();
    if (done) break;
    chunks.push(value);
    total += value.byteLength;
  }
  const out = new Uint8Array(total);
  let off = 0;
  for (const c of chunks) {
    out.set(c, off);
    off += c.byteLength;
  }
  return out;
}

/** Exact bit-for-bit inverse of Python `pack_bits_u8` in `afntc_codec.py`. */
export function unpackBitsU8(data: Uint8Array, count: number, bits: number): Uint8Array {
  if (bits === 8) {
    return data.slice(0, count);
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

/** Exact bit-for-bit inverse of Python `encode_planar_avg_u8` in `afntc_codec.py`. */
export function decodePlanarAvgU8(
  data: Uint8Array,
  h: number,
  w: number,
  c: number,
  bits: number
): Uint8Array {
  const mask = (1 << bits) - 1;
  const out = new Uint8Array(h * w * c);
  const planeSize = h * w;
  const prevRow = new Int32Array(w);
  const curRow = new Int32Array(w);

  for (let ch = 0; ch < c; ch++) {
    const chBase = ch * planeSize;
    // Row 0: pure horizontal prefix sum
    let left = 0;
    for (let x = 0; x < w; x++) {
      const zz = data[chBase + x];
      const s = (zz & 1) === 0 ? zz >> 1 : -((zz + 1) >> 1);
      left = (left + s) & mask;
      prevRow[x] = left;
      out[x * c + ch] = left;
    }
    // Rows 1..h-1: 2D Avg predictor (left + up) >> 1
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

/** Exact bit-for-bit inverse of Python `encode_planar_med_u8` in `afntc_codec.py`. */
export function decodePlanarMedU8(
  data: Uint8Array,
  h: number,
  w: number,
  c: number,
  channelBits: number[]
): Uint8Array {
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

/** Expand (H, W, C) uint8 array to RGBA8Unorm buffer. */
function expandToRGBA(u8: Uint8Array, h: number, w: number, c: number): Uint8Array {
  const rgba = new Uint8Array(h * w * 4);
  if (c === 4) {
    rgba.set(u8);
  } else if (c === 2) {
    const npix = h * w;
    for (let p = 0; p < npix; p++) {
      rgba[p * 4 + 0] = u8[p * 2 + 0];
      rgba[p * 4 + 1] = u8[p * 2 + 1];
      rgba[p * 4 + 2] = 0;
      rgba[p * 4 + 3] = 255;
    }
  } else if (c === 1) {
    const npix = h * w;
    for (let p = 0; p < npix; p++) {
      const v = u8[p];
      rgba[p * 4 + 0] = v;
      rgba[p * 4 + 1] = v;
      rgba[p * 4 + 2] = v;
      rgba[p * 4 + 3] = 255;
    }
  }
  return rgba;
}

/** Build a Three.js WebGPU DataTexture with explicit custom mipmaps matching PyTorch RGBA8Unorm grid. */
function buildPyramidTexture(
  payload: Uint8Array,
  cursorStart: number,
  levelsMeta: AFNTCLevelMeta[],
  quantBits: number,
  channelBits: number[],
  entropyMode: "bitpack" | "planar_avg" | "planar_med",
  mipStorage: "all" | "base_only",
  mipU8Full: boolean
): { texture: DataTexture; nextCursor: number } {
  const c = levelsMeta[0].c;
  const effBits =
    channelBits.length === c ? channelBits : Array.from({ length: c }, () => quantBits);
  const chLevels = effBits.map((b) => (1 << b) - 1);
  const chScale = chLevels.map((lv) => 255.0 / lv);
  let cursor = cursorStart;

  const texFormat = c === 1 ? RedFormat : c === 2 ? RGFormat : RGBAFormat;
  const packLevel = (u8: Uint8Array, h: number, w: number, ch: number): Uint8Array =>
    ch === 1 || ch === 2 || ch === 4 ? u8 : expandToRGBA(u8, h, w, ch);
  const mipEntries: Array<{ data: Uint8Array; width: number; height: number }> = [];

  for (const lm of levelsMeta) {
    const chunk = payload.subarray(cursor, cursor + lm.nbytes);
    cursor += lm.nbytes;
    const cnt = lm.h * lm.w * lm.c;
    const q =
      entropyMode === "planar_med"
        ? decodePlanarMedU8(chunk, lm.h, lm.w, lm.c, effBits)
        : entropyMode === "planar_avg"
          ? decodePlanarAvgU8(chunk, lm.h, lm.w, lm.c, effBits[0])
          : unpackBitsU8(chunk, cnt, effBits[0]);

    // Map quantized q in [0, 2^b_ch - 1] -> exact uint8 matching PyTorch `floor(q * 255 / (2^b_ch - 1) + 0.5)`
    const u8 = new Uint8Array(cnt);
    const npix = lm.h * lm.w;
    for (let p = 0; p < npix; p++) {
      const base = p * lm.c;
      for (let ch = 0; ch < lm.c; ch++) {
        u8[base + ch] = Math.floor(q[base + ch] * chScale[ch] + 0.5);
      }
    }
    mipEntries.push({ data: packLevel(u8, lm.h, lm.w, lm.c), width: lm.w, height: lm.h });

    // If base_only storage, deterministically reconstruct box mip chain matching PyTorch bit-for-bit!
    if (mipStorage === "base_only") {
      let curU8 = u8;
      let curH = lm.h;
      let curW = lm.w;
      while (curH > 1 || curW > 1) {
        const nh = Math.max(1, curH >> 1);
        const nw = Math.max(1, curW >> 1);
        const nextU8 = new Uint8Array(nh * nw * lm.c);
        for (let y = 0; y < nh; y++) {
          const y0 = Math.min(2 * y, curH - 1);
          const y1 = Math.min(2 * y + 1, curH - 1);
          for (let x = 0; x < nw; x++) {
            const x0 = Math.min(2 * x, curW - 1);
            const x1 = Math.min(2 * x + 1, curW - 1);
            const p00 = (y0 * curW + x0) * lm.c;
            const p01 = (y0 * curW + x1) * lm.c;
            const p10 = (y1 * curW + x0) * lm.c;
            const p11 = (y1 * curW + x1) * lm.c;
            const dst = (y * nw + x) * lm.c;
            for (let ch = 0; ch < lm.c; ch++) {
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
        mipEntries.push({ data: packLevel(nextU8, nh, nw, lm.c), width: nw, height: nh });
        curU8 = nextU8;
        curH = nh;
        curW = nw;
      }
    }
  }

  // Upload in native WebGPU filterable format (r8unorm / rg8unorm / rgba8unorm) to achieve
  // true 60% live GPU VRAM savings vs 1K 5-map BC7 (2.67 MB vs 6.67 MB) and 4x better aux cache locality!
  const tex = new DataTexture(
    mipEntries[0].data,
    mipEntries[0].width,
    mipEntries[0].height,
    texFormat,
    UnsignedByteType
  );
  tex.mipmaps = mipEntries as unknown as DataTexture["mipmaps"];
  tex.generateMipmaps = false;
  tex.minFilter = LinearMipmapLinearFilter;
  tex.magFilter = LinearFilter;
  tex.wrapS = RepeatWrapping;
  tex.wrapT = RepeatWrapping;
  tex.flipY = false;
  tex.colorSpace = NoColorSpace;
  tex.needsUpdate = true;
  return { texture: tex, nextCursor: cursor };
}

/** Parse a binary `.afntc` ArrayBuffer into an `AFNTCAsset` ready for `AFNTCNodeMaterial`. */
export async function parseAFNTC(buffer: ArrayBuffer): Promise<AFNTCAsset> {
  const bytes = new Uint8Array(buffer);
  const view = new DataView(buffer);

  const magic = String.fromCharCode(bytes[0], bytes[1], bytes[2], bytes[3]);
  if (magic !== "AFNC") {
    throw new Error(`Invalid .afntc magic header: ${magic}`);
  }
  const version = view.getUint16(4, true);
  if (version !== 1) {
    throw new Error(`Unsupported .afntc version: ${version}`);
  }
  const headerLen = view.getUint32(6, true);
  const headerJson = new TextDecoder("utf-8").decode(bytes.subarray(10, 10 + headerLen));
  const header = JSON.parse(headerJson) as AFNTCHeader;

  const rawPayloadSlice = bytes.subarray(10 + headerLen);
  const payload =
    header.compression === "zlib" ? await inflateZlib(rawPayloadSlice) : rawPayloadSlice;

  const entropyMode = header.entropy_mode ?? "bitpack";
  const mipStorage = header.mip_storage ?? "all";
  const auxQuantBits = header.aux_quant_bits ?? header.quant_bits;
  const pyrChannelBits = header.pyr_channel_bits ?? [];
  const auxChannelBits = header.aux_channel_bits ?? [];
  const mipU8Full = Boolean(header.mip_u8_full);

  let cursor = 0;
  const pyrBuild = buildPyramidTexture(
    payload,
    cursor,
    header.pyr_levels,
    header.quant_bits,
    pyrChannelBits,
    entropyMode,
    mipStorage,
    mipU8Full
  );
  cursor = pyrBuild.nextCursor;

  let auxTexture: DataTexture | null = null;
  if (header.aux_levels && header.aux_levels.length > 0) {
    const auxBuild = buildPyramidTexture(
      payload,
      cursor,
      header.aux_levels,
      auxQuantBits,
      auxChannelBits,
      entropyMode,
      mipStorage,
      mipU8Full
    );
    auxTexture = auxBuild.texture;
    cursor = auxBuild.nextCursor;
  }

  // Decode exact FP16 / INT8 decoder weights into Float32Arrays + packed StorageBuffer
  const weights: Record<string, Float32Array> = {};
  const weightShapes: Record<string, number[]> = {};
  const weightOffsets: Record<string, number> = {};
  let totalFloats = 0;

  for (const ws of header.weights) {
    const numel = ws.shape.reduce((a, b) => a * b, 1);
    const arr = new Float32Array(numel);
    const chunk = payload.subarray(cursor, cursor + ws.nbytes);
    cursor += ws.nbytes;

    if (ws.dtype === "int8") {
      const i8 = new Int8Array(chunk.buffer, chunk.byteOffset, numel);
      for (let i = 0; i < numel; i++) {
        arr[i] = i8[i] * ws.scale;
      }
    } else {
      const dv = new DataView(chunk.buffer, chunk.byteOffset, chunk.byteLength);
      for (let i = 0; i < numel; i++) {
        arr[i] = float16ToFloat32(dv.getUint16(i * 2, true));
      }
    }

    weights[ws.name] = arr;
    weightShapes[ws.name] = ws.shape;
    weightOffsets[ws.name] = totalFloats;
    totalFloats += numel;
  }

  // Pack all weights contiguously into one float StorageBufferAttribute AND one vec4-aligned StorageBufferAttribute
  const flatWeights = new Float32Array(Math.max(4, totalFloats));
  const vec4Chunks: Float32Array[] = [];
  const weightVec4Layout: Record<string, AFNTCVec4Layout> = {};
  let totalVec4s = 0;

  for (const ws of header.weights) {
    const arr = weights[ws.name];
    flatWeights.set(arr, weightOffsets[ws.name]);

    if (ws.shape.length === 2) {
      const [outDim, inDim] = ws.shape;
      const inGroups = Math.ceil(inDim / 4);
      if (outDim % 4 === 0) {
        // Column-tiled 4-output SIMD layout: for each output group og (4 rows),
        // input group g, lane k in 0..3 -> vec4(W[og*4+0..3, g*4+k]) for vertical vec4 FMA!
        const outGroups = outDim / 4;
        const packed = new Float32Array(outGroups * inGroups * 4 * 4);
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
        weightVec4Layout[ws.name] = { offset: totalVec4s, inGroups, outDim };
        vec4Chunks.push(packed);
        totalVec4s += outGroups * inGroups * 4;
      } else {
        const packed = new Float32Array(outDim * inGroups * 4);
        for (let o = 0; o < outDim; o++) {
          const srcRow = o * inDim;
          const dstRow = o * inGroups * 4;
          for (let i = 0; i < inDim; i++) {
            packed[dstRow + i] = arr[srcRow + i];
          }
        }
        weightVec4Layout[ws.name] = { offset: totalVec4s, inGroups, outDim };
        vec4Chunks.push(packed);
        totalVec4s += outDim * inGroups;
      }
    } else {
      const outDim = ws.shape[0];
      const outGroups = Math.ceil(outDim / 4);
      const packed = new Float32Array(outGroups * 4);
      packed.set(arr, 0);
      weightVec4Layout[ws.name] = { offset: totalVec4s, inGroups: 1, outDim };
      vec4Chunks.push(packed);
      totalVec4s += outGroups;
    }
  }

  const weightBuffer = new StorageBufferAttribute(flatWeights, 1);
  const flatVec4 = new Float32Array(Math.max(4, totalVec4s * 4));
  let vOff = 0;
  for (const ch of vec4Chunks) {
    flatVec4.set(ch, vOff);
    vOff += ch.length;
  }
  const weightVec4Buffer = new StorageBufferAttribute(flatVec4, 4);

  return {
    header,
    encodedBytes: buffer.byteLength,
    pyramidTexture: pyrBuild.texture,
    auxTexture,
    weights,
    weightBuffer,
    weightOffsets,
    weightShapes,
    weightVec4Buffer,
    weightVec4Count: Math.max(1, totalVec4s),
    weightVec4Layout,
  };
}

/** Fetch and parse a binary `.afntc` material file from a local URL. */
export async function loadAFNTC(url: string): Promise<AFNTCAsset> {
  const resp = await fetch(url);
  if (!resp.ok) {
    throw new Error(`Failed to fetch .afntc asset at ${url}: HTTP ${resp.status}`);
  }
  const buf = await resp.arrayBuffer();
  return parseAFNTC(buf);
}
