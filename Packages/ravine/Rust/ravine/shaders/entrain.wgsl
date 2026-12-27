// Semi-Lagrangian transport at 60 Hz. Gas rises relative to the mixture,
// which gains buoyancy as its density falls. Marching back along the
// characteristic lets the fastest part of the jet cross multiple cells.
@group(1) @binding(11) var wall:texture_3d<f32>;
@group(1) @binding(12) var predictor:texture_storage_3d<rgba16float,write>;
@group(1) @binding(13) var<storage,read_write> bubbles:array<Bubble>;

// Select a portion of the moving footprint in proportion to the
// incoming aerated flow. Short-lived inclusions are concentrated in
// the shear between the descending ropes and the water they displace.
fn captureAir(key:vec2f,dt:f32)->Bubble{
    var st=g.impact;
    var total=0.;
    var hit=vec4f(0.);
    for(var i=0;i<5;i++){
        let pair=key+vec2f(3.091,8.127)*f32(i);
        let offset=vec2f(hash(pair+1.29),hash(pair+2.86))-0.5;
        let q=g.impact+offset*vec2f(1.47,0.88);
        let flux=impactFlux(q);
        let weight=flux.x+2.38*flux.w;
        total+=weight;
        if(weight>hash(pair+6.78)*total){
            st=q;
            hit=flux;
        }
    }
    if(total<0.014){return Bubble(vec3f(0.),-dt,vec3f(0.),-1.,vec4f(0.),vec4f(0.));}
    let surface=plungeState(st);
    let d=max(0.,-surface.x);
    let heading=hit.yz/max(0.031,hit.x);
    let air=hit.w/max(0.053,hit.x);
    let speed=sqrt(19.62*(g.lipHeight+d))*(0.29+0.33*hash(key+9.87));
    let scatter=dir(6.283*hash(key+8.23))*hash(key+0.216);
    let depth=d+0.013+0.093*hash(key+0.712);
    let flow=heading+scatter*(1.17+2.6*air);
    let origin=st+flow*(depth-d)/speed;
    let radius=(0.000362+0.00153*sq(hash(key+4.57)))*clamp(0.846+0.54*air,0.83,1.26);
    return Bubble(vec3f(origin.x,-depth,origin.y),dt,vec3f(flow.x,-speed,flow.y),radius,vec4f(0.),vec4f(origin.x,-depth,origin.y,g.res.z));
}

// The leading capillary mode flattens a rising bubble into a
// spheroid. Slip sets the equilibrium shape. Integrate the damped
// oscillator in closed form because small bubbles ring much faster
// than the pressure field is updated.
fn evolveShape(b:Bubble,slip:vec3f,dt:f32)->vec4f{
    if(b.radius<0.00072){return vec4f(0.);}
    let previous=polarAxis(b);
    let r=b.radius;
    let weber=2.*998.*r*dot(slip,slip)/0.072;
    let bond=4.*998.*9.81*r*r/0.072;
    let stress=0.79*weber+0.189*bond;
    let forcing=0.517*stress/(stress+4.14)*ramp(0.00072,0.00189,r);
    let omega2=12.*0.072/(998.*r*r*r);
    let decay=0.242*sqrt(omega2)+4.8;
    let omega=sqrt(max(0.01,omega2-sq(decay)));
    let atten=exp(-decay*dt);
    let c=cos(omega*dt);
    let s=sin(omega*dt)/omega;
    let x=length(b.strain.xyz)-forcing;
    let speed=b.strain.w;
    let amplitude=forcing+atten*(x*c+(speed+decay*x)*s);
    let rate=atten*(speed*c-(omega2*x+decay*speed)*s);
    // Opposite axis directions are equivalent. Preserve handedness
    // through the reversal from a plunging jet to a rising bubble.
    let vector=slip+vec3f(0.,0.033,0.);
    let drive=vector*inverseSqrt(max(0.000001,dot(vector,vector)));
    let goal=select(-drive,drive,dot(previous,drive)>=0.);
    let axis=normalize(mix(previous,goal,1.-exp(-dt*(13.9+0.163*omega))));
    let free=amplitude>0. && amplitude<0.605;
    return vec4f(axis*clamp(amplitude,0.,0.605),select(0.,rate,free));
}

