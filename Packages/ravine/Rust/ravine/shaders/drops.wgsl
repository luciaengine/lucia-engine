@group(1) @binding(11) var<storage> bubbles:array<Bubble>;
@group(1) @binding(13) var<storage> streamSpray:array<SprayDrop>;
struct Drop{
    @builtin(position) pos:vec4f,
    @location(0) uv:vec2f,
    @location(1) attr:vec4f,
    @location(2) tint:vec3f,
    @location(3) polar:vec2f,
    @location(4) @interpolate(flat) shape:vec4f,
    @location(5) @interpolate(flat) plane:vec4f,
    @location(6) @interpolate(flat) ellipsoid:vec4f,
    @location(7) @interpolate(flat) travel:vec2f,
}

fn displacement(previous:vec3f,clip:vec4f)->vec2f{
    let last=g.history*vec4f(previous,1.);
    let now=uvOf(clip)-g.sampleOffset.xy;
    if(last.w<0.038){return vec2f(2.);}
    return clamp(uvOf(last)-now,vec2f(-2.),vec2f(2.));
}

fn capParticle(i:u32,slot:u32)->Drop{
    let b=bubbles[slot+arrayLength(&bubbles)-largeBubbles];
    let seed=f32(slot);
    let uv=array<vec2f,6>(vec2f(-1,-1),vec2f(1,-1),vec2f(1,1),vec2f(1,1),vec2f(-1,1),vec2f(-1,-1))[i];
    // Integrate drift and drainage at the fluid step, but keep the cap
    // rooted to the very same surface as the water pass at display time.
    let p=vec3f(b.p.x,surfaceHeight(b.p.xz),b.p.z);
    let dist=distance(p,g.eye.xyz);
    let clip=g.vp*vec4f(p,1.);
    let size=g.res.y*0.866*b.radius/max(0.113,clip.w);
    let radius=clamp(size,0.759,27.);
    let shift=uv*radius*2.08;
    let pos=clip+vec4f(shift*vec2f(2.,-2.)*clip.w/g.res.xy,0.,0.);
    let life=ramp(0.,0.086,b.age)*ramp(1.,0.926,b.age);
    let visible=b.v.y*life*ramp(0.078,0.243,dist)*ramp(5.56,2.4,dist)*sat(size*size*1.63);
    let light=(0.35+0.65*jetField(p).x)*(0.32+0.68*splashField(p).x);
    let dye=vec3f(0.57,0.71,0.91)*light*(0.63+hash(vec2f(seed,0.432))*0.72);
    let n=waterNormal(p.xz,dist);
    let below=mediumBoundary(normalize(p-g.eye.xyz))<0.;
    let axis=vec4f(n,select(1.,-1.,below));
    let extent=max(0.00006,b.radius)*radius/max(0.001,size);
    let bond=sq(b.radius/0.002715);
    let ring=0.977-0.237*exp(-bond);
    let lower=1.+sqrt(1.-sq(ring));
    let dome=2.-sqrt(4.-sq(ring));
    // Preserve the gas volume. A cap of height h and curvature
    // radius R has volume pi/3 times h^2 (3R-h).
    let volume=sq(lower)*(3.-lower)+sq(dome)*(6.-dome);
    let curve=extent*pow(4./volume,1./3.);
    return Drop(pos,uv,vec4f(dist,visible,b.radius,3.),dye,vec2f(0.),vec4f(size,b.age,ring,radius),vec4f(p,curve),axis,displacement(previousCenter(b),clip));
}
struct Flight{
    travel:vec3f,
    velocity:vec3f,
}
// Downward quadratic drag in the air column entrained by the jet.
// In the nearly vertical part of the stream the transverse damping
// is dominated by the much faster vertical relative velocity.
fn resist(v:vec3f,radius:f32,age:f32,wind:vec3f)->Flight{
    let k=0.000216/radius;
    let terminal=sqrt(9.81/k);
    let initial=(wind.y-v.y)/terminal;
    let eta=9.81*age/terminal;
    let down=log(cosh(eta)+initial*sinh(eta))/k-wind.y*age;
    let speed=terminal*(tanh(eta)+initial)/(1.+initial*tanh(eta))-wind.y;
    let drag=k*(2.06+0.68*speed);
    let loss=exp(-age*drag);
    let travel=wind.xz*age+(v.xz-wind.xz)*((1.-loss)/drag);
    let drift=mix(wind.xz,v.xz,loss);
    return Flight(vec3f(travel.x,-down,travel.y),vec3f(drift.x,-speed,drift.y));
}
// Ballistic spray and suspended sediment. Project both ends of a short
// shutter interval, including foreshortening for rays along the stream.
const first=99440u;
const gasStart=first+3072u*8u;

