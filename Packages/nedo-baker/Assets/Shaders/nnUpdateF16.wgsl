// NeDO Web Sim 0.7.0 / Apache-2.0. See NOTICE.
// FP16 update. Normalization, residuals, nonlinearities, pooling and direction output use FP32.
// The shared 96x96 matrix multiply is defined in nnGemmF16.wgsl.

enable f16;

struct NnStageParams {
  numVerts: u32,
  numGroups: u32,
  wgStride: u32,
  poolBuckets: u32,
  maxLogScale: f32,
  indexed: u32,
  deterministic: u32,
  reserved: u32,
}

const LN_EPS: f32 = 1e-5;
const INV_SQRT2: f32 = 0.7071067811865475;

const WV_PROJ_W: u32 = 2616u;
const WV_PROJ_B: u32 = 4920u;
const WV_NORM2_W: u32 = 4944u;
const WV_NORM2_B: u32 = 4968u;
const WV_MLP0_W: u32 = 4992u;
const WV_MLP0_B: u32 = 14208u;
const WV_MLP2_W: u32 = 14304u;
const WV_MLP2_B: u32 = 23520u;
const WV_OUTNORM_W: u32 = 23544u;
const WV_OUTNORM_B: u32 = 23568u;
const WV_DIR0_W: u32 = 23592u;
const WV_DIR0_B: u32 = 25896u;
const WV_DIR2_W: u32 = 25920u;
const WV_DIR2_B: u32 = 26016u;

@group(0) @binding(0) var<uniform> params: NnStageParams;
@group(0) @binding(1) var<storage, read> h0AndV: array<vec4<f16>>;
@group(0) @binding(2) var<storage, read> graphRowPtr: array<u32>;
@group(0) @binding(3) var<storage, read> graphColIdx: array<u32>;
@group(0) @binding(4) var<storage, read> candPin: array<vec4<f32>>;
@group(0) @binding(5) var<storage, read> weights: array<vec4<f16>, 28418>; // packWeights: 113672 halves
@group(0) @binding(6) var<storage, read_write> direction: array<vec4<f32>>;
@group(0) @binding(7) var<storage, read_write> poolBuckets: array<atomic<u32>>;

var<workgroup> sRed: array<vec4<f32>, 384>; // FP32 scratch for LN, pool, and single-pass dir2 (6144 B)
var<workgroup> smSkip: u32;

fn silu4(x: vec4<f32>) -> vec4<f32> {
  return x / (vec4<f32>(1.0) + exp(-clamp(x, vec4<f32>(-40.0), vec4<f32>(40.0))));
}

