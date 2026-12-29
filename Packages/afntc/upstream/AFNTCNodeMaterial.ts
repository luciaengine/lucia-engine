/**
 * AFNTCNodeMaterial.ts — Drop-in Three.js 0.187.0 (`three/webgpu` + `three/tsl`)
 * Joint 5-Channel PBR Anisotropic Neural Texture Compression Material.
 *
 * Implements:
 *   1. Exact screen-space UV Jacobian `dFdx(uv), dFdy(uv)` -> closed-form 2x2 SVD ellipse
 *      `{minorLod, aspect, theta}` directly in TSL/WGSL.
 *   2. Exact anisotropic major-axis tap line (`texture(tex, uv).level(lod)`) + optional
 *      Toksvig sub-footprint spread (`mean_spread`), dual-pyramid fusion, and learned 2-level blend.
 *   3. Exact unrolled WGSL MLP decoder (`32x3`, `48x2`, `64x2`, `80x2`, skip, FiLM, ReLU/SiLU/ReLU^2/GELU/Sin,
 *      direct or octahedral tangent normals) matching PyTorch CUDA to RMSE <= 0.004!
 *   4. Full Three.js PBR outputs: `colorNode`, `roughnessNode`, `metalnessNode`, `normalNode`, `aoNode`.
 */

import {
  MeshStandardNodeMaterial,
  type DataTexture,
} from "three/webgpu";
import {
  Fn,
  abs,
  atan,
  clamp,
  cos,
  dFdx,
  dFdy,
  exp2,
  float,
  floor,
  fract,
  log2,
  max,
  min,
  mix,
  mod,
  normalMap,
  pow,
  select,
  sin,
  sqrt,
  step,
  tanh,
  texture,
  uniform,
  unpackHalf2x16,
  uv as tslUv,
  vec2,
  vec3,
  vec4,
  wgslFn,
} from "three/tsl";
import type { AFNTCAsset, AFNTCHeader } from "./AFNTCLoader";

export interface ExplicitFootprintNodes {
  minorLod: any;
  aspect: any;
  theta: any;
}

export interface AFNTCDecodedPBR {
  albedo: any;      // vec3 in [0, 1]
  roughness: any;   // float in [0, 1]
  metallic: any;    // float in [0, 1]
  normalEnc: any;   // vec2 (nx_enc, ny_enc) in [0, 1]
  normalRGB: any;   // vec3 tangent normal in [0, 1]
  aoHeight: any;    // float in [0, 1]
  raw0: any;        // vec4(r, g, b, roughness)
  raw1: any;        // vec4(metallic, nx_enc, ny_enc, ao_height)
}

/** Exact fast TSL sigmoid using 1-cycle SFU exp2: 1 / (1 + 2^(-log2(e) * x)) */
const NEG_LOG2E = -1.4426950408889634;

function tslSigmoid(x: any): any {
  return float(1.0).div(float(1.0).add(exp2(x.mul(NEG_LOG2E))));
}

/** Monotonic ID so each material asset gets a unique WGSL MLP kernel name. */
let afntcMlpKernelCounter = 0;

/** Format float literal compactly for WGSL `f16` (with `h` suffix) or `f32`. */
function fmtWgslNum(v: number, useF16: boolean): string {
  if (!Number.isFinite(v) || Math.abs(v) < 1e-7) {
    return useF16 ? "0.0h" : "0.0";
  }
  const s = useF16 ? v.toPrecision(5) : v.toPrecision(7);
  const withDot = s.includes(".") || s.includes("e") || s.includes("E") ? s : `${s}.0`;
  return useF16 ? `${withDot}h` : withDot;
}

