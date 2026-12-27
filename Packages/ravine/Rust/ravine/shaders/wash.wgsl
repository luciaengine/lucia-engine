// Thickness in millimetres, film velocity in port heights per second,
// air fraction. The contact line pins as the film thins. Larger beads
// release and run together. Water can drain out through every edge.
struct Contact {
    dt:f32, aspect:f32, time:f32, retain:f32,
    incident:vec2f, flux:f32, gravity:f32,
}
@group(0) @binding(0) var<uniform> glass:Contact;
@group(0) @binding(1) var old:texture_2d<f32>;
@group(0) @binding(2) var next:texture_storage_2d<rgba16float,write>;

fn random(st:vec2f)->vec3f{
    var u=fract(st.xyx*vec3f(0.1031,0.11369,0.13787));
    u+=dot(u,u.yzx+31.71);
    return fract((u.xxy+u.yzz)*u.zyx);
}
fn load(p:vec2i)->vec4f{
    let size=vec2i(textureDimensions(old));
    if(any(p<vec2i(0)) || any(p>=size)){return vec4f(0.);}
    return textureLoad(old,p,0)*glass.retain;
}
@compute @workgroup_size(8,8,1)
fn flow(@builtin(global_invocation_id) id:vec3u){
    let p=vec2i(id.xy);
    let dims=vec2f(textureDimensions(old));
    let cell=vec2f(glass.aspect,1.)/dims;
    let dt=glass.dt;
    let here=load(p);
    var amount=vec4f(0.);
    var average=0.;
    var slope=vec2f(0.);
    // Gather the bilinear footprint of each parcel after it has moved.
    // The four destination weights of a parcel sum to one. The velocity
    // limiter guarantees that it cannot travel beyond this stencil.
    for(var j=-1;j<=1;j++){
        for(var i=-1;i<=1;i++){
            let r=vec2i(i,j);
            let q=load(p+r);
            let disp=clamp(q.yz*dt/cell,vec2f(-0.997),vec2f(0.997));
            let width=max(vec2f(0.),1.-abs(vec2f(r)+disp));
            amount+=q.x*width.x*width.y*vec4f(1.,q.yzw);
            if(abs(i)+abs(j)==1){
                average+=q.x*0.25;
                slope+=vec2f(r)*q.x;
            }
        }
    }
    let oldMass=amount.x;
    let momentum=amount.yzw/max(0.00001,oldMass);
    let g=glass.gravity;
    let st=(vec2f(p)+0.5-dims*0.5)*cell;
    let v=glass.incident;
    // Space and time variation in the pressure of the impinging spray.
    let advected=st-(v+vec2f(0.16,0.235))*glass.time*0.861;
    let swell=sin(advected.yx*vec2f(8.7,7.3)+sin(advected*6.37));
    let jets=advected*vec2f(9.51,7.13)+swell*0.713+0.27*cos(advected.yx*27.3);
    let cellId=floor(jets);
    let shape=random(cellId);
    let q=fract(jets)-0.067-shape.yz*0.866;
    let pulse=0.5+0.5*sin(5.37*glass.time+shape.x*31.);
    let shot=exp(-28.*dot(q,q))*pulse*shape.x;
    let spray=0.69+0.354*swell.y;
    let filmNoise=random(vec2f(p)*0.43+floor(glass.time*49.));
    let incident=glass.flux*dt*spray*(0.181+34.89*shot+5.33*pow(filmNoise.r,7.));
    let deposit=oldMass+incident;
    let h=clamp(deposit+(average-here.x)*dt*6.92-dt*(0.091+1.77*oldMass),0.,1.16);
    let mobility=smoothstep(0.035,0.296,h);
    let release=incident/(deposit+0.001);
    let radial=normalize(q+vec2f(0.0001,0.));
    let arrival=1.69*v+radial*(0.67+1.81*shot);
    let velocity=mix(momentum.xy,arrival,release);
    // Gravity drives the mobile film. Viscous drag arrests thin edges.
    let slide=g*2.081*(1.-exp(-11.1*h*h));
    let pressure=vec2f(0.,slide)-slope*1.41;
    let drag=exp(-dt*(17.3-7.1*mobility));
    let drift=mix(pressure,velocity,drag)*(0.82+0.18*mobility);
    let foam=mix(momentum.z,0.28+0.64*filmNoise.g,release)*exp(-dt*5.43);
    textureStore(next,p,vec4f(h,drift,foam));
}
