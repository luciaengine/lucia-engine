// Trajectories are evaluated both while a drop is airborne and at
// contact with the pool. Use the same event clock and source in both.
struct Spring{
    source:vec3f,
    supply:f32,
    velocity:vec3f,
    flight:f32,
}
@group(1) @binding(12) var<storage> seeps:array<Spring>;
struct DripEvent{
    age:f32,
    fill:f32,
    radius:f32,
}
// Water gathers on the underside of an overhang. Vary release times
// within each period while keeping the supply steady. A mark from
// the previous release can survive while the next drop is forming.
fn dripEvent(seed:f32,site:Spring,previous:bool)->DripEvent{
    let a=hash(vec2f(seed,2.));
    let b=hash(vec2f(seed,33.));
    let phase=hash(vec2f(seed,51.));
    let rate=(0.071+2.2*sq(site.supply))*(0.6+0.94*a);
    let period=max(site.flight+0.138,1./rate);
    let clock=g.eye.w/period+phase;
    let offset=select(0.,1.,previous);
    let fill=0.112+0.35*min(0.73,period-site.flight-0.138);
    let release=fill+(period-site.flight-fill)*hash(vec2f(seed,floor(clock)-offset+903.83));
    let age=(fract(clock)+offset)*period-release;
    let radius=(0.00147+0.0021*site.supply)*(0.79+0.51*b);
    return DripEvent(age,fill,radius);
}

@group(1) @binding(14) var<storage> flights:array<SplashFlight>;

struct Landing{
    st:vec2f,
    age:f32,
    duration:f32,
    radius:f32,
    speed:f32,
    excitation:f32,
}
fn impactCurrent(st:vec2f)->vec4f{
    if(st.y> -10.){return vec4f(-0.008,0.064,0.,0.);}
    return foamState(st);
}
fn touchdown(slot:u32)->Landing{
    if(slot<10400u){
        // A rebound can touch water before or after the next release.
        // Follow the most recent landing with a nonzero normal velocity.
        let drop=flights[slot];
        var at=drop.last;
        var age=drop.age+(drop.life-at.time)-at.duration;
        let next=drop.age-drop.hit.time-drop.hit.duration;
        if(drop.hit.speed>0. && next>=0. && (at.speed<=0. || age<0. || next<age)){
            at=drop.hit;
            age=next;
        }
        let root=emissionPoint(drop.base,at);
        let power=ramp(0.19,0.61,plungeState(root).b);
        return Landing(at.pool,age,min(drop.life,0.53),at.size,at.speed,select(0.,power,at.speed>0.));
    }
    let i=slot-10400u;
    let site=seeps[i];
    let seed=f32(i);
    let s=site.source;
    let v=site.velocity;
    let speed=sqrt(v.y*v.y+19.62*s.y);
    let arrival=(v.y+speed)/9.81;
    let clear=select(0.,1.,arrival-site.flight<0.00001);
    var event=dripEvent(seed,site,false);
    if(event.age<arrival){event=dripEvent(seed,site,true);}
    return Landing(s.xz+arrival*v.xz,event.age-arrival,0.73,event.radius,speed,clear);
}

// Convert a fraction of the incoming kinetic energy to the potential
// energy of a displaced cavity. Its collapse time includes both the
// capillary and gravitational restoring pressures.
fn cavitySize(drop:Landing)->vec2f{
    let volume=drop.radius*drop.radius*drop.radius;
    let r=sqrt(sqrt(0.126*volume*drop.speed*drop.speed/9.81));
    let tau=sqrt(r/(9.81+0.0000725/(r*r)));
    return vec2f(r,tau);
}
