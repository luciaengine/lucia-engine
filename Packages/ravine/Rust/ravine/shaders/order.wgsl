// Order the dispersed phase on each ray, back to front. In perspective,
// distance increases monotonically along every ray. Log spacing keeps
// bins well below the radius of a resolved bubble near the lens.
const binCount=4096u;
struct Bins{
    offsets:array<atomic<u32>,binCount>,
    keys:array<vec2u>,
}
struct Instances{
    command:vec4u,
    indices:array<u32>,
}
@group(0) @binding(1) var<storage,read_write> bins:Bins;
@group(0) @binding(2) var<storage,read_write> instances:Instances;
@group(0) @binding(3) var<storage> bodies:array<Bubble>;

@compute @workgroup_size(128)
fn binGas(@builtin(global_invocation_id) id:vec3u){
    let slot=id.x;
    if(slot>=arrayLength(&bins.keys)){return;}
    let b=bodies[slot];
    let dist=distance(b.p,g.eye.xyz);
    let clip=g.vp*vec4f(b.p,1.);
    // Include the extent of the out-of-focus image and swept shutter.
    let pad=max(0.10,clip.w*0.10);
    if(b.age<=0. || b.radius<=0. || dist>8.2 || clip.w<=0. || any(abs(clip.xy)>vec2f(clip.w+pad))){
        bins.keys[slot]=vec2u(binCount,0u);
        return;
    }
    let k=u32(clamp(4095.-694.*log2(1.+dist/0.14),0.,4095.));
    let rank=atomicAdd(&bins.offsets[k],1u);
    bins.keys[slot]=vec2u(k,rank);
}

var<workgroup> prefix:array<u32,256>;

// Each lane owns 16 consecutive bins. Only scan the lane totals
// across the workgroup, then distribute the offsets to each bin.
@compute @workgroup_size(256)
fn scanGas(@builtin(local_invocation_index) i:u32){
    let first=16u*i;
    var total=0u;
    var offsets:array<u32,16>;
    for(var j=0u;j<16u;j++){
        offsets[j]=total;
        total+=atomicLoad(&bins.offsets[first+j]);
    }
    prefix[i]=total;
    workgroupBarrier();
    for(var stride=1u;stride<256u;stride*=2u){
        var left=0u;
        if(i>=stride){left=prefix[i-stride];}
        workgroupBarrier();
        prefix[i]+=left;
        workgroupBarrier();
    }
    for(var j=0u;j<16u;j++){
        atomicStore(&bins.offsets[first+j],prefix[i]-total+offsets[j]);
    }
    if(i==255u){instances.command=vec4u(6u,prefix[i],0u,0u);}
}

@compute @workgroup_size(128)
fn scatterGas(@builtin(global_invocation_id) id:vec3u){
    let slot=id.x;
    if(slot>=arrayLength(&bins.keys)){return;}
    let key=bins.keys[slot];
    if(key.x<binCount){
        instances.indices[atomicLoad(&bins.offsets[key.x])+key.y]=slot;
    }
}
