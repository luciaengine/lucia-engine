// Resolve the folds smaller than one pressure cell in the frame of the
// moving fluid. Two overlapping time windows keep the eddies from
// shearing indefinitely along the injection path.
fn entrained(p:vec3f,range:f32)->vec2f{
    let uv=(p-basinOrigin)/basinSize;
    if(any(uv.xz<vec2f(0.)) || any(uv.xz>vec2f(1.)) || uv.y<0.){return vec2f(0.);}
    let h=max(0.,-p.y);
    let flow=flowAt(p);
    if(flow.w<0.00027){return vec2f(0.);}
    let t=g.eye.w;
    let gasVelocity=flow.xyz+vec3f(0.,0.235+0.142*flow.w,0.);
    let phase=fract(vec2f(0.,0.5)+t*2.9)-0.5;
    let a=p-phase.x*gasVelocity/2.9;
    let b=p-phase.y*gasVelocity/2.9;
    let w=ramp(0.,0.5,abs(phase.x));
    let scroll=vec3f(0.041,-0.13,-0.085)*t;
    let billow=mix(cloud(a*0.68+scroll),cloud(b*0.68+scroll+0.5),w);
    let subcell=(billow.xyz-0.5)*0.43;
    let curl=mix(cloud(a*2.07+subcell),cloud(b*2.07+subcell-0.33),w);
    let q=p+0.71*subcell+0.097*(curl.rgb-0.5);
    let layer=clusterAt((q-basinOrigin)/basinSize);
    let local=clusterAt(uv);
    let mass=mix(local,layer,0.179);
    let blend=0.33*billow.g+0.28*billow.a+0.39*curl.b;
    var density=max(0.,mass.b-0.42*flow.w)*(0.47+1.51*ramp(0.411,0.593,blend))*ramp(0.,0.003,flow.w);
    var radiance=1.;
    if(range<2.8){
        // The small inclusions travel only a few centimetres before
        // the surrounding velocity changes. Advect their optical
        // density over a shorter interval than the enclosing eddies.
        let dv=fract(vec2f(0.,0.5)+t*8.7)-0.5;
        let x=p-dv.x*gasVelocity/8.7;
        let y=p-dv.y*gasVelocity/8.7;
        let v=ramp(0.,0.5,abs(dv.x));
        let flakes=mix(cloud(x*7.13),cloud(y*7.13+0.31),v);
        let lace=mix(cloud(x*16.43+0.173*flakes.rgb),cloud(y*16.43+0.173*flakes.rgb+0.19),v);
        let fold=0.71*flakes.x+0.37*(flakes.w-0.5)+0.29*lace.z+0.53*(lace.w-0.5);
        let foam=ramp(0.404,0.62,fold);
        let sharp=ramp(2.8,0.49,range);
        density*=mix(1.,0.095+2.21*foam*foam,sharp);
        let light=0.61*flakes.g+0.39*lace.r+0.72*(lace.y-0.5)+0.47*(flakes.b-0.5);
        radiance=mix(1.,0.296+1.54*ramp(0.29,0.71,light),sharp);
    }
    let visible=ramp(0.024,0.82,mass.g);
    let ambient=(0.131+0.476*mass.x+0.387*mass.w)*(0.27+1.07*visible);
    let incident=ambient*(0.36+1.06*ramp(0.345,0.678,billow.r+0.71*(curl.g-0.5)));
    let glow=incident*exp(-h*0.569)*radiance;
    return vec2f(density,glow);
}

