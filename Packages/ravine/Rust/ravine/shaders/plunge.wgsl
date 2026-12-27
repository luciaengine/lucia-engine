// A forced, damped free surface on the deep reach. At the dominant
// wavelength of the spill, the phase velocity sqrt(g / k) is 1.13 m/s.
// Store displacement, vertical velocity, entrained foam and permeability.
@group(1) @binding(11) var poolOld:texture_2d<f32>;
@group(1) @binding(12) var poolNext:texture_storage_2d<rgba16float,write>;
@group(1) @binding(13) var shore:texture_2d<f32>;
@group(1) @binding(14) var origins:texture_2d<f32>;
@group(1) @binding(15) var departure:texture_storage_2d<rgba16float,write>;

fn difference(i:vec2i,h:f32)->f32{
    let q=textureLoad(poolOld,i,0);
    // A solid cell reflects the wave (zero normal derivative).
    return (q.r-h)*q.a;
}
@compute @workgroup_size(8,8)
fn surge(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    let permeability=textureLoad(shore,i,0).x;
    if(permeability<0.003){textureStore(poolNext,i,vec4f(0.));return;}
    let cell=vec2f(i)+0.5;
    let st=cell/40.-vec2f(4.25,25.75);
    let step=1./120.;
    let dx=vec2i(1,0);
    let q=textureLoad(poolOld,i,0);
    let lap=difference(i+dx,q.x)+difference(i-dx,q.x)
        +difference(i+dx.yx,q.x)+difference(i-dx.yx,q.x);
    let delta=st-g.impact;
    let distanceToEdge=128.-max(abs(cell.x-128.),abs(cell.y-128.));
    let sponge=ramp(34.,1.,distanceToEdge);
    let r=length(delta*vec2f(0.82,1.11));
    let axis=delta/(0.18+length(delta));
    let flow=axis*1.72/(1.+r*r*3.86)+vec2f(0.03,0.19);
    let time=g.eye.w;
    let swirls=lod(st*0.31+vec2f(0.19,-0.23)*time,0,2.4);
    let impact=impactFlux(st);
    let through=impact.yz/(0.43+impact.x);
    let drift=flow+0.44*(swirls.xy-0.5)+0.26*through;
    let previous=textureSampleLevel(poolOld,linearClamp,(cell-step*40.*drift)/256.,0.);
    var pressure=0.;
    var damping=1.62+42.*sponge+3.*(1.-permeability);
    var air=0.;
    if(r<1.46){
        // Incoming water depresses the surface. The pressure ridge rises
        // outside the individual jets as submerged water turns outward.
        let energy=lod(vec2f(0.62*delta.x,0.83*(g.flightTime-time)),4,2.06);
        let plumes=lod(st*0.53+vec2f(-0.19,0.91)*time,5,2.7);
        let plume=0.79*(plumes.r-0.5)+0.48*(energy.z-0.51)+0.61*(swirls.x-0.5);
        let core=1.-exp(-1.773*impact.x);
        let radius=r+0.157*plume;
        let axis=delta/(0.046+length(delta));
        let behind=impactFlux(st-0.34*axis);
        let returning=1.-exp(-2.41*behind.x);
        let rim=(0.42*ramp(0.39,0.,abs(radius-0.55))+0.81*returning)*(1.-core);
        let current=ramp(1.34,0.32,radius);
        let bubbles=(impact.w+behind.w+0.037)/(impact.x+behind.x+0.16);
        let aerated=clamp(0.41+1.93*bubbles+0.48*plume,0.35,1.22);
        let rise=0.098*rim-0.173*core+(0.21+0.18*rim)*plume+0.081*(plumes.g-0.5);
        pressure=184.*current*(rise*aerated-q.x);
        damping+=10.4*current;
        air=(5.4*core+2.59*rim+0.26+2.23*sat(plume))*aerated*current;
    }
    // A symplectic Euler step, Courant number 0.377. Attenuate short
    // waves and absorb residual energy over the outer thirty cells.
    let accel=(1.13*40.)*(1.13*40.)*lap+pressure;
    let v=(q.y+step*accel)/(1.+damping*step);
    let h=(q.x+step*v+0.036*lap)*(1.-sponge*0.14);
    let breaking=ramp(0.39,1.48,v)*ramp(0.012,0.121,h);
    let entrain=air+2.1*breaking;
    let foam=(previous.b+step*entrain)/(1.+step*(entrain+0.798+13.*sponge));
    textureStore(poolNext,i,vec4f(h,v,foam,permeability));
}

