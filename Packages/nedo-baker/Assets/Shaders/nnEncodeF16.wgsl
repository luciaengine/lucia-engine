// NeDO Web Sim 0.7.0 / Apache-2.0. See NOTICE.
// FP16 encoder. Input features, SiLU and normalization use FP32.
// The shared 96x96 matrix multiply is defined in nnGemmF16.wgsl.

enable f16;

struct NnStageParams {
  numVerts: u32,
  numGroups: u32,
  wgStride: u32,
  poolBuckets: u32,
}

const F32_TINY: f32 = 1.17549435e-38;
const LN_EPS: f32 = 1e-5;

const WV_ENC0_W: u32 = 0u;
const WV_ENC0_B: u32 = 216u;
const WV_ENC2_W: u32 = 240u;
const WV_ENC2_B: u32 = 2544u;
const WV_NORM1_W: u32 = 2568u;
const WV_NORM1_B: u32 = 2592u;

@group(0) @binding(0) var<uniform> params: NnStageParams;
@group(0) @binding(1) var<storage, read> rawGrad: array<vec4<f32>>;
@group(0) @binding(2) var<storage, read> histGrad: array<vec4<f32>>;
@group(0) @binding(3) var<storage, read> histUpd: array<vec4<f32>>;
@group(0) @binding(4) var<storage, read> candPin: array<vec4<f32>>;
@group(0) @binding(5) var<storage, read> groupState: array<vec4<f32>>;
@group(0) @binding(6) var<storage, read> weights: array<vec4<f16>, 28418>; // packWeights: 113672 halves
@group(0) @binding(7) var<storage, read_write> h0AndV: array<vec4<f16>>;

var<workgroup> sFeat: array<f32, 288>;      // 32 verts x 9 features (1152 B)
var<workgroup> sW: array<vec4<f16>, 225>; // 9 padded rows of 24 vectors
var<workgroup> sRed: array<vec2<f32>, 128>; // 16 ty x 8 tx (1024 B)
var<workgroup> smSkip: u32;

fn soft_clip(x: f32) -> f32 {
  return 10.0 * tanh(clamp(x * 0.1, -20.0, 20.0));
}

fn silu4(x: vec4<f32>) -> vec4<f32> {
  return x / (vec4<f32>(1.0) + exp(-clamp(x, vec4<f32>(-40.0), vec4<f32>(40.0))));
}

fn reduce_mean_8_x2(tx: u32, ty: u32, v: vec2<f32>) -> vec2<f32> {
  let r = ty * 8u;
  sRed[r + tx] = v;
  workgroupBarrier();
  let sum = sRed[r] + sRed[r + 1u] + sRed[r + 2u] + sRed[r + 3u]
          + sRed[r + 4u] + sRed[r + 5u] + sRed[r + 6u] + sRed[r + 7u];
  workgroupBarrier();
  return sum * (1.0 / 96.0);
}

