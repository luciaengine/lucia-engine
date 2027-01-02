// NeDO Web Sim 0.7.0 / Apache-2.0. See NOTICE.
// Stage 1. Spread gradient reads and peak detection over the whole GPU.
// Only unsigned counts and nonnegative maxima use global atomics. Each
// group then computes its RMS with the original 256-lane summation tree.
//
// groupStats holds peak bits, a reserved word, free count and vertex count.
// nn_scale_head consumes the vertex count and clears all four words.

struct NnReduceParams {
  numVerts: u32,
  numGroups: u32,
  indexed: u32,
  deterministic: u32,
  maxLogScale: f32, // Cap accepted history before the next network evaluation.
}

const F32_TINY: f32 = 1.17549435e-38;

@group(0) @binding(0) var<uniform> params: NnReduceParams;
@group(0) @binding(1) var<storage, read> gradBuf: array<vec4<f32>>;
@group(0) @binding(2) var<storage, read> candPin: array<vec4<f32>>;
@group(0) @binding(3) var<storage, read_write> rawGrad: array<vec4<f32>>;
@group(0) @binding(4) var<storage, read_write> groupStats: array<atomic<u32>>;
@group(0) @binding(5) var<storage, read_write> groupState: array<vec4<f32>>; // xyz = logScale, w = rms
@group(0) @binding(6) var<storage, read> groupRanges: array<vec4<u32>>;

@group(0) @binding(7) var<storage, read_write> fixedForces: array<vec4<u32>>;
@group(0) @binding(8) var<storage, read_write> diagnostics: array<atomic<u32>>;

// One lane owns each real vertex. Consume and clear even the pinned vertices.
// Subtract unsigned magnitudes before converting to float to retain cancellation.
fn combined_gradient(i: u32) -> vec3<f32> {
  let base = gradBuf[i].xyz;
  if (params.deterministic == 0u) { return base; }
  let pos = fixedForces[2u * i];
  if (pos.w == 0u) { return base; }
  let neg = fixedForces[2u * i + 1u].xyz;
  fixedForces[2u * i] = vec4<u32>(0u);
  fixedForces[2u * i + 1u] = vec4<u32>(0u);
  if ((pos.w & 8u) != 0u) { atomicMax(&diagnostics[2], 2u); }
  let diff = vec3<f32>(max(pos.xyz, neg) - min(pos.xyz, neg));
  let sum = round(base * 65536.0) + select(-diff, diff, pos.xyz >= neg);
  let touched = (vec3<u32>(pos.w) & vec3<u32>(1u, 2u, 4u)) != vec3<u32>(0u);
  return select(base, sum / 65536.0, touched);
}

var<workgroup> smemF32: array<f32, 128>;
var<workgroup> smemFree: array<u32, 128>;
var<workgroup> smemVert: array<u32, 128>;
var<workgroup> smemGrp: array<u32, 128>;

