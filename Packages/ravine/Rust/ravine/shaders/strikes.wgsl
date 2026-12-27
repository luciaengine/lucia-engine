@group(0) @binding(1) var<storage> cliff:array<FaceNode>;
@group(0) @binding(2) var<storage,read_write> flights:array<SplashFlight>;

struct Arc{
    origin:vec2f,
    axis:vec2f,
    speed:f32,
    drag:f32,
    angle:f32,
    period:f32,
    terminal:f32,
    life:f32,
    radius:f32,
}
struct Motion{
    p:vec3f,
    v:vec3f,
}

// Integrate quadratic drag separately along the two axes. Horizontal
// drag acts relative to the air rushing away from the impact.
fn evaluateArc(arc:Arc,t:f32)->Motion{
    let x=t/arc.period-arc.angle;
    let turn=cos(min(0.,x))/cosh(max(0.,x));
    let height=log(turn/cos(arc.angle))/arc.drag;
    let vertical=-arc.terminal*select(tan(x),tanh(x),x>0.);
    let drift=1.+arc.drag*arc.speed*t;
    let st=arc.origin+arc.axis*(log(drift)/arc.drag+0.427*t);
    let v=arc.axis*(arc.speed/drift+0.427);
    return Motion(vec3f(st.x,height,st.y),vec3f(v.x,vertical,v.y));
}

fn cliffSplash(arc:Arc,hit:Strike)->Strike{
    let v=evaluateArc(arc,hit.time).v;
    let speed=max(0.,-dot(hit.normal,v));
    let weber=2.*arc.radius*speed*speed/0.0000725;
    let split=ramp(21.,123.,weber);
    let rough=hash(hit.point.zx*128.);
    // The part that stays on the wall feeds the wet film. Sufficiently
    // violent impacts expel a smaller drop with less normal momentum.
    if(split<0.064+rough*0.49){return hit;}
    var s=hit;
    let tangent=v+speed*hit.normal;
    let normal=speed*(0.175+0.216*rough)*sqrt(split);
    s.outlet=normal*hit.normal+tangent*(0.41-0.155*rough);
    s.size=arc.radius*(0.317+0.198*split-0.079*rough);
    var a=ejected(s,0.).p;
    if(a.y<=0.){return hit;}
    var lo=0.;
    var hi=0.93;
    for(var i=0;i<15;i++){
        let at=0.5*(lo+hi);
        if(ejected(s,at).p.y>0.){lo=at;}else{hi=at;}
    }
    let duration=(lo+hi)*0.5;
    let steps=u32(ceil(duration*51.));
    let dt=duration/f32(steps);
    for(var i=0u;i<steps;i++){
        let b=ejected(s,dt*f32(i+1u)).p;
        let contact=sweepSheet(a,b);
        if(contact.w<=1.){
            s.duration=dt*(f32(i)+contact.w);
            return s;
        }
        a=b;
    }
    let splash=ejected(s,duration);
    s.duration=duration;
    s.speed=max(0.,-splash.v.y);
    s.pool=splash.p.xz;
    return s;
}

fn firstStrike(arc:Arc,event:f32)->Strike{
    var a=vec3f(arc.origin.x,0.,arc.origin.y);
    // Over 18 ms the sag relative to a chord is less than a millimetre,
    // even for the finer droplets. Intersect each swept segment, since
    // sampling at frame times can miss the leading edge of a shelf.
    let segments=u32(ceil(arc.life*56.));
    let dt=arc.life/f32(segments);
    var hit:Strike;
    hit.event=event;
    for(var step=0u;step<segments;step++){
        let b=evaluateArc(arc,dt*f32(step+1u)).p;
        let contact=sweepSheet(a,b);
        if(contact.w<=1.){
            hit.point=mix(a,b,contact.w);
            hit.normal=contact.xyz;
            hit.time=(f32(step)+contact.w)*dt;
            return cliffSplash(arc,hit);
        }
        a=b;
    }
    hit.point=vec3f(a.x,0.,a.z);
    hit.time=arc.life;
    hit.pool=a.xz;
    hit.size=arc.radius;
    hit.speed=arc.terminal*tanh(arc.life/arc.period-arc.angle);
    return hit;
}

fn aimed(seed:f32,event:f32,arc:Arc)->Arc{
    let angle=6.283*hash(vec2f(seed,2.))+1.57*(hash(vec2f(seed,event+0.19))-0.5);
    var flow=arc;
    flow.axis=dir(angle);
    flow.origin+=flow.axis*0.154;
    return flow;
}

// Initial conditions vary with each release. The mesh and the flight
// are independent of view and frame time, so only trace a new path when
// the event changes. A direct time jump refreshes both paths.
@compute @workgroup_size(64)
fn collide(@builtin(global_invocation_id) id:vec3u){
    let slot=id.x;
    if(slot>=arrayLength(&flights)){return;}
    // Two in every five spray instances leave the impact bowl.
    let seed=f32((slot/2u)*5u+3u+slot%2u);
    let b=hash(vec2f(seed,33.));
    let c=hash(vec2f(seed,72.25));
    let phase=hash(vec2f(seed,51.));
    let offset=vec2f(hash(vec2f(seed,7.)),hash(vec2f(seed,76.)))-0.5;
    let h=0.84+2.7*sq(b)+0.56*c;
    let radius=0.00031+0.00136*sq(c)+0.00117*(1.-b);
    let k=0.000216/radius;
    let terminal=sqrt(9.81/k);
    let period=terminal/9.81;
    let theta=atan(h/terminal);
    let life=period*(theta+asinh(h/terminal));
    let clock=phase+g.eye.w/life;
    let elapsed=life*fract(clock);
    let event=floor(clock);
    let speed=0.66+2.08*c;
    let origin=g.impact+offset*vec2f(0.967,0.493);
    let initial=Arc(origin,vec2f(0.),speed-0.427,k,theta,period,terminal,life,radius);
    let arc=aimed(seed,event,initial);
    let old=flights[slot];
    var hit=old.hit;
    var last=old.last;
    if(old.life==0. || hit.event!=event){
        if(old.life>0. && hit.event==event-1.){
            last=hit;
        }else{
            last=firstStrike(aimed(seed,event-1.,initial),event-1.);
        }
        hit=firstStrike(arc,event);
    }
    let current=evaluateArc(arc,min(elapsed,hit.time));
    flights[slot]=SplashFlight(hit,last,current.p,elapsed,current.v,radius,origin,life,0.);
}
