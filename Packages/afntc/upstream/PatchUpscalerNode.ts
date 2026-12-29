/**
 * PatchUpscalerNode.ts — Zero-Per-Asset Generalized Patch-Upscaling TSL Node (arXiv:2611.07289v2)
 * for Three.js 0.187.0 (`three/webgpu` + `three/tsl`).
 *
 * Loads a single cross-material shared MLP (`artifacts/patch_upscaler.json`) trained on diverse
 * CC0 PBR materials so ANY uncompressed low-res PBR texture set upscales anisotropically
 * on-the-fly in WebGPU with ZERO per-asset training!
 */

import { type Texture } from "three/webgpu";
import {
  clamp,
  cos,
  exp,
  exp2,
  float,
  fract,
  log2,
  max,
  sin,
  sqrt,
  texture,
  vec2,
  vec3,
} from "three/tsl";
import { computeAnisotropicFootprintTSL, type AFNTCDecodedPBR } from "./AFNTCNodeMaterial";

export interface PatchUpscalerWeightsJSON {
  architecture: string;
  downscale: number;
  mlp_hidden: number;
  mlp_layers: number;
  activation: "relu" | "silu" | "relu2" | "gelu" | "sin";
  tap_offsets: number[];
  tap_weights: number[];
  state_shapes: Record<string, number[]>;
  weights: Record<string, number[] | number[][]>;
}

function flattenWeight(w: number[] | number[][]): Float32Array {
  if (Array.isArray(w[0])) {
    const rows = w as number[][];
    const flat = new Float32Array(rows.length * rows[0].length);
    let k = 0;
    for (const r of rows) {
      for (const v of r) flat[k++] = v;
    }
    return flat;
  }
  return new Float32Array(w as number[]);
}

function sigmoidTSL(x: any): any {
  return float(1.0).div(float(1.0).add(exp(x.negate())));
}

function siluTSL(x: any): any {
  return x.mul(sigmoidTSL(x));
}

function linearTSL(x: any[], w: Float32Array, b: Float32Array, outDim: number, inDim: number): any[] {
  const out: any[] = new Array(outDim);
  for (let o = 0; o < outDim; o++) {
    let acc: any = float(b[o]);
    const row = o * inDim;
    for (let i = 0; i < inDim; i++) {
      acc = acc.add(x[i].mul(w[row + i]));
    }
    out[o] = acc;
  }
  return out;
}

export async function loadPatchUpscalerWeights(url: string): Promise<PatchUpscalerWeightsJSON> {
  const resp = await fetch(url);
  if (!resp.ok) {
    throw new Error(`Failed to load patch upscaler weights from ${url}: HTTP ${resp.status}`);
  }
  return (await resp.json()) as PatchUpscalerWeightsJSON;
}

/**
 * Create a zero-per-asset anisotropic patch-upscaler TSL node over low-res PBR textures.
 */
export function createPatchUpscalerNode(
  cfg: PatchUpscalerWeightsJSON,
  albedoTex: Texture,
  normalTex: Texture,
  ormTex: Texture, // R=AO/height, G=roughness, B=metallic
  uvNode: any,
  baseRes = 1024
): AFNTCDecodedPBR {
  const fp = computeAnisotropicFootprintTSL(uvNode, baseRes);
  const minorLod = fp.minorLod;
  const aspect = clamp(fp.aspect, float(1.0), float(16.0));
  const theta = fp.theta;

  const cond = [
    clamp(minorLod, float(0.0), float(6.0)).div(4.0),
    log2(aspect).div(4.0),
    cos(theta.mul(2.0)),
    sin(theta.mul(2.0)),
  ];

  const span = exp2(minorLod).mul(aspect).mul(0.85 / baseRes);
  const dir = vec2(cos(theta), sin(theta)).mul(span);
  const lodLow = max(minorLod.sub(Math.log2(cfg.downscale)), float(0.0));

  const tapFeatures: any[] = [];
  const baseAvg: any[] = new Array(8).fill(null);

  for (let k = 0; k < 3; k++) {
    const uvK = fract(uvNode.add(dir.mul(cfg.tap_offsets[k])));
    const a = texture(albedoTex, uvK).level(lodLow);
    const n = texture(normalTex, uvK).level(lodLow);
    const orm = texture(ormTex, uvK).level(lodLow);

    const ch = [a.x, a.y, a.z, orm.y, orm.z, n.x, n.y, orm.x];
    for (let c = 0; c < 8; c++) {
      tapFeatures.push(ch[c].mul(2.0).sub(1.0));
      const term = ch[c].mul(cfg.tap_weights[k]);
      baseAvg[c] = baseAvg[c] ? baseAvg[c].add(term) : term;
    }
  }

  let h: any[] = [...tapFeatures, ...cond];
  for (let l = 0; l < cfg.mlp_layers; l++) {
    const prev = h;
    const w = flattenWeight(cfg.weights[`hidden_layers.${l}.weight`]);
    const b = flattenWeight(cfg.weights[`hidden_layers.${l}.bias`]);
    const [outDim, inDim] = cfg.state_shapes[`hidden_layers.${l}.weight`];
    h = linearTSL(h, w, b, outDim, inDim).map((v) => siluTSL(v));
    if (l > 0 && prev.length === h.length) {
      h = h.map((v, i) => v.add(prev[i]));
    }
  }

  const outW = flattenWeight(cfg.weights["out_layer.weight"]);
  const outB = flattenWeight(cfg.weights["out_layer.bias"]);
  const [outDim, inDim] = cfg.state_shapes["out_layer.weight"];
  const raw = linearTSL(h, outW, outB, outDim, inDim).map((v) => sigmoidTSL(v));

  const out8 = raw.map((v, i) => clamp(baseAvg[i].mul(0.5).add(v.mul(0.5)), float(0.0), float(1.0)));

  const nxU = out8[5].mul(2.0).sub(1.0);
  const nyU = out8[6].mul(2.0).sub(1.0);
  const nzU = sqrt(max(float(1.0).sub(nxU.mul(nxU)).sub(nyU.mul(nyU)), float(1e-4)));

  return {
    albedo: vec3(out8[0], out8[1], out8[2]),
    roughness: out8[3],
    metallic: out8[4],
    normalEnc: vec2(out8[5], out8[6]),
    normalRGB: vec3(out8[5], out8[6], nzU.mul(0.5).add(0.5)),
    aoHeight: out8[7],
    raw0: null,
    raw1: null,
  };
}