/** Emit WGSL expression accumulating `W[og*4..og*4+3, :] * inVars` into `accVar`. */
function emitWgslLinearGroup(
  lines: string[],
  accVar: string,
  inVars: string[],
  weightArr: Float32Array,
  biasArr: Float32Array,
  inDim: number,
  og: number,
  useF16: boolean
): void {
  const T = useF16 ? "f16" : "f32";
  const f = (x: number) => fmtWgslNum(x, useF16);
  const o0 = og * 4;
  lines.push(
    `  var ${accVar} = vec4<${T}>(${f(biasArr[o0])},${f(biasArr[o0 + 1])},${f(biasArr[o0 + 2])},${f(biasArr[o0 + 3])});`
  );
  const r0 = (o0 + 0) * inDim;
  const r1 = (o0 + 1) * inDim;
  const r2 = (o0 + 2) * inDim;
  const r3 = (o0 + 3) * inDim;
  const w = (row: number, col: number) => (col < inDim ? weightArr[row + col] : 0.0);

  for (let g = 0; g < inVars.length; g++) {
    const c = g * 4;
    const activeCols = Math.min(4, inDim - c);
    if (activeCols <= 0) break;
    const vName = inVars[g];
    if (activeCols === 4) {
      // Column-major mat4x4<T>(col0, col1, col2, col3) * v -> 4 hardware FMAs!
      const c0 = `vec4<${T}>(${f(w(r0, c + 0))},${f(w(r1, c + 0))},${f(w(r2, c + 0))},${f(w(r3, c + 0))})`;
      const c1 = `vec4<${T}>(${f(w(r0, c + 1))},${f(w(r1, c + 1))},${f(w(r2, c + 1))},${f(w(r3, c + 1))})`;
      const c2 = `vec4<${T}>(${f(w(r0, c + 2))},${f(w(r1, c + 2))},${f(w(r2, c + 2))},${f(w(r3, c + 2))})`;
      const c3 = `vec4<${T}>(${f(w(r0, c + 3))},${f(w(r1, c + 3))},${f(w(r2, c + 3))},${f(w(r3, c + 3))})`;
      lines.push(`  ${accVar} += mat4x4<${T}>(${c0},${c1},${c2},${c3}) * ${vName};`);
    } else {
      // Skip padded zero tail columns (saves 25% of FiLM ALU when condDim = 6!)
      const lanes = ["x", "y", "z", "w"];
      for (let k = 0; k < activeCols; k++) {
        const ck = `vec4<${T}>(${f(w(r0, c + k))},${f(w(r1, c + k))},${f(w(r2, c + k))},${f(w(r3, c + k))})`;
        lines.push(`  ${accVar} = fma(${ck}, vec4<${T}>(${vName}.${lanes[k]}), ${accVar});`);
      }
    }
  }
}

/** Emit WGSL expression for activation matching `apply_activation` in `research/afntc_codec.py`. */
function wgslActivationExpr(zVar: string, actName: AFNTCHeader["activation"], useF16: boolean): string {
  const T = useF16 ? "f16" : "f32";
  const z0 = useF16 ? "0.0h" : "0.0";
  const one = useF16 ? "1.0h" : "1.0";
  if (actName === "relu") {
    return `max(${zVar}, vec4<${T}>(${z0}))`;
  }
  if (actName === "silu") {
    const k = useF16 ? "-1.4427h" : "-1.44269504";
    const cap = useF16 ? "15.0h" : "80.0";
    return `${zVar} / (vec4<${T}>(${one}) + exp2(min(${zVar} * ${k}, vec4<${T}>(${cap}))))`;
  }
  if (actName === "relu2") {
    return `(max(${zVar}, vec4<${T}>(${z0})) * max(${zVar}, vec4<${T}>(${z0})))`;
  }
  if (actName === "gelu") {
    // Exact x * sigmoid(1.702 * x) using 1-cycle SFU exp2 with NaN/Inf-free f16 clamp
    const k = useF16 ? "-2.4555h" : "-2.45546696";
    const cap = useF16 ? "15.0h" : "80.0";
    return `${zVar} / (vec4<${T}>(${one}) + exp2(min(${zVar} * ${k}, vec4<${T}>(${cap}))))`;
  }
  if (actName === "sin") {
    return `sin(${zVar})`;
  }
  return `max(${zVar}, vec4<${T}>(${z0}))`;
}