@compute @workgroup_size(8, 16)
fn nn_encode(
  @builtin(workgroup_id) wgId: vec3<u32>,
  @builtin(local_invocation_id) lid: vec3<u32>,
) {
  let baseVid = (wgId.y * params.wgStride + wgId.x) * 32u;
  if (baseVid >= params.numVerts) { return; }
  let tx = lid.x; // 0..7  (3 vec4s = 12 channels)
  let ty = lid.y; // 0..15 (2 verts)
  let tid = ty * 8u + tx;
  // Bodies are 64-vertex aligned (divisible by 32), so bit 15 (isInactive) at baseVid is uniform across this tile
  if (tid == 0u) {
    smSkip = bitcast<u32>(candPin[baseVid].w) & 0x8000u;
  }
  if (workgroupUniformLoad(&smSkip) != 0u) { return; }
  let vBase = ty * 2u;
  let vid0 = baseVid + vBase;
  let c0 = tx * 3u;

  // 1. Load 9D soft-clipped features for 32 vertices
  if (tid < 32u) {
    let vid = baseVid + tid;
    let fOff = tid * 9u;
    var activeVert = false;
    var flags = 0u;
    if (vid < params.numVerts) {
      flags = bitcast<u32>(candPin[vid].w);
      activeVert = (flags & 0x8000u) == 0u;
    }
    if (activeVert) {
      let isPinned = (flags & 1u) != 0u;
      let g = (flags >> 1u) & 0x3fffu;
      let gs = groupState[g];
      let invRms = 1.0 / gs.w;
      let rg = rawGrad[vid].xyz;
      let hg = select(histGrad[vid].xyz, vec3<f32>(0.0), isPinned);
      let hu = select(histUpd[vid].xyz, vec3<f32>(0.0), isPinned);
      let s0 = max(exp(gs.x), F32_TINY);
      let s1 = max(exp(gs.y), F32_TINY);
      let s2 = max(exp(gs.z), F32_TINY);
      sFeat[fOff + 0u] = soft_clip(rg.x * invRms);
      sFeat[fOff + 1u] = soft_clip(rg.y * invRms);
      sFeat[fOff + 2u] = soft_clip(rg.z * invRms);
      sFeat[fOff + 3u] = soft_clip(hg.x * invRms);
      sFeat[fOff + 4u] = soft_clip(hg.y * invRms);
      sFeat[fOff + 5u] = soft_clip(hg.z * invRms);
      sFeat[fOff + 6u] = soft_clip(hu.x / s0);
      sFeat[fOff + 7u] = soft_clip(hu.y / s1);
      sFeat[fOff + 8u] = soft_clip(hu.z / s2);
    } else {
      for (var k = 0u; k < 9u; k = k + 1u) { sFeat[fOff + k] = 0.0; }
    }
  }
  // Cooperatively load W_ENC0_W (9 * 24 = 216 vec4<f16>) into sW
  {
    sW[(tid / 24u) * 25u + (tid % 24u)] = weights[WV_ENC0_W + tid];
    if (tid < 88u) {
      let i1 = tid + 128u;
      sW[(i1 / 24u) * 25u + (i1 % 24u)] = weights[WV_ENC0_W + i1];
    }
  }
  workgroupBarrier();

  // 2. input_encoder.0: Linear(9 -> 96) in FP32 + SiLU -> f16
  let b0A = vec4<f32>(weights[WV_ENC0_B + c0]);
  let b0B = vec4<f32>(weights[WV_ENC0_B + c0 + 1u]);
  let b0C = vec4<f32>(weights[WV_ENC0_B + c0 + 2u]);
  var tA0 = b0A; var tB0 = b0B; var tC0 = b0C;
  var tA1 = b0A; var tB1 = b0B; var tC1 = b0C;
  let f0 = (vBase + 0u) * 9u;
  let f1 = (vBase + 1u) * 9u;
  for (var k = 0u; k < 9u; k = k + 1u) {
    let wA = vec4<f32>(sW[k * 25u + c0]);
    let wB = vec4<f32>(sW[k * 25u + c0 + 1u]);
    let wC = vec4<f32>(sW[k * 25u + c0 + 2u]);
    let x0 = vec4<f32>(sFeat[f0 + k]);
    let x1 = vec4<f32>(sFeat[f1 + k]);
    tA0 = fma(x0, wA, tA0); tB0 = fma(x0, wB, tB0); tC0 = fma(x0, wC, tC0);
    tA1 = fma(x1, wA, tA1); tB1 = fma(x1, wB, tB1); tC1 = fma(x1, wC, tC1);
  }
  let eA0 = vec4<f16>(silu4(tA0)); let eB0 = vec4<f16>(silu4(tB0)); let eC0 = vec4<f16>(silu4(tC0));
  let eA1 = vec4<f16>(silu4(tA1)); let eB1 = vec4<f16>(silu4(tB1)); let eC1 = vec4<f16>(silu4(tC1));
  workgroupBarrier();

  // 3. input_encoder.2: Linear(96 -> 96)
  let encoded = gemm_96x96(
    tx, ty, WV_ENC2_W, M2x12H(eA0, eB0, eC0, eA1, eB1, eC1),
    weights[WV_ENC2_B + c0], weights[WV_ENC2_B + c0 + 1u], weights[WV_ENC2_B + c0 + 2u]
  );

  // 4. blocks.0.norm1: LayerNorm(h0) strictly in FP32 -> store h0 & v as vec4<f16>
  let hA0 = vec4<f32>(encoded.a0); let hB0 = vec4<f32>(encoded.b0); let hC0 = vec4<f32>(encoded.c0);
  let hA1 = vec4<f32>(encoded.a1); let hB1 = vec4<f32>(encoded.b1); let hC1 = vec4<f32>(encoded.c1);

  let ones = vec4<f32>(1.0);
  let mean = reduce_mean_8_x2(tx, ty, vec2<f32>(
    dot(hA0 + hB0 + hC0, ones),
    dot(hA1 + hB1 + hC1, ones),
  ));
  let dA0 = hA0 - mean.x; let dB0 = hB0 - mean.x; let dC0 = hC0 - mean.x;
  let dA1 = hA1 - mean.y; let dB1 = hB1 - mean.y; let dC1 = hC1 - mean.y;
  let variance = reduce_mean_8_x2(tx, ty, vec2<f32>(
    dot(dA0, dA0) + dot(dB0, dB0) + dot(dC0, dC0),
    dot(dA1, dA1) + dot(dB1, dB1) + dot(dC1, dC1),
  ));
  let inv = inverseSqrt(variance + vec2<f32>(LN_EPS));
  let nwA = vec4<f32>(weights[WV_NORM1_W + c0]); let nbA = vec4<f32>(weights[WV_NORM1_B + c0]);
  let nwB = vec4<f32>(weights[WV_NORM1_W + c0 + 1u]); let nbB = vec4<f32>(weights[WV_NORM1_B + c0 + 1u]);
  let nwC = vec4<f32>(weights[WV_NORM1_W + c0 + 2u]); let nbC = vec4<f32>(weights[WV_NORM1_B + c0 + 2u]);

  let vBufBase = params.numVerts * 24u;
  if (vid0 + 0u < params.numVerts) {
    let o = (vid0 + 0u) * 24u + c0;
    h0AndV[o] = encoded.a0; h0AndV[o + 1u] = encoded.b0; h0AndV[o + 2u] = encoded.c0;
    h0AndV[vBufBase + o] = vec4<f16>(dA0 * inv.x * nwA + nbA);
    h0AndV[vBufBase + o + 1u] = vec4<f16>(dB0 * inv.x * nwB + nbB);
    h0AndV[vBufBase + o + 2u] = vec4<f16>(dC0 * inv.x * nwC + nbC);
  }
  if (vid0 + 1u < params.numVerts) {
    let o = (vid0 + 1u) * 24u + c0;
    h0AndV[o] = encoded.a1; h0AndV[o + 1u] = encoded.b1; h0AndV[o + 2u] = encoded.c1;
    h0AndV[vBufBase + o] = vec4<f16>(dA1 * inv.y * nwA + nbA);
    h0AndV[vBufBase + o + 1u] = vec4<f16>(dB1 * inv.y * nwB + nbB);
    h0AndV[vBufBase + o + 2u] = vec4<f16>(dC1 * inv.y * nwC + nbC);
  }
}
