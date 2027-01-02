// NeDO Web Sim 0.7.0 / Apache-2.0. See NOTICE.
// GPU Flat-BVH Triangle Mesh Collider closest-point signed-distance contact & friction pass.
// Transforms query vertices into collider local space so rigid/kinematic meshes require ZERO BVH refit.
// NeDO.cpp uses parity for closed colliders and pseudo-normals for open meshes.
// Storage buffers: 8 (<= 8 WebGPU baseline limit).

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
  closed: u32,
  _pad1: u32,
  _pad2: u32,
}

struct BvhNode {
  minAndLeft: vec4<f32>,   // xyz = aabbMin, w = bitcast<f32>(leftChild or firstTri)
  maxAndRight: vec4<f32>,  // xyz = aabbMax, w = bitcast<f32>(rightChild or 0x80000000|count)
}

struct TriVert {
  pos: vec4<f32>,
  norm: vec4<f32>,
}

@group(0) @binding(0) var<uniform> params: TriMeshParams;
@group(0) @binding(1) var<storage, read> posMass: array<vec4<f32>>;
@group(0) @binding(2) var<storage, read> candPin: array<vec4<f32>>;
@group(0) @binding(3) var<storage, read> motion: array<f32>;
@group(0) @binding(4) var<storage, read> bvhNodes: array<BvhNode>;
@group(0) @binding(5) var<storage, read> meshVerts: array<TriVert>;
@group(0) @binding(6) var<storage, read> meshTris: array<vec4<u32>>;
@group(0) @binding(7) var<storage, read_write> planes: array<vec4<f32>>;
@group(0) @binding(8) var<storage, read> bodyCull: array<u32>;

fn quat_conj(q: vec4<f32>) -> vec4<f32> { return vec4<f32>(-q.xyz, q.w); }

fn quat_rotate(q: vec4<f32>, v: vec3<f32>) -> vec3<f32> {
  let t = 2.0 * cross(q.xyz, v);
  return v + q.w * t + cross(q.xyz, t);
}

fn aabb_dist_sq(p: vec3<f32>, bmin: vec3<f32>, bmax: vec3<f32>) -> f32 {
  let g = max(max(bmin - p, p - bmax), vec3<f32>(0.0));
  return dot(g, g);
}

struct TriClosest {
  point: vec3<f32>,
  bary: vec3<f32>,
}

fn triangle_closest_point(a: vec3<f32>, b: vec3<f32>, c: vec3<f32>, p: vec3<f32>) -> TriClosest {
  let ab = b - a;
  let ac = c - a;
  let n = cross(ab, ac);
  let areaSq = dot(n, n);
  if (areaSq > 0.0) {
    let v = dot(cross(p - a, ac), n) / areaSq;
    let w = dot(cross(ab, p - a), n) / areaSq;
    let u = 1.0 - v - w;
    if (u >= 0.0 && v >= 0.0 && w >= 0.0) {
      return TriClosest(a + v * ab + w * ac, vec3<f32>(u, v, w));
    }
  }
  var bestPt = a;
  var bestBary = vec3<f32>(1.0, 0.0, 0.0);
  var bestDistSq = dot(p - a, p - a);
  {
    let l2 = dot(ab, ab);
    if (l2 > 0.0) {
      let t = clamp(dot(p - a, ab) / l2, 0.0, 1.0);
      let pt = a + t * ab;
      let d2 = dot(p - pt, p - pt);
      if (d2 < bestDistSq) { bestDistSq = d2; bestPt = pt; bestBary = vec3<f32>(1.0 - t, t, 0.0); }
    }
  }
  {
    let bc = c - b;
    let l2 = dot(bc, bc);
    if (l2 > 0.0) {
      let t = clamp(dot(p - b, bc) / l2, 0.0, 1.0);
      let pt = b + t * bc;
      let d2 = dot(p - pt, p - pt);
      if (d2 < bestDistSq) { bestDistSq = d2; bestPt = pt; bestBary = vec3<f32>(0.0, 1.0 - t, t); }
    }
  }
  {
    let ca = a - c;
    let l2 = dot(ca, ca);
    if (l2 > 0.0) {
      let t = clamp(dot(p - c, ca) / l2, 0.0, 1.0);
      let pt = c + t * ca;
      let d2 = dot(p - pt, p - pt);
      if (d2 < bestDistSq) { bestDistSq = d2; bestPt = pt; bestBary = vec3<f32>(t, 0.0, 1.0 - t); }
    }
  }
  return TriClosest(bestPt, bestBary);
}