// Waves riding over the 6.25 cm shallow-water grid. At each step follow
// a surface parcel upstream, estimate the rate of compression and lateral
// shear in its frame and scatter part of that energy into short waves.
// The two concentrations distinguish white, freshly entrained air from
// the older foam advected out of the jumps.
@compute @workgroup_size(8,8)
fn whitecaps(@builtin(global_invocation_id) id:vec3u){
    let cell=vec2f(id.xy)+0.5;
    if(id.x>=192u){
        // A 120 Hz time history along the last wet row. Each point
        // carries its height, vertical momentum and air over the edge.
        if(id.y==0u){
            let coord=(vec2f(g.brink.x-0.5,g.brink.y-0.018)+vec2f(3.,29.03))*64.;
            let uv=(coord+vec2f(cell.x-192.,0.))/256.;
            textureStore(poolNext,vec2i(id.xy),textureSampleLevel(poolOld,linearClamp,uv,0.));
        }else{
            textureStore(poolNext,vec2i(id.xy),textureLoad(poolOld,vec2i(id.xy)-vec2i(0,1),0));
        }
        return;
    }
    let st=cell/64.-vec2f(3.,29.03);
    let flow=feederState(st);
    let speed=length(flow.yz);
    let wet=ramp(0.048,0.28,speed);
    if(wet<0.003){textureStore(poolNext,vec2i(id.xy),vec4f(0.));return;}
    let axis=flow.yz/speed;
    let side=vec2f(-axis.y,axis.x);
    let up=feederState(st-0.055*axis);
    let down=feederState(st+0.055*axis);
    let crossFlow=feederState(st+0.055*side)-feederState(st-0.055*side);
    let jump=dot(up.yz-down.yz,axis);
    let shear=abs(dot(crossFlow.yz,axis));
    let live=ramp(0.21,0.78,speed-shear*0.57);
    let breaker=ramp(0.023,0.581,jump+0.31*shear+1.99*abs(up.x-down.x));
    let bubbles=ramp(0.076,0.293,flow.w);
    let energy=(0.12+0.51*bubbles+0.845*breaker)*ramp(0.012,1.04,speed);
    let time=g.eye.w;
    let rolls=lod(st*0.39-vec2f(0.051,0.48)*time,4,3.54);
    let froth=lod(st*0.69+rolls.xy*0.068-vec2f(-0.19,1.15)*time,5,3.77);
    let dt=1./120.;
    let velocity=flow.yz+(rolls.xy-0.5)*energy*0.91;
    let size=vec2f(textureDimensions(poolOld));
    let uv=(cell-64.*dt*velocity)/size;
    let q=textureSampleLevel(poolOld,linearClamp,uv,0.);
    let dx=vec2f(1.,0.)/size;
    let dz=vec2f(0.,1.)/size;
    let lap=textureSampleLevel(poolOld,linearClamp,uv+dx,0.).x
           +textureSampleLevel(poolOld,linearClamp,uv-dx,0.).x
           +textureSampleLevel(poolOld,linearClamp,uv+dz,0.).x
           +textureSampleLevel(poolOld,linearClamp,uv-dz,0.).x-4.*q.x;
    // Velocity and curvature are measured in metres and seconds.
    // A 28 cm gravity wave travels at 0.66 m/s, Courant number 0.35.
    let pressure=energy*(0.059*(rolls.b-0.5)+0.061*(froth.x-0.5)+0.022*(rolls.a-0.5));
    let accel=sq(64.*0.66)*lap+317.*(pressure-q.x);
    let damping=3.54+9.*(1.-wet);
    let v=(q.y+dt*accel)/(1.+damping*dt);
    let h=(q.x+dt*v+0.021*lap)*wet;
    let curl=ramp(0.426,0.571,0.49*rolls.b+0.51*froth.g);
    let crest=ramp(0.002,0.016,h)*ramp(0.036,0.36,v);
    let source=(breaker*(0.52+14.2*curl*curl)*(0.084+1.41*live)+0.86*bubbles+23.4*crest)*energy;
    let air=(q.w+dt*source)/(1.+dt*(source+5.73));
    let deposit=3.49*air+0.18*source;
    let foam=(q.z+dt*deposit)/(1.+dt*(deposit+1.17));
    textureStore(poolNext,vec2i(id.xy),vec4f(h,v,foam*wet,air*wet));
}

