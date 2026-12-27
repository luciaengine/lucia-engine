struct WaterVertex {
    @location(0) p:vec3f,
    @location(1) n:vec4f,
    @location(2) tint:vec4f,
    @location(3) uv:vec2f,
}
struct Jet {
    @builtin(position) pos:vec4f,
    @location(0) p:vec3f,
    @location(1) n:vec3f,
    @location(2) param:vec4f,
    @location(3) fold:vec3f,
    @location(4) volume:f32,
    @location(5) velocity:vec3f,
}
fn waterClip(p:vec3f)->vec4f{
    if(g.light.w==4.){return windowClip(p);}
    return g.vp*vec4f(p,1.);
}
fn ligament(a:WaterVertex,spill:Spill,age:f32,born:f32)->Jet{
    let flow=spill.water;
    let seed=a.tint.g;
    let material=vec2f(3.21*seed,-0.81*born);
    let thread=lod(material,0,3.72);
    let eddy=lod(material*1.52+0.13*thread.rg,4,3.94);
    let speed=length(vec2f(flow.z,0.21+9.81*age));
    let rest=0.02*a.tint.b;
    let nozzle=rest*clamp(sqrt(spill.rate/0.331),0.59,1.26);
    let contracted=nozzle*sqrt(flow.z/speed);
    // A capillary instability grows as the accelerating stream thins.
    // The initial wavelength is about nine radii. Its phase rides with
    // each material point, through pinch-off into a train of long drops.
    // Keep the carrier frequency independent of the instantaneous
    // gauge reading. Multiplying a noisy frequency by absolute time
    // would drive the phase error up as long as the scene runs.
    let frequency=min(71.,g.jetSpeed/(9.*rest));
    let phase=born*(2.*pi*frequency)+13.*seed+9.6*thread.r+4.*eddy.b
            +2.14*clamp(spill.rate/0.331-1.,-0.42,0.42);
    let wave=sin(phase);
    let timeScale=sqrt((998./0.072)*pow(mix(nozzle,contracted,0.62),3.));
    let breakup=ramp(0.44,4.7,age/timeScale);
    let neck=0.74*(thread.g-0.5)+0.49*(eddy.b-0.5)+0.31*wave+0.09*sin(1.63*phase);
    let intact=ramp(-0.54+0.51*breakup,0.31,neck);
    let radius=contracted*clamp(0.91+1.43*neck,0.004,1.58)*mix(1.,intact,breakup);
    let v=normalize(vec3f(flow.y, -0.21-9.81*age, flow.z));
    let across=normalize(cross(v,vec3f(0.,1.,0.)));
    let up=cross(across,v);
    let local=a.n.x*across+a.n.z*up;
    let bend=(0.026+0.146*age)*(thread.xy-0.5)+0.058*age*(eddy.xy-0.5)
        +contracted*0.49*vec2f(cos(phase*0.49),wave);
    let p=a.p+vec3f(flow.y*age,flow.x-g.lipHeight,(flow.z-g.jetSpeed)*age)
        +across*bend.x+up*bend.y+local*radius;
    let n=normalize(local+v*(0.89*cos(phase)+0.89*(eddy.r-0.5)));
    return Jet(waterClip(p),p,n,vec4f(a.uv.x,age,seed,0.),vec3f(intact,neck,radius),spill.rate,
        vec3f(flow.y,-0.21-9.81*age,flow.z));
}
// Use the trajectory and thickness of the solved rim, including
// the local loss of mass as a neck opens between two drops.
fn leadingEdge(a:WaterVertex,seed:f32,u:f32)->Jet{
    let i=i32(round(255.*a.uv.x));
    let j=rimRow+i32(seed);
    let point=textureLoad(torrent,vec2i(i,j),0);
    let state=textureLoad(torrent,vec2i(i+256,j),0);
    let lo=textureLoad(torrent,vec2i(max(0,i-1),j),0).xyz;
    let hi=textureLoad(torrent,vec2i(min(255,i+1),j),0).xyz;
    let tangent=normalize(hi-lo+vec3f(0.000002));
    let axis=normalize(cross(state.xyz,tangent)+vec3f(0.00001));
    let normal=normalize(a.n.x*axis+a.n.z*cross(tangent,axis));
    let p=point.xyz+vec3f(g.impact.x,0.,g.impact.y)+normal*state.w;
    return Jet(waterClip(p),p,normal,vec4f(u,0.,seed/127.,3.),
        vec3f(point.w,0.,state.w),0.,state.xyz);
}
fn pinchDrop(a:WaterVertex,seed:f32)->Jet{
    let i=i32(round(31.*a.uv.x));
    let j=rimRow+256+i32(seed);
    let point=textureLoad(torrent,vec2i(i,j),0);
    let state=textureLoad(torrent,vec2i(i+256,j),0);
    let center=point.xyz+vec3f(g.impact.x,0.,g.impact.y);
    let n=normalize(a.n.xyz);
    let neck=textureLoad(torrent,vec2i(i+32,j),0);
    let axis=normalize(neck.xyz+vec3f(0.00001));
    // The quadrupole mode of a free drop oscillates at
    // omega^2 = 8 sigma / (rho r^3). Its initial stretch follows
    // the axis of the severed neck. Both transverse radii shrink
    // as the longitudinal radius grows, conserving volume.
    let r=max(0.00142,neck.w);
    let omega=sqrt(8.*0.072/(998.*r*r*r));
    let age=max(0.,splashClock(seed).y-3.17/omega);
    let shape=exp(0.434*cos(omega*age)*exp(-age*4.73));
    let axial=axis*dot(axis,n);
    let side=n-axial;
    let unit=axial*shape+side*inverseSqrt(shape);
    let normal=normalize(axial/shape+side*sqrt(shape));
    let p=center+state.w*unit;
    return Jet(waterClip(p),p,normal,vec4f(axis,4.),
        vec3f(point.w,0.,state.w),shape,state.xyz);
}
fn eject(a:WaterVertex)->Jet{
    let seed=round(a.tint.b*255.);
    let u=2.*a.uv.x-1.;
    if(a.tint.g>0.5){return leadingEdge(a,seed,u);}
    if(a.tint.g>0.1){return pinchDrop(a,seed);}
    let r=a.uv.y;
    let fragment=ejection(seed,u,r);
    let p=fragment.p;
    let dy=fragment.velocity.y;
    let v=fragment.velocity.xz;
    let n=normalize(vec3f(-v.x*dy,0.08+dot(v,v),-v.y*dy));
    return Jet(waterClip(p),p,n,vec4f(u,r,seed/127.,2.),
        vec3f(fragment.power,fragment.turbulence,fragment.age),0.,fragment.velocity);
}
// Follow neighbouring fluid elements back to the lip for a smooth
// normal at a fold. The streamwise derivative compares two release
// times at this instant. It differs from the velocity of one parcel.
fn sheetPoint(x:f32,age:f32)->vec3f{
    let born=g.eye.w-age;
    return attached(x,born,age,0.,launch(x,born)).p;
}
fn sheetNormal(x:f32,age:f32,rest:vec3f)->vec3f{
    let a=0.0058;
    let b=0.0087;
    let side=sheetPoint(x+b,age)-sheetPoint(x-b,age);
    let tangent=sheetPoint(x,age+a)-sheetPoint(x,age-a);
    let area=cross(tangent,side);
    let direction=select(-area,area,dot(area,rest)>0.);
    let normal=normalize(direction+0.000018*rest);
    let amount=ramp(0.0058,0.043,age)*ramp(0.725,0.234,age);
    return normalize(mix(rest,normal,0.781*amount));
}
@vertex fn flow(a:WaterVertex)->Jet{
    var p=a.p;
    let n=normalize(a.n.xyz);
    if(a.tint.a<0.01){
        p.y=surfaceHeight(p.xz);
        if(p.z>7.23){
            p.y+=riffleLevel(p.xz);
        }
        return Jet(waterClip(p),p,n,vec4f(0.),vec3f(0.),0.,vec3f(0.));
    }
    if(a.tint.r<0.5){return eject(a);}
    let skin=a.tint.g;
    let age=a.uv.y*4.1-3.;
    let time=age-g.eye.w;
    let x=a.uv.x-0.5;
    let lift=ramp(-0.133,-0.004,age);
    let spill=launch(x,-time);
    let flow=spill.water;
    if(a.tint.b>0.){return ligament(a,spill,age,-time);}
    p.y+=flow.x-g.lipHeight;
    p.z+=notch(x,age);
    if(age< -0.004){
        p.y=mix(feederLevel(p.xz),p.y,lift);
    }
    if(age>0.){
        p+=vec3f(flow.y,0.,flow.z-g.jetSpeed)*age;
    }
    let jet=foldSheet(p,a.n,x,age,skin,spill,-time);
    p=jet.p;
    var normal=n;
    if(skin<0.01 && age>0.0058 && age<0.725){normal=sheetNormal(x,age,n);}
    return Jet(waterClip(p),p,normal,vec4f(a.uv.x,age,skin,0.56+flow.w),jet.fold,spill.rate,
        vec3f(flow.y,-0.21-9.81*max(0.,age),flow.z));
}