@compute @workgroup_size(128)
fn nn_reduce_peak(
  @builtin(global_invocation_id) gid: vec3<u32>,
  @builtin(local_invocation_id) lid: vec3<u32>,
) {
  let i = gid.x;
  let lane = lid.x;

  var g = 0xffffffffu;
  var pk = 0.0;
  var isFree = 0u;
  var isValid = 0u;
  if (i < params.numVerts) {
    let flags = bitcast<u32>(candPin[i].w);
    if ((flags & 0x8000u) != 0u) {
      rawGrad[i] = vec4<f32>(0.0);
    } else {
      isValid = 1u;
      let isPinned = (flags & 1u) != 0u;
      g = (flags >> 1u) & 0x3fffu;
      let gr = combined_gradient(i);
      if (isPinned) {
        rawGrad[i] = vec4<f32>(0.0);
      } else {
        let grFinite = (gr.x == gr.x) && (gr.y == gr.y) && (gr.z == gr.z)
                    && (abs(gr.x) < 1e30) && (abs(gr.y) < 1e30) && (abs(gr.z) < 1e30);
        if (grFinite) {
          rawGrad[i] = vec4<f32>(gr, 0.0);
          isFree = 1u;
          pk = max(abs(gr.x), max(abs(gr.y), abs(gr.z)));
        } else {
          rawGrad[i] = vec4<f32>(0.0);
        }
      }
    }
  }

  // Reduce the first group locally. A workgroup can straddle layers
  // or contain several disconnected components with different group IDs.
  smemGrp[lane] = g;
  workgroupBarrier();

  let g0 = smemGrp[0];
  let inG0 = (g0 != 0xffffffffu) && (g == g0);
  smemF32[lane] = select(0.0, pk, inG0);
  smemFree[lane] = select(0u, isFree, inG0);
  smemVert[lane] = select(0u, isValid, inG0);
  workgroupBarrier();

  if (lane < 64u) {
    smemF32[lane] = max(smemF32[lane], smemF32[lane + 64u]);
    smemFree[lane] = smemFree[lane] + smemFree[lane + 64u];
    smemVert[lane] = smemVert[lane] + smemVert[lane + 64u];
  }
  workgroupBarrier();
  if (lane < 32u) {
    smemF32[lane] = max(smemF32[lane], smemF32[lane + 32u]);
    smemFree[lane] = smemFree[lane] + smemFree[lane + 32u];
    smemVert[lane] = smemVert[lane] + smemVert[lane + 32u];
  }
  workgroupBarrier();
  if (lane < 16u) {
    smemF32[lane] = max(smemF32[lane], smemF32[lane + 16u]);
    smemFree[lane] = smemFree[lane] + smemFree[lane + 16u];
    smemVert[lane] = smemVert[lane] + smemVert[lane + 16u];
  }
  workgroupBarrier();
  if (lane < 8u) {
    smemF32[lane] = max(smemF32[lane], smemF32[lane + 8u]);
    smemFree[lane] = smemFree[lane] + smemFree[lane + 8u];
    smemVert[lane] = smemVert[lane] + smemVert[lane + 8u];
  }
  workgroupBarrier();
  if (lane < 4u) {
    smemF32[lane] = max(smemF32[lane], smemF32[lane + 4u]);
    smemFree[lane] = smemFree[lane] + smemFree[lane + 4u];
    smemVert[lane] = smemVert[lane] + smemVert[lane + 4u];
  }
  workgroupBarrier();
  if (lane < 2u) {
    smemF32[lane] = max(smemF32[lane], smemF32[lane + 2u]);
    smemFree[lane] = smemFree[lane] + smemFree[lane + 2u];
    smemVert[lane] = smemVert[lane] + smemVert[lane + 2u];
  }
  workgroupBarrier();

  if (lane == 0u && g0 != 0xffffffffu) {
    let maxPk = max(smemF32[0], smemF32[1]);
    let totFree = smemFree[0] + smemFree[1];
    let totVert = smemVert[0] + smemVert[1];
    if (maxPk > 0.0) { atomicMax(&groupStats[g0 * 4u], bitcast<u32>(maxPk)); }
    if (totFree > 0u) { atomicAdd(&groupStats[g0 * 4u + 2u], totFree); }
    if (totVert > 0u) { atomicAdd(&groupStats[g0 * 4u + 3u], totVert); }
  }
  if (!inG0 && g != 0xffffffffu) {
    atomicAdd(&groupStats[g * 4u + 3u], 1u);
    if (isFree != 0u) {
      atomicAdd(&groupStats[g * 4u + 2u], 1u);
      if (pk > 0.0) { atomicMax(&groupStats[g * 4u], bitcast<u32>(pk)); }
    }
  }
}

var<workgroup> smPerGrpF32: array<f32, 256>;
var<workgroup> smRngStart: u32;
var<workgroup> smRngSpan: u32;
var<workgroup> smPerGrpPeak: f32;
var<workgroup> smPerGrpTotFree: u32;
var<workgroup> smPerGrpTotVert: u32;

