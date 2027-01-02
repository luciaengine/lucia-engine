// NeDO.cpp contact-plane evaluation following NeDO energy/kernels.py.
// Friction smoothing adapted from NeDO Web Sim 0.7.0. See LICENSE and NOTICE.
struct TriMeshParams {
  pos: vec4<f32>,          // xyz = world position, w = friction
  prevPos: vec4<f32>,      // xyz = prev world position, w = maxQueryDist
  quat: vec4<f32>,         // current rotation quaternion
  prevQuat: vec4<f32>,     // previous rotation quaternion
  contactRadius: f32,
  contactStiffness: f32,
  frictionSmooth: f32,
  numVerts: u32,
  collisionFilter: u32,
  _pad0: u32,
  _pad1: u32,
  _pad2: u32,
}

@group(0) @binding(0) var<uniform> params: TriMeshParams;
@group(0) @binding(1) var<storage, read> posMass: array<vec4<f32>>;
@group(0) @binding(2) var<storage, read> candPin: array<vec4<f32>>;
@group(0) @binding(3) var<storage, read> vertProps: array<vec4<f32>>;
@group(0) @binding(4) var<storage, read> planes: array<vec4<f32>>;
@group(0) @binding(5) var<storage, read_write> gradBuf: array<vec4<f32>>;

fn friction_grad(rel: vec3<f32>, n: vec3<f32>, muLoad: f32, eps: f32) -> vec3<f32> {
  let tangent = rel - dot(rel, n) * n;
  let dist = length(tangent);
  if (dist <= 0.0 || muLoad <= 0.0) { return vec3<f32>(0.0); }
  var deriv = muLoad;
  if (dist < eps) {
    let ratio = dist / eps;
    deriv = muLoad * ratio * (2.0 - ratio);
  }
  let g = (deriv / dist) * tangent;
  return g - dot(g, n) * n;
}

@compute @workgroup_size(64)
fn trimesh_bvh_contact(@builtin(global_invocation_id) gid: vec3<u32>) {
  let i = gid.x;
  if (i >= params.numVerts || planes[3u*i].w == 0.0) { return; }
  let x = candPin[i].xyz;
  let n = planes[3u*i+1u].xyz;
  let gap = dot(x - planes[3u*i].xyz, n);
  let pen = params.contactRadius - gap;
  if (pen <= 0.0) { return; }
  let load = params.contactStiffness * (pen / params.contactRadius) * pen;
  let relative = x - posMass[i].xyz - planes[3u*i+2u].xyz;
  let mu = min(vertProps[i].y, params.pos.w);
  let slip = friction_grad(relative, n, mu * load, params.frictionSmooth);
  gradBuf[i] = vec4<f32>(gradBuf[i].xyz - load * n + slip, 0.0);
}