@vertex fn particle(@builtin(vertex_index) i:u32,@builtin(instance_index) index:u32)->Drop{
    return particleAt(i,index);
}
@vertex fn sorted(@builtin(vertex_index) i:u32,@location(0) slot:u32)->Drop{
    return particleAt(i,gasStart+slot);
}
fn particleAt(i:u32,index:u32)->Drop{
    let seepStart=gasStart+arrayLength(&bubbles)-largeBubbles;
    let reboundStart=seepStart+5u*arrayLength(&seeps);
    let risingStart=reboundStart+arrayLength(&flights);
    let rising=index>=risingStart;
    let seep=index>=seepStart && !rising;
    let rebound=index>=reboundStart && !rising;
    let secondary=seep && index-seepStart>=arrayLength(&seeps);
    if(index>=35800u && index<35800u+largeBubbles){return capParticle(i,index-35800u);}
    let seed=f32(index-select(select(0u,seepStart,seep),risingStart,rising));
    let time=g.eye.w;
    let a=hash(vec2f(seed,2.));
    let b=hash(vec2f(seed,33.));
    let c=hash(vec2f(seed,72.25));
    let phase=hash(vec2f(seed,51.));
    let offset=vec2f(hash(vec2f(seed,7.)),hash(vec2f(seed,76.)))-0.5;
    let rapid=index>=71800u && index<gasStart;
    let bubble=index>=26000u && !rapid && !seep;
    let plume=index>=gasStart && index<seepStart;
    let gas=plume || rising;
    var p:vec3f;
    var velocity:vec3f;
    var radius:f32;
    var opacity:f32;
    var color=vec3f(0.69,0.84,1.);
    var opening=g.light.xyz;
    var shutter=0.00155+0.00163*phase;
    var pole=vec3f(0.,1.,0.);
    var ratio=1.;
    var clarity=1.;
    var previous=vec3f(0.);

    if(rising){
        // A pocket in the gravel releases a handful of bubbles in quick
        // succession. Start below the bed, letting its depth hide the rise
        // until each bubble clears the local sand or rock.
        let family=f32((index-risingStart)/5u);
        let source=vec2f(-2.87,-21.2)+vec2f(5.31,27.7)*
            vec2f(hash(vec2f(family,13.4)),hash(vec2f(family,49.8)));
        let size=hash(vec2f(family,8.2));
        let speed=0.162+0.133*size;
        let cycle=fract(hash(vec2f(family,22.7))+time*speed/3.62-0.114*sq(phase));
        let lift=3.62*cycle;
        let drift=vec2f(0.083*sin(source.y*1.7),0.104+0.067*cos(source.x*2.9))+0.084*offset;
        let frequency=2.1+2.7*a;
        let sway=dir(6.283*c+time*frequency);
        let wobble=0.004+0.012*size;
        let xz=source+drift*lift+wobble*sway;
        p=vec3f(xz.x,lift-3.54,xz.y);
        let dist=distance(p,g.eye.xyz);
        if(dist>8.2 || p.y>0.045){
            var empty:Drop;
            empty.pos=vec4f(0.,0.,-1.,1.);
            return empty;
        }
        let lateral=drift*speed+wobble*frequency*vec2f(-sway.y,sway.x);
        velocity=vec3f(lateral.x,speed,lateral.y);
        radius=(0.0017+0.0058*sq(size))*(0.59+0.63*a)*pow(1.-0.097*p.y,-1./3.);
        ratio=1.-0.27*ramp(0.001,0.008,radius);
        pole=normalize(velocity);
        var depth=-p.y;
        if(depth<0.08){depth+=surfaceHeight(xz);}
        opacity=(0.84+0.24*b)*ramp(0.,0.06,depth)*ramp(0.,0.12,lift);
        let focus=waveBundle(p);
        let entry=vec3f(focus.x,0.049,focus.y);
        let sun=sunVisibility(entry)*clamp(focus.z,0.,3.);
        clarity=sat(0.28+0.47*skyLight(entry)+0.58*sun);
        opening=normalize(mix(vec3f(0.,1.,0.),normalize(entry-p),sat(sun)));
        color=vec3f(0.65,0.93,1.)*(0.78+1.24*clarity+0.69*sun)*exp(-0.25*depth);
    }else if(rebound){
        // A bead leaving the wall can outlive its primary arc. The
        // earlier impact is still active until the next impact arrives.
        let drop=flights[index-reboundStart];
        var hit=drop.hit;
        var age=drop.age-hit.time;
        if(age<0.){
            hit=drop.last;
            age=drop.age+(drop.life-hit.time);
        }
        if(age<0. || age>=hit.duration){
            var empty:Drop;
            empty.pos=vec4f(0.,0.,-1.,1.);
            return empty;
        }
        let bead=ejected(hit,age);
        p=bead.p;
        velocity=bead.v;
        let root=emissionPoint(drop.base,hit);
        radius=hit.size;
        let source=ramp(0.19,0.61,plungeState(root).b);
        opacity=(0.44+0.27*a)*source*ramp(0.,0.008,min(age,hit.duration-age));
        color=vec3f(0.51,0.73,0.91)*(0.48+0.79*b+0.52*skyLight(p));
        shutter=0.0026;
    }else if(secondary){
        let ix=index-seepStart-arrayLength(&seeps);
        let hit=touchdown(10400u+ix/4u);
        // Three small satellites separate as the rim expands.
        // A larger one pinches off from the central column later.
        let center=ix%4u==0u;
        let cavity=cavitySize(hit);
        let born=cavity.y*select(0.39+0.32*a,1.98,center);
        let age=hit.age-born;
        let weight=hit.excitation*ramp(0.016,0.07,hit.duration);
        if(age<0. || age>0.213 || weight<0.01 || distance(hit.st,g.eye.xz)>3.6){
            return Drop(vec4f(2.,2.,0.,1.),vec2f(0.),vec4f(0.),vec3f(0.),vec2f(0.),vec4f(0.),vec4f(0.),vec4f(0.),vec2f(0.));
        }
        let axis=dir(6.283*phase);
        let unit=sqrt(9.81*cavity.x);
        let speed=unit*select(0.63+0.94*a,1.38+0.62*c,center);
        let rim=axis*cavity.x*select(0.94,0.,center);
        let initial=cavity.x*select(0.092,0.76,center);
        let drift=axis*unit*select(0.66+0.94*b,0.13*a,center);
        let current=0.74*impactCurrent(hit.st).xy;
        let st=hit.st+hit.age*current+rim+age*drift;
        let rise=initial+age*(speed-4.905*age);
        let up=swellHeight(st)+rise;
        p=vec3f(st.x,up,st.y);
        velocity=vec3f(drift.x+current.x,speed-9.81*age,drift.y+current.y);
        radius=hit.radius*select(0.18+0.22*c,0.56+0.27*a,center);
        opacity=0.93*weight*ramp(0.,0.009,age)*ramp(0.,0.002,rise)
            *ramp(3.54,1.79,distance(p,g.eye.xyz));
        let daylight=skyLight(p);
        color=vec3f(0.55,0.72,0.83)*(0.34+0.57*daylight+0.41*c);
        shutter=0.00183;
    }else if(seep){
        let site=seeps[index-seepStart];
        let event=dripEvent(seed,site,false);
        let age=event.age;
        let t=clamp(age,0.,site.flight);
        let growth=ramp(-event.fill,0.,age);
        p=site.source+site.velocity*t+vec3f(0.,0.005*(1.-growth)-4.905*t*t,0.);
        velocity=select(vec3f(0.),site.velocity-vec3f(0.,9.81*t,0.),age>0.);
        radius=event.radius*sqrt(growth);
        opacity=(0.49+0.46*c)*growth*ramp(site.flight,site.flight-0.017,age)
            *ramp(7.43,4.92,distance(g.eye.xyz,p));
        let sky=skyLight(p);
        let sun=sunVisibility(p);
        let shade=0.147+0.531*sky+0.112*ramp(0.,2.8,site.source.y-p.y);
        color=vec3f(0.49,0.67,0.73)*shade*(0.39+0.81*a)+vec3f(1.,0.893,0.679)*sun;
        opacity*=0.76;
        shutter=0.0034;
    }else if(plume){
        let slot=index-gasStart;
        let tracer=bubbles[slot];
        p=tracer.p;
        previous=previousCenter(tracer);
        velocity=tracer.v;
        pole=polarAxis(tracer);
        ratio=polarRatio(tracer);
        radius=max(0.,tracer.radius);
        var sink=max(0.,-p.y);
        if(p.y> -0.31){sink=max(0.,surfaceHeight(p.xz)-p.y);}
        let duration=bubbleLife(slot);
        let fade=ramp(duration,0.83*duration,tracer.age);
        let small=slot>=largeBubbles;
        let fresh=ramp(0.,select(0.054,0.026,small),sink)*ramp(0.,select(0.027,0.019,small),tracer.age);
        opacity=(0.82+0.36*c)*fresh*fade*select(0.942,1.34,small);
        color=vec3f(0.68,0.967,1.)*(0.57+0.86*b)*exp(-0.368*sink);
        // The bright aperture seen by each bubble moves as light
        // crosses the rippled surface and the aerated plume above it.
        let caustic=waveBundle(p);
        let source=vec3f(caustic.x,0.049,caustic.y);
        let beam=normalize(source-p);
        let cluster=clusterAt((p-basinOrigin)/basinSize);
        let glow=ramp(0.29,3.54,cluster.b);
        let micro=slot>=primaryBubbles;
        let cover=jetField(source);
        let sun=sunVisibility(source)*clamp(caustic.z,0.13,3.8)*cover.x;
        let light=cluster.r+0.73*cluster.w;
        let lobe=normalize(vec3f(-0.15,1.,0.22)+0.76*(cloud(p*1.83).xyz-0.5));
        opening=normalize(mix(lobe,beam,ramp(0.016,0.67,sun)));
        let key=cluster.r*(0.66+0.54*sun+0.314*sq(cover.x));
        let diffuse=(0.273+0.614*light)*(1.+select(1.18,1.746,micro)*glow);
        color*=diffuse+key*(1.-0.388*glow);
        clarity=sat(1.09*key+0.384*cluster.w);
        shutter=0.00147;
    }else if(index>=first){
        let piece=index-first;
        let family=f32(piece/8u)+4271.;
        let lead=piece%8u==0u;
        let u=hash(vec2f(family,41.8));
        let w=hash(vec2f(family,19.1));
        let x=hash(vec2f(family,22.64))-0.5;
        let life=1.062+0.094*u;
        let t=fract(hash(vec2f(family,5.51))+time/life)*life;
        let born=time-t;
        let spill=launch(x,born);
        let birth=spill.water;
        let skin=select(0.,1.,w<0.7);
        let detach=0.104+0.784*hash(vec2f(family,39.17));
        let release=min(t,detach);
        let age=t-release;
        let jet=attached(x,born,release,skin,spill);
        let after=attached(x,born,release+0.004,skin,spill);
        let tangent=(after.p-jet.p)*250.+vec3f(0.,0.01962,0.);
        // A surface fold opens into a chain of drops. The leading
        // mass pulls away from the much lighter satellite droplets.
        let n=normalize(vec3f(0.,g.jetSpeed,0.21+9.81*release));
        let pull=vec3f(0.52*x+jet.fold.x,0.,0.)+n*(0.24+jet.fold.y+0.43*jet.fold.z);
        let thread=select(phase,0.,lead);
        let kick=pull*(0.34+0.61*u-0.186*thread)+vec3f(offset.x,a-0.5,offset.y)*thread*0.52;
        let wind=vec3f(0.59*birth.y,-0.64-2.06*release,0.59*birth.z);
        radius=select(0.00063+0.00248*sq(b),0.00295+0.00236*u,lead);
        radius*=clamp(sqrt(spill.rate/0.332),0.63,1.15);
        let flight=resist(tangent+kick,radius,age,wind);
        p=jet.p+flight.travel+0.013*pull-thread*0.003*tangent;
        velocity=flight.velocity;
        let tear=ramp(-0.027,0.036,t-detach)*ramp(0.446,0.237,age);
        opacity=(0.24+0.51*c)*tear*ramp(0.,0.07,p.y)*ramp(life,life-0.07,t)
                *ramp(7.46,4.76,distance(p,g.eye.xyz));
        color*=(0.43+1.17*a)*(0.71+0.81*birth.w);
        shutter=0.00121+0.00117*phase;
    }else if(index>=84200u){
        let id=f32((index-84200u)%127u);
        let edge=2.12*offset.x;
        let packet=ejection(id,edge,0.002+0.42*sq(a)*a);
        let lag=clamp(0.21+0.973*sq(phase)+0.47*a,0.,1.4);
        let kick=vec3f(offset.y,0.42*b-0.063,c-0.5)*lag;
        p=packet.p+kick*packet.age;
        velocity=packet.velocity+kick;
        radius=0.000537+0.00381*sq(b)+0.00145*sq(a);
        opacity=(0.264+0.51*a)*packet.power*ramp(0.,0.07,p.y)*ramp(8.7,5.1,distance(p,g.eye.xyz));
        color*=0.27+1.02*c;
        shutter=0.00169+0.00087*phase;
    }else if(rapid){
        let drop=streamSpray[index-71800u];
        if(drop.radius<=0.){
            var empty:Drop;
            empty.pos=vec4f(0.,0.,-1.,1.);
            return empty;
        }
        p=drop.p;
        velocity=drop.v;
        previous=select(p,drop.previous,g.res.w>0.);
        radius=drop.radius;
        opacity=drop.opacity*ramp(0.,0.019,drop.age)*ramp(0.47,0.388,drop.age);
        let sun=sunVisibility(p);
        let dome=skyLight(p);
        color*=vec3f(0.81,0.87,0.93)*(0.58+0.68*dome)+vec3f(1.76,1.52,1.08)*sun;
        shutter=0.00176;
    }else if(!bubble){
        if(index%5u<3u){
            // Several satellites separate from one stretching ligament.
            // Their shared starting position and momentum keep a thin
            // stream coherent before a small transverse impulse, gravity
            // and size-dependent drag separate the individual drops.
            let id=index/5u*3u+index%5u;
            let family=f32(id/5u);
            let principal=id%5u==0u;
            let u=hash(vec2f(family,41.8));
            let w=hash(vec2f(family,19.1));
            let rim=hash(vec2f(family,22.64))-0.5;
            let rotation=6.283*hash(vec2f(family,82.04));
            let life=1.096+0.094*u;
            let clock=hash(vec2f(family,5.51));
            let t=fract(clock+time/life+0.007*(phase-0.5))*life;
            let x=rim+offset.x*(0.007+0.013*w);
            let spill=launch(x,time-t);
            let birth=spill.water;
            let sideways=dir(rotation);
            let v=vec3f(birth.y+sideways.x*(0.036+0.166*u),-0.19+0.49*(u-0.5),
                birth.z+sideways.y*0.203+0.05);
            let size=hash(vec2f(family,47.41));
            radius=mix(0.00039,0.00247,sq(b)*(0.49+0.51*size))+select(0.,0.00086+0.00067*size,principal);
            radius*=clamp(sqrt(spill.rate/0.332),0.58,1.21);
            let release=min(t,0.042+0.41*sq(w)+0.029*a);
            let age=t-release;
            let kick=vec3f(a-0.5,c-0.5,offset.y)*select(0.21+0.21*u,0.161,principal);
            let wind=vec3f(0.59*birth.y,-0.64-2.06*release,0.59*birth.z);
            let flight=resist(v+kick-vec3f(0.,9.81*release,0.),radius,age,wind);
            p=vec3f(g.brink.x+x*g.lipWidth,birth.x-0.141*sq(x),g.brink.y+0.061*sideways.y)
              +v*release+flight.travel-vec3f(0.,4.905*release*release,0.);
            velocity=flight.velocity;
            let split=0.16+0.84*ramp(0.,0.068,age);
            opacity=split*(0.084+0.33*b+0.18*size)*ramp(0.026,0.211,t)
                   *ramp(0.,0.07,p.y)*ramp(life,life-0.07,t);
            color*=(0.33+1.23*c)*(0.71+0.74*birth.w);
            shutter=0.00173+0.00167*phase;
        }else{
            let splash=flights[index/5u*2u+index%5u-3u];
            let root=plungeState(emissionPoint(splash.base,splash.hit));
            let t=splash.age;
            let life=splash.hit.time;
            let base=mix(root.x,0.,ramp(0.,0.139,t));
            p=splash.p+vec3f(0.,base,0.);
            velocity=splash.v;
            radius=splash.radius;
            opacity=(0.17+0.28*a)*ramp(0.,0.016,min(t,life-t))*ramp(0.19,0.61,root.b);
            color*=0.35+0.86*phase;
        }
    }else{
        let s=fract(phase+time*(0.005+0.024*b));
        let travel=fract(0.5+offset.y+time*0.0024);
        let base=vec2f(-0.49,-8.7)+vec2f(offset.x,travel-0.5)*vec2f(5.42,32.);
        let eddy=cloud(vec3f(base*0.22,s-time*0.032)).rg-0.5;
        let xz=base+eddy*0.38+vec2f(0.033*sin(time*0.79+seed),0.31*s);
        p=vec3f(xz.x,-(1.-s)*3.1,xz.y);
        opacity=(0.43+0.47*sq(b))*ramp(0.,0.18,s)*ramp(1.,0.96,s)*ramp(0.,0.036,min(travel,1.-travel));
        radius=0.00074+0.0026*sq(a)+0.0019*pow(a,9.);
        velocity=vec3f(0.02,0.067,0.083);
        color=vec3f(0.136,0.264,0.21);
        {
            // Flecks of organic material become visible crossing a beam.
            let focus=waveBundle(p);
            let light=sunVisibility(vec3f(focus.x,0.02,focus.y));
            let spin=0.66+0.44*sin(time*(0.67+2.99*c)+seed);
            let flare=pow(sat(dot(normalize(p-g.eye.xyz),g.light.xyz)),6.);
            let power=(0.06+light)*focus.z*spin*(0.61+2.7*flare);
            color+=vec3f(1.043,0.994,0.72)*power;
        }
        shutter=0.0028;
    }

    let clip=g.vp*vec4f(p,1.);
    let uv=array<vec2f,6>(vec2f(-1,-1),vec2f(1,-1),vec2f(1,1),vec2f(1,1),vec2f(-1,1),vec2f(-1,-1))[i];
    let shed=index<26000u || (index>=71800u && !gas);
    let relative=select(velocity,velocity-g.motion.xyz,shed || gas);
    let dt=uvOf(g.vp*vec4f(p+relative*shutter,1.))-uvOf(clip);
    let axis=normalize(dt*g.res.xy+vec2f(0.0001,0.));
    let streak=length(dt*g.res.xy);
    let dist=distance(p,g.eye.xyz);
    let size=g.res.y*0.866*radius/max(0.13,clip.w);
    // A 5.94 mm aperture focused four metres away. As the drop
    // defocuses it spreads the same energy over a larger footprint.
    let coc=0.00297*g.res.y*0.866*abs(1./max(0.113,dist)-0.25);
    let spread=sqrt(size*size+0.69+coc*coc);
    let lens=sqrt(size*size+0.59+sq(0.526*coc));
    let rad=select(select(clamp(size,0.73,8.),min(46.,lens),gas),min(22.,spread),shed);
    let elong=rad+min(43.,0.5*streak);
    var across=rad;
    var along=elong;
    var tensor=vec3f(0.);
    var tilt=vec2f(0.);
    if(gas && ratio<0.99999){
        // Resolve the bubble in its own frame. Use a and a*q for the
        // equatorial and polar radii, with a^3*q = volume radius^3.
        // Coordinates in the fragment stage are measured in units of a.
        let view=normalize(p-g.eye.xyz);
        let right=normalize(cross(view,ray(uvOf(clip)+axis*32./g.res.xy)));
        let basis=mat3x3f(right,cross(right,view),view);
        let q=mix(1.,ratio,sat(size/rad));
        tensor=(pole*basis)*sqrt(max(0.,1./sq(q)-1.));
        across*=pow(q,-1./3.);
        along=across+min(43.,0.5*streak);
        let wobble=time*(11.+17.*a)+6.283*b;
        tilt=vec2f(sin(wobble*0.93),sin(wobble*1.27+phase*6.28))*(1.-q);
    }
    let shift=axis*uv.y*along+vec2f(-axis.y,axis.x)*uv.x*across;
    let pos=clip+vec4f(shift*vec2f(2.,-2.)*clip.w/g.res.xy,0.,0.);
    let focal=select(ramp(0.16,0.61,dist),ramp(0.068,0.168,dist),bubble);
    let resolved=sat(size*1.26);
    let coverage=select(resolved*mix(resolved,1.,ramp(0.07,0.623,size)),resolved,bubble || rapid || index%5u<3u);
    if(shed){
        opacity*=focal*sat(sq(size/rad))*min(1.,86./max(1.,streak))*1.38;
    }else if(gas){
        opacity*=focal*sat(1.26*sq(size/rad));
    }else{
        opacity*=focal*coverage*min(1.,sqrt(3.1*rad/elong));
    }
    if(index>=8700u && index<26000u){opacity*=ramp(10.,7.14,abs(g.eye.z+23.5));}
    var polar=vec2f(0.,-1.);
    if(bubble){
        let towardSky=normalize((uvOf(g.vp*vec4f(p+0.12*opening,1.))-uvOf(clip))*g.res.xy+vec2f(0.0001,0.));
        polar=vec2f(dot(vec2f(-axis.y,axis.x),towardSky),dot(axis,towardSky));
        opacity*=exp(-dist*0.071)*ramp(8.2,4.2,dist);
        color=waterPath(color,dist,max(0.,-g.eye.y*0.61-0.39*p.y));
    }else{
        let sky=normalize(vec3f(0.19,1.,0.43));
        let up=normalize((uvOf(g.vp*vec4f(p+0.12*sky,1.))-uvOf(clip))*g.res.xy+vec2f(0.0001,0.));
        polar=vec2f(dot(vec2f(-axis.y,axis.x),up),dot(axis,up));
        if(!rapid || index>=84200u){
            let m=jetField(p);
            color*=(0.14+0.86*m.r+0.087*m.b)*(0.38+0.62*splashField(p).x);
        }
    }
    let dropKind=select(-1.,-2.,secondary);
    let kind=select(select(select(0.,dropKind,shed),1.,bubble),2.+0.41*sat(size/rad),gas);
    let toward=select(opening,normalize(vec3f(0.19,1.,0.43)),shed);
    let mu=dot((p-g.eye.xyz)/max(0.01,dist),toward);
    if(shed){tilt.x=sat(size/rad);}
    if(!plume && !(rapid && index<84200u)){
        let dt=max(0.,g.res.w);
        previous=p-velocity*dt;
        if(!bubble){previous.y-=4.905*dt*dt;}
    }
    return Drop(pos,uv,vec4f(dist,opacity,along/across,kind),color,polar,vec4f(tilt,mu,across),
                vec4f(uvOf(clip),axis),vec4f(tensor,clarity),displacement(previous,clip));
}

