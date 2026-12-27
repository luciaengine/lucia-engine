// Sample the same gusts for every part of a plant, including the
// petiole, carrying limb and their depth-only shadow silhouettes.
@group(0) @binding(1) var gustNow:texture_3d<f32>;
@group(0) @binding(2) var gustLast:texture_3d<f32>;
@group(0) @binding(3) var gustSampler:sampler;

fn observer()->vec3f{
    return select(g.eye.xyz,g.eye.xyz*vec3f(1.,-1.,1.),g.light.w==1.);
}
fn windUVW(p:vec3f,aquatic:bool)->vec3f{
    // Do not leak surface agitation into a dry bank through the
    // interpolation kernel when a plant straddles the water line.
    let centre=g.windOrigin.w*0.5;
    let y=select(max(centre,p.y),min(-centre,p.y),aquatic);
    let extent=vec3f(textureDimensions(gustNow))*g.windOrigin.w;
    return (vec3f(p.x,y,p.z)-g.windOrigin.xyz)/extent;
}
fn windSample(uvw:vec3f)->vec4f{
    return textureSampleLevel(gustNow,gustSampler,uvw,0.);
}
fn lastWind(uvw:vec3f)->vec4f{
    return textureSampleLevel(gustLast,gustSampler,uvw,0.);
}
fn trackWind()->bool{
    return g.light.w==0. && g.res.w>0.;
}
fn woody(id:f32)->bool{
    return id==2. || id==5. || id==6. || id==7. || id==10.;
}
struct Bending{
    shift:vec3f,
    previous:vec3f,
    turn:vec3f,
}
fn stillPlant()->Bending{
    return Bending(vec3f(0.),vec3f(0.),vec3f(0.));
}
fn branch(p:vec3f,id:f32)->Bending{
    if(!woody(id)){return stillPlant();}
    let uvw=windUVW(p,false);
    let at=windSample(uvw).xyz;
    var delta=vec3f(0.);
    if(trackWind()){delta=lastWind(uvw).xyz-at;}
    return Bending(at,delta,vec3f(0.));
}

// Bending is zero at the node. Small leaves twist in the slipstream
// more readily than the rib of a large frond. The same calculation is
// used at both times for reprojection, including contact with the eye.
fn leafLoad(p:vec3f,w:f32,code:u32,eye:vec4f,air:vec4f)->vec4f{
    let t=eye.w;
    let offset=p-eye.xyz;
    let d=length(offset);
    let k=w*w;
    let kind=code&7u;
    if(kind==2u){
        let drag=ramp(0.46,0.074,d)*1.14*offset;
        let ripple=sin(dot(p,vec3f(7.84,5.57,3.54))-4.04*t+air.w);
        let stream=air.xyz+vec3f(0.028,-0.009,0.014)*ripple;
        return vec4f(k*(stream+drag),w*(0.092*air.w+0.087*ripple));
    }
    let push=ramp(0.597,0.094,d)*vec3f(offset.x*1.58,offset.y-0.569,offset.z*1.58);
    // Broadleaf vertices share a seed. Let neighbouring leaves flutter
    // out of phase and use their actual flexible length for tip travel.
    let leaf=kind==3u;
    let phase=select(0.,2.4*f32(code>>3u),leaf);
    let flutter=sin(dot(p,vec3f(6.13,7.23,5.81))-6.415*t+1.273*air.w+phase);
    let twist=sin(dot(p,vec3f(7.44,-4.78,8.38))-9.15*t+0.622*flutter-phase);
    let fan=(0.55+0.45*abs(air.w))*flutter;
    let wave=vec3f(0.067,0.015,0.087)*air.w+vec3f(0.026,0.031,-0.018)*fan;
    let flex=select(0.661*k+0.339*w,k,leaf);
    let shift=air.xyz+flex*(wave+vec3f(-0.002,0.012,0.004)*twist);
    return vec4f(shift+k*push,w*(0.102*air.w+0.146*fan+0.096*twist));
}
fn blade(p:vec3f,w:f32,code:u32)->Bending{
    let kind=code&7u;
    if(kind==7u){return stillPlant();}
    let uvw=windUVW(p,kind==2u);
    let atm=windSample(uvw);
    let at=leafLoad(p,w,code,vec4f(observer(),g.breeze.x),atm);
    var delta=vec3f(0.);
    if(trackWind()){delta=leafLoad(p,w,code,g.priorEye,lastWind(uvw)).xyz-at.xyz;}
    return Bending(at.xyz,delta,vec3f(0.781,-0.239,-0.576)*at.w);
}
