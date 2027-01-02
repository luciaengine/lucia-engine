// NeDO.cpp, Apache-2.0. Portable prefilter inspired by NeDO collision/dat.py.
// Share conservative current bounds and maximum proposed motion across pairs.
// Keep the padding separate so the comparison uses the direct kernel's rounding.
struct Sizes { vertices:u32, faces:u32, edges:u32, reserved:u32 }
struct Bounds { loPad:vec4<f32>, hiMotion:vec4<f32> }
@group(0) @binding(0) var<uniform> sizes: Sizes;
@group(0) @binding(1) var<storage,read> positions:array<vec4<f32>>;
@group(0) @binding(2) var<storage,read> disp:array<vec4<f32>>;
@group(0) @binding(3) var<storage,read> faces:array<vec4<u32>>;
@group(0) @binding(4) var<storage,read> edges:array<vec2<u32>>;
@group(0) @binding(5) var<storage,read_write> boxes:array<Bounds>;

@compute @workgroup_size(64)
fn dat_bounds(@builtin(global_invocation_id) gid:vec3<u32>) {
  let i=gid.x;
  var ids=vec3<u32>(i);
  if(i>=sizes.vertices+sizes.faces) {
    let edge=i-sizes.vertices-sizes.faces;
    if(edge>=sizes.edges){return;}
    ids=edges[edge].xyy;
  } else if (i>=sizes.vertices) {
    ids=faces[i-sizes.vertices].xyz;
  }
  let a=positions[ids.x].xyz;
  let b=positions[ids.y].xyz;
  let c=positions[ids.z].xyz;
  let lo=min(a,min(b,c));
  let hi=max(a,max(b,c));
  let mag=max(abs(lo),abs(hi));
  let scale=max(1.0,max(mag.x,max(mag.y,mag.z)));
  let ext=hi-lo;
  let eps=max(1e-6,4.0*1.1920929e-7*scale);
  let u=disp[ids.x].xyz;
  let v=disp[ids.y].xyz;
  let w=disp[ids.z].xyz;
  let m2=max(dot(u,u),max(dot(v,v),dot(w,w)));
  let pad=(sqrt(m2)+24.0*eps+0.01*max(ext.x,max(ext.y,ext.z)))*(1.0/0.94)+1e-5*scale;
  boxes[i]=Bounds(vec4<f32>(lo,pad),vec4<f32>(hi,m2));
}
