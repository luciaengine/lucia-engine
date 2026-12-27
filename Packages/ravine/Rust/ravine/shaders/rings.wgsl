@group(1) @binding(15) var waveKernel:texture_2d<f32>;

struct Ring{
    @builtin(position) pos:vec4f,
    @location(0) delta:vec2f,
    @location(1) wave:vec4f,
}
@vertex
fn release(@builtin(vertex_index) i:u32,@builtin(instance_index) index:u32)->Ring{
    let drop=touchdown(index);
    let t=drop.age;
    let radius=drop.radius/0.002;
    let momentum=radius*radius*radius*drop.speed/3.;
    let current=impactCurrent(drop.st);
    // Dense rafts suppress the short waves rapidly. A pocket of
    // clearer water beside the same crest can carry a train of rings.
    let air=select(0.,plungeState(drop.st).b,drop.st.y< -10.);
    let clear=exp(-2.87*air-1.32*current.z-2.42*current.w);
    let decay=ramp(drop.duration,0.64*drop.duration,t);
    let action=drop.excitation*min(momentum,5.3)*clear*decay;
    if(t<0. || action<0.032){
        return Ring(vec4f(2.,2.,0.,1.),vec2f(0.),vec4f(0.));
    }
    let axis=array<vec2f,6>(vec2f(-1,-1),vec2f(1,-1),vec2f(1,1),
                            vec2f(1,1),vec2f(-1,1),vec2f(-1,-1))[i];
    let hole=cavitySize(drop);
    let limit=min(0.287,max(0.026+t*0.431,3.8*hole.x));
    let pool=wavePool(drop.st.y);
    let center=(drop.st-pool.origin)+current.xy*t*0.74;
    let point=clamp(center+axis*limit,vec2f(0.),pool.span);
    let delta=point-center;
    let uv=(point+pool.offset)/vec2f(6.,9.);
    let pos=vec4f(2.*uv.x-1.,1.-2.*uv.y,0.,1.);
    return Ring(pos,delta,vec4f(t,action,hole));
}
// A central depression with a raised collar. Integrating across
// the whole footprint gives zero net displacement. The collapse
// produces a narrow jet which reverses its sign.
fn dimple(r:f32,width:f32,depth:f32)->vec2f{
    let x=sq(r/width);
    let weight=depth*exp(-x);
    return vec2f(1.-x,(x-2.)*2.*r/(width*width))*weight;
}
@fragment fn ringWave(a:Ring)->@location(0) vec4f{
    let r=length(a.delta);
    let t=a.wave.x;
    // The highest frequency packet has a finite group velocity.
    let margin=ramp(min(0.287,0.025+0.429*t),min(0.245,0.014+0.386*t),r);
    let radius=a.wave.z;
    let age=t/a.wave.w;
    if(margin<=0. && (age>3.78 || r>3.8*radius)){discard;}
    let coord=(vec2f(1000.*r,512.*t)+0.5)/vec2f(textureDimensions(waveKernel));
    let radial=textureSampleLevel(waveKernel,linearClamp,coord,0.).xy;
    let action=0.51*a.wave.y*margin;
    var displacement=radial*action;
    if(age<3.78 && r<3.8*radius){
        let depth=radius*sat(a.wave.y);
        let collapse=exp(-sq((age-0.69)/0.49))*ramp(0.,0.219,age);
        let jet=exp(-sq((age-2.04)/0.56));
        let hole=dimple(r,radius*0.96,-0.431*depth*collapse);
        let up=dimple(r,radius*0.53,0.896*depth*jet);
        displacement=displacement*(1.-0.81*collapse-0.23*jet)+hole+up;
    }
    let dh=displacement.y*a.delta/max(0.0001,r);
    return vec4f(-dh,displacement.x,abs(displacement.y));
}
