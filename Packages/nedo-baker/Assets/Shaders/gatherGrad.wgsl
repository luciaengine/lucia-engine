// NeDO Web Sim 0.7.0 / Apache-2.0. See NOTICE.
// Deterministic static CSR corner-gradient gather passes.
// Provides both single-table gather (tet or face-only) and fused dual-table gather
// (cloth stretching + cloth bending in one pass, halving gradBuf traffic and dispatches).
// Storage buffers: 5 (single) / 8 (pair) <= 8 WebGPU baseline limit.

struct GatherParams {
  numVerts: u32,
  _pad0: u32,
  _pad1: u32,
  _pad2: u32,
}

@group(0) @binding(0) var<uniform> params: GatherParams;
@group(0) @binding(1) var<storage, read> rowPtrA: array<u32>;
@group(0) @binding(2) var<storage, read> colIdxA: array<u32>;
@group(0) @binding(3) var<storage, read> cornerGradA: array<vec4<f32>>;
@group(0) @binding(4) var<storage, read> rowPtrB: array<u32>;
@group(0) @binding(5) var<storage, read> colIdxB: array<u32>;
@group(0) @binding(6) var<storage, read> cornerGradB: array<vec4<f32>>;
@group(0) @binding(7) var<storage, read_write> outGrad: array<vec4<f32>>;
@group(0) @binding(8) var<storage, read> candPin: array<vec4<f32>>;

@compute @workgroup_size(64)
fn gather_corner_grad(@builtin(global_invocation_id) gid: vec3<u32>) {
  let v = gid.x;
  if (v >= params.numVerts) { return; }
  if ((bitcast<u32>(candPin[v].w) & 0x8000u) != 0u) { return; }

  let start = rowPtrA[v];
  let end = rowPtrA[v + 1u];
  if (start == end) { return; }

  var sum = vec3<f32>(0.0);
  for (var k = start; k < end; k = k + 1u) {
    sum = sum + cornerGradA[colIdxA[k]].xyz;
  }
  outGrad[v] = vec4<f32>(outGrad[v].xyz + sum, 0.0);
}

@compute @workgroup_size(64)
fn gather_corner_grad_pair(@builtin(global_invocation_id) gid: vec3<u32>) {
  let v = gid.x;
  if (v >= params.numVerts) { return; }
  if ((bitcast<u32>(candPin[v].w) & 0x8000u) != 0u) { return; }

  let sA = rowPtrA[v];
  let eA = rowPtrA[v + 1u];
  let sB = rowPtrB[v];
  let eB = rowPtrB[v + 1u];
  if (sA == eA && sB == eB) { return; }

  var sum = vec3<f32>(0.0);
  // Expose independent corner loads while adding stretch, then bend,
  // in the original adjacency order. Handle arbitrary valence in the tails.
  var kA = sA;
  for (; kA + 3u < eA; kA += 4u) {
    sum += cornerGradA[colIdxA[kA]].xyz;
    sum += cornerGradA[colIdxA[kA + 1u]].xyz;
    sum += cornerGradA[colIdxA[kA + 2u]].xyz;
    sum += cornerGradA[colIdxA[kA + 3u]].xyz;
  }
  for (; kA < eA; kA++) {
    sum += cornerGradA[colIdxA[kA]].xyz;
  }
  var kB = sB;
  for (; kB + 7u < eB; kB += 8u) {
    sum += cornerGradB[colIdxB[kB]].xyz;
    sum += cornerGradB[colIdxB[kB + 1u]].xyz;
    sum += cornerGradB[colIdxB[kB + 2u]].xyz;
    sum += cornerGradB[colIdxB[kB + 3u]].xyz;
    sum += cornerGradB[colIdxB[kB + 4u]].xyz;
    sum += cornerGradB[colIdxB[kB + 5u]].xyz;
    sum += cornerGradB[colIdxB[kB + 6u]].xyz;
    sum += cornerGradB[colIdxB[kB + 7u]].xyz;
  }
  for (; kB < eB; kB++) {
    sum += cornerGradB[colIdxB[kB]].xyz;
  }
  outGrad[v] = vec4<f32>(outGrad[v].xyz + sum, 0.0);
}
