// One sample per material vertex, before projection. Preserve the flux
// of each nozzle when the stream stretches over several cells or folds
// back on itself in the light's view.
struct Parcel{
    x:f32, y:f32, z:f32, normal:u32, tint:u32, uv:u32, measure:f32,
}
@group(1) @binding(11) var<storage> parcels:array<Parcel>;
@group(1) @binding(12) var<storage,read_write> density:array<atomic<u32>>;
struct Impact{
    volume:atomic<i32>,
    lateral:atomic<i32>,
    axial:atomic<i32>,
    bubbles:atomic<i32>,
}
@group(1) @binding(13) var<storage,read_write> impulse:array<Impact>;

// Approximate the flux integral through the moving pool surface with
// a tent kernel of unit area in the vertical direction. Project each
// parcel onto the crossing point before binning horizontal momentum.
const precisionQ=16777216.;
fn intercept(p:vec3f,x:f32,age:f32,volume:f32,bubbles:f32){
    if(age<0.8){return;}
    let surface=plungeState(p.xz);
    let h=p.y-surface.x;
    let band=0.156;
    if(abs(h)>=band){return;}
    let speed=0.21+9.81*age;
    let drift=(p.xz-g.brink-vec2f(x*g.lipWidth,0.))/age;
    let contact=p.xz+drift*h/speed;
    let cell=vec2i(floor(32.+25.*(contact-g.impact)));
    if(any(cell<vec2i(0)) || any(cell>=vec2i(64))){return;}
    let j=cell.x+64*cell.y;
    let q=volume*max(0.,speed+surface.y)*(1.-abs(h)/band)/band;
    let units=vec4i(round(vec4f(1.,drift,bubbles)*q*precisionQ));
    atomicAdd(&impulse[j].volume,units.x);
    atomicAdd(&impulse[j].lateral,units.y);
    atomicAdd(&impulse[j].axial,units.z);
    atomicAdd(&impulse[j].bubbles,units.w);
}
@compute @workgroup_size(128)
fn deposit(@builtin(global_invocation_id) id:vec3u){
    if(id.x>=arrayLength(&parcels)){return;}
    let v=parcels[id.x];
    let uv=unpack2x16unorm(v.uv);
    let skin=unpack4x8unorm(v.tint).g;
    let age=uv.y*4.1-3.;
    let x=uv.x-0.5;
    let frame=unpack4x8snorm(v.normal);
    let spill=launch(x,g.eye.w-age);
    let flow=spill.water;
    let center=vec3f(v.x,v.y,v.z+notch(x,age))+vec3f(age*flow.y,flow.x-g.lipHeight,age*(flow.z-g.jetSpeed));
    let jet=foldSheet(center,frame,x,age,skin,spill,g.eye.w-age);
    // Each parcel represents du * dt * flow speed * launch depth.
    // 16384 integer units fill one cell, whose volume is 6.1e-5 m^3.
    let churn=clamp(0.69+0.84*flow.w+0.64*jet.fold.x+0.56*(jet.fold.z-0.5),0.24,1.44);
    let volume=v.measure*spill.rate;
    intercept(jet.p,x,age,volume,flow.w);
    let cell=opacityCoords(jet.p)*vec3f(opacitySize)-0.5;
    if(any(cell<vec3f(0.)) || any(cell>=vec3f(opacitySize)-1.) || jet.p.y< -0.02){return;}
    let q=vec3u(cell);
    let f=fract(cell);
    let i=q.x+opacitySize.x*(q.y+opacitySize.y*q.z);
    let mass=volume*churn*(16384./0.000061);
    let xw=vec2f(1.-f.x,f.x)*mass;
    for(var z=0u;z<2u;z++){
        let zw=select(1.-f.z,f.z,z==1u);
        for(var y=0u;y<2u;y++){
            let j=i+opacitySize.x*(y+z*opacitySize.y);
            let weight=xw*zw*select(1.-f.y,f.y,y==1u);
            atomicAdd(&density[j],u32(weight.x+0.5));
            atomicAdd(&density[j+1u],u32(weight.y+0.5));
        }
    }
}

// Spread the parcel impulses over the 6 cm mixing length at entry.
// The channels are downward liquid flux in m/s, horizontal momentum
// flux in m²/s² and entrained air flux in m/s, all per unit pool area.
@group(0) @binding(3) var<storage> landing:array<vec4i>;
@group(0) @binding(4) var transfer:texture_storage_2d<rgba16float,write>;
@compute @workgroup_size(8,8)
fn spread(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    var accum=vec4f(0.);
    var norm=0.;
    for(var y=-4;y<=4;y++){
        for(var x=-4;x<=4;x++){
            let j=i+vec2i(x,y);
            let w=exp(-0.5*f32(x*x+y*y)/2.25);
            if(all(j>=vec2i(0)) && all(j<vec2i(64))){
                accum+=w*vec4f(landing[j.x+j.y*64]);
            }
            norm+=w;
        }
    }
    textureStore(transfer,i,accum*((25.*25.)/(precisionQ*norm)));
}