// Volume of water between a bubble and its surroundings. The centre
// ray records the bed or air opening. Then integrate the shadow and
// in-scattered light of nearby bubble clusters toward that radiance.
fn localRadiance(p:vec3f,d:vec3f,far:vec3f)->vec4f{
    var extent=0.;
    var transmission=1.;
    var scattered=vec3f(0.);
    let height=max(0.,-p.y);
    let distanceToSurface=min(1.,height/max(0.001,d.y));
    let edge=vec3f(0.476,0.704,0.814)*(0.56+0.89*sat(d.y));
    for(var i=0u;i<4u;i++){
        let step=min(0.067*exp2(0.913*f32(i)),distanceToSurface-extent);
        if(step<0.0001){break;}
        let point=p+d*(extent+0.5*step);
        let mixture=clusterAt((point-basinOrigin)/basinSize);
        let light=0.114+0.581*mixture.r+0.406*mixture.a;
        let energy=light*exp(-0.49*max(0.,-point.y));
        let next=transmission*exp(-step*mixture.b);
        scattered+=energy*(transmission-next)*edge;
        transmission=next;
        extent+=step;
    }
    return vec4f(transmission*far+scattered,transmission);
}

fn bubbleLight(p:vec3f,d:vec3f)->vec4f{
    let h=max(0.,-p.y);
    let diffuse=vec3f(0.007,0.038,0.037)+vec3f(0.014,0.071,0.062)*sat(0.5+0.72*d.y);
    var far=diffuse;
    if(d.y>0.16){
        // Estimate where the ray intersects the moving surface. Include
        // short waves when the main raster pass sees the same patch.
        let st=p.xz+d.xz*(h/d.y);
        let wave=plungeState(st);
        let range=max(0.,(h+wave.x)/d.y);
        let contact=p+d*range;
        let foot=contact.xz;
        let pulse=plungeState(foot);
        let slope=vec2f(pulse.x-plungeState(foot+vec2f(0.024,0.)).x,
                        pulse.x-plungeState(foot+vec2f(0.,0.024)).x);
        var normal=normalize(vec3f(slope.x,0.024,slope.y));
        let clip=g.vp*vec4f(contact,1.);
        if(clip.w>0.038){
            let xy=uvOf(clip);
            if(all(xy>vec2f(0.)) && all(xy<vec2f(1.))){
                let surface=poolAt(vec2i(xy*g.res.xy));
                let visible=ramp(0.159,0.019,abs(surface.w-distance(contact,g.eye.xyz)));
                let weight=visible*ramp(0.068,0.12,surface.w);
                normal=normalize(mix(normal,unpackNormal(surface.xy),weight*0.71));
            }
        }
        let cosine=sat(dot(normal,d));
        let air=refract(d,-normal,1.333);
        var daylight=diffuse;
        if(air.y>0.){
            let sample=read(canopy,windowUV(air));
            let sky=min(sample.rgb*0.94,vec3f(4.));
            daylight=mix(diffuse,sky,(1.-dielectric(cosine,1.333))*ramp(-0.02,0.11,air.y));
        }
        // A boiling crest replaces the distant image with the bright,
        // low-contrast underside of the surface froth.
        let roughened=surfaceFoam(contact,normal,range,daylight,true).rgb;
        far=waterPath(roughened,range,h*0.49);
    }else{
        let v=g.vp*vec4f(p+d*1.92,1.);
        if(v.w>0.064){
            let uv=uvOf(v);
            let margin=min(uv,1.-uv);
            let mask=ramp(0.,0.117,min(margin.x,margin.y));
            if(mask>0.){
                let range=dot(position(uv)-p,d);
                let hit=uvOf(g.vp*vec4f(p+d*clamp(range,0.41,7.36),1.));
                let q=read(scene,clamp(hit,vec2f(0.002),vec2f(0.998)));
                let bed=waterPath(q.rgb,max(0.,range),max(0.,0.5*(h-q.a)));
                far=mix(diffuse,bed,mask*ramp(0.021,-0.117,q.a)*ramp(0.,0.127,range));
            }
        }
    }
    return localRadiance(p,d,far);
}