// The material coordinates are x at the lip and time of flight. The
// ratio of their Jacobian to the current area gives relative thickness
// after stretching. Account for the smooth ballistic stretch separately.
fn filmThickness(a:Jet,area:vec3f)->f32{
    let u=dpdx(a.param.xy);
    let v=dpdy(a.param.xy);
    let speed=length(vec2f(g.jetSpeed,0.21+9.81*max(0.,a.param.y)));
    let parcel=abs(u.x*v.y-u.y*v.x)*g.lipWidth*speed;
    let supply=mix(1.,a.volume/0.323,ramp(-0.02,0.26,a.param.y));
    return min(1.37,supply*parcel/max(1e-14,length(area)));
}
struct JetSurface{
    @location(0) face:vec4f,
    @location(1) inlet:vec4f,
}
fn jetSurface(a:Jet)->JetSurface{
    let t=distance(a.p,g.eye.xyz);
    let x=a.param.x-0.5;
    let age=a.param.y;
    let skin=a.param.z;
    let fraction=max(0.,age);
    let s=age-g.eye.w;
    let turn=ramp(-0.19,0.32,age);
    let end=ramp(0.08,1.04,age);
    let st=vec2f(x*1.02,s*0.84)+a.fold.xy*0.057+skin*0.73;
    let turbulent=tex(st,4);
    let knot=tex(st*vec2f(2.4,1.52)+turbulent.ba*0.027,4);
    let foam=tex(st*2.7+turbulent.xy*0.011,5);
    let large=a.fold.z+0.58*a.fold.x;
    let fractionAir=0.43*large+0.39*turbulent.b+0.18*knot.b;
    let hole=0.37*large+0.41*turbulent.b+0.22*knot.a+0.071*(foam.r-0.5);
    let border=ramp(0.28,0.51,abs(x));
    let fracture=(0.33+end*0.26+border*0.36)*ramp(-0.02,0.41,age)+border*0.22*ramp(-0.03,0.04,age)*ramp(0.39,0.08,age);
    let feed=(a.volume-0.323)*ramp(0.057,0.314,age);
    let thread=ramp(fracture-0.1,fracture+0.151,hole+0.49*feed);
    let area=cross(dpdy(a.p),dpdx(a.p));
    let thickness=filmThickness(a,area);
    let tear=ramp(0.057,0.284,thickness+0.094*(knot.a-0.5));
    let fill=ramp(0.157,0.493,t)*thread*mix(1.,ramp(0.498,0.419,abs(x)),ramp(-0.17,0.023,age))*mix(1.,tear,end);
    if(fill<0.018 || a.p.y< -0.057){discard;}
    let n0=normalize(a.n);
    let across=vec3f(1.,0.,0.);
    let along=cross(across,n0);
    let gradient=(turbulent.xy-0.5)*0.692+(knot.xy-0.5)*0.461;
    var n=normalize(n0+across*(gradient.x+0.25*a.fold.y+x*0.51)+along*gradient.y/(1.+fraction*2.46));
    var face=normalize(area);
    face=select(-face,face,dot(face,n0)>0.);
    n=normalize(mix(n,face,0.168));
    let churn=ramp(0.376,0.82,fractionAir+0.46*(a.param.w-0.91)+0.059*turbulent.a);
    let jet=0.249+0.31*turn+0.05*end+0.03*border;
    let crest=ramp(0.56,0.04,abs(age+1.33))*0.23;
    let shadow=0.54+0.63*ramp(0.24,0.73,large);
    var bubbles=sat((jet+crest)*(0.16+1.12*churn)*shadow+0.09*foam.b+0.16*(knot.a-0.5)-0.055);
    if(age<0.11){
        let st=a.p.xz;
        let state=feederState(st);
        let v=state.yz;
        let wave=transport(st,v*0.473,2.1*g.eye.w,vec2f(0.96,0.64),4,0.83+t*0.076);
        let boil=transport(st,v*0.37,2.62*g.eye.w,vec2f(0.76,0.81),5,0.64+t*0.11);
        let lines=0.71*(wave.b-0.5)+1.16*(boil.r-0.5)+0.84*(boil.g-0.5);
        let crest=feederWaves(st);
        let fast=sat(0.54*length(v));
        let white=ramp(0.131,0.733,0.52*state.w+0.47*crest.z+0.83*crest.w+0.66*lines+0.36*(boil.b-0.5));
        let flicker=0.016+0.69*white+0.048*boil.b+0.16*max(0.,a.param.w-0.56);
        bubbles=mix(bubbles,sat(flicker),ramp(0.11,-0.016,age));
        let perturb=vec3f(wave.x-0.5,0.,wave.y-0.5)*(0.61+1.062*fast)
             +vec3f(boil.g-0.5,0.,boil.r-0.5)*(0.272+0.78*crest.w);
        let e=vec2f(0.016,0.);
        let slope=vec2f(feederWaves(st-e).x-feederWaves(st+e).x,
             feederWaves(st-e.yx).x-feederWaves(st+e.yx).x);
        let grade=vec2f(feederState(st-e).x-feederState(st+e).x,
             feederState(st-e.yx).x-feederState(st+e.yx).x);
        let swell=normalize(vec3f(slope.x+grade.x,0.032,slope.y+grade.y));
        let bent=normalize(mix(swell,face,0.19)+perturb);
        n=normalize(mix(n,bent,ramp(0.115,-0.044,age)));
    }
    // Keep the actual release time even at the brink, where a wave
    // crest and the falling sheet can be at the same elevation.
    return JetSurface(vec4f(packNormal(n),jetPhase(bubbles,fill),t),
                      vec4f(x,age,thickness,a.param.w-0.56));
}

