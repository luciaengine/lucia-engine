// A center-weighted incident exposure meter. One group samples a stratified
// grid on the linear film plane. The result remains on the GPU and persists
// through resolution changes. Bright highlights have a separate shoulder.
@group(0) @binding(0) var frame:texture_2d<f32>;
@group(0) @binding(1) var<uniform> elapsed:vec4f;
@group(0) @binding(2) var<storage, read_write> state:vec4f;
var<workgroup> samples:array<vec4f,256>;

@compute @workgroup_size(16,16)
fn meter(@builtin(local_invocation_index) lane:u32){
    let size=vec2f(textureDimensions(frame));
    var total=vec4f(0.);
    for(var i=0u;i<8u;i++){
        let cell=lane+256u*i;
        let uv=(vec2f(vec2u(cell%64u,cell/64u))+0.5)/vec2f(64.,32.);
        let xy=uv-0.5;
        let weight=1.02-1.6*dot(xy,xy);
        let radiance=textureLoad(frame,vec2i(uv*size),0).rgb;
        let y=dot(radiance,vec3f(0.25,0.65,0.1));
        total+=weight*vec4f(clamp(log2(max(0.001,y)),-7.2,0.96),smoothstep(0.73,2.,y),min(1.,y),1.);
    }
    samples[lane]=total;
    for(var stride=128u;stride>0u;stride>>=1u){
        workgroupBarrier();
        if(lane<stride){samples[lane]+=samples[lane+stride];}
    }
    if(lane==0u){
        let readings=samples[0].xyz/samples[0].w;
        let midtone=clamp((-4.48-readings.x)*0.224,-0.52,0.79);
        let highlights=smoothstep(0.014,0.32,readings.y);
        let desired=midtone-highlights*1.14;
        let speed=select(1.84,4.71,state.x>desired);
        let change=select(1.,1.-exp(-elapsed.x*speed),state.w>0.);
        let stops=mix(state.x,desired,change);
        state=vec4f(stops,exp2(stops),readings.x,1.);
    }
}