// Cast through the BVH for the sign of a closed mesh, including concavities.
// Near a triangle boundary use the local pseudo-normal to avoid counting a
// shared edge twice. Direction is strictly positive on all three axes.
fn parity_sign(p: vec3<f32>, fallback: f32) -> f32 {
  let root = bvhNodes[0];
  if (any(p < root.minAndLeft.xyz) || any(p > root.maxAndRight.xyz)) { return 1.0; }
  let dir = vec3<f32>(1.0, 0.031417, 0.097173);
  var stack: array<u32, 64>;
  var sp = 1u;
  stack[0] = 0u;
  var sign = 1.0;
  while (sp > 0u) {
    sp--;
    let node = bvhNodes[stack[sp]];
    let lo = (node.minAndLeft.xyz - p) / dir;
    let hi = (node.maxAndRight.xyz - p) / dir;
    if (max(0.0, max(lo.x, max(lo.y, lo.z))) > min(hi.x, min(hi.y, hi.z))) { continue; }
    let left = bitcast<u32>(node.minAndLeft.w);
    let right = bitcast<u32>(node.maxAndRight.w);
    if ((right & 0x80000000u) == 0u) {
      if (sp > 62u) { return fallback; }
      stack[sp] = left;
      stack[sp+1u] = right;
      sp += 2u;
      continue;
    }
    for (var k = 0u; k < (right & 0x7fffffffu); k++) {
      let ids = meshTris[left+k];
      let a = meshVerts[ids.x].pos.xyz;
      let e = meshVerts[ids.y].pos.xyz - a;
      let f = meshVerts[ids.z].pos.xyz - a;
      let h = cross(dir, f);
      let det = dot(e,h);
      if (det == 0.0) { continue; }
      let q = cross(p-a,e);
      let u = dot(p-a,h)/det;
      let v = dot(dir,q)/det;
      let edge = min(u, min(v, 1.0-u-v));
      if (dot(f,q)/det > 0.0) {
        if (abs(edge) < 1e-6) { return fallback; }
        if (edge > 0.0) { sign = -sign; }
      }
    }
  }
  return sign;
}

fn delta(v: u32) -> vec3<f32> {
  return vec3<f32>(motion[3u*v], motion[3u*v+1u], motion[3u*v+2u]);
}

