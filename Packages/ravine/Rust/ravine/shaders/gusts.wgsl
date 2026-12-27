// The volume covers the channel in quarter-metre cells. XYZ describes
// motion shared by a branch and its dependents. W is the faster local
// load seen by small flexible organs. A wave packet travels up the +Z
// reach at about 2.4 m/s, with eddies shearing away from the main flow.
@group(0) @binding(1) var shelter:texture_3d<f32>;
@group(0) @binding(2) var windField:texture_storage_3d<rgba16float,write>;

fn currentLoad(p:vec3f,t:f32,site:vec4f)->vec4f{
    // Below the surface the roots carry the resistance. Longer blades
    // stream with the outgoing current and turn in the recirculation
    // either side of the impact, with a shorter crosswise ripple.
    let nearFall=ramp(5.1,0.87,length(p.xz-g.impact));
    let surge=0.76*sin(1.74*p.z-1.82*t+1.66*p.x)+0.34*sin(0.82*p.z+2.86*p.y-0.64*t);
    let wave=3.1*p.z+3.46*p.y-2.57*t+surge*0.81;
    let roll=sin(1.83*p.x+0.93*p.z-1.21*t+0.52*sin(wave));
    let curl=sin(wave+nearFall*1.14);
    let share=0.78+0.22*site.r+0.36*nearFall;
    let flow=vec3f(0.067*curl+0.046*roll,-0.032*curl-0.021*surge,0.118*surge+0.029*roll);
    return vec4f(share*flow,share*curl);
}

@compute @workgroup_size(4,4,4)
fn gusts(@builtin(global_invocation_id) id:vec3u){
    let p=g.windOrigin.xyz+g.windOrigin.w*(vec3f(id)+0.5);
    let site=textureLoad(shelter,vec3i(id),0);
    let t=g.breeze.x;
    if(p.y<0.){
        textureStore(windField,id,currentLoad(p,t,site));
        return;
    }
    let down=dot(p.xz,g.breeze.yz);
    let across=dot(p.xz,g.breeze.zy*vec2f(1.,-1.));
    // The lee recovers gradually. Only freely suspended limbs respond
    // to the long wave, while leaves in crevices can still flutter.
    let clear=ramp(0.057,0.815,site.r);
    let height=ramp(2.84,14.4,p.y);
    let sail=(0.556+0.444*site.g)*(0.872+0.128*height);
    let suspended=(0.24+0.76*site.a)*clear;
    let stiffness=site.b;
    let travel=down-g.breeze.w*t-0.182*p.y;
    let packet=0.5+0.5*sin(0.347*travel+0.41*sin(0.63*across+0.424*t));
    let surge=0.618+0.593*packet*packet;
    let eddy=0.71*across+0.83*down+0.383*p.y-2.19*t;
    let slow=0.596*travel+0.336*sin(0.629*across-0.33*t);
    let front=0.846*travel+0.146*p.y+0.528*sin(eddy*0.76);
    // Keep the phase nearly uniform across a crown. Local stiffness
    // limits the excursion without twisting adjacent parts of a limb.
    let bend=0.16+0.72*sin(0.31*travel+0.52*sin(0.38*across-0.24*t));
    let sweep=0.23*cos(0.34*across+0.16*down-0.91*t);
    let stroke=(0.004+0.052*height*height)*(1.-0.9*stiffness);
    let along=vec3f(g.breeze.y,0.037,g.breeze.z);
    let transverse=vec3f(g.breeze.z,0.074,-g.breeze.y);
    let offset=sail*surge*suspended*stroke*(along*bend+transverse*sweep);
    let falls=ramp(4.5,0.51,distance(p.xz,g.impact))*ramp(5.6,0.15,p.y);
    let whorl=sin(2.6*across+1.74*down+0.928*p.y-4.17*t+0.73*sin(eddy));
    let gust=0.804*sin(slow)+0.428*sin(front)+0.28*whorl+0.223*sin(eddy);
    let air=surge*sail*(0.146+gust)+0.35*falls*whorl;
    textureStore(windField,id,vec4f(offset,air));
}
