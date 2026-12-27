// Wrap each drifting pattern in two phases so the velocity field can turn
// without shearing texture coordinates further every second.
fn transport(st:vec2f,vel:vec2f,t:f32,scale:vec2f,layer:i32,level:f32)->vec4f{
    let a=fract(t)-0.5;
    let b=fract(t+0.5)-0.5;
    let first=lod((st-vel*a)*scale,layer,level);
    let second=lod((st-vel*b)*scale+0.5,layer,level);
    return mix(first,second,abs(a)*2.);
}
// The meshed surface and the airborne drops sample these same crests.
fn feederLevel(st:vec2f)->f32{
    let current=feederState(st);
    let shortWave=feederWaves(st);
    let wave=transport(st,current.yz*0.473,2.1*g.eye.w,vec2f(0.96,0.64),4,2.);
    let ridge=transport(st,current.yz*0.37,2.62*g.eye.w,vec2f(0.76,0.81),5,1.4);
    let energy=min(1.,0.27*length(current.yz)+0.87*current.w);
    let height=0.082*(wave.b-0.49)+0.082*(ridge.r-0.5)+0.029*(ridge.g-0.5);
    return current.x+energy*height+shortWave.x;
}
fn riffleLevel(st:vec2f)->f32{
    let current=channelState(st);
    let speed=length(current.yz);
    let force=ramp(7.23,9.3,st.y)*ramp(0.12,1.3,speed);
    let roll=transport(st,current.yz*0.497,1.98*g.eye.w,vec2f(0.42,0.31),4,3.8);
    let churn=transport(st,current.yz*0.31,2.71*g.eye.w,vec2f(0.552,0.461),5,3.9);
    let energy=0.08+min(1.04,0.23*speed+0.92*current.w);
    let swell=0.115*(roll.z-0.49)+0.119*(churn.r-0.51)+0.043*(churn.g-0.52);
    return riverHeight(st)+force*energy*swell;
}
// Cubic reconstruction of both wave bands. Slope continuity matters
// for the reflection because the glitter path magnifies tiny tilts.
fn shelfBands(st:vec2f)->vec4f{
    let cell=(st+vec2f(3.25,2.))*48.;
    let reach=min(cell,vec2f(288.,576.)-cell);
    let fade=ramp(3.,29.,min(reach.x,reach.y));
    if(fade==0.){return vec4f(0.);}
    let px=cell-0.5;
    let u=fract(px);
    let v=1.-u;
    let a=v*v*v/6.;
    let d=u*u*u/6.;
    let s=a+(4.-6.*u*u+3.*u*u*u)/6.;
    let base=floor(px)+vec2f(0.5,3072.5);
    let size=vec2f(textureDimensions(torrent));
    let lo=(base-a/s)/size;
    let hi=(base+1.+d/(1.-s))/size;
    let bl=textureSampleLevel(torrent,linearClamp,lo,0.);
    let br=textureSampleLevel(torrent,linearClamp,vec2f(hi.x,lo.y),0.);
    let tl=textureSampleLevel(torrent,linearClamp,vec2f(lo.x,hi.y),0.);
    let tr=textureSampleLevel(torrent,linearClamp,hi,0.);
    return mix(mix(tr,tl,s.x),mix(br,bl,s.x),s.y)*fade;
}
fn swellHeight(st:vec2f)->f32{
    let t=g.eye.w;

    let delta=st-g.impact;
    let d=length(delta);
    let a=lod(st*vec2f(0.086,0.19)+t*vec2f(0.002,-0.047),3,0.74);
    let b=lod(st.yx*vec2f(0.133,0.118)+t*vec2f(0.027,0.011),0,1.3);
    let r=distance(st,g.wake.xz);
    let wake=sin(28.*(r-1.6*g.wake.y))*ramp(0.42,0.,abs(r-1.6*g.wake.y))*ramp(1.9,0.,g.wake.y);
    // Intersecting wave trains. Each travels with the capillary-gravity
    // dispersion relation, plus the much slower drift of the current.
    let q=st+vec2f(0.006,-0.064)*t+(a.xy+b.xy-1.)*vec2f(0.108,0.038);
    let swell=0.011*(a.x+b.x-1.)+0.0026*sin(dot(q,vec2f(-3.17,8.7))-9.53*t);
    let east=sin(dot(q,vec2f(19.15,10.94))-14.73*t+a.x*4.);
    let west=sin(dot(q,vec2f(-13.74,22.17))-16.03*t+b.r*5.6);
    let north=sin(dot(q,vec2f(-4.75,-33.5))-18.3*t-a.r*2.7);
    let crosswind=sin(dot(q,vec2f(36.8,-19.77))-20.35*t+b.x*3.7);
    let ripple=0.00116*east+0.00143*west+0.00106*north+0.00077*crosswind;
    let lee=0.33+0.59*ramp(0.26,0.71,a.r)+0.31*ramp(0.26,0.71,b.x);
    var height=(ripple*lee+swell*0.81)+wake*0.009;
    // The tongues of the upper riffle launch two bands of waves.
    if(st.y> -2. && st.y<9.36){
        let waves=shelfBands(st);
        let reach=ramp(-2.,1.16,st.y)*ramp(9.36,7.85,st.y);
        height+=dot(waves.xy,vec2f(0.931,1.173))*reach;
    }
    if(st.y< -14.){
        let wave=sin(15.*d-t*11.+2.8*a.x)+0.65*sin(9.3*d-t*8.6+2.7*b.x);
        height+=0.016*wave*exp(-d*0.55)*ramp(8.,6.,d);
        if(st.y< -19.35){
            let surge=plungeState(st);
            height+=surge.r;
            if(d<2.32){
                let energy=ramp(2.31,0.46,d)*surge.b;
                let front=delta*1.41/(0.18+d);
                let short=transport(st,front*0.26,t*2.6,vec2f(0.57),5,3.8);
                height+=energy*(0.109*(short.r-0.5)+0.062*(short.g-0.5));
            }
        }
    }
    return height;
}
fn gravityHeight(st:vec2f)->f32{
    return swellHeight(st)+ringWaves(st).z;
}
fn surfaceHeight(st:vec2f)->f32{
    // Resolve the longer capillary waves in the geometry as well as
    // the slope. The normal and the lens see the shorter waves too.
    return gravityHeight(st)+capillaries(st,vec2f(0.),0.034,0.,0.).z;
}
fn capillaries(st:vec2f,reach:vec2f,cone:f32,tangent:f32,t:f32)->vec3f{
    let ripple=lod(st*vec2f(0.34,0.53)+vec2f(0.022,-0.091)*g.eye.w,4,0.43+t*0.1);
    // Parasitic ripples grow on the steeper face of an incoming
    // gravity wave. The ratio of vertical velocity to angular frequency
    // estimates the orbital excursion carrying the shorter waves.
    let obstruction=(st-vec2f(0.293,3.187))*vec2f(0.663,0.549);
    let wavefront=shelfBands(st);
    let surge=exp(-0.86*dot(obstruction,obstruction));
    let reflected=exp(-dot(obstruction,obstruction))*ramp(-0.0026,0.0031,wavefront.x+wavefront.y);
    let lee=(0.36+1.07*ramp(0.29,0.72,ripple.w))*(1.+reflected*1.173+0.34*surge);
    let drift=vec2f(0.008,-0.064);
    let orbit=dot(wavefront.zw,vec2f(1./11.76,1./15.91));
    let q=st+0.0147*(ripple.rg-0.5)+vec2f(0.396,-1.)*orbit*surge;
    var capillary=vec3f(0.);
    for(var i=0;i<14;i++){
        let f=f32(i);
        let k=39.07*exp2(0.204*f);
        let kdir=dir(f*1.898+0.296*sin(f*3.64)+0.71);
        let omega=sqrt(9.81*k+7.25e-5*k*k*k);
        let phase=k*dot(q,kdir)+ripple.b*3.72+f*2.347
                 +g.eye.w*(k*dot(kdir,drift)-omega);
        let width=k*cone*(1.+0.47*tangent*abs(dot(kdir,reach)));
        let resolved=ramp(5.43,1.19,width);
        capillary+=vec3f(kdir*sin(phase),cos(phase)/k)*(0.0168-0.00058*f)*resolved;
    }
    let micro=(ripple.xy-0.5)*vec2f(0.071,0.063)*ramp(29.,5.,t);
    if(surge>0.001){
        // The small reflected waves at the point of the rock are
        // shorter than the resolved bands. The higher harmonic radiates
        // at twice the frequency of the incoming long wave.
        let delta=q-vec2f(0.421,2.723);
        let r=length(delta);
        let k=vec2f(26.11,55.12);
        let omega=sqrt(9.81*k+7.25e-5*k*k*k);
        let phase=k*r-omega*g.eye.w+vec2f(2.826,4.41)*ripple.xy;
        let width=k*cone*(1.+0.47*tangent*abs(dot(delta,reach))/(0.02+r));
        let short=vec2f(0.096,0.084)*surge*(1.-smoothstep(vec2f(1.19),vec2f(5.43),width));
        let slope=delta*(dot(sin(phase),short)/(0.02+r));
        capillary+=vec3f(slope,dot(cos(phase)/k,short));
    }
    return vec3f(micro,0.)+capillary*lee;
}
fn waterNormal(st:vec2f,t:f32)->vec3f{
    let r=0.006+t*0.00057;
    let sx=vec2f(r*0.5,0.);
    let sy=vec2f(0.,r*0.5);
    let slope=vec2f(swellHeight(st-sx)-swellHeight(st+sx),
                     swellHeight(st-sy)-swellHeight(st+sy))/r;
    // Each wave packet travels at its capillary-gravity phase speed.
    // The pixel footprint grows along the view ray at grazing angles,
    // resolving more of the cross-stream slopes than the radial ones.
    let incident=st-g.eye.xz;
    let reach=incident*inverseSqrt(0.0001+dot(incident,incident));
    let cone=t*1.155/g.res.y;
    let tangent=t/max(0.114*t,abs(g.eye.y));
    let rings=ringWaves(st).xy*ramp(0.015,0.003,cone*(1.+0.19*tangent));
    let slopes=slope+rings+capillaries(st,reach,cone,tangent,t).xy;
    return normalize(vec3f(slopes.x,1.,slopes.y));
}
fn packNormal(n:vec3f)->vec2f{
    let a=n.xy/(abs(n.x)+abs(n.y)+abs(n.z));
    return select((1.-abs(a.yx))*select(vec2f(-1.),vec2f(1.),a>=vec2f(0.)),a,n.z>=0.);
}
// Distance to the air/water boundary across the curved lens port.
// The same interface clips both kinds of scattering and the near field.
const portRadius=0.067;
const capillaryLength=0.002715;
fn rimHeight(d:vec3f)->vec2f{
    if(abs(g.eye.y)>=0.31){return vec2f(g.eye.y,0.);}
    let near=g.eye.xyz+d*portRadius;
    let h=near.y-gravityHeight(near.xz);
    if(abs(h)>0.013){return vec2f(h,0.);}
    // Integrate the same fine wave train used by the glints. This
    // matters on the lens even when a mesh interval spans a full wave.
    let point=near.xz;
    let ripple=capillaries(point,d.xz,0.,1.,0.).z;
    let pin=lod(d.xz*0.14+point*1.24+vec2f(0.005,-0.009)*g.eye.w,0,1.63);
    let pull=0.41+0.421*clamp(g.motion.y,-0.51,1.42);
    let local=pull+1.69*(pin.r-0.49)+1.04*(pin.g-0.5);
    let height=capillaryLength*clamp(local,0.043,1.387);
    let weight=ramp(0.013,0.007,abs(h));
    return vec2f(h-weight*(ripple+height),height);
}
fn mediumBoundary(d:vec3f)->f32{
    return rimHeight(d).x;
}
// In [2,4) a half float represents all 1024 combinations exactly.
// The lake instead carries its foam concentration in [0,1].
fn jetPhase(air:f32,fill:f32)->f32{
    return 2.+(round(air*31.)+32.*round(fill*31.))/512.;
}
fn jetMixture(phase:f32)->vec2f{
    let bits=u32((phase-2.)*512.);
    return vec2f(f32(bits&31u),f32(bits>>5u))/31.;
}
fn unpackNormal(a:vec2f)->vec3f{
    var n=vec3f(a,1.-abs(a.x)-abs(a.y));
    let t=max(-n.z,0.);
    n.x+=select(t,-t,n.x>=0.);
    n.y+=select(t,-t,n.y>=0.);
    return normalize(n);
}