fn erf_approx4(x: vec4<f32>) -> vec4<f32> {
  let signVal = select(vec4<f32>(1.0), vec4<f32>(-1.0), x < vec4<f32>(0.0));
  let ax = abs(x);
  let t = vec4<f32>(1.0) / (vec4<f32>(1.0) + 0.3275911 * ax);
  let poly = ((((1.061405429 * t - 1.453152027) * t + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t;
  return signVal * (vec4<f32>(1.0) - poly * exp(-ax * ax));
}

fn gelu_exact4(x: vec4<f32>) -> vec4<f32> {
  return 0.5 * x * (vec4<f32>(1.0) + erf_approx4(x * INV_SQRT2));
}

fn atomic_add_pool(idx: u32, delta: f32) {
  if (params.deterministic != 0u) {
    // Each tile or indexed vertex has its own output. No reduction races.
    atomicStore(&poolBuckets[idx], bitcast<u32>(delta));
    return;
  }
  if (delta == 0.0) { return; }
  var oldBits = atomicLoad(&poolBuckets[idx]);
  loop {
    let nextBits = bitcast<u32>(bitcast<f32>(oldBits) + delta);
    let res = atomicCompareExchangeWeak(&poolBuckets[idx], oldBits, nextBits);
    if (res.exchanged) { break; }
    oldBits = res.old_value;
  }
}

fn agg_nbr12(vid: u32, col0: u32, vBase: u32) -> array<vec4<f16>, 3> {
  if (vid >= params.numVerts) {
    return array<vec4<f16>, 3>(vec4<f16>(0.0h), vec4<f16>(0.0h), vec4<f16>(0.0h));
  }
  let rStart = graphRowPtr[vid];
  let rEnd = graphRowPtr[vid + 1u];
  let invDeg = 1.0 / f32(max(rEnd - rStart, 1u));
  var s0 = vec4<f32>(0.0);
  var s1 = vec4<f32>(0.0);
  var s2 = vec4<f32>(0.0);
  for (var e = rStart; e < rEnd; e = e + 1u) {
    let off = vBase + graphColIdx[e] * 24u + col0;
    s0 = s0 + vec4<f32>(h0AndV[off]);
    s1 = s1 + vec4<f32>(h0AndV[off + 1u]);
    s2 = s2 + vec4<f32>(h0AndV[off + 2u]);
  }
  return array<vec4<f16>, 3>(vec4<f16>(s0 * invDeg), vec4<f16>(s1 * invDeg), vec4<f16>(s2 * invDeg));
}

fn reduce_mean_8_x2(tx: u32, ty: u32, v: vec2<f32>) -> vec2<f32> {
  let r = ty * 8u;
  sRed[r + tx] = vec4<f32>(v, 0.0, 0.0);
  workgroupBarrier();
  let sum = sRed[r].xy + sRed[r + 1u].xy + sRed[r + 2u].xy + sRed[r + 3u].xy
          + sRed[r + 4u].xy + sRed[r + 5u].xy + sRed[r + 6u].xy + sRed[r + 7u].xy;
  workgroupBarrier();
  return sum * (1.0 / 96.0);
}

@compute @workgroup_size(8, 16)
fn nn_update(
  @builtin(workgroup_id) wgId: vec3<u32>,
  @builtin(local_invocation_id) lid: vec3<u32>,
) {
  let baseVid = (wgId.y * params.wgStride + wgId.x) * 32u;
  if (baseVid >= params.numVerts) { return; }
  let tx = lid.x; // 0..7
  let ty = lid.y; // 0..15
  let tid = ty * 8u + tx;
  // Bodies are 64-vertex aligned (divisible by 32), so bit 15 (isInactive) at baseVid is uniform across this tile
  if (tid == 0u) {
    smSkip = bitcast<u32>(candPin[baseVid].w) & 0x8000u;
  }
  if (workgroupUniformLoad(&smSkip) != 0u) { return; }
  let vid0 = baseVid + ty * 2u;
  let c0 = tx * 3u;
  let vBase = params.numVerts * 24u;

  // 1. Neighbor mean aggregation for 32 vertices
  let nb0 = agg_nbr12(vid0 + 0u, c0, vBase);
  let nb1 = agg_nbr12(vid0 + 1u, c0, vBase);
  let nbr = M2x12H(nb0[0], nb0[1], nb0[2], nb1[0], nb1[1], nb1[2]);

  // 2. r = h0 + projection(mean) (residual addition strictly in FP32)
  let pOut = gemm_96x96(
    tx, ty, WV_PROJ_W, nbr,
    weights[WV_PROJ_B + c0], weights[WV_PROJ_B + c0 + 1u], weights[WV_PROJ_B + c0 + 2u],
  );
  var rA0 = vec4<f32>(pOut.a0); var rB0 = vec4<f32>(pOut.b0); var rC0 = vec4<f32>(pOut.c0);
  var rA1 = vec4<f32>(pOut.a1); var rB1 = vec4<f32>(pOut.b1); var rC1 = vec4<f32>(pOut.c1);
  if (vid0 + 0u < params.numVerts) { let o = (vid0 + 0u) * 24u + c0; rA0 = rA0 + vec4<f32>(h0AndV[o]); rB0 = rB0 + vec4<f32>(h0AndV[o + 1u]); rC0 = rC0 + vec4<f32>(h0AndV[o + 2u]); }
  if (vid0 + 1u < params.numVerts) { let o = (vid0 + 1u) * 24u + c0; rA1 = rA1 + vec4<f32>(h0AndV[o]); rB1 = rB1 + vec4<f32>(h0AndV[o + 1u]); rC1 = rC1 + vec4<f32>(h0AndV[o + 2u]); }

  // 3. norm2(r) strictly in FP32 -> n2 (f16)
  let ones = vec4<f32>(1.0);
  let meanR = reduce_mean_8_x2(tx, ty, vec2<f32>(
    dot(rA0 + rB0 + rC0, ones),
    dot(rA1 + rB1 + rC1, ones),
  ));
  let da0 = rA0 - meanR.x; let db0 = rB0 - meanR.x; let dc0 = rC0 - meanR.x;
  let da1 = rA1 - meanR.y; let db1 = rB1 - meanR.y; let dc1 = rC1 - meanR.y;
  let varR = reduce_mean_8_x2(tx, ty, vec2<f32>(
    dot(da0, da0) + dot(db0, db0) + dot(dc0, dc0),
    dot(da1, da1) + dot(db1, db1) + dot(dc1, dc1),
  ));
  let iR = inverseSqrt(varR + vec2<f32>(LN_EPS));
  let nwA = vec4<f32>(weights[WV_NORM2_W + c0]); let nbA = vec4<f32>(weights[WV_NORM2_B + c0]);
  let nwB = vec4<f32>(weights[WV_NORM2_W + c0 + 1u]); let nbB = vec4<f32>(weights[WV_NORM2_B + c0 + 1u]);
  let nwC = vec4<f32>(weights[WV_NORM2_W + c0 + 2u]); let nbC = vec4<f32>(weights[WV_NORM2_B + c0 + 2u]);
  let n2 = M2x12H(
    vec4<f16>(da0 * iR.x * nwA + nbA), vec4<f16>(db0 * iR.x * nwB + nbB), vec4<f16>(dc0 * iR.x * nwC + nbC),
    vec4<f16>(da1 * iR.y * nwA + nbA), vec4<f16>(db1 * iR.y * nwB + nbB), vec4<f16>(dc1 * iR.y * nwC + nbC),
  );

  // 4. MLP: Linear(96->384, GELU) -> Linear(384->96) + r (FP32 residual accumulation!)
  let bmA = vec4<f32>(weights[WV_MLP2_B + c0]);
  let bmB = vec4<f32>(weights[WV_MLP2_B + c0 + 1u]);
  let bmC = vec4<f32>(weights[WV_MLP2_B + c0 + 2u]);
  rA0 = rA0 + bmA; rB0 = rB0 + bmB; rC0 = rC0 + bmC;
  rA1 = rA1 + bmA; rB1 = rB1 + bmB; rC1 = rC1 + bmC;
  let zeroH = vec4<f16>(0.0h);
  for (var slice = 0u; slice < 4u; slice = slice + 1u) {
    let h = gemm_96x96(
      tx, ty, WV_MLP0_W + slice * 96u * 24u, n2,
      weights[WV_MLP0_B + slice * 24u + c0],
      weights[WV_MLP0_B + slice * 24u + c0 + 1u],
      weights[WV_MLP0_B + slice * 24u + c0 + 2u],
    );
    let hAct = M2x12H(
      vec4<f16>(gelu_exact4(vec4<f32>(h.a0))), vec4<f16>(gelu_exact4(vec4<f32>(h.b0))), vec4<f16>(gelu_exact4(vec4<f32>(h.c0))),
      vec4<f16>(gelu_exact4(vec4<f32>(h.a1))), vec4<f16>(gelu_exact4(vec4<f32>(h.b1))), vec4<f16>(gelu_exact4(vec4<f32>(h.c1))),
    );
    let m = gemm_96x96(tx, ty, WV_MLP2_W + slice * 96u * 24u, hAct, zeroH, zeroH, zeroH);
    rA0 = rA0 + vec4<f32>(m.a0); rB0 = rB0 + vec4<f32>(m.b0); rC0 = rC0 + vec4<f32>(m.c0);
    rA1 = rA1 + vec4<f32>(m.a1); rB1 = rB1 + vec4<f32>(m.b1); rC1 = rC1 + vec4<f32>(m.c1);
  }

  // 5. output_norm(x) strictly in FP32 -> z
  let meanX = reduce_mean_8_x2(tx, ty, vec2<f32>(
    dot(rA0 + rB0 + rC0, ones),
    dot(rA1 + rB1 + rC1, ones),
  ));
  let xa0 = rA0 - meanX.x; let xb0 = rB0 - meanX.x; let xc0 = rC0 - meanX.x;
  let xa1 = rA1 - meanX.y; let xb1 = rB1 - meanX.y; let xc1 = rC1 - meanX.y;
  let varX = reduce_mean_8_x2(tx, ty, vec2<f32>(
    dot(xa0, xa0) + dot(xb0, xb0) + dot(xc0, xc0),
    dot(xa1, xa1) + dot(xb1, xb1) + dot(xc1, xc1),
  ));
  let iX = inverseSqrt(varX + vec2<f32>(LN_EPS));
  let owA = vec4<f32>(weights[WV_OUTNORM_W + c0]); let obA = vec4<f32>(weights[WV_OUTNORM_B + c0]);
  let owB = vec4<f32>(weights[WV_OUTNORM_W + c0 + 1u]); let obB = vec4<f32>(weights[WV_OUTNORM_B + c0 + 1u]);
  let owC = vec4<f32>(weights[WV_OUTNORM_W + c0 + 2u]); let obC = vec4<f32>(weights[WV_OUTNORM_B + c0 + 2u]);
  let zA0 = xa0 * iX.x * owA + obA; let zB0 = xb0 * iX.x * owB + obB; let zC0 = xc0 * iX.x * owC + obC;
  let zA1 = xa1 * iX.y * owA + obA; let zB1 = xb1 * iX.y * owB + obB; let zC1 = xc1 * iX.y * owC + obC;

  // 6. Coalesced striped group pool (64-vert body alignment guarantees single group per 32-vert tile)
  let g0 = (bitcast<u32>(candPin[baseVid].w) >> 1u) & 0x3fffu;
  let bucket = (baseVid >> 5u) % params.poolBuckets;
  // NeDO.cpp supports noncontiguous components within one tile. For this
  // layout scatter to the actual component rather than reducing unrelated panels.
  if (params.indexed != 0u) {
    for(var j=0u;j<2u;j++) {
      let flags=bitcast<u32>(candPin[vid0+j].w);
      if ((flags & 0x8000u)==0u) {
        let groupId=(flags>>1u)&0x3fffu;
        let slot = select(groupId * params.poolBuckets + bucket, vid0 + j, params.deterministic != 0u);
        let dst = slot * 96u + c0 * 4u;
        let A=select(zA0,zA1,j==1u);
        let B=select(zB0,zB1,j==1u);
        let C=select(zC0,zC1,j==1u);
        for(var lane=0u;lane<4u;lane++){
          atomic_add_pool(dst+lane,A[lane]);
          atomic_add_pool(dst+4u+lane,B[lane]);
          atomic_add_pool(dst+8u+lane,C[lane]);
        }
      }
    }
  } else {
    var sumA = vec4<f32>(0.0);
    var sumB = vec4<f32>(0.0);
    var sumC = vec4<f32>(0.0);
    if (vid0 + 0u < params.numVerts && (bitcast<u32>(candPin[vid0 + 0u].w) & 0x8000u) == 0u) {
      sumA = sumA + zA0; sumB = sumB + zB0; sumC = sumC + zC0;
    }
    if (vid0 + 1u < params.numVerts && (bitcast<u32>(candPin[vid0 + 1u].w) & 0x8000u) == 0u) {
      sumA = sumA + zA1; sumB = sumB + zB1; sumC = sumC + zC1;
    }
    sRed[ty * 24u + c0] = sumA;
    sRed[ty * 24u + c0 + 1u] = sumB;
    sRed[ty * 24u + c0 + 2u] = sumC;
    workgroupBarrier();
    if (ty < 8u) {
      sRed[ty * 24u + c0] = sRed[ty * 24u + c0] + sRed[(ty + 8u) * 24u + c0];
      sRed[ty * 24u + c0 + 1u] = sRed[ty * 24u + c0 + 1u] + sRed[(ty + 8u) * 24u + c0 + 1u];
      sRed[ty * 24u + c0 + 2u] = sRed[ty * 24u + c0 + 2u] + sRed[(ty + 8u) * 24u + c0 + 2u];
    }
    workgroupBarrier();
    if (ty < 4u) {
      sRed[ty * 24u + c0] = sRed[ty * 24u + c0] + sRed[(ty + 4u) * 24u + c0];
      sRed[ty * 24u + c0 + 1u] = sRed[ty * 24u + c0 + 1u] + sRed[(ty + 4u) * 24u + c0 + 1u];
      sRed[ty * 24u + c0 + 2u] = sRed[ty * 24u + c0 + 2u] + sRed[(ty + 4u) * 24u + c0 + 2u];
    }
    workgroupBarrier();
    if (ty < 2u) {
      sRed[ty * 24u + c0] = sRed[ty * 24u + c0] + sRed[(ty + 2u) * 24u + c0];
      sRed[ty * 24u + c0 + 1u] = sRed[ty * 24u + c0 + 1u] + sRed[(ty + 2u) * 24u + c0 + 1u];
      sRed[ty * 24u + c0 + 2u] = sRed[ty * 24u + c0 + 2u] + sRed[(ty + 2u) * 24u + c0 + 2u];
    }
    workgroupBarrier();
    if (ty == 0u) {
      let tA = sRed[c0] + sRed[24u + c0];
      let tB = sRed[c0 + 1u] + sRed[24u + c0 + 1u];
      let tC = sRed[c0 + 2u] + sRed[24u + c0 + 2u];
      let slot = select(g0 * params.poolBuckets + bucket, baseVid / 32u, params.deterministic != 0u);
      let bIdx = slot * 96u + c0 * 4u;
      atomic_add_pool(bIdx + 0u, tA.x); atomic_add_pool(bIdx + 1u, tA.y);
      atomic_add_pool(bIdx + 2u, tA.z); atomic_add_pool(bIdx + 3u, tA.w);
      atomic_add_pool(bIdx + 4u, tB.x); atomic_add_pool(bIdx + 5u, tB.y);
      atomic_add_pool(bIdx + 6u, tB.z); atomic_add_pool(bIdx + 7u, tB.w);
      atomic_add_pool(bIdx + 8u, tC.x); atomic_add_pool(bIdx + 9u, tC.y);
      atomic_add_pool(bIdx + 10u, tC.z); atomic_add_pool(bIdx + 11u, tC.w);
    }
  }
  workgroupBarrier();

  // 7. direction_head: Linear(96->96, SiLU) -> Linear(96->3, tanh) (single-pass reduction for all 32 verts!)
  let zMat = M2x12H(
    vec4<f16>(zA0), vec4<f16>(zB0), vec4<f16>(zC0),
    vec4<f16>(zA1), vec4<f16>(zB1), vec4<f16>(zC1),
  );
  let d0Raw = gemm_96x96(
    tx, ty, WV_DIR0_W, zMat,
    weights[WV_DIR0_B + c0], weights[WV_DIR0_B + c0 + 1u], weights[WV_DIR0_B + c0 + 2u],
  );

  let wd0 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 0u]).xyz;
  let wd1 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 1u]).xyz;
  let wd2 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 2u]).xyz;
  let wd3 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 3u]).xyz;
  let wd4 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 4u]).xyz;
  let wd5 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 5u]).xyz;
  let wd6 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 6u]).xyz;
  let wd7 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 7u]).xyz;
  let wd8 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 8u]).xyz;
  let wd9 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 9u]).xyz;
  let wd10 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 10u]).xyz;
  let wd11 = vec4<f32>(weights[WV_DIR2_W + c0 * 4u + 11u]).xyz;
  let pA0 = silu4(vec4<f32>(d0Raw.a0)); let pB0 = silu4(vec4<f32>(d0Raw.b0)); let pC0 = silu4(vec4<f32>(d0Raw.c0));
  let pA1 = silu4(vec4<f32>(d0Raw.a1)); let pB1 = silu4(vec4<f32>(d0Raw.b1)); let pC1 = silu4(vec4<f32>(d0Raw.c1));
  let d3_0 = pA0.x * wd0 + pA0.y * wd1 + pA0.z * wd2 + pA0.w * wd3 + pB0.x * wd4 + pB0.y * wd5 + pB0.z * wd6 + pB0.w * wd7 + pC0.x * wd8 + pC0.y * wd9 + pC0.z * wd10 + pC0.w * wd11;
  let d3_1 = pA1.x * wd0 + pA1.y * wd1 + pA1.z * wd2 + pA1.w * wd3 + pB1.x * wd4 + pB1.y * wd5 + pB1.z * wd6 + pB1.w * wd7 + pC1.x * wd8 + pC1.y * wd9 + pC1.z * wd10 + pC1.w * wd11;
  let bDir2 = vec4<f32>(weights[WV_DIR2_B]).xyz;
  sRed[(ty * 2u + 0u) * 8u + tx] = vec4<f32>(d3_0, 0.0);
  sRed[(ty * 2u + 1u) * 8u + tx] = vec4<f32>(d3_1, 0.0);
  workgroupBarrier();
  if (tid < 32u) {
    let vid = baseVid + tid;
    if (vid < params.numVerts) {
      let rOff = tid * 8u;
      let s3 = bDir2 + sRed[rOff].xyz + sRed[rOff + 1u].xyz + sRed[rOff + 2u].xyz + sRed[rOff + 3u].xyz
             + sRed[rOff + 4u].xyz + sRed[rOff + 5u].xyz + sRed[rOff + 6u].xyz + sRed[rOff + 7u].xyz;
      direction[vid] = vec4<f32>(tanh(clamp(s3, vec3<f32>(-20.0), vec3<f32>(20.0))), 0.0);
    }
  }
}