@compute @workgroup_size(256)
fn nn_reduce_per_group(
  @builtin(workgroup_id) wgId: vec3<u32>,
  @builtin(local_invocation_id) lid: vec3<u32>,
) {
  let g = wgId.x;
  if (g >= params.numGroups) { return; }
  let lane = lid.x;

  if (lane == 0u) {
    let rng = groupRanges[g];
    smRngStart = rng.x;
    smRngSpan = rng.y;
    smPerGrpPeak = bitcast<f32>(atomicLoad(&groupStats[g * 4u]));
    smPerGrpTotFree = atomicLoad(&groupStats[g * 4u + 2u]);
    smPerGrpTotVert = atomicLoad(&groupStats[g * 4u + 3u]);
  }
  let startVert = workgroupUniformLoad(&smRngStart);
  let spanVerts = workgroupUniformLoad(&smRngSpan);

  let totVertU = workgroupUniformLoad(&smPerGrpTotVert);
  if (totVertU == 0u) { return; }

  // The peak pass wrote zero for inactive, pinned or invalid entries.
  // Read four consecutive iterations of each lane without reassociation.
  let pk = smPerGrpPeak;
  let denom = select(1.0, pk, pk > 0.0);
  var mySq = 0.0;
  var k = lane;
  if (params.indexed == 0u) {
    for (; k + 768u < spanVerts; k += 1024u) {
      let i = startVert + k;
      let a = rawGrad[i].xyz / denom;
      let b = rawGrad[i + 256u].xyz / denom;
      let c = rawGrad[i + 512u].xyz / denom;
      let d = rawGrad[i + 768u].xyz / denom;
      mySq = mySq + dot(a, a) + dot(b, b) + dot(c, c) + dot(d, d);
    }
  }
  for (; k < spanVerts; k += 256u) {
    var i = startVert + k;
    if (params.indexed != 0u) { i = groupRanges[params.numGroups + i / 4u][i % 4u]; }
    let s = rawGrad[i].xyz / denom;
    mySq = mySq + dot(s, s);
  }

  smPerGrpF32[lane] = mySq;
  workgroupBarrier();
  if (lane < 128u) { smPerGrpF32[lane] = smPerGrpF32[lane] + smPerGrpF32[lane + 128u]; }
  workgroupBarrier();
  if (lane < 64u) { smPerGrpF32[lane] = smPerGrpF32[lane] + smPerGrpF32[lane + 64u]; }
  workgroupBarrier();
  if (lane < 32u) { smPerGrpF32[lane] = smPerGrpF32[lane] + smPerGrpF32[lane + 32u]; }
  workgroupBarrier();
  if (lane < 16u) { smPerGrpF32[lane] = smPerGrpF32[lane] + smPerGrpF32[lane + 16u]; }
  workgroupBarrier();
  if (lane < 8u) { smPerGrpF32[lane] = smPerGrpF32[lane] + smPerGrpF32[lane + 8u]; }
  workgroupBarrier();
  if (lane < 4u) { smPerGrpF32[lane] = smPerGrpF32[lane] + smPerGrpF32[lane + 4u]; }
  workgroupBarrier();
  if (lane < 2u) { smPerGrpF32[lane] = smPerGrpF32[lane] + smPerGrpF32[lane + 2u]; }
  workgroupBarrier();

  if (lane == 0u) {
    let sumSq = smPerGrpF32[0] + smPerGrpF32[1];
    let count = max(f32(smPerGrpTotFree * 3u), 1.0);
    let meanSq = max(sumSq / count, F32_TINY);
    let rms = max(pk * sqrt(meanSq), F32_TINY);
    let prev = groupState[g];
    groupState[g] = vec4<f32>(min(prev.xyz, vec3<f32>(params.maxLogScale)), rms);
  }
}
