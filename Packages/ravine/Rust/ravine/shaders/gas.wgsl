// The continuous interface pass binds irradiance probes here. Bubble
// and spray passes use velocities in m/s and air volume fraction.
@group(1) @binding(6) var waterVolume:texture_3d<f32>;
struct Bubble{
    p:vec3f, age:f32,
    v:vec3f, radius:f32,
    // xyz encodes (1 - polar/equatorial radius) along the symmetry
    // axis. The fourth component is the rate of that deformation.
    strain:vec4f,
    previous:vec4f,
}
// The pressure solver can take zero, one or several steps per
// exposure. Keep the centre from just before its first step so that
// the rendered displacement includes the complete physical interval.
fn previousCenter(b:Bubble)->vec3f{
    return select(b.p,b.previous.xyz,b.previous.w==g.res.z);
}
fn polarRatio(b:Bubble)->f32{
    return max(0.395,1.-length(b.strain.xyz));
}
fn polarAxis(b:Bubble)->vec3f{
    let q=b.strain.xyz;
    let r2=dot(q,q);
    return select(vec3f(0.,1.,0.),q*inverseSqrt(max(1.e-14,r2)),r2>1.e-14);
}
// The largest inclusions carry surface caps. The finest bubbles
// disperse back into the continuous gas field soon after impact.
const largeBubbles=36000u;
const primaryBubbles=4u*largeBubbles;
fn bubbleLife(slot:u32)->f32{
    let dye=hash(vec2f(f32(slot),23.48));
    if(slot>=primaryBubbles){return 0.218+0.897*dye;}
    return select(8.,0.413+1.71*dye,slot>=largeBubbles);
}
const basinOrigin=vec3f(-3.75,-2.5,-25.);
const basinSize=vec3f(4.,2.5,3.75);
fn flowAt(p:vec3f)->vec4f{
    return textureSampleLevel(waterVolume,linearClamp,(p-basinOrigin)/basinSize,0.);
}