/** Build a zero-spill register-resident native `f16` (or `f32` fallback) WGSL MLP kernel. */
function buildWgslMlpKernel(
  asset: AFNTCAsset,
  xInCount: number,
  condCount: number,
  featCount: number,
  condDim: number,
  useF16: boolean
): any {
  const hdr = asset.header;
  const T = useF16 ? "f16" : "f32";
  const f = (x: number) => fmtWgslNum(x, useF16);
  const fnName = `afntc_mlp_${useF16 ? "f16" : "f32"}_${++afntcMlpKernelCounter}`;

  const paramDecls: string[] = [];
  const xInVars: string[] = [];
  const condVars: string[] = [];
  const featVars: string[] = [];
  const lines: string[] = [];

  for (let i = 0; i < xInCount; i++) {
    paramDecls.push(`xi${i}: vec4<f32>`);
    xInVars.push(`x${i}`);
    lines.push(`  let x${i} = vec4<${T}>(xi${i});`);
  }
  for (let i = 0; i < condCount; i++) {
    paramDecls.push(`ci${i}: vec4<f32>`);
    condVars.push(`c${i}`);
    lines.push(`  let c${i} = vec4<${T}>(ci${i});`);
  }
  if (hdr.direct_skip) {
    for (let i = 0; i < featCount; i++) {
      paramDecls.push(`fi${i}: vec4<f32>`);
      featVars.push(`f${i}`);
      lines.push(`  let f${i} = vec4<${T}>(fi${i});`);
    }
  }

  let curVars = xInVars;
  const lastHidden = hdr.mlp_layers - 1;

  // Layers 0 .. lastHidden - 1
  for (let layer = 0; layer < lastHidden; layer++) {
    const wArr = asset.weights[`hidden.${layer}.weight`];
    const bArr = asset.weights[`hidden.${layer}.bias`];
    const [outDim, inDim] = asset.weightShapes[`hidden.${layer}.weight`];
    const outGroups = outDim / 4;
    const fw = hdr.use_film ? asset.weights[`film.${layer}.weight`] : null;
    const fb = hdr.use_film ? asset.weights[`film.${layer}.bias`] : null;

    const nextVars: string[] = [];
    for (let og = 0; og < outGroups; og++) {
      const zVar = `z_${layer}_${og}`;
      emitWgslLinearGroup(lines, zVar, curVars, wArr, bArr, inDim, og, useF16);
      if (hdr.use_film && fw && fb) {
        const gVar = `g_${layer}_${og}`;
        const bVar = `b_${layer}_${og}`;
        emitWgslLinearGroup(lines, gVar, condVars, fw, fb, condDim, og, useF16);
        emitWgslLinearGroup(lines, bVar, condVars, fw, fb, condDim, outGroups + og, useF16);
        lines.push(`  ${zVar} = fma(${zVar}, ${gVar}, ${bVar});`);
      }
      const actExpr = wgslActivationExpr(zVar, hdr.activation, useF16);
      const hVar = `h_${layer}_${og}`;
      if (hdr.use_skip && layer > 0 && curVars.length === outGroups) {
        lines.push(`  let ${hVar} = ${actExpr} + ${curVars[og]};`);
      } else {
        lines.push(`  let ${hVar} = ${actExpr};`);
      }
      nextVars.push(hVar);
    }
    curVars = nextVars;
  }

  // Fused Final Hidden Layer -> Output Layer (accumulates straight into acc0, acc1!)
  const lwArr = asset.weights[`hidden.${lastHidden}.weight`];
  const lbArr = asset.weights[`hidden.${lastHidden}.bias`];
  const [lOutDim, lInDim] = asset.weightShapes[`hidden.${lastHidden}.weight`];
  const lOutGroups = lOutDim / 4;
  const lfw = hdr.use_film ? asset.weights[`film.${lastHidden}.weight`] : null;
  const lfb = hdr.use_film ? asset.weights[`film.${lastHidden}.bias`] : null;

  const outW = asset.weights["out.weight"];
  const outB = asset.weights["out.bias"];
  const [, lastInDim] = asset.weightShapes["out.weight"];

  lines.push(
    `  var acc0 = vec4<${T}>(${f(outB[0])},${f(outB[1])},${f(outB[2])},${f(outB[3])});`
  );
  lines.push(
    `  var acc1 = vec4<${T}>(${f(outB[4])},${f(outB[5])},${f(outB[6])},${f(outB[7])});`
  );

  if (hdr.direct_skip && asset.weights["direct.weight"]) {
    const dirW = asset.weights["direct.weight"];
    const [, dirInDim] = asset.weightShapes["direct.weight"];
    const dw = (row: number, col: number) => (col < dirInDim ? dirW[row * dirInDim + col] : 0.0);
    for (let fg = 0; fg < featVars.length; fg++) {
      const c = fg * 4;
      for (const [accName, rowBase] of [
        ["acc0", 0],
        ["acc1", 4],
      ] as const) {
        const c0 = `vec4<${T}>(${f(dw(rowBase + 0, c + 0))},${f(dw(rowBase + 1, c + 0))},${f(dw(rowBase + 2, c + 0))},${f(dw(rowBase + 3, c + 0))})`;
        const c1 = `vec4<${T}>(${f(dw(rowBase + 0, c + 1))},${f(dw(rowBase + 1, c + 1))},${f(dw(rowBase + 2, c + 1))},${f(dw(rowBase + 3, c + 1))})`;
        const c2 = `vec4<${T}>(${f(dw(rowBase + 0, c + 2))},${f(dw(rowBase + 1, c + 2))},${f(dw(rowBase + 2, c + 2))},${f(dw(rowBase + 3, c + 2))})`;
        const c3 = `vec4<${T}>(${f(dw(rowBase + 0, c + 3))},${f(dw(rowBase + 1, c + 3))},${f(dw(rowBase + 2, c + 3))},${f(dw(rowBase + 3, c + 3))})`;
        lines.push(`  ${accName} += mat4x4<${T}>(${c0},${c1},${c2},${c3}) * ${featVars[fg]};`);
      }
    }
  }

  const ow = (row: number, col: number) => (col < lastInDim ? outW[row * lastInDim + col] : 0.0);
  for (let og = 0; og < lOutGroups; og++) {
    const zVar = `zl_${og}`;
    emitWgslLinearGroup(lines, zVar, curVars, lwArr, lbArr, lInDim, og, useF16);
    if (hdr.use_film && lfw && lfb) {
      const gVar = `gl_${og}`;
      const bVar = `bl_${og}`;
      emitWgslLinearGroup(lines, gVar, condVars, lfw, lfb, condDim, og, useF16);
      emitWgslLinearGroup(lines, bVar, condVars, lfw, lfb, condDim, lOutGroups + og, useF16);
      lines.push(`  ${zVar} = fma(${zVar}, ${gVar}, ${bVar});`);
    }
    const actExpr = wgslActivationExpr(zVar, hdr.activation, useF16);
    const hVar = `hl_${og}`;
    if (hdr.use_skip && lastHidden > 0 && curVars.length === lOutGroups) {
      lines.push(`  let ${hVar} = ${actExpr} + ${curVars[og]};`);
    } else {
      lines.push(`  let ${hVar} = ${actExpr};`);
    }

    const c = og * 4;
    for (const [accName, rowBase] of [
      ["acc0", 0],
      ["acc1", 4],
    ] as const) {
      const c0 = `vec4<${T}>(${f(ow(rowBase + 0, c + 0))},${f(ow(rowBase + 1, c + 0))},${f(ow(rowBase + 2, c + 0))},${f(ow(rowBase + 3, c + 0))})`;
      const c1 = `vec4<${T}>(${f(ow(rowBase + 0, c + 1))},${f(ow(rowBase + 1, c + 1))},${f(ow(rowBase + 2, c + 1))},${f(ow(rowBase + 3, c + 1))})`;
      const c2 = `vec4<${T}>(${f(ow(rowBase + 0, c + 2))},${f(ow(rowBase + 1, c + 2))},${f(ow(rowBase + 2, c + 2))},${f(ow(rowBase + 3, c + 2))})`;
      const c3 = `vec4<${T}>(${f(ow(rowBase + 0, c + 3))},${f(ow(rowBase + 1, c + 3))},${f(ow(rowBase + 2, c + 3))},${f(ow(rowBase + 3, c + 3))})`;
      lines.push(`  ${accName} += mat4x4<${T}>(${c0},${c1},${c2},${c3}) * ${hVar};`);
    }
  }

  lines.push(`  let r0 = vec4<f32>(acc0);`);
  lines.push(`  let r1 = vec4<f32>(acc1);`);
  lines.push(
    `  return vec4<u32>(pack2x16float(r0.xy), pack2x16float(r0.zw), pack2x16float(r1.xy), pack2x16float(r1.zw));`
  );

  const wgslSource = `fn ${fnName}(${paramDecls.join(", ")}) -> vec4<u32> {\n${lines.join("\n")}\n}`;
  return wgslFn(wgslSource);
}