// Cubic reconstruction reduces the numerical diffusion of long, thin
// filaments. Limiting the interpolant between the neighbouring values
// keeps it positive, even at a sharp front or just beside the bank.
fn interpolate(a:vec2f,b:vec2f,c:vec2f,d:vec2f,t:f32)->vec2f{
    let m=0.5*(c-a);
    let n=0.5*(d-b);
    let q=mix(b,c,t)+t*(1.-t)*mix(m-(c-b),(c-b)-n,t);
    return clamp(q,min(b,c),max(b,c));
}
fn backtrace(cell:vec2f)->vec2f{
    let p=cell-0.5;
    let i=vec2i(floor(p));
    let f=fract(p);
    var lines:array<vec2f,4>;
    for(var r=0;r<4;r++){
        let j=i+vec2i(-1,r-1);
        lines[r]=interpolate(textureLoad(poolOld,j,0).zw,
            textureLoad(poolOld,j+vec2i(1,0),0).zw,
            textureLoad(poolOld,j+vec2i(2,0),0).zw,
            textureLoad(poolOld,j+vec2i(3,0),0).zw,f.x);
    }
    return interpolate(lines[0],lines[1],lines[2],lines[3],f.y);
}

// Surface velocity (world x,z), fractional foam cover and young foam.
// The latter drains faster. A raft only remains bright when it is
// continually replenished by a breaker or the air escaping the plume.
@compute @workgroup_size(8,8)
fn carryFoam(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    let wet=textureLoad(shore,i,0).x;
    // Store the substep counter in a corner outside the wet region.
    // Run on solver time even when several substeps share one frame.
    let tick=(u32(textureLoad(origins,vec2i(0),0).x)+1u)%24u;
    if(all(i==vec2i(0))){
        textureStore(departure,i,vec4f(f32(tick),0.,0.,0.));
        textureStore(poolNext,i,vec4f(0.));
        return;
    }
    if(wet<0.003){
        textureStore(departure,i,vec4f(0.));
        textureStore(poolNext,i,vec4f(0.));
        return;
    }
    let cell=vec2f(i)+0.5;
    let size=vec2f(textureDimensions(poolOld));
    let st=cell/48.-vec2f(4.25,25.75);
    let dt=1./60.;
    let now=textureLoad(poolOld,i,0);
    let midpoint=textureSampleLevel(poolOld,linearClamp,(cell-24.*dt*now.xy)/size,0.).xy;
    let origin=clamp(cell-48.*dt*midpoint,vec2f(1.53),size-1.53);
    let carry=textureSampleLevel(poolOld,linearClamp,origin/size,0.);
    let foam=backtrace(origin);

    // Trace film coordinates along the same curved path as the air.
    // Displacements in metres preserve sub-millimetre precision in
    // half floats. Stagger the resets to bound distortion in eddies.
    let offset=textureSampleLevel(origins,linearClamp,origin/size,0.);
    let dxz=(origin-cell)/48.;
    let a=select(offset.xy+dxz,vec2f(0.),tick==0u);
    let b=select(offset.zw+dxz,vec2f(0.),tick==12u);
    textureStore(departure,i,vec4f(a,b));

    let delta=st-g.impact;
    let r=length(delta*vec2f(0.78,1.04));
    let axis=delta/(0.187+length(delta));
    let jet=impactFlux(st);
    let surge=plungeState(st);
    let time=g.eye.w;
    // Residual circulation down the long reach, turned at the banks.
    let curl=lod(st*0.133+vec2f(0.017,-0.056)*time,4,2.52);
    let desc=lod(st*0.264+0.078*curl.xy+vec2f(-0.027,-0.134)*time,0,3.29);
    let spiral=lod(st*0.319+vec2f(-0.027,-0.142)*time,4,3.08);
    let crossCurrent=vec2f(curl.y-0.5,0.5-curl.x)+0.76*vec2f(spiral.y-0.5,0.5-spiral.x);
    let drift=vec2f(0.039,0.223+0.19*ramp(-24.,-19.,st.y))+2.84*crossCurrent;
    let wheel=vec2f(axis.y,-axis.x)*(desc.x-0.5)*2.12;
    let returnFlow=axis*2.15/(1.+r*r*1.72)+0.31*jet.yz/(0.26+jet.x);
    let speed=drift+returnFlow+wheel/(1.+r*0.83);
    let dx=vec2i(1,0);
    let dz=vec2i(0,1);
    let east=textureLoad(poolOld,i+dx,0);
    let west=textureLoad(poolOld,i-dx,0);
    let north=textureLoad(poolOld,i+dz,0);
    let south=textureLoad(poolOld,i-dz,0);
    let mean=0.25*(east.xy+west.xy+north.xy+south.xy);
    var u=mix(carry.xy,mean,0.131);
    u=mix(u,speed,dt*(5.17+7.13*ramp(1.7,0.,r)));
    if(r<2.74){
        let e=vec2f(0.037,0.);
        let slope=vec2f(plungeState(st+e).x-plungeState(st-e).x,
             plungeState(st+e.yx).x-plungeState(st-e.yx).x)/0.074;
        u-=dt*9.81*clamp(slope,vec2f(-1.3),vec2f(1.3));
    }
    // Reflect only the incoming component. Currents shear parallel to
    // the rock instead of pulling dry texels out into the stream.
    let normal=vec2f(textureLoad(shore,i+dx*3,0).r-textureLoad(shore,i-dx*3,0).r,
                     textureLoad(shore,i+dz*3,0).r-textureLoad(shore,i-dz*3,0).r);
    u-=normal*min(0.,dot(u,normal))/(0.053+dot(normal,normal));
    let compress=24.*(west.x-east.x+south.y-north.y);
    let twist=24.*(east.y-west.y+south.x-north.x);
    let crest=ramp(0.18,0.86,surge.y)*ramp(0.013,0.126,surge.x);
    let birth=(10.61*jet.w+2.78*jet.x+3.1*sq(surge.b)+5.6*crest)*ramp(2.51,0.87,r);
    let source=birth*clamp(0.81+1.87*(desc.g-0.5)+0.72*(curl.z-0.5),0.17,1.67);
    // Drainage thins the old films. They are most likely to break
    // under shear, long after leaving the band of aerated water.
    let old=sat(1.-foam.y/max(0.001,foam.x));
    let decay=0.176+0.267*desc.r+0.058*min(4.,abs(twist))+
        sq(old)*(0.461+0.166*min(3.,abs(twist)));
    let strain=0.93*clamp(compress,-4.74,5.34);
    let load=source+max(0.,strain)*foam.x;
    let cover=(foam.x+dt*load)/(1.+dt*(load+decay+max(0.,-strain)));
    let young=(foam.y+dt*source)/(1.+dt*(source+2.19));
    let sponge=ramp(0.,0.39,min(min(cell.x,cell.y),min(size.x-cell.x,size.y-cell.y))/48.);
    textureStore(poolNext,i,vec4f(u,cover,min(cover,young))*wet*sponge);
}