// Track the largest inclusions individually. These persist across
// frames, shedding their initial momentum to the water around them.
fn touchesSurface(b:Bubble)->bool{
    if(b.age<=0. || b.p.y< -0.317){return false;}
    // Project the oblate inclusion onto the vertical. It can reach
    // the local surface while its centre is still below the trough.
    let polar=polarRatio(b);
    let extent=b.radius*pow(polar,-1./3.)*sqrt(1.-(1.-sq(polar))*sq(polarAxis(b).y));
    return b.p.y+extent>=surfaceHeight(b.p.xz);
}
fn follow(slot:u32){
    let b=bubbles[slot];
    let seed=f32(slot);
    let time=g.eye.w;
    let dt=1./60.;
    let fine=slot>=largeBubbles;
    if(b.age<=0. || touchesSurface(b) || b.age>bubbleLife(slot)){
        if(b.radius==0.){
            // Stagger the initial generation over the first second.
            bubbles[slot]=Bubble(vec3f(0.),-hash(vec2f(seed,49.)),vec3f(0.),-1.,vec4f(0.),vec4f(0.));
        }else if(b.age< -dt){
            bubbles[slot].age+=dt;
        }else if(slot>=primaryBubbles){
            bubbles[slot]=captureAir(vec2f(seed,time),dt);
        }else{
            let key=vec2f(seed,time);
            let roll=hash(key);
            let large=0.00087+0.0061*sq(roll)+0.0061*pow(hash(key+7.),14.);
            let radius=select(large,0.000554+0.00219*sq(roll)+0.00039*hash(key+7.),fine);
            let x=(hash(key+12.)-0.5)*select(1.13,0.99,fine);
            let spill=launch(x,time-g.flightTime);
            let feed=spill.water;
            let rim=hash(key+5.67);
            let scatter=dir(6.283*hash(key+3.1))*rim;
            let spread=select(0.087+0.49*pow(rim,5.),0.058+0.26*sq(rim),fine);
            let center=g.brink+vec2f(x*g.lipWidth,0.)+g.flightTime*feed.yz+spread*scatter;
            let sink=select(0.047,0.018,fine)+0.063*hash(key+21.);
            let level=min(0.,surfaceHeight(center));
            let p=vec3f(center.x,level-sink,center.y);
            let v=vec3f(feed.y+2.68*scatter.x,-2.16-4.1*hash(key+6.),feed.z+2.91*scatter.y);
            bubbles[slot]=Bubble(p,dt,v,radius*sqrt(spill.rate/0.331),vec4f(0.),vec4f(p,g.res.z));
        }
        return;
    }
    let field=flowAt(b.p+0.5*dt*b.v);
    let margin=min(b.p-basinOrigin,basinOrigin+basinSize-b.p);
    let current=ramp(0.013,0.27,min(min(margin.x,margin.z),b.p.y-basinOrigin.y));
    let size=ramp(0.001,0.008,b.radius);
    let eddy=cloud(b.p*1.41+vec3f(0.064,0.28,-0.19)*time);
    let axis=dir(4.79*seed+0.74*b.age);
    let lift=min(0.138,136.*b.radius)+0.19*sqrt(size);
    let wiggle=axis*(0.059+0.19*size)*sin(34.*b.age+seed);
    let slip=vec3f(wiggle.x,lift,wiggle.y);
    var carrying=(field.xyz+(eddy.xyz-0.5)*(1.16+4.17*field.w))*current;
    let exit=ramp(-22.15,-21.39,b.p.z);
    if(exit>0.){
        // The large eddies below the aerated plume empty into the
        // downstream reach. Continue the shallow flow under the surface,
        // retaining turbulent dispersion while inclusions rise out.
        let u=foamState(b.p.xz).xy;
        let wave=cloud(b.p*0.571+vec3f(-0.031,0.07,-0.178)*time);
        let xz=mix(vec2f(0.019,0.283),u,ramp(-2.87,-0.13,b.p.y));
        let turn=(wave.xyz-0.5)*vec3f(1.61,1.33,1.21)+(eddy.xyz-0.5)*0.84;
        let drift=vec3f(xz.x,0.,xz.y)+turn+slip.y*0.16*vec3f(axis.x,0.,axis.y);
        carrying=mix(carrying,drift,exit);
    }
    let u=carrying+slip;
    let velocity=mix(b.v,u,select(0.47-0.23*size,0.66,fine));
    let pos=b.p+0.5*dt*(b.v+velocity);
    let wet=textureSampleLevel(wall,linearClamp,(pos-basinOrigin)/basinSize,0.).x;
    // Large, strongly deformed inclusions fragment in the shear layer.
    // The gas field accounts for the finer unresolved fragments.
    let relative=b.v-u;
    let weber=2.*b.radius*998.*dot(relative,relative)/0.072;
    let fragment=ramp(5.8,28.6,weber)*ramp(0.0022,0.008,b.radius);
    // The equivalent spherical radius follows hydrostatic pressure.
    // The deformation below preserves the resulting gas volume.
    let oldPressure=101325.-9790.*min(0.,b.p.y);
    let newPressure=101325.-9790.*min(0.,pos.y);
    let radius=b.radius*exp(-dt*1.03*fragment)*pow(oldPressure/newPressure,1./3.);
    let strain=evolveShape(b,velocity-carrying,dt);
    bubbles[slot]=Bubble(pos,select(0.,b.age+dt,wet>0.54),velocity,radius,strain,vec4f(previousCenter(b),g.res.z));
}