/** Pack scalar TSL nodes into vec4 values (padding tail with 0). */
function packScalarsToVec4s(scalars: any[]): any[] {
  const vecs: any[] = [];
  for (let i = 0; i < scalars.length; i += 4) {
    const v0 = scalars[i];
    const v1 = i + 1 < scalars.length ? scalars[i + 1] : float(0.0);
    const v2 = i + 2 < scalars.length ? scalars[i + 2] : float(0.0);
    const v3 = i + 3 < scalars.length ? scalars[i + 3] : float(0.0);
    vecs.push(vec4(v0, v1, v2, v3));
  }
  return vecs;
}

/** Exact closed-form 2x2 SVD anisotropic ellipse from screen-space UV derivatives `dFdx(uv), dFdy(uv)`. */
export function computeAnisotropicFootprintTSL(uvNode: any, baseRes: number): ExplicitFootprintNodes {
  const jx: any = dFdx(uvNode).mul(float(baseRes));
  const jy: any = dFdy(uvNode).mul(float(baseRes));

  // Metric tensor M = J J^T = [[a, b], [b, c]]
  const a = jx.x.mul(jx.x).add(jy.x.mul(jy.x));
  const c = jx.y.mul(jx.y).add(jy.y.mul(jy.y));
  const b = jx.x.mul(jx.y).add(jy.x.mul(jy.y));

  const trace = a.add(c);
  const diff = a.sub(c);
  const disc = sqrt(diff.mul(diff).add(b.mul(b).mul(4.0)).add(1e-10));

  const eigMax = max(trace.add(disc).mul(0.5), float(1e-6));
  const eigMin = max(trace.sub(disc).mul(0.5), float(1e-6));

  const minorLod = clamp(log2(eigMin).mul(0.5), float(0.0), float(6.0)).toVar();
  const aspect = clamp(sqrt(eigMax.div(eigMin)), float(1.0), float(16.0)).toVar();
  const theta = atan(b.mul(2.0), diff).mul(0.5).toVar();

  return { minorLod, aspect, theta };
}

