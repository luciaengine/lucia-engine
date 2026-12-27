@group(0) @binding(0) var<uniform> g:Globals;
@group(1) @binding(0) var cache:texture_2d_array<f32>;
@group(1) @binding(1) var tile:sampler;
@group(1) @binding(2) var sunMap:texture_depth_2d;
@group(1) @binding(3) var skyMap:texture_depth_2d_array;
@group(1) @binding(4) var pcf:sampler_comparison;
@group(1) @binding(5) var linearClamp:sampler;
@group(1) @binding(7) var structureField:texture_3d<f32>;

@group(1) @binding(9) var photons:texture_2d<f32>;
@group(1) @binding(10) var torrent:texture_2d<f32>;

fn cloud(st:vec3f)->vec4f{return textureSampleLevel(structureField,tile,st,0.);}

const pi=3.14159265;
const gold=2.39996323;
fn sq(x:f32)->f32{return x*x;}
fn sat(x:f32)->f32{return clamp(x,0.,1.);}
fn ramp(x:f32,y:f32,a:f32)->f32{let t=sat((a-x)/(y-x));return t*t*(3.-2.*t);}
fn hash(p:vec2f)->f32{
    var q=fract(p.xyx*vec3f(0.1031,0.11369,0.13787));
    q+=dot(q,q.yzx+19.19);
    return fract((q.x+q.y)*q.z);
}
fn dir(a:f32)->vec2f{return vec2f(cos(a),sin(a));}
fn luminance(c:vec3f)->f32{return dot(c,vec3f(0.25,0.65,0.1));}
fn uvOf(p:vec4f)->vec2f{return p.xy*vec2f(0.5,-0.5)/p.w+0.5;}
fn unproject(uv:vec2f,z:f32)->vec3f{
    let p=g.inv*vec4f((uv-0.5)*vec2f(2.,-2.),z,1.);
    return p.xyz/p.w;
}
fn ray(uv:vec2f)->vec3f{return normalize(unproject(uv,1.)-g.eye.xyz);}
fn tex(uv:vec2f,i:i32)->vec4f{return textureSampleBias(cache,tile,uv,i,-0.41);}
fn lod(uv:vec2f,i:i32,l:f32)->vec4f{return textureSampleLevel(cache,tile,uv,i,l);}

struct Quad{
    @builtin(position) pos:vec4f,
    @location(0) uv:vec2f,
}
@vertex fn fullscreen(@builtin(vertex_index) i:u32)->Quad{
    let p=vec2f(f32((i<<1u)&2u),f32(i&2u));
    return Quad(vec4f(p*vec2f(2.,-2.)+vec2f(-1.,1.),1.,1.),p);
}
