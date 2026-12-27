// Deposit projected optical cross section instead of the number of
// particles. A 2 mm radius air inclusion intercepts four times as much
// light as a 1 mm one. Radii, ages and trajectories come from the flow.
@group(0) @binding(1) var<storage> specks:array<Bubble>;
@group(0) @binding(2) var<storage,read_write> area:array<atomic<u32>>;
@group(0) @binding(3) var radiance:texture_storage_3d<rgba8unorm,write>;
const scaleArea=4096.;

@compute @workgroup_size(128)
fn interceptLight(@builtin(global_invocation_id) id:vec3u){
    if(id.x>=arrayLength(&specks)-largeBubbles){return;}
    let b=specks[id.x];
    if(b.age<=0. || b.radius<=0.){return;}
    let cell=(b.p-basinOrigin)*32.-0.5;
    if(any(cell<vec3f(0.)) || any(cell>=vec3f(cloudGrid)-1.)){return;}
    let i=vec3u(cell);
    let offset=i.x+cloudGrid.x*(i.y+cloudGrid.y*i.z);
    let f=fract(cell);
    let lifetime=bubbleLife(id.x);
    let opacity=ramp(0.,0.033,b.age)*ramp(lifetime,0.83*lifetime,b.age);
    // Area per cubic metre in 3.125 cm cells. Trilinear splatting
    // prevents a bright discontinuity as a particle changes cells.
    let fraction=select(0.82,0.301,id.x>=primaryBubbles);
    // Project a volume-preserving spheroid along the overhead
    // illumination. A flattened bubble presents more area when
    // viewed from above than when seen on edge.
    let ratio=polarRatio(b);
    let areaFactor=sqrt(mix(sq(ratio),1.,sq(polarAxis(b).y)))*pow(ratio,-2./3.);
    let rate=fraction*opacity*scaleArea*(pi*32.*32.*32.)*sq(b.radius)*areaFactor;
    let pair=vec2f(1.-f.x,f.x)*rate;
    for(var z=0u;z<2u;z++){
        let row=pair*select(1.-f.z,f.z,z==1u);
        for(var y=0u;y<2u;y++){
            let j=offset+cloudGrid.x*(y+cloudGrid.y*z);
            let weights=vec2u(row*select(1.-f.y,f.y,y==1u)+0.5);
            atomicAdd(&area[j],weights.x);
            atomicAdd(&area[j+1u],weights.y);
        }
    }
}

var<workgroup> intervals:array<f32,256>;
@compute @workgroup_size(8,4,8)
fn bubbleLight(@builtin(global_invocation_id) id:vec3u,@builtin(local_invocation_index) groupIndex:u32){
    let st=id.xy;
    let base=id.z*10u;
    let stride=cloudGrid.x*cloudGrid.y;
    var lines:array<vec2f,10>;
    var total=0.;
    let rim=st.x==0u || st.x+1u==cloudGrid.x || st.y==0u || st.y+1u==cloudGrid.z;
    for(var j=0u;j<10u;j++){
        let row=base+j;
        let i=vec3u(st.x,row,st.y);
        let k=st.x+cloudGrid.x*row+stride*st.y;
        let filled=textureSampleLevel(waterVolume,linearClamp,(vec3f(i)+0.5)/vec3f(cloudGrid),0.).w;
        let center=atomicLoad(&area[k]);
        var sum=4u*center;
        if(!rim){
            sum+=atomicLoad(&area[k-1u])+atomicLoad(&area[k+1u])
                +atomicLoad(&area[k-stride])+atomicLoad(&area[k+stride]);
        }
        let resolved=f32(sum)/(8.*scaleArea);
        // Finer inclusions concentrate around resolved swarms, with
        // some diffuse air remaining after the last larger bubble rises.
        let clustering=1.-exp(-3.31*resolved);
        let extinction=0.92*resolved+filled*(0.78+16.9*clustering);
        lines[j]=vec2f(resolved,extinction);
        total+=extinction/32.;
    }
    intervals[groupIndex]=total;
    workgroupBarrier();
    var entire=0.;
    var upper=0.;
    for(var j=0u;j<8u;j++){
        let v=intervals[(groupIndex&31u)+32u*j];
        entire+=v;
        upper+=select(0.,v,j>id.z);
    }
    for(var j=9;j>=0;j--){
        let sample=lines[j];
        let path=upper+sample.y/64.;
        let reverse=max(0.,entire-path);
        let sky=exp(-0.664*path);
        let bounce=exp(-0.156*path)*(1.-exp(-0.96*reverse));
        let p=vec3u(st.x,base+u32(j),st.y)+cloudOffset;
        textureStore(radiance,vec3i(p),vec4f(sky,sqrt(sample/vec2f(2.5,12.)),bounce));
        upper+=sample.y/32.;
    }
}
