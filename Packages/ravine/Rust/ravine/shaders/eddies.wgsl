// Seamless three-dimensional turbulent fields for the spray cloud. The
// octaves share a period, but can be advected at independent velocities.
@group(0) @binding(0) var eddies:texture_storage_3d<rgba8unorm,write>;
fn random(p:vec3u, n:u32)->f32{
    let cell=p%n;
    var a=(cell.x*1597334677u)^(cell.y*3812015801u)^(cell.z*2798796415u);
    a=(a^(a>>16u))*0x7feb352du;
    a=(a^(a>>15u))*0x846ca68bu;
    return f32(a^(a>>16u))/4294967296.;
}
fn noise(st:vec3f,n:u32)->f32{
    let a=st*f32(n);
    let i=vec3u(floor(a));
    let f=fract(a);
    let u=f*f*(3.-2.*f);
    let dx=vec3u(1,0,0);
    let dy=vec3u(0,1,0);
    let dz=vec3u(0,0,1);
    let v0=mix(random(i,n),random(i+dx,n),u.x);
    let v1=mix(random(i+dy,n),random(i+dx+dy,n),u.x);
    let v2=mix(random(i+dz,n),random(i+dx+dz,n),u.x);
    let v3=mix(random(i+dy+dz,n),random(i+dx+dy+dz,n),u.x);
    return mix(mix(v0,v1,u.y),mix(v2,v3,u.y),u.z);
}
fn fbm(p:vec3f)->f32{
    return noise(p,5u)*0.51+noise(p,10u)*0.275+noise(p,20u)*0.145+noise(p,40u)*0.07;
}
@compute @workgroup_size(4,4,4)
fn main(@builtin(global_invocation_id) id:vec3u){
    let st=(vec3f(id)+0.5)/vec3f(textureDimensions(eddies));
    let a=fbm(st);
    let b=fbm(st.yzx+0.374);
    let c=fbm(st.zxy+0.628);
    let q=st+0.263*vec3f(a,b,c);
    let cloud=fbm(q)*0.64+noise(q,18u)*0.245+noise(st,46u)*0.115;
    textureStore(eddies,vec3i(id),vec4f(a,b,c,cloud));
}
