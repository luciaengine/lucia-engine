// Spray from the rapids and upper channel. Once launched a drop no
// longer moves with the crest which supplied its initial momentum.
@group(0) @binding(1) var<storage,read_write> flights:array<SprayDrop>;

fn jumpFlow(st:vec2f,upper:bool)->vec4f{
    if(upper){return feederState(st);}
    return channelState(st);
}
fn jumpLevel(st:vec2f,upper:bool)->f32{
    if(upper){
        // Continue the contact test over the brink as the channel
        // bed drops out from under the arc.
        let t=max(0.,st.y-g.brink.y)/g.jetSpeed;
        return feederLevel(st)-t*(0.21+4.905*t);
    }
    return swellHeight(st)+riffleLevel(st);
}
fn breakWave(seed:vec2f,member:f32,upper:bool)->SprayDrop{
    let a=hash(seed+11.17);
    let b=hash(seed+8.321);
    var st=vec2f((a-0.44)*2.97,9.21+7.13*b);
    if(upper){
        let distance=0.07+3.16*pow(b,1.42);
        let bend=ramp(0.,2.8,distance);
        let axis=mix(g.brink.x,-1.26,bend)-0.312*distance*ramp(1.37,0.,distance);
        st=vec2f(axis+(a-0.5)*(1.07+0.69*bend),g.brink.y-distance);
    }
    let water=jumpFlow(st,upper);
    let speed=length(water.yz);
    let direction=water.yz/max(0.012,speed);
    let before=jumpFlow(st-direction*0.063,upper);
    let after=jumpFlow(st+direction*0.063,upper);
    let loss=dot(before.yz-after.yz,direction);
    let head=after.x-before.x;
    let rise=jumpLevel(st,upper)-water.x;
    var film=riffleFilm(st).w;
    var vertical=0.;
    if(upper){
        let wave=feederWaves(st);
        film=wave.w;
        vertical=clamp(wave.y,-0.23,0.64);
    }
    let breaker=ramp(0.028,0.67,loss+3.41*head);
    let crest=ramp(-0.006,0.043,rise+vertical*0.034);
    let air=sat(1.17*film+0.82*water.w);
    let power=(0.081+0.34*air+0.47*breaker+0.43*crest)*ramp(0.29,1.47,speed);
    let chance=ramp(0.146,0.546,power);
    if(hash(seed+14.28)>=chance){return SprayDrop();}

    // A small fan of liquid leaves the same point on the roller.
    // The light satellites separate sideways from its leading drop.
    let burst=hash(seed+13.172);
    let lateral=vec2f(-direction.y,direction.x)*(hash(seed+8.57)-0.5);
    let small=member>0.;
    let offset=seed+member*19.632;
    let spread=dir(6.283*hash(offset+9.721))*select(0.,0.19+0.61*hash(offset),small);
    let drift=water.yz*(0.34+0.52*hash(seed+18.19))+lateral*power+spread;
    let impulse=(0.52+sq(burst)*1.58+0.49*hash(offset+4.13))*power;
    let up=clamp(impulse+0.21*vertical,0.19,2.573);
    let radius=0.00077+select(0.00394,0.00223,small)*hash(offset+4.61);
    let strength=(0.56+0.417*hash(offset+15.17))*sat(0.18+power);
    let p=vec3f(st.x,water.x+rise+radius,st.y);
    return SprayDrop(p,0.,vec3f(drift.x,up,drift.y),radius,p,strength);
}

@compute @workgroup_size(128)
fn advanceSpray(@builtin(global_invocation_id) id:vec3u){
    let slot=id.x;
    let dt=g.res.w;
    if(slot>=arrayLength(&flights) || dt<=0.){return;}
    let upper=slot>=9200u;
    let family=f32(slot/4u);
    let period=0.482+0.217*hash(vec2f(family,7.61));
    let tick=g.eye.w/period+hash(vec2f(family,29.3));
    let age=fract(tick)*period;
    var drop=flights[slot];
    var duration=dt;
    if(age<dt){
        drop=breakWave(vec2f(family,floor(tick)),f32(slot%4u),upper);
        duration=age;
        flights[slot]=drop;
    }
    if(drop.radius<=0.){return;}
    drop.previous=drop.p;
    // Integrate gravity and quadratic drag. Use the mean velocity for
    // travel and test the moving surface along the trajectory.
    let steps=max(1,i32(ceil(duration*120.)));
    let h=duration/f32(steps);
    for(var i=0;i<steps;i++){
        drop.age+=h;
        let v=drop.v;
        let drag=(0.000216/drop.radius)*length(v);
        drop.v=(v-vec3f(0.,9.81*h,0.))/(1.+drag*h);
        drop.p+=0.5*h*(drop.v+v);
        if(drop.age>0.031 && drop.p.y<jumpLevel(drop.p.xz,upper)-drop.radius){
            drop.radius=0.;
            break;
        }
    }
    if(drop.age>0.689){drop.radius=0.;}
    flights[slot]=drop;
}
