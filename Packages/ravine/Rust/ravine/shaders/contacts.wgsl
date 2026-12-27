// The last flight can still be launching waves when the next begins.
// Keep both contacts, together with the current position and velocity.
struct Strike{
    point:vec3f,
    time:f32,
    normal:vec3f,
    event:f32,
    // The main secondary droplet. Speed is zero when the last
    // contact is rock. Only a water landing can produce a new ring.
    outlet:vec3f,
    duration:f32,
    pool:vec2f,
    size:f32,
    speed:f32,
}
struct SplashFlight{
    hit:Strike,
    last:Strike,
    p:vec3f,
    age:f32,
    v:vec3f,
    radius:f32,
    base:vec2f,
    life:f32,
    padding:f32,
}

// Recover the emitting spot for either event. The launch position
// and horizontal flight share the same azimuth.
fn emissionPoint(base:vec2f,hit:Strike)->vec2f{
    return base+normalize(hit.point.xz-base)*0.154;
}

struct Bead{
    p:vec3f,
    v:vec3f,
}
// Linearize drag over the short secondary arc using the characteristic
// speed of this flight. This gives a closed form for position at any
// time and the same contact time in the droplet and wave passes.
fn ejected(s:Strike,t:f32)->Bead{
    let rate=0.000216*sqrt(dot(s.outlet,s.outlet)+9.81*max(0.,s.point.y))/max(0.00013,s.size);
    let drag=max(0.124,rate);
    let gravity=vec3f(0.,-9.81,0.);
    let terminal=gravity/drag;
    let weight=exp(-drag*t);
    let velocity=(s.outlet-terminal)*weight+terminal;
    let travel=(s.outlet-terminal)*((1.-weight)/drag)+terminal*t;
    return Bead(s.point+s.normal*s.size+travel,velocity);
}