// Each sheet keeps the position and velocity of the breaking crest at
// launch. A later wave can overtake a splash, but cannot lift it in flight.
@compute @workgroup_size(8)
fn rebound(@builtin(global_invocation_id) id:vec3u){
    let k=i32(id.x);
    let seed=f32(k);
    let clock=splashClock(seed);
    let key=vec2f(0.273*seed,clock.x);
    let cycle=1.+f32(u32(clock.x)&1023u);
    let last=textureLoad(poolOld,vec2i(k,1),0);
    if(last.w==cycle){
        textureStore(poolNext,vec2i(k,0),textureLoad(poolOld,vec2i(k,0),0));
        textureStore(poolNext,vec2i(k,1),last);
        return;
    }

    // Reservoir sample the incident volume. Several sheets can radiate
    // from one heavy jet while a gap can pass without an ejection.
    var center=g.impact;
    var total=0.;
    for(var j=0;j<7;j++){
        let pair=key+7.13*f32(j);
        let q=g.impact+vec2f(1.19,0.87)*(vec2f(hash(pair+2.01),hash(pair+0.27))-0.5);
        let volume=impactFlux(q).x;
        total+=volume;
        if(volume>hash(pair+3.46)*total){center=q;}
    }
    let hit=impactFlux(center);
    let water=hit.yz/max(0.013,hit.x);
    let axis=dir(seed*gold+1.81*(hash(key+9.1)-0.5));
    let lip=center+(0.128+0.281*hash(key+6.6))*axis;
    let wave=plungeState(lip);
    let raft=foamState(lip);
    let eddy=lod(lip*0.428+0.13*key,4,3.54).xyz-0.5;
    let rush=ramp(0.03,1.77,hit.x)+0.34*sq(sat(wave.y));
    let head=sqrt(19.62*max(0.,g.lipHeight-wave.x));
    let outward=axis*(0.054+0.073*hash(key+1.89)+0.029*rush);
    let drift=head*(outward+0.042*eddy.xy)+0.141*water+0.238*raft.xy;
    let up=head*(0.098+0.091*hash(key+0.143)+0.065*rush+0.044*eddy.z)
        +0.34*clamp(wave.y,-0.48,1.18);
    let power=ramp(0.014,0.63,total)*wave.a*(0.53+0.47*ramp(0.06,0.74,hit.x));
    let p=vec3f(lip.x,wave.x,lip.y);
    textureStore(poolNext,vec2i(k,0),vec4f(p,power));
    textureStore(poolNext,vec2i(k,1),vec4f(drift.x,up,drift.y,cycle));
}

