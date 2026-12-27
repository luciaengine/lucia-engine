// Both the visible surface and the parcels used to transport light must
// sample the same eddies at the same time along their ballistic paths.
struct Sheet{
    p:vec3f,
    fold:vec3f,
}
fn notch(x:f32,age:f32)->f32{
    let rim=0.052*sin(9.262*x+1.6)+0.032*cos(22.4*x-0.63);
    return rim*ramp(0.65,0.,-age*g.jetSpeed);
}
fn shear(x:f32,skin:f32,depth:f32)->vec2f{
    let crossStream=vec2f(0.038*x+0.022*sin(15.4*x),0.);
    if(skin==0.){return crossStream;}
    let s=1.-2.*depth;
    let lateral=2.*x*(0.019+abs(s)*0.043)+0.037*sin(7.6*s+23.02*x);
    let axial=s*(0.128+0.047*sin(36.4*x))+0.045*sin(13.4*x+14.*s);
    return crossStream+vec2f(lateral,axial);
}
fn foldSheet(center:vec3f,frame:vec4f,x:f32,age:f32,skin:f32,spill:Spill,born:f32)->Sheet{
    // The packed fourth component stores sqrt(relative depth) within
    // the incoming column. Conservation of volume fixes its height h
    // after a fall of duration t as h(t) = discharge / speed(t).
    let n=normalize(frame.xyz);
    let speed=length(vec2f(spill.water.z,0.21+9.81*max(0.,age)));
    let depth=sq(frame.w);
    let drift=shear(x,skin,depth)*max(0.,age);
    var p=center+vec3f(drift.x,0.,drift.y)-n*(spill.rate/speed)*depth;
    let time=-born;
    let lift=ramp(-0.133,-0.004,age);
    let u=vec2f(x*0.49,time*0.65)+skin*vec2f(1.742,0.317);
    let eddy=lod(u,0,2.54).rgb-0.5;
    let w=lod(vec2f(x*1.04+eddy.r*0.072,0.93*time+0.056*eddy.g)+skin*0.68,4,3.54);
    let decay=ramp(0.,0.93,age);
    let scatter=0.052*lift+0.236*decay+skin*(0.031+0.111*decay);
    let bend=(0.064*eddy.x+0.031*(w.z-0.5))*lift;
    p.x+=scatter*(0.84*eddy.r+0.29*eddy.g+0.071*(w.r-0.5));
    p+=n*(bend+scatter*(0.69*eddy.g+0.291*(w.z-0.47)+0.037*eddy.b));
    return Sheet(p,vec3f(eddy.xy,w.z));
}

// Follow the same material point as the sheet, including the time
// history of the waves arriving over the rock lip. Evaluate a short
// interval along that path for the velocity at the instant it tears.
fn attached(x:f32,born:f32,age:f32,skin:f32,spill:Spill)->Sheet{
    let b=spill.water;
    let frame=vec4f(normalize(vec3f(0.,g.jetSpeed,0.21+9.81*age)),skin*(25./127.));
    let p=vec3f(g.brink.x+x*g.lipWidth+b.y*age,b.x-age*(0.21+4.905*age),
                g.brink.y+b.z*age+notch(x,age));
    return foldSheet(p,frame,x,age,skin,spill,born);
}

// Light reaches the gorge from the opening above and in front of the
// cataract. Shear the grid so its depth axis follows that oblique beam.
// Offsetting depth by elevation fits the curved stream into 48 slices.
const opacitySize=vec3u(64,192,48);
fn opacityCoords(p:vec3f)->vec3f{
    let q=p-vec3f(g.brink.x,0.,g.impact.y);
    let st=q.xy-vec2f(0.269,1.39)*q.z;
    return (vec3f(st,q.z+0.36*q.y)+vec3f(1.24,0.64,1.))/vec3f(2.84,8.64,2.2);
}
@group(1) @binding(8) var deepShadow:texture_3d<f32>;
fn jetField(p:vec3f)->vec4f{
    let uvw=opacityCoords(p);
    let m=min(uvw.xy,1.-uvw.xy);
    let w=ramp(0.,0.028,min(m.x,m.y));
    let texel=clamp(uvw*vec3f(opacitySize),vec3f(0.5),vec3f(opacitySize)-0.5);
    let raw=textureSampleLevel(deepShadow,linearClamp,texel/vec3f(textureDimensions(deepShadow)),0.);
    return mix(vec4f(1.,0.,1.,0.),raw,w);
}
// Splash light is stored in the other half of the same volume. Here
// the dominant light arrives from above the opening in front of the
// cliff. Shear the vertical grid so a column follows this light.
const splashSize=vec3u(192,64,128);
const cloudGrid=vec3u(128,80,120);
const cloudOffset=vec3u(0,192,0);
// Transmitted sky, resolved area density, local extinction, and
// diffuse light returned by bubbles below this slice of the plume.
fn clusterAt(uvw:vec3f)->vec4f{
    let m=min(uvw,1.-uvw)*vec3f(cloudGrid);
    let visible=ramp(0.,2.81,min(min(m.x,m.z),uvw.y*f32(cloudGrid.y)));
    if(visible==0.){return vec4f(1.,0.,0.,0.);}
    let texel=clamp(uvw*vec3f(cloudGrid),vec3f(0.5),vec3f(cloudGrid)-0.5)+vec3f(cloudOffset);
    let q=textureSampleLevel(deepShadow,linearClamp,texel/vec3f(textureDimensions(deepShadow)),0.);
    return mix(vec4f(1.,0.,0.,0.),vec4f(q.r,2.5*sq(q.g),12.*sq(q.b),q.a),visible);
}
fn splashCoords(p:vec3f)->vec3f{
    let st=p.xz-g.impact-p.y*vec2f(0.13,0.28);
    return vec3f(st.x,p.y,st.y)*50.+vec3f(96.,11.,64.);
}
fn splashField(p:vec3f)->vec4f{
    let coord=splashCoords(p);
    let margin=min(coord,vec3f(splashSize)-coord);
    let w=ramp(0.57,5.13,min(margin.x,min(margin.y,margin.z)));
    if(w==0.){return vec4f(1.,0.,0.,0.);}
    let texel=coord.yxz+vec3f(64.,0.,0.);
    let raw=textureSampleLevel(deepShadow,linearClamp,texel/vec3f(textureDimensions(deepShadow)),0.);
    return mix(vec4f(1.,0.,0.,0.),raw,w);
}
// A patch of a folded stream can see the bright opening, the more
// diffuse light behind the falls, and light scattered by nearby foam.
fn jetLight(m:vec4f)->f32{
    return 0.118+0.227*m.w+1.153*m.x+0.171*m.z;
}