fn spindrift(p:vec3f,range:f32)->vec2f{
    let t=g.eye.w;
    let h=max(0.,4.72-p.y);
    let age=(sqrt(0.0441+19.62*h)-0.21)*0.10194;
    let q=p.xz-jetAxis(age);
    let travel=age-t;
    var density=0.;
    var intensity=0.;
    if(abs(q.x)<1.17 && abs(q.y)<0.98 && age>0.045){
        let coord=vec3f(q.x*0.68,travel*0.79,q.y*0.9);
        let coarse=cloud(coord);
        let fine=cloud(coord*3.4+0.39*coarse.gbr);
        let offset=age*(coarse.rgb-0.5)*vec3f(0.28,0.14,0.31)+0.071*(fine.rgb-0.5);
        let m=jetField(p+offset);
        let lift=ramp(0.073,0.74,age);
        let streak=ramp(0.39,0.64,0.47*coarse.g+0.32*coarse.a+0.21*fine.b);
        let crossing=0.36+0.64*ramp(0.28,2.38,range);
        density=m.g*(0.46+5.32*streak*streak)*lift*crossing;
        intensity=(0.062+0.529*coarse.a+0.29*fine.g)*(0.16+1.01*streak)*jetLight(m);
        // Within a few centimetres the geometry is too coarse to
        // represent folded air/liquid interfaces. Conserve the near
        // optical thickness with the deposited parcel density.
        if(range<0.534){
            let folded=jetField(p+0.28*offset);
            let near=ramp(0.534,0.127,range)*ramp(0.024,0.34,age);
            let streaks=cloud(9.7*coord+0.692*fine.bgr);
            let foam=ramp(0.369,0.668,0.71*streaks.b+0.11*coarse.a+0.18*fine.g);
            let mass=sq(folded.g)*(0.036+foam*1.09)*near*7.42;
            let energy=(0.058+0.65*foam*foam+0.167*streaks.g)*(0.123+1.12*jetLight(folded));
            intensity=mix(intensity,energy,mass/(0.0001+mass+density));
            density+=mass;
        }
    }
    if(p.y<1.53){
        let delta=p.xz-g.impact;
        let surge=plungeState(p.xz);
        let flow=cloud(p*0.63-vec3f(0.081,0.26,0.21)*t);
        let s=delta*vec2f(0.951,1.31)+(flow.rb-0.5)*0.253;
        let d=length(s);
        let boil=cloud(p*1.31+flow.rgb*0.46-vec3f(0.04,0.39,0.31)*t);
        let eddy=0.61*flow.a+0.39*boil.g;
        let h=p.y+0.47*(flow.g-0.52)+0.26*(boil.b-0.5)-surge.x-0.042*surge.y;
        let crown=ramp(1.13,0.15,d)*ramp(0.316,0.052,h+0.17*d);
        let mist=ramp(1.92,0.36,d)*ramp(0.985,0.,h+0.42*d);
        let burst=impactFlux(p.xz);
        let jets=1.-exp(-1.81*burst.x-1.19*burst.w);
        let film=splashField(p);
        let clouds=splashField(p+vec3f(flow.r-0.5,boil.a-0.5,flow.b-0.5)*vec3f(0.284,0.136,0.284));
        let froth=(film.z*0.422+clouds.z*0.965+0.38*film.a)*ramp(0.27,0.571,eddy);
        let volume=(crown*(2.18+3.26*jets)+mist*(0.262+0.224*jets))*ramp(0.35,0.69,eddy)+froth;
        let l=(0.075+0.37*flow.b+0.62*boil.a)*(0.61+0.39*ramp(0.,0.46,h));
        intensity=mix(intensity,l*(0.34+0.81*jetField(p).x)*(0.61+0.61*clouds.r),volume/(0.001+volume+density));
        density+=volume;
    }
    return vec2f(density,intensity);
}