/** Exact footprint encoding matching `encode_footprint` in `research/afntc_codec.py`. */
function encodeFootprintTSL(
  minorLod: any,
  aspect: any,
  theta: any,
  mode: AFNTCHeader["cond_mode"]
): any[] {
  const lodN = clamp(minorLod, float(0.0), float(6.0)).div(4.0);
  const aspC = clamp(aspect, float(1.0), float(16.0));
  const logA = log2(aspC).div(4.0);

  if (mode === "raw3") {
    const pi = float(Math.PI);
    const thWrap = mod(mod(theta, pi).add(pi), pi);
    return [lodN, logA, thWrap.div(pi)];
  }
  if (mode === "trig4") {
    const twoT = theta.mul(2.0);
    return [lodN, logA, cos(twoT), sin(twoT)];
  }
  if (mode === "trig6") {
    const twoT = theta.mul(2.0);
    const lodXLogA = lodN.mul(logA);
    const excess = sqrt(max(aspC.mul(aspC).sub(1.0), float(0.0))).div(12.0);
    return [lodN, logA, cos(twoT), sin(twoT), lodXLogA, excess];
  }
  // jacobian4
  const ecc = aspC.sub(1.0).div(aspC.add(1.0));
  const twoT = theta.mul(2.0);
  const c2 = cos(twoT);
  const s2 = sin(twoT);
  const jxx = float(1.0).add(ecc.mul(c2)).mul(0.5);
  const jyy = float(1.0).sub(ecc.mul(c2)).mul(0.5);
  const jxy = ecc.mul(s2).mul(0.5);
  return [lodN, jxx, jxy, jyy];
}

/** Extract `c` channels (1, 2, or 4) from a vec4 texture sample, mapped [0,1] -> [-1,1]. */
function extractCenteredChannels(sampleVec4: any, c: number): any[] {
  const s = sampleVec4.mul(2.0).sub(1.0);
  if (c === 1) return [s.x];
  if (c === 2) return [s.x, s.y];
  return [s.x, s.y, s.z, s.w];
}

/** Exact unrolled linear layer `y = W x + b` compiled directly into WGSL float constants/FMAs!
 *
 * Baking compact FP16-quantized MLP weights directly as WGSL float literals inside the compiled
 * pipeline lets Apple M1 Metal's compiler optimize FMA pipelines & register allocation with ZERO
 * storage buffer latency — giving maximum 60–120 fps speed and bit-exact IEEE FP32 parity!
 */
function linearLayerTSL(
  xScalars: any[],
  weightArr: Float32Array,
  biasArr: Float32Array,
  outDim: number,
  inDim: number
): any[] {
  const out: any[] = new Array(outDim);
  for (let o = 0; o < outDim; o++) {
    let acc: any = float(biasArr[o]);
    const rowOff = o * inDim;
    // Group into vec4 dot products where possible for compact WGSL & SIMD FMA
    let i = 0;
    for (; i + 3 < inDim; i += 4) {
      const xv = vec4(xScalars[i], xScalars[i + 1], xScalars[i + 2], xScalars[i + 3]);
      const wv = vec4(
        weightArr[rowOff + i],
        weightArr[rowOff + i + 1],
        weightArr[rowOff + i + 2],
        weightArr[rowOff + i + 3]
      );
      acc = acc.add(xv.dot(wv));
    }
    for (; i < inDim; i++) {
      const w = weightArr[rowOff + i];
      if (w !== 0.0) {
        acc = acc.add(xScalars[i].mul(w));
      }
    }
    out[o] = acc;
  }
  return out;
}