// One workgroup follows the material coordinates of one free rim.
// Integrate from launch to the present age instead of advancing with
// the display clock. Every fan has the same history on a camera cut.
var<workgroup> strand:array<vec4f,256>;
var<workgroup> motion:array<vec4f,256>;
var<workgroup> stock:array<vec2f,256>;
var<workgroup> retain:array<f32,32>;
var<workgroup> crests:array<f32,256>;
var<workgroup> sites:array<f32,32>;
var<workgroup> nSites:u32;

// Adjacent weights add to one, including the two partial intervals
// beyond the outermost peaks.
fn shareRim(i:u32,at:f32)->f32{
    if(at<sites[i]){
        if(i==0u){return 1.;}
        return ramp(sites[i-1u],sites[i],at);
    }
    if(i+1u==nSites){return 1.;}
    return ramp(sites[i+1u],sites[i],at);
}

@compute @workgroup_size(256)
fn capillarity(@builtin(workgroup_id) group:vec3u,@builtin(local_invocation_index) i:u32){
    let seed=f32(group.x);
    let u=2.*f32(i)/255.-1.;
    let free=freeFan(seed,u,0.);
    let origin=vec3f(g.impact.x,0.,g.impact.y);
    let acceleration=vec3f(0.,-9.81,0.);
    let to=vec2i(i32(i),i32(group.x));
    let left=max(1u,i)-1u;
    let right=min(255u,i+1u);
    // A material interval is much smaller than the thickness at
    // release. Average the launch impulse over that thickness.
    var end=vec4f(free.p-origin,free.age);
    var speed=vec4f(free.velocity,free.finger);
    for(var j=0;j<7;j++){
        strand[i]=end;
        motion[i]=speed;
        workgroupBarrier();
        end=0.5*end+0.25*(strand[left]+strand[right]);
        speed=0.5*speed+0.25*(motion[left]+motion[right]);
        workgroupBarrier();
    }
    // The local maxima of the launch corrugation seed the surviving
    // beads. Keep them in material coordinates so a moving camera or a
    // longer frame cannot reassign a bead to a different part of a fan.
    crests[i]=speed.w;
    workgroupBarrier();
    if(i==0u){
        var count=0u;
        for(var j=1u;j<255u;j++){
            let a=crests[j-1u];
            let b=crests[j];
            let c=crests[j+1u];
            if(b>=a && b>c){
                // Quadratic fit locates a crest between samples.
                let at=f32(j)+0.5*(c-a)/max(1e-7,2.*b-a-c);
                if(count<32u){
                    sites[count]=at;
                    count++;
                }
            }
        }
        if(count==0u){sites[0]=127.5;}
        nSites=max(1u,count);
    }
    workgroupBarrier();
    let age=end.w;
    let born=splashClock(seed).y-age;
    let t=max(0.,min(0.188,splashClock(seed).y));
    let step=t/64.;
    let initial=free.radius;
    let material=0.254/255.;
    let floorLength=0.86*material;
    var v=speed.xyz-acceleration*age;
    var p=end.xyz-age*(v+0.5*acceleration*age);
    var growth=0.;
    var radius=initial;
    // In a liquid cylinder surface tension provides a restoring force
    // per unit mass of sigma * curvature / (rho * radius). Update
    // the radius from local arclength so stretching thins the thread.
    // The short-wave cutoff is the material spacing of the solver.
    for(var j=0;j<64;j++){
        let local=step*f32(j)-born;
        let dt=clamp(local+step,0.,step);
        let wet=ramp(-0.003,0.008,local);
        strand[i]=vec4f(p,wet);
        motion[i]=vec4f(v,0.);
        workgroupBarrier();
        let a=strand[left];
        let b=strand[right];
        let va=motion[left].xyz;
        let vb=motion[right].xyz;
        workgroupBarrier();
        let dl=a.xyz-p;
        let dr=b.xyz-p;
        let l=sqrt(dot(dl,dl)+sq(floorLength));
        let r=sqrt(dot(dr,dr)+sq(floorLength));
        let lengthScale=0.5*(l+r);
        radius=initial*sqrt(material/lengthScale);
        let capillary=sqrt(998.*radius*radius*radius/0.072);
        growth+=dt/max(0.001,capillary);
        let attached=wet*min(a.w,b.w)*ramp(5.3,1.3,growth);
        let tension=0.072/(998.*radius*lengthScale)*(dl/l+dr/r);
        let damping=(va+vb-2.*v)*min(74.,0.116/lengthScale);
        let force=acceleration+attached*(tension+damping);
        p+=dt*(v+0.5*dt*force);
        v+=dt*force;
    }
    // Once the necks have separated, the beads continue freely.
    let extra=clamp(age+born-t,0.,age);
    p+=extra*(v+0.5*extra*acceleration);
    v+=extra*acceleration;
    // Average over the width of the strand. Knots are material
    // samples, not independent drops. Unresolved bends are shorter
    // than one cross section, even when the thread has separated.
    for(var j=0;j<5;j++){
        strand[i]=vec4f(p,0.);
        motion[i]=vec4f(v,0.);
        workgroupBarrier();
        p=0.5*p+0.25*(strand[left].xyz+strand[right].xyz);
        v=0.5*v+0.25*(motion[left].xyz+motion[right].xyz);
        workgroupBarrier();
    }
    strand[i]=vec4f(p,0.);
    workgroupBarrier();
    let dl=distance(p,strand[left].xyz);
    let dr=distance(p,strand[right].xyz);
    let extent=max(0.81,0.5*(dl+dr)/material);
    let separation=max(dl,dr)/material;
    radius=initial*inverseSqrt(extent);
    growth+=extra/max(0.001,sqrt(998.*radius*radius*radius/0.072));
    let unstable=ramp(0.76,3.23,growth);
    let amplitude=speed.w;
    let bead=clamp(0.93+0.51*amplitude+unstable*(2.37*amplitude-1.11),0.,2.01);
    let falloff=ramp(0.995,0.637,abs(u));
    let thread=ramp(11.9,4.7,separation);
    let neck=min(0.0061,radius*bead)*falloff*sqrt(free.power)*thread;
    let coherence=mix(1.,ramp(0.12,1.14,bead),unstable)*ramp(18.,5.3,separation);
    // Collect the liquid excluded by a pinching neck. The volume of
    // an interval divided by pi is length * radius^2. Overlapping
    // windows partition the initial mass continuously between drops.
    let supplied=material*sq(initial*falloff)*free.power;
    let held=material*extent*sq(neck);
    workgroupBarrier();
    strand[i]=vec4f(p,supplied);
    motion[i]=vec4f(v,held);
    stock[i]=vec2f(free.power,max(unstable,1.-thread));
    workgroupBarrier();
    if(i<nSites){
        var center=vec3f(0.);
        var momentum=vec3f(0.);
        var release=vec2f(0.);
        var mass=0.;
        var used=0.;
        var low=0u;
        var high=255u;
        if(i>0u){low=u32(sites[i-1u]);}
        if(i+1u<nSites){high=u32(ceil(sites[i+1u]));}
        for(var j=low;j<=high;j++){
            let w=shareRim(i,f32(j));
            let amount=strand[j].w*w;
            center+=strand[j].xyz*amount;
            momentum+=motion[j].xyz*amount;
            release+=stock[j]*amount;
            used+=motion[j].w*w;
            mass+=amount;
        }
        let inv=1./max(1e-18,mass);
        release*=inv;
        // Limit the thickness of a stretched thread, then transfer
        // all remaining volume to its drop. V/pi = 4r^3/3.
        let displaced=max(0.,mass-used)*ramp(0.,0.74,release.y);
        let heldMass=min(1.37*used,mass-displaced);
        let loss=max(0.,mass-heldMass);
        let drop=pow(0.75*loss,1./3.);
        // Orientation of the neck and its equivalent full-size sphere
        // drive the drop's free oscillation after separation. Use the
        // undivided mass for the clock so it stays stable as water moves.
        let axis=normalize(strand[high].xyz-strand[low].xyz+vec3f(1e-8));
        let full=pow(0.75*mass,1./3.);
        textureStore(poolNext,to+vec2i(32,256),vec4f(axis,full));
        retain[i]=heldMass/max(1e-18,used);
        textureStore(poolNext,to+vec2i(0,256),vec4f(center*inv,release.x));
        textureStore(poolNext,to+vec2i(256,256),vec4f(momentum*inv,drop));
    }else if(i<32u){
        textureStore(poolNext,to+vec2i(32,256),vec4f(0.));
        textureStore(poolNext,to+vec2i(0,256),vec4f(0.));
        textureStore(poolNext,to+vec2i(256,256),vec4f(0.));
    }
    workgroupBarrier();
    var k=0u;
    while(k+1u<nSites && sites[k+1u]<=f32(i)){k++;}
    let stretch=mix(retain[min(nSites-1u,k+1u)],retain[k],shareRim(k,f32(i)));
    let thickness=neck*sqrt(stretch);
    // Keep coordinates near zero for half precision. The second pair
    // of planes carries deviations from free flight into the sheet.
    textureStore(poolNext,to,vec4f(p,free.power));
    textureStore(poolNext,to+vec2i(256,0),vec4f(v,thickness));
    textureStore(poolNext,to+vec2i(0,128),vec4f(p-(free.p-origin),coherence));
    textureStore(poolNext,to+vec2i(256,128),vec4f(v-free.velocity,unstable));
}