// In units of the equatorial radius, the interface has the quadratic
// form x·Mx = 1, where M = I + h h^T. A zero h gives a sphere.
fn metric(x:vec3f,h:vec3f)->vec3f{
    return x+h*dot(h,x);
}

// Trace an orthographic bundle through a bubble. The rays have a
// common view direction in this small footprint, but each intersects
// a different pair of surface normals at entry and exit.
fn bubbleSample(q:vec2f,a:Drop,focus:f32)->vec4f{
    let b=q*1.061+a.shape.xy*(q.yx*q.yx-vec2f(0.4))*0.212;
    let h=a.ellipsoid.xyz;
    let d=vec3f(0.,0.,1.);
    let origin=vec3f(b,0.);
    let u=metric(origin,h);
    let inv=1./(1.+sq(h.z));
    let r2=max(0.,dot(origin,u)-sq(u.z)*inv);
    if(r2>1.041){return vec4f(0.);}
    let ir=sqrt(r2);
    let entry=origin-d*(u.z*inv+sqrt(max(0.,(1.-r2)*inv)));
    let gradient=metric(entry,h);
    let normal=normalize(gradient);
    let ci=sat(-normal.z);
    let i=sqrt(sat(1.-ci*ci));
    let j=min(1.,i*1.333);
    let cj=sqrt(max(0.,1.-j*j));
    let reflectedRay=reflect(d,normal);
    let inside=normalize(1.333*d+(1.333*ci-cj)*normal);
    let chord=max(0.,-2.*dot(inside,gradient)/dot(inside,metric(inside,h)));
    let exitNormal=normalize(metric(entry+inside*chord,h));
    let transmittedRay=refract(inside,-exitNormal,0.75019);
    let mu=a.shape.z;
    let source=vec3f(a.polar*sqrt(max(0.,1.-mu*mu)),mu);
    let reflection=dot(reflectedRay,source);
    let through=dot(transmittedRay,source);
    let width=clamp(0.69/a.shape.w+0.49*(1.-focus),0.041,0.31);
    let tir=ramp(0.75019-width,0.75019+width,i);
    let cap=ramp(1.02,0.97-1.08*width,ir);
    let front=dielectric(ci,1.333);
    let rear=dielectric(sat(dot(inside,exitNormal)),0.75019);
    // Sum the internal reflection series. The entry and exit angles
    // can differ on a flattened bubble, even for the central ray.
    let transmit=(1.-front)*(1.-rear)/max(0.0001,1.-front*rear);
    let reflected=mix(1.-transmit,1.,tir);
    let peak=pow(sat(reflection),52.+69.*focus)*(0.271+0.93*a.ellipsoid.w);
    let halo=pow(sat(reflection),6.);
    let sky=ramp(0.23,0.73,through);
    let window=ramp(0.67,1.,through);
    let outer=0.031+0.393*halo+0.87*pow(sat(reflection),14.)+0.18*sq(i);
    let beam=pow(sat(through),24.);
    let inner=0.044+0.265*sky+0.418*window+0.31*beam;
    let line=exp(-sq((i-0.736)/width))*focus*(0.39+0.69*a.ellipsoid.w);
    let light=mix(inner,outer,reflected)+peak*4.12+line*(0.054+0.236*sky);
    let strength=0.29+0.57*reflected+0.337*line+0.87*peak+0.119*sky;
    var radiance=a.tint*light;
    let resolved=ramp(1.77,6.42,a.shape.w)*focus;
    if(resolved>0. && ir<1.02){
        let view=ray(a.plane.xy);
        let p=g.eye.xyz+view*a.attr.x;
        let right=normalize(cross(view,ray(a.plane.xy+a.plane.zw*32./g.res.xy)));
        let basis=mat3x3f(right,cross(right,view),view);
        let out=basis*transmittedRay;
        let back=basis*reflectedRay;
        let body=mix(bubbleLight(p,out),bubbleLight(p,back),reflected);
        let attenuated=waterPath(body.rgb,a.attr.x,max(0.,-p.y));
        let glint=(3.91*peak+0.277*halo+0.129*beam)*(0.138+0.862*body.w)
                 +line*(0.012+0.096*sky)*(0.176+body.w);
        let environment=attenuated+a.tint*(glint+0.029*light);
        radiance=mix(radiance,environment,resolved);
    }
    let alpha=cap*mix(sat(strength),sat(0.47+0.48*reflected+0.43*line+0.91*peak),resolved);
    return vec4f(radiance*alpha,alpha);
}
@fragment fn mist(a:Drop)->Composite{
    let light=dropLight(a);
    return Composite(light,vec4f(a.travel,a.attr.x,sat(light.a)));
}
// The trapped gas is the intersection of two spheres. In coordinates
// relative to their common water circle the two centres lie below the
// surface. Follow one internal reflection as well as direct transmission.
fn throughCap(base:vec3f,plane:vec3f,film:f32,ring:f32,entry:vec3f,direction:vec3f)->vec3f{
    let bowl=sqrt(1.-ring*ring);
    let dome=sqrt(4.-ring*ring);
    var at=entry;
    var d=direction;
    var light=vec3f(0.);
    var weight=1.;
    for(var bounce=0;bounce<2;bounce++){
        let a=at+plane*bowl;
        let b=at+plane*dome;
        let c=dot(a,d);
        let f=dot(b,d);
        let low=sqrt(max(0.,1.+c*c-dot(a,a)))-c;
        let high=sqrt(max(0.,4.+f*f-dot(b,b)))-f;
        let upper=high<low;
        at+=max(0.,min(low,high))*d;
        let n=normalize(at+plane*select(bowl,dome,upper));
        let p=base+film*at;
        var r=dielectric(sat(dot(d,n)),0.75019);
        var source:vec3f;
        if(upper){
            // The film is locally parallel and surrounded by air.
            // Its two faces add the geometric series of reflections.
            r=2.*r/(1.+r);
            let curtain=normalize(vec3f(g.impact.x,1.76,g.impact.y)-p);
            let fall=pow(sat(dot(d,curtain)),32.);
            source=plungeLight(p,d)+fall*vec3f(0.269,0.368,0.452);
        }else{
            source=bubbleLight(p,refract(d,-n,0.75019)).rgb;
        }
        light+=weight*(1.-r)*source;
        weight*=r;
        if(weight<0.043){break;}
        d=reflect(d,n);
    }
    return light;
}
fn dropLight(a:Drop)->vec4f{
    let uv=a.pos.xy/g.res.xy;
    let solid=distance(position(uv),g.eye.xyz);
    let water=interfaceAt(vec2i(a.pos.xy)).a;
    let t=min(solid,select(solid,water,water>0.065));
    if(a.attr.w>2.5){
        if(a.attr.y<0.0001){return vec4f(0.);}
        // The cap has two air/film interfaces. At the same pressure
        // difference its curvature radius is twice that of the lower
        // bowl. Both spherical patches meet at the same water circle.
        let under=a.ellipsoid.w<0.;
        let plane=a.ellipsoid.xyz;
        let film=a.plane.w;
        let base=a.plane.xyz;
        let ring=a.shape.z;
        let curvature=select(2.,1.,under);
        let offset=sqrt(sq(curvature)-sq(ring));
        let axis=normalize(ray(uv));
        let r=curvature*film;
        let center=base-plane*offset*film;
        let delta=center-g.eye.xyz;
        let forward=dot(delta,axis);
        let foot=axis*forward-delta;
        let r2=dot(foot,foot)/sq(r);
        if(r2>=1.017){return vec4f(0.);}
        let cosine=sqrt(sat(1.-r2));
        let local=foot/r-axis*cosine;
        let n=normalize(local);
        let z=forward-r*cosine;
        let height=(dot(plane,local)*curvature-offset)*a.ellipsoid.w;
        let edge=clamp(0.76/a.shape.w,0.091,0.63);
        let cap=ramp(-edge,edge,height)*ramp(1.017,1.-edge,r2);
        let cover=ramp(-0.00049,0.00052,t-z)*cap;
        if(cover<0.001){return vec4f(0.);}
        let v=reflect(axis,n);
        let gap=normalize(vec3f(-0.49,8.2,-20.3)-base);
        let key=sat(dot(v,gap));
        let curtain=normalize(vec3f(g.impact.x,1.76,g.impact.y)-base);
        let source=sat(dot(v,curtain));
        let glint=5.24*pow(key,33.)+38.54*pow(key,149.)+1.67*pow(source,34.);
        let ridge=exp(-sq(height/0.101));
        let fresnel=dielectric(cosine,select(0.75019,1.333,under));
        let environment=plungeLight(base,v);
        let sky=a.tint*glint;
        let bounced=sky+min(vec3f(2.6),environment);
        let diffuse=a.tint*(0.183+0.31*ridge+0.18*sq(1.-cosine));
        let entry=local*curvature-offset*plane;
        if(under){
            let reflected=bubbleLight(base+film*entry,v).rgb;
            var transmitted=vec3f(0.);
            if(fresnel<0.999){
                let through=refract(axis,n,1.333);
                transmitted=throughCap(base,plane,film,ring,entry,through);
            }
            let glow=mix(transmitted,reflected,fresnel)+diffuse*(0.068+0.316*ridge);
            let damp=waterPath(glow,z,max(0.,-0.59*g.eye.y));
            let alpha=0.33+0.326*fresnel+0.266*ridge;
            return vec4f(damp,cover*a.attr.y*alpha);
        }
        let below=throughCap(base,plane,film,ring,entry,axis);
        let filmR=2.*fresnel/(1.+fresnel);
        let body=mix(below,bounced,filmR);
        let bright=body+0.097*sky+diffuse*(0.079+0.67*ridge);
        let alpha=0.625+0.28*filmR+0.37*ridge+0.18*sat(glint);
        return vec4f(bright,cover*a.attr.y*sat(alpha));
    }
    let fade=ramp(0.,select(0.068,0.011,a.attr.w< -1.5),t-a.attr.x);
    let y=max(0.,1.-(1.-abs(a.uv.y))*a.attr.z);
    let r=length(vec2f(a.uv.x,y));
    let edge=ramp(1.,0.163,r);
    if(a.attr.w>1.5){
        // Integrate the projected bubble along the exposure, clipping
        // the interval first. Motion redistributes rim light and the
        // much dimmer transmitted image along different paths.
        let span=max(0.005,a.attr.z-1.);
        let y=a.uv.y*a.attr.z;
        let lo=max(-span,y-1.);
        let hi=min(span,y+1.);
        let focus=sat((a.attr.w-2.)/0.41);
        // Each stratum spans the pixel and part of the shutter. Use
        // eight samples whose horizontal, vertical and time coordinates
        // have zero pairwise covariance. A slanted highlight then has
        // the same width when the bubble reverses direction.
        let samples=8+8*i32(min(1.,(hi-lo)*a.shape.w*0.159));
        var sum=vec4f(0.);
        for(var j=0;j<samples;j++){
            let offset=mix(lo,hi,(f32(j)+0.5)/f32(samples));
            let aperture=array<vec2f,8>(
                vec2f(1.,3.),vec2f(-5.,-5.),vec2f(7.,-1.),vec2f(-3.,7.),
                vec2f(3.,-7.),vec2f(-7.,1.),vec2f(5.,5.),vec2f(-1.,-3.)
            )[j%8];
            let sub=aperture*(0.0625/a.shape.w);
            sum+=bubbleSample(vec2f(a.uv.x,y-offset)+sub,a,focus);
        }
        // Integrated extinction between the viewer and each bubble keeps
        // far-side highlights from shining through the opaque plume.
        let rim=vec2f(0.5)/vec2f(textureDimensions(history));
        let mist=read(history,clamp(uv,rim,1.-rim));
        let front=mist.z/max(0.001,mist.y);
        let veil=ramp(-0.19,0.53,a.attr.x-front)*sat(-mist.a);
        let light=sum.rgb/max(0.001,sum.a);
        let coverage=sum.a*(hi-lo)/(2.*span*f32(samples));
        let alpha=sat(coverage*a.attr.y*fade*(1.-0.67*veil));
        return vec4f(light,alpha);
    }
    if(a.attr.w>0.5){
        return vec4f(a.tint,0.79*a.attr.y*fade*edge*(0.23+0.77*edge));
    }
    if(a.attr.w< -0.5){
        // Integrate a moving disk over the open shutter. The interval
        // during which the disk covers this ray is the overlap between
        // the trajectory and the corresponding chord of the drop.
        let span=max(0.03,a.attr.z-1.);
        let u=a.uv.x;
        let v=a.uv.y*a.attr.z;
        let chord=sqrt(sat(1.-u*u));
        let lo=max(-span,v-chord);
        let hi=min(span,v+chord);
        let fraction=sat((hi-lo)/(2.*span));
        let center=vec2f(u,v-0.5*(lo+hi));
        let focus=a.shape.x;
        let edge=length(center);
        let normal=a.polar*sqrt(sat(0.5+0.5*a.shape.z))*focus;
        let variance=max(0.14,0.72/a.shape.w)+0.41*(1.-focus);
        let width=variance+0.44*max(0.,hi-lo);
        let glint=(center-normal)/vec2f(variance,width);
        let caustic=(center+0.67*normal)/vec2f(0.19+variance,0.17+width);
        let sky=4.18*exp(-dot(glint,glint)*1.62)*variance/width;
        let prism=1.04*exp(-dot(caustic,caustic)*1.96)*(0.17+variance)/(0.17+width);
        let reflectance=0.081+0.31*sq(edge)+sky+prism;
        let shutter=1.-0.68*sq(sq(a.uv.y));
        let alpha=fade*shutter*sat(a.attr.y*fraction)*ramp(1.,mix(0.18,0.84,focus),edge);
        return vec4f(a.tint*reflectance,alpha);
    }
    let local=vec2f(a.uv.x,sign(a.uv.y)*y);
    let pole=dot(local,a.polar);
    let width=max(0.094,0.58/a.shape.w);
    let line=ramp(1.,0.45,r);
    // A round drop reflects the bright opening on one side and
    // focuses transmitted light into a second, broader highlight.
    let reflection=exp(-sq((pole-0.38)/width));
    let caustic=exp(-sq((pole+0.51)/(0.117+width)));
    let shine=0.17+0.71*caustic+1.79*reflection+0.25*r;
    let lit=mix(0.67+0.31*line,shine,ramp(0.73,2.1,a.shape.w));
    let coat=0.19+0.81*sq(1.-0.79*a.uv.y*a.uv.y);
    return vec4f(a.tint*lit,a.attr.y*fade*coat*ramp(1.,0.43,r));
}
