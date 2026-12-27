// Project face velocities onto a divergence-free field. Use the forward
// gradient paired with its backward divergence, so their product is the
// ordinary six-neighbour Laplacian. Pressure is scaled by dt / dx.
@group(0) @binding(0) var predicted:texture_3d<f32>;
@group(0) @binding(1) var potential:texture_3d<f32>;
@group(0) @binding(2) var cavity:texture_3d<f32>;
@group(0) @binding(3) var outputField:texture_storage_3d<rgba16float,write>;
const dx=vec3i(1,0,0);
const dy=vec3i(0,1,0);
const dz=vec3i(0,0,1);
fn inside(p:vec3i)->vec3i{
    return clamp(p,vec3i(0),vec3i(textureDimensions(potential))-1);
}
fn v(p:vec3i)->vec3f{return textureLoad(predicted,inside(p),0).xyz;}
fn cell(p:vec3i)->vec4f{return textureLoad(potential,inside(p),0);}
fn open(p:vec3i)->f32{return textureLoad(cavity,inside(p),0).x;}

@compute @workgroup_size(4,4,4)
fn divergence(@builtin(global_invocation_id) id:vec3u){
    let p=vec3i(id);
    let u=v(p);
    let flux=u*vec3f(open(p+dx),open(p+dy),open(p+dz));
    let incoming=vec3f(v(p-dx).x,v(p-dy).y,v(p-dz).z)*open(p);
    let d=dot(flux-incoming,vec3f(1.));
    textureStore(outputField,p,vec4f(cell(p).x*0.973,d,open(p),0.));
}

fn neighbour(q:vec4f,center:f32)->f32{return mix(center,q.x,q.z);}
@compute @workgroup_size(4,4,4)
fn relax(@builtin(global_invocation_id) id:vec3u){
    let p=vec3i(id);
    let q=cell(p);
    let x=neighbour(cell(p+dx),q.x)+neighbour(cell(p-dx),q.x);
    let y=neighbour(cell(p+dy),q.x)+neighbour(cell(p-dy),q.x);
    let z=neighbour(cell(p+dz),q.x)+neighbour(cell(p-dz),q.x);
    // Warm-started weighted Jacobi. Pressure on the free surface equals
    // atmospheric pressure, allowing injection and outflow at the top.
    let next=mix(q.x,(x+y+z-q.y)/6.,0.826);
    let air=id.y+1u==textureDimensions(potential).y;
    textureStore(outputField,p,vec4f(select(next*q.z,0.,air),q.yz,0.));
}

@compute @workgroup_size(4,4,4)
fn project(@builtin(global_invocation_id) id:vec3u){
    let p=vec3i(id);
    let q=textureLoad(predicted,p,0);
    let h=cell(p);
    let x=cell(p+dx);
    let y=cell(p+dy);
    let z=cell(p+dz);
    let velocity=q.xyz-(vec3f(x.x,y.x,z.x)-h.x);
    let faces=h.z*vec3f(x.z,y.z,z.z);
    textureStore(outputField,p,vec4f(velocity*faces,q.w));
}