// Only the smoothly varying, integrated aerosol requires many 3D taps.
// The film, bubbles and spray droplets are resolved at full resolution.
@fragment fn jetVolume(screen:Quad)->@location(0) vec4f{
    let pixel=screen.pos.xy;
    let uv=screen.uv;
    let d=ray(uv);
    let o=g.eye.xyz;
    let a=(vec3f(-3.87,-2.61,-25.58)-o)/d;
    let b=(vec3f(0.77,4.81,-21.17)-o)/d;
    let lo=min(a,b);
    let hi=max(a,b);
    let start=max(max(lo.x,lo.y),max(lo.z,0.023));
    if(min(min(hi.x,hi.y),hi.z)<=start){return vec4f(0.);}
    let air=mediumBoundary(d)>=0.;
    let fog=select(ramp(14.,6.,start),1.,air);
    if(fog<0.001){return vec4f(0.);}
    let px=vec2i(uv*g.res.xy);
    let w=select(poolAt(px),interfaceAt(px),air);
    let solid=distance(o,position(uv));
    var far=select(solid,w.a,w.a>0.065 && w.a<solid);
    if(w.z>1. && far<1.){
        let pierced=1.-jetMixture(w.z).y;
        far=mix(far,min(solid,1.21),pierced*ramp(1.,0.39,far));
    }
    let jets=read(image,uv);
    if(air && jets.a>0.000001){
        far=mix(jets.z/jets.a,far,exp(-1.36*jets.x));
    }
    let end=min(min(hi.x,hi.y),min(hi.z,far));
    if(end<=start){return vec4f(0.);}
    let count=clamp(i32(4.+(end-start)*select(11.9,8.2,air)),7,select(34,24,air));
    let length=(end-start)/f32(count);
    // Neighbouring rays in a 2 by 2 block cover four successive
    // sub-intervals. A fully random offset would leave conspicuous
    // holes when the first few samples dominate in thick spray.
    let parity=vec2u(pixel)&vec2u(1);
    let stratum=0.125+0.25*f32(parity.y)+0.5*f32(parity.x^parity.y);
    let random=fract(hash(pixel)+0.618*g.res.z);
    let jitter=mix(random,stratum,select(0.,ramp(1.34,0.12,start),air));
    var trans=1.;
    var light=0.;
    var depth=0.;
    var s=start;
    // Concentrate intervals near the glass, where the sheet
    // transitions to a participating medium. Anchor the steps
    // to the entry face so a moving exit cannot slide them.
    for(var i=0;i<301;i++){
        let dsAir=0.051+0.091*ramp(0.481,1.614,o.y+s*d.y);
        let span=select(min(min(length,0.021),0.0027+0.054*s),min(dsAir,0.015+0.13*s),air);
        let ds=min(span,end-s);
        let t=s+ds*jitter;
        s+=ds;
        let p=o+t*d;
        var vapor:vec2f;
        if(air){vapor=spindrift(p,t);}
        else{vapor=entrained(p,t);}
        let absorbed=trans*(1.-exp(-vapor.x*ds));
        light+=absorbed*vapor.y;
        depth+=absorbed*t;
        trans-=absorbed;
        if(s>=end-0.00001 || trans<0.015){break;}
    }
    return vec4f(light,1.-trans,depth,select(-1.,1.,air)*(1.-trans))*fog;
}
fn scatterJet(d:vec3f,far:f32,background:vec3f,air:bool,uv:vec2f)->vec4f{
    let s=vec2f(0.5)/vec2f(textureDimensions(history));
    let st=clamp(uv,s,1.-s);
    var q=read(history,st);
    if(q.y<0.0001){return vec4f(background,far);}
    // Integrate a complete block without filtering across the waterline.
    if(air && q.z<q.y*2.35){
        let v=vec2f(s.x,-s.y);
        let bound=1.-s;
        let sum=read(history,min(bound,st+s))+read(history,st-s)
            +read(history,min(bound,st+v))+read(history,min(bound,st-v));
        q=mix(q,sum*0.25,ramp(q.y*2.35,q.y*1.27,q.z)*ramp(0.70,0.98,q.w/q.y));
    }
    let distance=q.z/q.y;
    let clip=ramp(-0.059,0.062,far-distance)*ramp(0.,0.78,select(-q.a,q.a,air)/q.y);
    let trans=1.-q.y;
    let light=q.x;
    var c=vec3f(0.565,0.726,0.89)*light;
    if(!air){
        let depthBelow=max(0.,-g.eye.y-0.39*distance*d.y);
        let albedo=vec3f(0.79,0.858,0.88)*light/max(0.001,1.-trans);
        c=waterPath(albedo,distance,depthBelow)*vec3f(0.819,1.194,1.17)*(1.-trans);
    }
    return mix(vec4f(background,far),vec4f(background*trans+c,q.z+far*trans),clip);
}