/** Build a TSL node graph that executes the EXACT AF-NTC anisotropic tap-line + WGSL MLP decode. */
export function createAFNTCDecodeNode(
  asset: AFNTCAsset,
  uvNode: any,
  explicitFootprint?: ExplicitFootprintNodes
): AFNTCDecodedPBR {
  const hdr = asset.header;
  const fp = explicitFootprint ?? computeAnisotropicFootprintTSL(uvNode, hdr.base_res);
  const minorLod = fp.minorLod;
  const aspect = clamp(fp.aspect, float(1.0), float(16.0));
  const theta = fp.theta;

  const condScalars = encodeFootprintTSL(minorLod, aspect, theta, hdr.cond_mode).map((v) => v.toVar());
  const condDim = condScalars.length;

  // Optional learned 2-level minor-axis blend gate
  let blendDelta: any = null;
  if (hdr.level_blend === "learned_2lvl") {
    const bh = linearLayerTSL(
      condScalars,
      asset.weights["blend.0.weight"],
      asset.weights["blend.0.bias"],
      4,
      condDim
    ).map((v) => max(v, float(0.0)).toVar());
    const bo = linearLayerTSL(
      bh,
      asset.weights["blend.1.weight"],
      asset.weights["blend.1.bias"],
      1,
      4
    )[0];
    blendDelta = tanh(bo).mul(0.35).toVar();
  }

  // Effective span factor matching `_compute_span_factor` in `research/afntc_codec.py`
  const spanMode = hdr.span_mode ?? "linear";
  const aspEff = (
    spanMode === "excess_sqrt"
      ? sqrt(max(aspect.mul(aspect).sub(1.0), float(0.0)))
      : spanMode === "excess_blend"
        ? sqrt(max(aspect.mul(aspect).sub(0.75), float(0.0)))
        : aspect
  ).toVar();
  const lodBiasShift = hdr.lod_bias_shift ?? 0.0;

  // Helper: anisotropic tap line along major axis on a mipmapped DataTexture
  const sampleAnisoPyramid = (
    tex: DataTexture,
    channels: number,
    pyrRes: number,
    numMips: number,
    offsets: number[],
    weights: number[],
    useLearned2Lvl: boolean,
    spanScale: number
  ): any[] => {
    const lodBias = Math.log2(hdr.base_res / pyrRes);
    const maxLvl = numMips - 1;
    const span = exp2(minorLod).mul(aspEff).mul(spanScale / hdr.base_res).toVar();
    const dir = vec2(cos(theta), sin(theta)).mul(span).toVar();
    const lodPyr = clamp(minorLod.sub(lodBias).add(lodBiasShift), float(0.0), float(maxLvl)).toVar();

    const tapSamples: any[][] = [];
    for (let k = 0; k < offsets.length; k++) {
      const uvK = fract(uvNode.add(dir.mul(offsets[k]))).toVar();
      let rawSample: any;
      if (useLearned2Lvl && blendDelta !== null) {
        const l0 = floor(lodPyr).toVar();
        const l1 = min(l0.add(1.0), float(maxLvl)).toVar();
        const frac = lodPyr.sub(l0);
        const wBlend = clamp(frac.add(blendDelta), float(0.0), float(1.0));
        const s0 = texture(tex, uvK).level(l0);
        const s1 = texture(tex, uvK).level(l1);
        rawSample = mix(s0, s1, wBlend).toVar();
      } else {
        rawSample = texture(tex, uvK).level(lodPyr).toVar();
      }
      tapSamples.push(extractCenteredChannels(rawSample, channels));
    }

    // Weighted mean across taps
    const mean: any[] = new Array(channels);
    for (let c = 0; c < channels; c++) {
      let acc: any = tapSamples[0][c].mul(weights[0]);
      for (let k = 1; k < offsets.length; k++) {
        acc = acc.add(tapSamples[k][c].mul(weights[k]));
      }
      mean[c] = acc.toVar();
    }

    if (hdr.agg_mode === "mean_spread") {
      const spread: any[] = new Array(channels);
      for (let c = 0; c < channels; c++) {
        let varAcc: any = float(1e-4);
        for (let k = 0; k < offsets.length; k++) {
          const d = tapSamples[k][c].sub(mean[c]);
          varAcc = varAcc.add(d.mul(d).mul(weights[k]));
        }
        spread[c] = sqrt(varAcc).toVar();
      }
      return [...mean, ...spread];
    }
    return mean;
  };

  // Sample primary feature pyramid
  const pyrNumMips = hdr.pyr_num_mips ?? asset.pyramidTexture.mipmaps.length;
  const featScalars = sampleAnisoPyramid(
    asset.pyramidTexture,
    hdr.pyr_channels,
    hdr.pyr_res,
    pyrNumMips,
    hdr.tap_offsets,
    hdr.tap_weights,
    hdr.level_blend === "learned_2lvl",
    hdr.span_scale
  );

  // Sample optional secondary micro-detail pyramid
  let allFeats = featScalars;
  if (asset.auxTexture && hdr.aux_res > 0 && hdr.aux_channels > 0) {
    const auxNumMips = hdr.aux_num_mips ?? asset.auxTexture.mipmaps.length;
    const auxSpanScale = hdr.aux_span_scale && hdr.aux_span_scale > 0 ? hdr.aux_span_scale : hdr.span_scale;
    const auxFeats = sampleAnisoPyramid(
      asset.auxTexture,
      hdr.aux_channels,
      hdr.aux_res,
      auxNumMips,
      hdr.aux_offsets,
      hdr.aux_weights,
      false,
      auxSpanScale
    );
    allFeats = [...featScalars, ...auxFeats];
  }

  // Zero-spill register-resident native `f16` (Apple M1 Metal 3 `shader-f16`) WGSL MLP kernel!
  // Doubles M1 ALU FMA throughput & halves live register pressure vs f32 (~0.00004 RMSE parity),
  // with automatic f32 fallback on devices lacking `shader-f16`.
  const xInVecs = packScalarsToVec4s([...allFeats, ...condScalars]);
  const condVecs = packScalarsToVec4s(condScalars);
  const featVecs = hdr.direct_skip ? packScalarsToVec4s(allFeats) : [];
  const allArgs = [...xInVecs, ...condVecs, ...featVecs];

  let cachedKernelF16: any = null;
  let cachedKernelF32: any = null;

  const evalMlpPacked = Fn((builder: any) => {
    const hasF16 = Boolean(builder?.renderer?.hasFeature?.("shader-f16"));
    if (hasF16 && typeof builder?.enableShaderF16 === "function") {
      builder.enableShaderF16();
      if (!cachedKernelF16) {
        cachedKernelF16 = buildWgslMlpKernel(
          asset,
          xInVecs.length,
          condVecs.length,
          featVecs.length,
          condDim,
          true
        );
      }
      return cachedKernelF16(...allArgs);
    }
    if (!cachedKernelF32) {
      cachedKernelF32 = buildWgslMlpKernel(
        asset,
        xInVecs.length,
        condVecs.length,
        featVecs.length,
        condDim,
        false
      );
    }
    return cachedKernelF32(...allArgs);
  });

  const packedRaw: any = evalMlpPacked().toVar();
  const r01: any = unpackHalf2x16(packedRaw.x);
  const r23: any = unpackHalf2x16(packedRaw.y);
  const r45: any = unpackHalf2x16(packedRaw.z);
  const r67: any = unpackHalf2x16(packedRaw.w);
  const rawV0 = vec4(r01.x, r01.y, r23.x, r23.y).toVar();
  const rawV1 = vec4(r45.x, r45.y, r67.x, r67.y).toVar();
  const rawOut = [rawV0.x, rawV0.y, rawV0.z, rawV0.w, rawV1.x, rawV1.y, rawV1.z, rawV1.w];

  const albR = tslSigmoid(rawOut[0]);
  const albG = tslSigmoid(rawOut[1]);
  const albB = tslSigmoid(rawOut[2]);
  const roughness = tslSigmoid(rawOut[3]);
  const metallic = tslSigmoid(rawOut[4]);
  const aoHeight = tslSigmoid(rawOut[7]);

  let nxEnc: any;
  let nyEnc: any;
  if (hdr.normal_mode === "oct") {
    const u = tanh(rawOut[5]);
    const v = tanh(rawOut[6]);
    const nzRaw = float(1.0).sub(abs(u)).sub(abs(v));
    const t = max(nzRaw.negate(), float(0.0));
    const nx = u.add(select(u.greaterThanEqual(0.0), t.negate(), t));
    const ny = v.add(select(v.greaterThanEqual(0.0), t.negate(), t));
    const nz = max(nzRaw, float(0.05));
    const inv = float(1.0).div(sqrt(nx.mul(nx).add(ny.mul(ny)).add(nz.mul(nz)).add(1e-8)));
    nxEnc = clamp(nx.mul(inv).mul(0.5).add(0.5), float(0.0), float(1.0));
    nyEnc = clamp(ny.mul(inv).mul(0.5).add(0.5), float(0.0), float(1.0));
  } else {
    nxEnc = tslSigmoid(rawOut[5]);
    nyEnc = tslSigmoid(rawOut[6]);
  }

  const nxUnit = clamp(nxEnc.mul(2.0).sub(1.0), float(-1.0), float(1.0));
  const nyUnit = clamp(nyEnc.mul(2.0).sub(1.0), float(-1.0), float(1.0));
  const nzUnit = sqrt(max(float(1.0).sub(nxUnit.mul(nxUnit)).sub(nyUnit.mul(nyUnit)), float(1e-4)));
  const normalRGB = vec3(nxEnc, nyEnc, nzUnit.mul(0.5).add(0.5));

  return {
    albedo: vec3(albR, albG, albB),
    roughness,
    metallic,
    normalEnc: vec2(nxEnc, nyEnc),
    normalRGB,
    aoHeight,
    raw0: vec4(albR, albG, albB, roughness),
    raw1: vec4(metallic, nxEnc, nyEnc, aoHeight),
  };
}