// The shallow-water solve carries air through the full depth. Bubbles
// reaching the free surface behave differently. They run ahead on the
// faster skin, linger in recirculation zones and thin out as a train
// of breaking waves spreads into the pool. Store velocity in world
// coordinates, fractional cover and the short-lived young white foam.
fn clearance(st:vec2f)->f32{
    let bank=channelShore(st);
    return bank.x-bank.y;
}
@compute @workgroup_size(8,8)
fn riffles(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    let cell=vec2f(i)+0.5;
    let size=vec2f(textureDimensions(poolOld));
    let st=riffleOrigin+cell.yx/riffleScale;
    let bed=channelShore(st);
    let depth=bed.x-bed.y;
    let wet=ramp(-0.034,0.043,depth);
    if(wet<0.003){textureStore(poolNext,i,vec4f(0.));return;}
    let dt=1./60.;
    let flow=channelState(st);
    let speed=length(flow.yz);
    let now=textureLoad(poolOld,i,0);
    let halfStep=(cell-now.yx*riffleScale*(0.5*dt))/size;
    let midpoint=textureSampleLevel(poolOld,linearClamp,halfStep,0.);
    let origin=clamp(cell-riffleScale*dt*midpoint.yx,vec2f(1.51),size-1.51);
    let drift=textureSampleLevel(poolOld,linearClamp,origin/size,0.).xy;
    let film=backtrace(origin);
    // Central differences on the surface current. Columns are z and
    // rows are x here. Converging currents compress existing patches.
    let dx=vec2i(0,1);
    let dz=vec2i(1,0);
    let east=textureLoad(poolOld,i+dx,0);
    let west=textureLoad(poolOld,i-dx,0);
    let north=textureLoad(poolOld,i+dz,0);
    let south=textureLoad(poolOld,i-dz,0);
    let mean=0.25*(east.xy+west.xy+north.xy+south.xy);
    let compress=0.5*riffleScale*(west.x-east.x+south.y-north.y);
    let twist=0.5*riffleScale*(east.y-west.y+south.x-north.x);
    let d=vec2f(0.056,0.);
    let slope=vec2f(riverHeight(st+d)-riverHeight(st-d),
                    riverHeight(st+d.yx)-riverHeight(st-d.yx))/(2.*d.x);
    let jump=dot(slope,flow.yz);
    let froude=speed*inverseSqrt(9.81*max(0.029,depth));
    let broken=ramp(0.62,1.56,froude);
    let roller=ramp(0.033,0.44,jump)*ramp(0.17,0.72,speed);
    let vorticity=sat(0.053*abs(twist));
    let time=g.eye.w;
    let roll=lod(st*0.244+time*vec2f(0.019,0.131),4,2.1);
    let boil=lod(st*0.577+time*vec2f(-0.072,0.472),4,3.8);
    let streak=lod(st*0.586+roll.xy*0.19+time*vec2f(0.028,0.31),0,3.2);
    let across=vec2f(roll.y-0.5,0.5-roll.x)+0.68*vec2f(boil.y-0.5,0.5-boil.x);
    let shear=0.24+0.83*flow.w+0.32*broken+0.38*vorticity;
    let skin=flow.yz*(1.08+0.22*ramp(0.18,0.84,depth))+0.81*across*shear;
    var u=mix(mix(drift,mean,0.154),skin,dt*(7.2+5.64*speed));
    if(depth<0.21){
        let n=vec2f(clearance(st+d)-clearance(st-d),clearance(st+d.yx)-clearance(st-d.yx));
        let turn=ramp(0.21,0.064,depth);
        u-=turn*n*min(0.,dot(u,n))/(0.0007+dot(n,n));
    }
    // Air escapes rapidly from a shallow hydraulic jump. Subsequent
    // convergence packs the bubbles into lines. A diverging current
    // opens clear holes, even in water with a high entrained fraction.
    let strain=0.69*clamp(compress,-6.14,6.45);
    let burst=(3.76*roller+0.29*max(0.,compress-2.7))*ramp(0.14,0.63,speed);
    let supply=2.86*sq(flow.w)+flow.w*(1.41*broken+1.79*vorticity+burst);
    let source=supply*clamp(0.93+2.17*(streak.r-0.5)+0.82*(boil.b-0.5),0.097,1.92);
    let decay=0.28+0.32*streak.g+0.35*film.y+0.45*vorticity;
    let load=source+max(0.,strain)*film.x;
    let cover=(film.x+dt*load)/(1.+dt*(load+decay+max(0.,-strain)));
    let young=(film.y+dt*source)/(1.+dt*(source+1.75));
    let rim=min(cell,size-cell);
    let edge=ramp(0.,9.,min(rim.x,rim.y));
    textureStore(poolNext,i,vec4f(u,cover,min(cover,young))*wet*edge);
}