// At the surface an inclusion leaves a cap. A breaking crest can
// also create a cap directly. Let these drift with the surface flow
// until drainage thins the film and the bubble bursts.
fn followCap(slot:u32,b:Bubble){
    let c=bubbles[slot];
    let key=vec2f(f32(slot),g.eye.w);
    let dt=1./60.;
    let emerging=touchesSurface(b);
    var st=c.p.xz;
    var age=c.age+dt;
    var radius=c.radius;
    var v=c.v.xz;
    if(emerging || age>=1. || radius<=0.){
        let axis=dir(6.283*hash(key+0.27));
        let rim=0.186+0.74*hash(key+2.227);
        let center=g.impact+vec2f(1.181,0.84)*axis*rim;
        st=select(center,b.p.xz,emerging);
        radius=select(0.00118+0.0028*sq(hash(key+1.93)),b.radius,emerging);
        age=select(0.,hash(key+1.87)*0.81,c.radius==0.);
        v=select(axis*0.68,b.v.xz,emerging);
    }
    let run=foamState(st);
    v=mix(v,run.xy,0.286);
    st+=dt*v;
    let surge=plungeState(st);
    let h=surfaceHeight(st);
    let shear=0.318*abs(surge.g)+0.58*ramp(0.002,0.008,radius);
    let drainage=0.61+0.74*hash(vec2f(f32(slot),0.198))+shear;
    let life=age+dt*(drainage-1.);
    let activeFoam=surge.a*ramp(0.091,0.481,0.32*surge.b+0.73*run.b+0.62*surge.r);
    let p=vec3f(st.x,h,st.y);
    let prior=select(previousCenter(c),p,age<=dt);
    bubbles[slot]=Bubble(p,life,vec3f(v.x,activeFoam,v.y),radius,vec4f(0.),vec4f(prior,g.res.z));
}
@compute @workgroup_size(4,4,4)
fn entrain(@builtin(global_invocation_id) id:vec3u){
    let dims=textureDimensions(waterVolume);
    let slot=id.x+dims.x*(id.y+dims.y*id.z);
    let count=arrayLength(&bubbles)-largeBubbles;
    if(slot<largeBubbles){followCap(slot+count,bubbles[slot]);}
    for(var j=slot;j<count;j+=dims.x*dims.y*dims.z){follow(j);}
    let i=vec3i(id);
    let open=textureLoad(wall,i,0).x;
    if(open<0.003){textureStore(predictor,i,vec4f(0.));return;}
    let p=basinOrigin+(vec3f(id)+0.5)/16.;
    let dt=1./60.;
    let q=textureLoad(waterVolume,i,0);
    let midpoint=flowAt(p-0.5*dt*q.xyz);
    let origin=p-dt*midpoint.xyz;
    let advected=flowAt(origin);
    let slip=vec3f(0.,0.235+0.142*advected.w,0.);
    let gas=flowAt(origin-dt*slip).w;
    let time=g.eye.w;
    let curl=cloud(p*0.68+vec3f(0.091,0.24,-0.077)*time).xyz-0.5;
    // Feed unresolved turbulent energy back into the jet shear layer.
    // The following projection suppresses divergent forcing.
    let swirl=cloud(p*0.415+vec3f(0.073,-0.13,0.091)*time).brg-0.5;
    var u=advected.xyz*0.978+(curl+0.57*swirl)*(0.012+1.09*sqrt(gas));
    u.y+=dt*7.9*gas;
    var fraction=gas*0.979;
    if(p.y> -0.17){
        // Feed the same ballistic sheet that drives the pressure waves.
        // Delay injection by the flight from the weir to the pool.
        let arrival=impactFlux(p.xz+0.073*curl.xz);
        let swell=plungeState(p.xz);
        let power=(1.-exp(-1.54*arrival.x))*ramp(-0.169,-0.038,p.y);
        let speed=sqrt(19.62*max(0.,g.lipHeight-swell.x));
        let feed=arrival.yzw/max(0.012,arrival.x);
        let incoming=vec3f(feed.x,-speed,feed.y);
        let inertia=0.46+0.218*feed.z+0.364*curl.g;
        u=mix(u,incoming*inertia+curl*1.29,0.69*power);
        let edge=length((p.xz-g.impact)*vec2f(0.7,1.05));
        let axis=(p.xz-g.impact)/(edge+0.18);
        let boil=vec3f(axis.x,0.41*swell.y,axis.y+0.19);
        u+=0.073*boil*ramp(1.34,0.36,edge)*(1.-power)*swell.z;
        let white=sat(0.09+0.35*swell.z+0.274*feed.z+0.62*curl.g);
        fraction=mix(fraction,white,power);
        // Large bubbles escape on the return to the free surface.
        fraction*=1.-0.36*ramp(-0.143,0.,p.y)*ramp(-0.13,0.18,u.y);
    }
    let edge=min(p-basinOrigin,basinOrigin+basinSize-p);
    let relax=ramp(0.,0.32,min(min(edge.x,edge.z),p.y-basinOrigin.y));
    textureStore(predictor,i,vec4f(u,fraction)*open*(0.69+0.31*relax));
}
