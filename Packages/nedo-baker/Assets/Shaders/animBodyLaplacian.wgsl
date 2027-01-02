// NeDO Web Sim 0.7.0 / Apache-2.0. See NOTICE.
// Optional Laplacian edge-difference regularization for deformable animated character bodies.
// Ported from zhojyu/nedo/nedo/solver/deformable_body.py::_body_laplacian_gradient.
// Only dispatched when at least one animated body uses regularization: 'laplacian'.
// Storage buffers: 5 (<= 8 WebGPU baseline limit).

struct AnimLapParams {
  numSurfEdges: u32,
  _p0: u32,
  _p1: u32,
  _p2: u32,
}

@group(0) @binding(0) var<uniform> params: AnimLapParams;
@group(0) @binding(1) var<storage, read> candPin: array<vec4<f32>>;
@group(0) @binding(2) var<storage, read> inertial: array<vec4<f32>>;     // holds tSub
@group(0) @binding(3) var<storage, read> surfEdges: array<vec2<u32>>;
@group(0) @binding(4) var<storage, read> bodyParams: array<vec4<f32>>;   // y=1(anim), z=kLap, w=2(laplacian)
@group(0) @binding(5) var<storage, read_write> gradU32: array<atomic<u32>>;

// The host appends floatForceAdd or fixedForceAdd for this pipeline.

@compute @workgroup_size(64)
fn anim_body_laplacian(@builtin(global_invocation_id) gid: vec3<u32>) {
  let e = gid.x;
  if (e >= params.numSurfEdges) { return; }

  let edge = surfEdges[e];
  let cu = candPin[edge.x];
  let flags = bitcast<u32>(cu.w);
  if ((flags & 0x8000u) != 0u) { return; }
  let bIdx = (flags >> 16u) & 0x0fffu;
  let bp = bodyParams[bIdx];
  if (bp.y < 0.5 || bp.w < 1.5 || bp.z <= 0.0) { return; }

  let cv = candPin[edge.y].xyz;
  let tu = inertial[edge.x].xyz;
  let tv = inertial[edge.y].xyz;
  let d = bp.z * ((cu.xyz - tu) - (cv - tv));
  atomic_add_vec3(edge.x, d);
  atomic_add_vec3(edge.y, -d);
}