// Each stream carries the distribution of disturbances it took from
// the sill. The transverse dimensions shrink as the water accelerates.
// Integrate optical depth, in-scattered light and a depth moment into
// separate channels. A thin filament only partly obscures its neighbours.
struct Transmission{
    @location(0) optics:vec4f,
    @location(1) velocity:vec4f,
    @location(2) orientation:vec4f,
    @location(3) bead:vec4f,
}
fn integrateFilm(a:Jet,t:f32,coat:f32,light:f32,weight:f32,facet:vec3f,tube:f32)->Transmission{
    let rebound=select(0.,1.,a.param.w>1.75);
    // Store the first moment of the clear interfaces. Randomly
    // oriented or foamy layers leave less directional transmission.
    let facing=select(-facet,facet,dot(facet,surfaceObserver(a.p))>0.);
    return Transmission(vec4f(coat,weight*light,t*weight,weight),
                        vec4f(a.velocity,rebound)*weight,
                        vec4f(facing,tube*length(facing))*weight,vec4f(0.));
}
@fragment fn filaments(a:Jet)->Transmission{
    let tv=a.p-g.eye.xyz;
    let t=length(tv);
    let d=tv/t;
    let uv=a.pos.xy/g.res.xy;
    let ground=distance(position(uv),g.eye.xyz);
    let w=poolAt(vec2i(uv*g.res.xy));
    let shield=select(ground,w.w,w.w>0.06);
    let overlap=ramp(-0.011,0.031,shield-t)*ramp(0.042,0.17,t);
    return opticalFilm(a,d,t,overlap);
}
@fragment fn mirroredSpray(a:Jet)->@location(0) vec4f{
    if(a.p.y<0.){discard;}
    let d=-surfaceObserver(a.p);
    let t=distance(a.p,g.eye.xyz);
    let film=opticalFilm(a,d,t,ramp(0.019,0.14,a.p.y));
    let tau=film.optics;
    if(tau.x<0.0007 || tau.w<1.e-10){discard;}
    if(film.bead.w>0.000001){
        return vec4f(film.bead.rgb/film.bead.w,1.-exp(-1.36*tau.x));
    }
    let intensity=tau.y/tau.w;
    let light=vec3f(0.54,0.681,0.879)*intensity;
    let strength=length(film.orientation.xyz);
    let clear=ramp(5.41,1.3,t)*sat(strength/tau.w)*exp(-0.63*tau.x);
    var result=light;
    if(clear>0.013){
        let n=film.orientation.xyz/strength;
        let f=dielectric(sat(-dot(d,n)),0.75019);
        let glass=mix(plungeLight(a.p,refract(d,n,0.75019)),plungeLight(a.p,reflect(d,n)),f);
        result=mix(light,glass,clear);
    }
    return vec4f(haze(result,a.p),1.-exp(-1.36*tau.x));
}
// In principal coordinates a deformed drop is a unit sphere. Position
// and direction transform with inverse scale, normals with its transpose.
fn beadMap(x:vec3f,axis:vec3f,stretch:f32)->vec3f{
    let axial=axis*dot(axis,x);
    return axial/stretch+(x-axial)*sqrt(stretch);
}
fn beadLight(p:vec3f,ray:vec3f)->vec3f{
    let sceneLight=plungeLight(p,ray);
    // The dynamic curtain is absent from the static light probes.
    // Approximate its solid angle at this height before sampling sky.
    let along=max(0.,dot(g.impact-p.xz,ray.xz)/max(0.078,dot(ray.xz,ray.xz)));
    let z=p.y+ray.y*along;
    let age=(sqrt(0.0441+19.62*max(0.,g.lipHeight-z))-0.21)/9.81;
    let r=(p.xz+ray.xz*along-jetAxis(age))*vec2f(2.17,4.41);
    let cover=ramp(1.49,0.292,dot(r,r))*ramp(-0.02,0.23,z)*ramp(4.78,4.31,z)*ramp(0.,0.17,along);
    let foam=vec3f(0.42,0.593,0.783)*(0.91+0.086*z);
    return mix(sceneLight,foam,cover);
}
fn glassBead(a:Jet,d:vec3f,t:f32,overlap:f32)->Transmission{
    let n=normalize(a.n);
    let ci=dot(-d,n);
    if(ci<=0. || a.fold.z<=0.00006){discard;}
    let axis=normalize(a.param.xyz);
    let stretch=a.volume;
    let radius=a.fold.z;
    let reflected=reflect(d,n);
    let front=dielectric(ci,0.75019);
    let slit=normalize(vec3f(-0.49,8.2,-20.3)-a.p);
    let aligned=sat(dot(slit,reflected));
    let glint=pow(aligned,32.)+4.17*pow(aligned,151.);
    let exposed=jetField(a.p).r*splashField(a.p).x;
    var radiance=front*(beadLight(a.p,reflected)+vec3f(88.7,95.3,101.1)*glint*exposed);
    var unit=normalize(beadMap(n,axis,1./stretch));
    var p=a.p;
    var internal=refract(d,n,0.75019);
    var fraction=1.-front;
    // The rear interface can reflect a grazing ray back into the
    // drop. Follow it through the next two bounces, including total
    // internal reflection when the shape is strongly flattened.
    for(var i=0;i<3;i++){
        let local=beadMap(internal,axis,stretch);
        let dt=max(0.,-2.*dot(unit,local)/dot(local,local));
        unit=normalize(unit+local*dt);
        p+=internal*(dt*radius);
        let outward=normalize(beadMap(unit,axis,stretch));
        let turn=dielectric(sat(dot(internal,outward)),1.333);
        if(turn<1.){
            let path=refract(internal,-outward,1.333);
            radiance+=fraction*(1.-turn)*beadLight(p,path);
        }
        fraction*=turn;
        if(fraction<0.003){break;}
        internal=reflect(internal,outward);
    }
    let field=jetField(a.p);
    let white=jetLight(field)*vec3f(0.47,0.61,0.72);
    radiance+=white*fraction;
    let power=exposed*0.73+0.27;
    let foam=ramp(0.13,0.49,field.g)*0.12+0.006;
    let light=mix(radiance*power,white,foam);
    let coat=overlap*ramp(0.,0.15,ci)*a.fold.x*sat(373.*radius)*ramp(16.,11.,t);
    let weight=coat*2.7/(0.08+t*t);
    return Transmission(vec4f(2.16*coat,weight*luminance(light),t*weight,weight),
        vec4f(a.velocity,1.)*weight,vec4f(0.),vec4f(light,1.)*weight);
}
fn opticalFilm(a:Jet,d:vec3f,t:f32,overlap:f32)->Transmission{
    let age=a.param.y;
    if(overlap<0.001){discard;}
    let skin=a.param.z;
    let m=jetField(a.p);
    let incident=jetLight(m);
    if(a.param.w>3.5){return glassBead(a,d,t,overlap);}
    if(a.param.w>2.5){
        let drizzle=tex(vec2f(0.269*a.param.x,3.17*skin)+a.n.xz*0.021,5);
        let n=normalize(a.n+(drizzle.xyz-0.5)*0.82);
        let cosInc=dot(-d,n);
        let fresnel=0.021+0.979*pow(sat(1.-cosInc),5.);
        let reflection=reflect(d,n);
        let sky=normalize(vec3f(0.13,1.,0.28));
        let glint=pow(sat(dot(reflection,sky)),31.);
        let crown=splashField(a.p);
        let light=incident*(0.27+0.76*crown.x);
        let shine=(0.058+0.483*sq(drizzle.b)+0.214*n.y+1.71*fresnel+4.123*glint)*light;
        let coat=overlap*ramp(-0.19,0.22,cosInc)*a.fold.x*sat(298.*a.fold.z)*ramp(16.,11.,t);
        let weight=coat*2.7/(0.08+t*t);
        return integrateFilm(a,t,coat,max(0.,shine),weight,n,1.);
    }
    if(a.param.w>1.75){
        let u=a.param.x;
        let v=a.param.y;
        let q=vec2f(u*0.18,0.41*v)+3.27*skin;
        let turbulence=tex(q,4);
        let lace=tex(q*1.83+0.074*turbulence.xy,5);
        let reach=sq(u)+0.91*sq(v*1.89-0.91);
        let border=max(ramp(1.11,0.32,reach),ramp(1.,0.47,abs(u))*ramp(0.166,0.038,v));
        let rupture=0.59*turbulence.b+0.73*lace.r+0.46*lace.z+0.26*lace.g+0.67*a.fold.y;
        let breakup=tex(q*3.47+0.08*lace.xy,5);
        let rim=0.36*(breakup.a-0.5)+0.41*(breakup.z-0.5);
        let area=cross(dpdy(a.p),dpdx(a.p));
        let ss=dpdx(a.param.xy);
        let tt=dpdy(a.param.xy);
        let span=length(area)/max(1e-14,abs(ss.x*tt.y-ss.y*tt.x));
        // A fan stretches radially until the weakest parts puncture.
        // Pull the thinning film into brighter ridges around the holes.
        let stretched=ramp(0.006,0.101,span)+0.76*ramp(0.13,0.38,span);
        let tear=rupture+0.29*border+rim-1.886*a.fold.z-0.28*stretched;
        let film=ramp(0.738,1.29,tear);
        let rimLight=ramp(0.173,0.,abs(tear-0.932));
        let spray=ramp(2.44,1.43,stretched+1.34*a.fold.z);
        let coat=overlap*border*spray*(0.81*film+0.39*rimLight)*a.fold.x*ramp(33.,22.,t);
        let face=normalize(area);
        let oriented=select(face,-face,dot(face,a.n)<0.);
        let normal=mix(a.n,oriented,0.35);
        let n=normalize(normal+vec3f(turbulence.r-0.5,lace.g-0.5,turbulence.g-0.5)*1.91);
        let spark=pow(sat(dot(reflect(d,n),normalize(vec3f(0.43,0.96,0.215)))),17.);
        let brightness=(0.161+0.72*sat(n.y)+5.71*spark+0.504*rimLight)*max(0.093,0.014+1.26*lace.z+0.71*turbulence.a+2.01*rim);
        let pour=splashField(a.p);
        let weight=coat*2.08/(0.08+t*t);
        let light=(0.25+0.89*m.x+0.132*m.z)*(0.19+0.803*pour.x+0.244*pour.z);
        let glass=0.52+0.38*ramp(0.27,0.84,film)+0.084*rimLight;
        return integrateFilm(a,t,coat,brightness*light,weight,n*glass,0.09+0.27*rimLight);
    }
    let x=a.param.x-0.5;
    let s=age-g.eye.w;
    if(a.param.w<0.5){
        let q=vec2f(s*2.15,skin*12.69)+0.021*a.n.xy+0.016*vec2f(a.n.z, a.fold.y);
        let frost=tex(q,4);
        let burst=tex(q*vec2f(3.21,1.7)+0.011*frost.xy,5);
        let n=normalize(a.n+0.91*(frost.xzy-0.5)+0.93*(burst.rgb-0.5)+0.18*(tex(q*4.74,4).rgb-0.5));
        let incoming=dot(n,-d);
        let glint=pow(sat(dot(reflect(d,n),normalize(vec3f(0.31,0.94,0.29)))),16.);
        let light=0.33+1.41*(frost.z-0.5)+0.92*a.fold.y+1.34*(burst.z-0.5);
        let caustic=pow(sat(dot(reflect(d,n),normalize(vec3f(-0.2,0.87,-0.27)))),8.);
        let scattering=light*(0.32+0.78*abs(n.y)+0.39*ramp(0.79,0.,incoming));
        let angle=ramp(-0.16,0.71,incoming);
        let clear=ramp(0.076,0.293,age)*ramp(0.,0.077,a.p.y)*ramp(9.4,6.1,t);
        let clarity=ramp(0.019,0.78,t);
        let spray=ramp(0.136,0.684,0.73*burst.b+0.57*frost.a);
        let edge=ramp(0.02,0.87,incoming+0.52*(burst.a-0.5)+0.29*(frost.g-0.5));
        let coat=overlap*angle*clear*sat(116.*a.fold.z)*(0.11+0.63*a.fold.x)*clarity*spray*(0.14+0.89*edge);
        let weight=coat*1.91/(0.08+t*t);
        let shine=incident*scattering+2.01*glint*m.r+0.71*caustic*m.b;
        return integrateFilm(a,t,coat,shine,weight,n*0.78,0.84);
    }
    let st=vec2f(1.33*x,s*0.79)+skin*vec2f(3.13,0.81)+a.fold.xy*0.115;
    let fine=tex(st,4);
    let waves=tex(st*vec2f(3.16,1.96)+0.026*fine.ba,4);
    let mist=tex(st*vec2f(3.81,3.64)+0.023*waves.xy,5);
    // Break the entire cross section into correlated ropes before
    // resolving smaller uncorrelated tears on each stream.
    let tow=lod(vec2f(x*0.87,s*0.54),0,1.43);
    let pulse=0.93*(tow.r-0.5)+0.4*(tow.g-0.5);
    let coarse=0.34*a.fold.z+0.72*a.fold.x;
    let air=coarse+0.38*fine.z+0.28*waves.z+0.46*pulse;
    let border=ramp(0.27,0.52,abs(x));
    let edge=ramp(0.5,0.432,abs(x));
    let outer=abs(1.84*skin-1.11);
    let neck=0.469+0.107*outer+0.11*border-0.064*ramp(0.71,0.11,age);
    let density=ramp(neck-0.089,neck+0.31,air+0.26*(mist.g-0.5)+0.29*(a.volume-0.323));
    let stretch=1.+age*3.1;
    let pore=tex(st*vec2f(2.71,7.14)+0.041*waves.rg,10);
    let scale=ramp(5.3,1.3,t);
    let porous=mix(1.,0.46+0.39*ramp(0.38,0.706,pore.a),scale);
    let mass=porous*(1.034-0.38*outer)*density*(0.24+0.76*density)/sqrt(stretch);
    let slip=ramp(0.081,0.326,age+0.114*pulse)*overlap*ramp(0.127,0.476,t)*edge*ramp(0.,0.11,a.p.y);
    let normal=normalize(a.n+vec3f((fine.x-0.5)*1.58+0.7*a.fold.y,
        (fine.y-0.5)/stretch,0.)+vec3f(waves.xy-0.5,0.)*0.67);
    let crossSection=abs(dot(d,normal));
    let area=cross(dpdy(a.p),dpdx(a.p));
    let face=normalize(area);
    let thickness=filmThickness(a,area);
    let rough=0.63*(mist.w-0.5)+0.72*(waves.b-0.5);
    let breakup=ramp(0.167,0.713,thickness+rough+scale*0.69*(pore.z-0.39));
    let grazing=sat(abs(dot(d,face))*3.);
    let coat=mass*slip*(0.19+1.02*mist.z+0.76*mist.w)*breakup
        *inverseSqrt(0.42+crossSection*crossSection)*mix(0.24,1.,grazing);
    let opening=normalize(vec3f(0.23,1.,0.53));
    let sky=sat(dot(reflect(d,normal),opening));
    let lit=0.29+0.64*sat(dot(normal,opening));
    let cells=0.43*(pore.z-0.41)+0.91*(pore.w-0.46)+0.74*(mist.z-0.47);
    let emission=max(0.001,0.263+0.97*waves.a+0.85*(mist.w-0.5)+scale*cells);
    let layer=0.34+0.69*skin*skin+0.23*border+0.62*a.fold.y;
    let skylight=(0.76+2.07*ramp(2.37,4.63,a.p.y)+0.48*sunVisibility(a.p))*(0.43+0.57*ramp(0.097,0.465,age));
    let ropes=cloud(vec3f(a.p.x*0.93,a.p.z*0.88,1.43*s));
    let source=emission*layer*skylight*(0.063+lit)*max(0.106,1.06+pulse*1.93+(ropes.x-0.51)*2.34)+0.041*sky;
    let glint=pow(sky,34.)*0.79+sq(ramp(0.79,0.96,waves.a))*1.18;
    // Favour forward surfaces without numerical underflow at pool scale.
    let order=coat*mix(1.,1./(0.12+9.1*sq(t)),scale)/(0.08+t*t);
    let clear=0.173+0.24*ramp(0.74,0.23,density);
    return integrateFilm(a,t,coat,source*incident+glint*m.r,order,normal*clear,0.19);
}
fn rapidNormal(st:vec2f,t:f32,current:vec4f)->vec3f{
    let e=vec2f(0.041,0.);
    let h=vec2f(riverHeight(st-e)-riverHeight(st+e),riverHeight(st-e.yx)-riverHeight(st+e.yx));
    let swell=normalize(vec3f(h.x,e.x*2.,h.y));
    let wave=transport(st,current.yz*0.434,g.eye.w*2.15,vec2f(0.82,0.64),4,1.25+t*0.099);
    let roll=transport(st,current.yz*0.497,1.98*g.eye.w,vec2f(0.42,0.31),4,1.76+t*0.057);
    let velocity=ramp(0.,2.11,length(current.yz));
    let blend=ramp(7.65,11.67,st.y);
    let perturb=(wave.xy-0.5)*(0.29+1.13*velocity)+(roll.xy-0.5)*(0.61+1.77*current.w);
    let bent=normalize(swell+vec3f(perturb.x,0.,perturb.y));
    let normal=normalize(mix(waterNormal(st,t),bent,blend));
    return normal;
}
@fragment fn curtain(a:Jet)->JetSurface{
    if(a.pos.z>textureLoad(depth,vec2i(a.pos.xy),0)){discard;}
    return jetSurface(a);
}
@fragment fn surface(a:Jet)->@location(0) vec4f{
    // Retain the opaque depth behind the interface for refraction, but
    // skip all wave differentials on the far side of the banks.
    if(a.pos.z>textureLoad(depth,vec2i(a.pos.xy),0)){return vec4f(0.);}
    let t=distance(a.p,g.eye.xyz);
    // Inside the lens port a wave must not hide a second crossing
    // further along the ray. Keep the first external interface.
    if(t<0.065){discard;}
    if(a.p.z>7.32){
        let st=a.p.xz;
        let current=channelState(st);
        let normal=rapidNormal(st,t,current);
        return vec4f(packNormal(normal),current.w,t);
    }
    let contact=leafContact(a.p.xz,t);
    let wave=waterNormal(a.p.xz,t);
    let n=normalize(wave+wave.y*vec3f(contact.x,0.,contact.y));
    return vec4f(packNormal(n),-sat(contact.z),t);
}
@fragment fn mirroredFall(a:Jet)->@location(0) vec4f{
    if(a.p.y<0.){discard;}
    if(a.p.z>7.23){
        // A ray reflected off the pool can meet a breaking crest.
        // The channel bed must disappear behind that second interface.
        let p=a.p;
        if(p.y<0.018){discard;}
        let delta=p-g.eye.xyz;
        let t=length(delta);
        let d=-surfaceObserver(p);
        let state=channelState(p.xz);
        let face=rapidNormal(p.xz,t,state);
        let n=select(-face,face,dot(d,face)<0.);
        let direction=reflect(d,n);
        let f=dielectric(sat(dot(-d,n)),0.75019);
        let rocks=streamReflection(p,direction);
        let light=mix(vec3f(0.011,0.062,0.048),rocks,f);
        let surface=whitewater(p,face,d,t,light);
        return vec4f(haze(surface,p),t);
    }
    let order=jetSurface(a);
    let info=order.face;
    let n=unpackNormal(info.xy);
    let phase=jetMixture(info.z);
    let skin=a.param.z;
    if(phase.y<0.11 || (skin>0. && (a.param.y<0.071 || phase.y<0.73))){discard;}
    let d=-surfaceObserver(a.p);
    let face=select(n,-n,dot(n,d)>0.);
    let bent=refract(d,face,0.75019);
    let behind=plungeLight(a.p,bent);
    let scatter=jetRadiance(a.p,d,face,phase.x,behind,order.inlet);
    return vec4f(haze(scatter.rgb,a.p),info.w);
}