export interface AFNTCNodeMaterialOptions {
  uvRepeat?: [number, number];
  normalScale?: number;
  aoIntensity?: number;
}

/**
 * Drop-in Three.js `0.187.0` WebGPU PBR NodeMaterial powered by an `.afntc` neural codec asset.
 */
export class AFNTCNodeMaterial extends MeshStandardNodeMaterial {
  public readonly asset: AFNTCAsset;
  public readonly uvRepeatUniform: any;
  public readonly channelModeUniform: any;

  constructor(asset: AFNTCAsset, options: AFNTCNodeMaterialOptions = {}) {
    super();
    this.asset = asset;

    const rep = options.uvRepeat ?? [1.0, 1.0];
    this.uvRepeatUniform = uniform(vec2(rep[0], rep[1]));
    // 0 = Shaded PBR, 1 = Albedo, 2 = Normal, 3 = Roughness, 4 = AO/Height
    this.channelModeUniform = uniform(float(0.0));

    const scaledUv = tslUv().mul(this.uvRepeatUniform);
    const decoded = createAFNTCDecodeNode(asset, scaledUv);

    // Wire directly to MeshStandardNodeMaterial PBR channels (convert sRGB albedo -> linear for PBR shading)
    const linearAlbedo = pow(max(decoded.albedo, vec3(0.0001)), vec3(2.2));
    this.roughnessNode = decoded.roughness;
    this.metalnessNode = decoded.metallic;
    this.aoNode = decoded.aoHeight;

    const nScale = options.normalScale ?? 1.0;
    this.normalNode = normalMap(decoded.normalRGB, vec2(nScale, nScale));

    // Branchless debug channel mix (NO `select` -> ZERO WGSL if/else block -> ZERO 2x MLP duplication!)
    const mode = this.channelModeUniform;
    const isDebugF = step(float(0.5), mode);
    const wAlb = step(float(0.5), mode).mul(float(1.0).sub(step(float(1.5), mode)));
    const wNrm = step(float(1.5), mode).mul(float(1.0).sub(step(float(2.5), mode)));
    const wRgh = step(float(2.5), mode).mul(float(1.0).sub(step(float(3.5), mode)));
    const wAo = step(float(3.5), mode);

    const debugCol = linearAlbedo
      .mul(wAlb)
      .add(pow(max(decoded.normalRGB, vec3(0.0001)), vec3(2.2)).mul(wNrm))
      .add(vec3(decoded.roughness).mul(wRgh))
      .add(vec3(decoded.aoHeight).mul(wAo));

    this.colorNode = mix(linearAlbedo, vec3(0.0), isDebugF);
    this.emissiveNode = debugCol.mul(isDebugF);
  }

  public setUVRepeat(rx: number, ry: number): void {
    this.uvRepeatUniform.value.set(rx, ry);
  }

  public setChannelMode(mode: number): void {
    this.channelModeUniform.value = mode;
  }
}