// Integrate each column in eight sections. Share their optical depths
// so every cell is read once for both directions of transmission.
@group(0) @binding(1) var<storage> column:array<u32>;
@group(0) @binding(2) var field:texture_storage_3d<rgba8unorm,write>;
var<workgroup> sections:array<u32,256>;
@compute @workgroup_size(8,4,8)
fn transmit(@builtin(global_invocation_id) id:vec3u,@builtin(local_invocation_index) groupIndex:u32){
    let i=id.x+id.y*opacitySize.x;
    let stride=opacitySize.x*opacitySize.y;
    let base=id.z*6u;
    var segment:array<u32,6>;
    var local=0u;
    for(var r=0u;r<6u;r++){
        segment[r]=column[i+(base+r)*stride];
        local+=segment[r];
    }
    sections[groupIndex]=local;
    workgroupBarrier();
    var total=0u;
    var prior=0u;
    for(var j=0u;j<8u;j++){
        let sum=sections[(groupIndex&31u)+j*32u];
        total+=sum;
        prior+=select(0u,sum,j>id.z);
    }
    let k=1./16384.;
    var front=f32(prior)*k;
    let cap=1.-exp(-0.47*f32(total)*k);
    for(var r=5;r>=0;r--){
        let z=i32(base)+r;
        let rho=f32(segment[r])*k;
        let near=front+0.5*rho;
        let far=max(0.,f32(total)*k-near);
        let light=exp(-1.56*near);
        let reverse=exp(-1.46*far);
        textureStore(field,vec3i(vec2i(id.xy),z),vec4f(light,sqrt(rho),reverse,cap));
        front+=rho;
    }
}

// Sample each rebounding sheet in material space. A full-power burst
// lifts roughly 0.6 litres over its emission interval. An equal number
// of parcels spread over a larger sheet leave it optically thinner.
@compute @workgroup_size(8,8)
fn loft(@builtin(global_invocation_id) id:vec3u){
    let sample=vec2f(id.xy)+vec2f(0.5);
    let st=sample/vec2f(32.,40.);
    let u=2.*st.x-1.;
    let sheet=ejection(f32(id.z),u,st.y);
    if(sheet.power<0.002){return;}
    let cell=splashCoords(sheet.p)-0.5;
    if(any(cell<vec3f(0.)) || any(cell>=vec3f(splashSize)-1.)){return;}
    let surf=plungeState(sheet.p.xz);
    let visible=ramp(-0.027,0.008,sheet.p.y-surf.x);
    let rim=(1.-0.68*u*u)*(1.38-0.671*st.y);
    let flux=sheet.power*visible*rim*clamp(0.91+2.01*sheet.turbulence,0.24,1.31);
    // One 2 cm cell holds 8 mL, or 4096 fixed point units.
    let amount=flux*(4096.*75./1280.);
    let q=vec3u(cell);
    let frac=fract(cell);
    let base=q.x+splashSize.x*(q.y+splashSize.y*q.z);
    let ww=vec2f(1.-frac.x,frac.x)*amount;
    for(var z=0u;z<2u;z++){
        let weight=ww*select(1.-frac.z,frac.z,z==1u);
        for(var y=0u;y<2u;y++){
            let j=base+splashSize.x*(y+splashSize.y*z);
            let pair=vec2u(weight*select(1.-frac.y,frac.y,y==1u)+0.5);
            atomicAdd(&density[j],pair.x);
            atomicAdd(&density[j+1u],pair.y);
        }
    }
}

// One workgroup integrates 64 columns, with each lane responsible
// for sixteen cells. Blur transverse to the rays by the approximate
// radius of a breaking finger before computing attenuation. The other
// channels retain both its interior and the mist surrounding it.
@compute @workgroup_size(8,8,4)
fn overhead(@builtin(global_invocation_id) id:vec3u,@builtin(local_invocation_index) groupIndex:u32){
    let stride=splashSize.x*splashSize.y;
    let base=id.x+stride*id.y;
    var lines:array<vec2u,16>;
    var total=0u;
    for(var j=0u;j<16u;j++){
        let i=base+(id.z*16u+j)*splashSize.x;
        let inside=column[i];
        var sum=4u*inside;
        if(id.x>0u && id.x+1u<splashSize.x && id.y>0u && id.y+1u<splashSize.z){
            sum+=column[i-1u]+column[i+1u]+column[i-stride]+column[i+stride];
        }
        total+=sum;
        lines[j]=vec2u(inside,sum);
    }
    sections[groupIndex]=total;
    workgroupBarrier();
    var prior=0u;
    for(var k=id.z+1u;k<4u;k++){
        prior+=sections[(groupIndex&63u)+k*64u];
    }
    let factor=1./(4096.*8.);
    var sky=f32(prior)*factor;
    for(var j=15;j>=0;j--){
        let sample=vec2f(lines[j])*factor;
        let coverage=sample.y;
        let above=sky+0.5*coverage;
        let rho=vec2f(8.*sample.x,coverage);
        let transmission=exp(-2.51*above);
        let spray=1.-exp(-1.48*sky);
        let cell=vec3i(i32(id.z)*16+64+j,vec2i(id.xy));
        textureStore(field,cell,vec4f(transmission,sqrt(3.49*rho),spray));
        sky+=coverage;
    }
}
