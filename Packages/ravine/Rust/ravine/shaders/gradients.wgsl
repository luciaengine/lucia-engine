// Each mip represents a new physical footprint. Reconstruct the slope
// of the resolved layer there instead of averaging opposing normals.
@group(0) @binding(0) var gradients:texture_storage_2d_array<rgba8unorm,write>;
@group(0) @binding(1) var fields:texture_2d_array<f32>;
fn h(uv:vec2i,layer:i32)->f32{
    let t=textureLoad(fields,uv&(vec2i(textureDimensions(fields))-1),layer,0);
    return select(t.r,t.r*0.63+t.g*0.37,layer==2);
}
fn difference(uv:vec2i,i:i32)->vec2f{
    let e=vec2i(1,0);
    let g=vec2f(h(uv+e,i)-h(uv-e,i),h(uv+e.yx,i)-h(uv-e.yx,i));
    let foot=1024./f32(textureDimensions(fields).x);
    let stone=i==1 || i==2 || i==9 || i>=13;
    let scale=select(0.009*foot*foot,0.009*pow(foot,0.59),stone);
    return 0.5+g*0.49*inverseSqrt(scale+dot(g,g));
}
@compute @workgroup_size(8,8,1)
fn main(@builtin(global_invocation_id) id:vec3u){
    if(any(id.xy>=textureDimensions(gradients))){return;}
    let uv=vec2i(id.xy);
    let base=array(1,6,8,11,13)[id.z];
    textureStore(gradients,uv,i32(id.z),vec4f(difference(uv,base),difference(uv,base+1)));
}