// Query at the start of the substep. All optimizer iterations use this plane.
@compute @workgroup_size(64)
fn trimesh_query(@builtin(global_invocation_id) gid: vec3<u32>) {
  let i = gid.x;
  if (i >= params.numVerts || params.contactStiffness <= 0.0) { return; }

  planes[3u*i] = vec4<f32>(0.0);
  let cVec = candPin[i];
  let flags = bitcast<u32>(cVec.w);
  if ((flags & 0x8000u) != 0u || posMass[i].w < 0.0) { return; }
  let bIdx = (flags >> 16u) & 0x0fffu;
  let bFilter = bodyCull[bIdx * 128u + 1u];
  let cFilter = params.collisionFilter;
  if ((((bFilter & 0xffffu) & (cFilter >> 16u)) == 0u) || (((cFilter & 0xffffu) & (bFilter >> 16u)) == 0u)) {
    return;
  }
  let xWorld = posMass[i].xyz;
  let qInv = quat_conj(params.quat);
  let pLocal = quat_rotate(qInv, xWorld - params.pos.xyz);

  let maxD = params.prevPos.w;
  var bestDistSq = maxD * maxD;

  // Quick root AABB cull
  let root = bvhNodes[0];
  if (aabb_dist_sq(pLocal, root.minAndLeft.xyz, root.maxAndRight.xyz) >= bestDistSq) {
    return;
  }

  var stack: array<u32, 64>;
  var sp = 1u;
  stack[0] = 0u;

  var found = false;
  var bestLocalPt = vec3<f32>(0.0);
  var bestMotion = vec3<f32>(0.0);
  var bestPseudoN = vec3<f32>(0.0, 1.0, 0.0);

  while (sp > 0u) {
    sp = sp - 1u;
    let nodeIdx = stack[sp];
    let node = bvhNodes[nodeIdx];
    if (aabb_dist_sq(pLocal, node.minAndLeft.xyz, node.maxAndRight.xyz) >= bestDistSq) {
      continue;
    }

    let leftOrFirst = bitcast<u32>(node.minAndLeft.w);
    let rightOrCount = bitcast<u32>(node.maxAndRight.w);
    if ((rightOrCount & 0x80000000u) != 0u) {
      // Leaf node
      let count = rightOrCount & 0x7fffffffu;
      for (var t = 0u; t < count; t = t + 1u) {
        let tri = meshTris[leftOrFirst + t];
        let va = meshVerts[tri.x];
        let vb = meshVerts[tri.y];
        let vc = meshVerts[tri.z];
        let cl = triangle_closest_point(va.pos.xyz, vb.pos.xyz, vc.pos.xyz, pLocal);
        let diff = pLocal - cl.point;
        let d2 = dot(diff, diff);
        if (d2 < bestDistSq) {
          bestDistSq = d2;
          bestLocalPt = cl.point;
          bestMotion = cl.bary.x * delta(tri.x) + cl.bary.y * delta(tri.y) + cl.bary.z * delta(tri.z);
          let interpN = cl.bary.x * va.norm.xyz + cl.bary.y * vb.norm.xyz + cl.bary.z * vc.norm.xyz;
          let fnCross = cross(vb.pos.xyz - va.pos.xyz, vc.pos.xyz - va.pos.xyz);
          let useN = select(fnCross, interpN, dot(interpN, interpN) > 1e-12);
          let useLen = length(useN);
          bestPseudoN = select(vec3<f32>(0.0, 1.0, 0.0), useN / useLen, useLen > 1e-12);
          found = true;
        }
      }
    } else {
      // Internal node: push farther child first so closer child is visited first
      let cL = bvhNodes[leftOrFirst];
      let cR = bvhNodes[rightOrCount];
      let dL = aabb_dist_sq(pLocal, cL.minAndLeft.xyz, cL.maxAndRight.xyz);
      let dR = aabb_dist_sq(pLocal, cR.minAndLeft.xyz, cR.maxAndRight.xyz);
      if (dL < dR) {
        if (dR < bestDistSq && sp < 64u) { stack[sp] = rightOrCount; sp = sp + 1u; }
        if (dL < bestDistSq && sp < 64u) { stack[sp] = leftOrFirst; sp = sp + 1u; }
      } else {
        if (dL < bestDistSq && sp < 64u) { stack[sp] = leftOrFirst; sp = sp + 1u; }
        if (dR < bestDistSq && sp < 64u) { stack[sp] = rightOrCount; sp = sp + 1u; }
      }
    }
  }

  if (!found) { return; }

  let relLocal = pLocal - bestLocalPt;
  let dist = sqrt(bestDistSq);
  var signVal = select(-1.0, 1.0, dot(relLocal, bestPseudoN) >= 0.0);
  if (params.closed != 0u && dist > 1e-7) { signVal = parity_sign(pLocal, signVal); }
  let localN = select(bestPseudoN, signVal * (relLocal / dist), dist > 1e-7);
  planes[3u*i] = vec4<f32>(bestLocalPt, 1.0);
  planes[3u*i+1u] = vec4<f32>(localN, 0.0);
  planes[3u*i+2u] = vec4<f32>(bestMotion, 0.0);
}
