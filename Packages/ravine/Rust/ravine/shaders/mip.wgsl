@group(0) @binding(0) var outPage:texture_storage_2d_array<rgba8unorm,write>;
@group(0) @binding(1) var src:texture_2d_array<f32>;
@compute @workgroup_size(8,8,1)
fn main(@builtin(global_invocation_id) id:vec3u){
    if(any(id.xy>=textureDimensions(outPage))){return;}
    let p=vec2i(id.xy*2u);
    let z=i32(id.z);
    textureStore(outPage,vec2i(id.xy),z,0.25*(textureLoad(src,p,z,0)+textureLoad(src,p+vec2i(1,0),z,0)+textureLoad(src,p+vec2i(0,1),z,0)+textureLoad(src,p+vec2i(1),z,0)));
}
