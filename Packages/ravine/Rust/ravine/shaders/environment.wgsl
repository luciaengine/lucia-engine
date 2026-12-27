// Project the submerged part of the solar ray into air. The shadow map
// follows Snell's law at the mean surface, even on the steep channel walls.
fn solarPoint(p:vec3f)->vec3f{
    let s=g.light.xyz;
    let w=refract(-s,vec3f(0.,1.,0.),0.75019);
    let delta=(w.xz/w.y-s.xz/s.y)*max(0.,-p.y);
    return p+vec3f(delta.x,0.,delta.y);
}
fn sunVisibility(p:vec3f)->f32{
    let clip=g.sun*vec4f(solarPoint(p),1.);
    return textureSampleCompareLevel(sunMap,pcf,uvOf(clip),clip.z-0.00005);
}
fn sunDisk(p:vec3f,n:vec3f,exitPoint:vec3f,depth:f32)->f32{
    let clip=g.sun*vec4f(solarPoint(p+0.011*n),1.);
    let uv=uvOf(clip);
    let z=clip.z-0.000067;
    // Two depth bands share a sun map. The foreground band has a
    // narrower penumbra than the canopy. Test their difference locally
    // so the hard contact never inherits the canopy's filter radius.
    let opening=g.sun*vec4f(exitPoint,1.);
    let refracted=ramp(0.,0.19,depth);
    let near=min(z-1.42/63.,mix(z,opening.z-0.037/63.,refracted));
    // The sample pattern stays in light space. Moving it with frame
    // jitter would make the projected flecks of sunlight swim.
    let step=vec2f(1./32.,1./56.);
    let o=vec2f(0.00419,0.00332);
    let tangent=o.yx*vec2f(-1.,1.);
    let u=step*o;
    let v=step*tangent;
    let mask=textureSampleCompareLevel(sunMap,pcf,uv+u,z)
        +textureSampleCompareLevel(sunMap,pcf,uv-u,z)
        +textureSampleCompareLevel(sunMap,pcf,uv+v,z)
        +textureSampleCompareLevel(sunMap,pcf,uv-v,z);
    let far=textureSampleCompareLevel(sunMap,pcf,uv+u,near)
        +textureSampleCompareLevel(sunMap,pcf,uv-u,near)
        +textureSampleCompareLevel(sunMap,pcf,uv+v,near)
        +textureSampleCompareLevel(sunMap,pcf,uv-v,near);
    let contact=sat(1.-(far-mask)*0.25);
    if(contact<0.0001){return 0.;}
    // Trace the upper portion of rays from their refracted footprint.
    // Estimate blocker range from a set of depth intervals. Bilinear
    // comparisons preserve the partial coverage of a twig or leaf.
    let skyUV=mix(uv,uvOf(opening),refracted);
    var tap=vec2f(0.6171,-0.7869);
    var sum=vec3f(0.);
    for(var i=0;i<8;i++){
        let at=skyUV+step*tap*sqrt((f32(i)+0.4)/8.)*(0.0391+0.0037*depth);
        let full=textureSampleCompareLevel(sunMap,pcf,at,near);
        let mid=textureSampleCompareLevel(sunMap,pcf,at,near-3.63/63.);
        let high=textureSampleCompareLevel(sunMap,pcf,at,near-8.51/63.);
        sum+=vec3f(mid-full,high-mid,1.-high);
        tap=vec2f(tap.x*-0.73737-tap.y*0.67549,tap.x*0.67549+tap.y*-0.73737);
    }
    let distanceToBlocker=(7.1*0.72+dot(sum,vec3f(1.81,6.14,11.38)))/(0.72+sum.x+sum.y+sum.z);
    let standOff=(z-near)*63.-depth*0.33;
    let cone=step*0.00465*(distanceToBlocker+standOff);
    var canopyLight=0.;
    let samples=28;
    for(var i=0;i<samples;i++){
        let delta=cone*sqrt((f32(i)+0.5)/f32(samples))*tap;
        canopyLight+=textureSampleCompareLevel(sunMap,pcf,skyUV+delta,near);
        tap=vec2f(tap.x*-0.73737-tap.y*0.67549,tap.x*0.67549+tap.y*-0.73737);
    }
    return contact*canopyLight/f32(samples);
}
fn sunLight(p:vec3f,n:vec3f)->f32{
    return sunDisk(p,n,p,0.);
}
fn probeUV(p:vec3f)->vec3f{
    let uvw=(p+vec3f(8.,4.,30.))/vec3f(16.,17.6,54.4);
    return vec3f(clamp(uvw.x,0.00625,0.99375)/6.,uvw.yz);
}
fn skyLight(p:vec3f)->f32{
    let clip=g.sky*vec4f(p,1.);
    let uv=uvOf(clip);
    let z=clip.z-0.001;
    return 0.25*(textureSampleCompareLevel(skyMap,pcf,uv+vec2f(0.003,0.001),0,z)
        +textureSampleCompareLevel(skyMap,pcf,uv-vec2f(0.003,0.001),0,z)
        +textureSampleCompareLevel(skyMap,pcf,uv+vec2f(-0.002,0.002),0,z)
        +textureSampleCompareLevel(skyMap,pcf,uv+vec2f(0.002,-0.002),0,z));
}
fn daylight(d:vec3f)->vec3f{
    let up=max(0.052,d.y);
    let mu=clamp(dot(d,g.light.xyz),-1.,1.);
    let forward=max(0.,mu);
    let light=vec3f(1.,0.915,0.72);
    let phase=0.0059/pow(1.72-1.687*mu,1.5);
    let air=1.-exp(-vec3f(0.095,0.228,0.491)/up);
    var radiance=(0.79+0.38*mu*mu)*air*vec3f(2.17,2.41,3.45)+light*(0.059+phase);
    radiance+=vec3f(0.91,0.84,0.77)*ramp(0.63,0.07,up);
    let wind=vec3f(0.00177,0.,0.00055)*g.eye.w+g.eye.xyz*0.000212;
    let view=d/up;
    let sun=g.light.xyz/g.light.y;
    var transmission=1.;
    var result=vec3f(0.);
    // Integrate a layer of wind-driven cumulus. Sample towards the sun
    // for a warm rim and retain a cooler multiple-scatter term in shade.
    for(var i=0;i<8;i++){
        let u=(f32(i)+0.5)/8.;
        let p=wind+view*(0.231+0.138*u);
        let vapor=cloud(p);
        let cover=0.71*vapor.w+0.29*vapor.r;
        let density=ramp(0.556,0.732,cover+0.067*(1.-4.*sq(u-0.5)));
        let dark=cloud(p+sun*0.062);
        let direct=exp(-3.3*ramp(0.49,0.72,0.74*dark.w+0.26*dark.x)*(1.-u));
        let scatter=light*(0.69+1.41*direct)*(1.+1.96*phase)+vec3f(0.086,0.17,0.278);
        let opacity=1.-exp(-density*0.72);
        result+=transmission*opacity*scatter;
        transmission*=1.-opacity;
    }
    let disc=60.*ramp(0.999978,0.999993,forward)+6.*pow(forward,1042.);
    return result+transmission*(radiance+light*disc);
}
// A break in the upstream crown admits diffuse sky into the narrower arm.
fn clearing(p:vec3f)->f32{
    let q=(p.xz+vec2f(0.13,-0.23)*p.y-vec2f(0.37,9.4))*vec2f(0.64,0.227);
    return exp(-dot(q,q));
}
fn haze(c:vec3f,p:vec3f)->vec3f{
    let t=distance(p,g.eye.xyz);
    let suspended=0.23+0.77*ramp(0.43,6.71,p.y);
    let mist=1.-exp(-suspended*(0.00051*t+0.000198*sq(max(0.,t-9.))+0.00049*sq(max(0.,p.z-7.))));
    return mix(c,vec3f(0.227,0.319,0.361),mist);
}
// Snap the detailed sunlight grid to the world so the lines stay put as
// the camera moves. The lower part of the atlas covers the entire reach.
fn focusCenter()->vec2f{return round(g.eye.xz*64.)/64.;}
// Shear the underwater field along the refracted solar direction. A
// vertical column then needs to cover only the deviation due to waves.
const beamWidth=384u;
const beamDepth=0.21875;
const atlasHeight=1536.;
fn beamRate(outer:bool)->f32{
    return select(96.,40.,outer);
}
fn beamCorner(rate:f32)->vec2f{
    // Both layers are snapped directly to river coordinates. Rays
    // in the overlap stay at the same locations on every frame.
    let mid=g.eye.xz-1.42*beamDrift();
    return round(mid*rate)-0.5*f32(beamWidth);
}
fn beamDrift()->vec2f{
    let flat=refract(-g.light.xyz,vec3f(0.,1.,0.),0.75019);
    return flat.xz/max(-flat.y,0.25);
}
fn beamTile(i:u32)->vec2u{
    return vec2u(256u,0u)+vec2u(i%2u,i/2u)*beamWidth;
}
fn beamSample(st:vec2f,slice:u32)->f32{
    if(slice==0u){return 1.;}
    let i=slice-1u;
    let pixel=st+vec2f(beamTile(i/4u));
    let raw=textureSampleLevel(photons,linearClamp,pixel/vec2f(textureDimensions(photons)),0.);
    return raw[i%4u];
}
fn beamCoverage(uv:vec2f)->f32{
    let edge=min(uv,vec2f(f32(beamWidth))-uv);
    return ramp(19.,76.,min(edge.x,edge.y));
}
fn layerFocus(uv:vec2f,h:f32)->f32{
    let f=clamp(h/beamDepth,0.,16.);
    let i=min(15u,u32(f));
    return mix(beamSample(uv,i),beamSample(uv,i+1u),f-f32(i));
}
fn beamFocus(st:vec2f,h:f32,broad:f32)->f32{
    let x=st-beamDrift()*h;
    let small=x*beamRate(false)-beamCorner(beamRate(false));
    let large=x*beamRate(true)-beamCorner(beamRate(true));
    let a=beamCoverage(small);
    let b=beamCoverage(large);
    var power=broad;
    if(b>0. && a<1.){
        let pixel=large+vec2f(0.,2.*f32(beamWidth));
        power=mix(power,layerFocus(pixel,h),b);
    }
    if(a>0.){power=mix(power,layerFocus(small,h),a);}
    return mix(broad,power,ramp(17.,15.,h/beamDepth));
}
fn incident(st:vec2f,h:f32,fine:bool)->vec4f{
    let spacing=select(32.,64.,fine);
    let offset=select(vec2f(4.,25.),vec2f(2.,20.)-focusCenter(),fine);
    let scale=spacing/vec2f(textureDimensions(photons));
    let s0=(st+offset)*scale;
    let low=select(0.,1152.5/atlasHeight,fine);
    let high=select(1151.5/atlasHeight,1407.5/atlasHeight,fine);
    let central=refract(-g.light.xyz,vec3f(0.,1.,0.),0.75019);
    let base=s0+central.xz/central.y*scale*h;
    let limit=255.5/f32(textureDimensions(photons).x);
    let ray=textureSampleLevel(photons,linearClamp,vec2f(min(limit,base.x),clamp(base.y,low,high)),0.);
    let bend=s0-ray.xy*scale*h;
    let uv=mix(base,bend,0.88);
    let field=textureSampleLevel(photons,linearClamp,vec2f(min(limit,uv.x),clamp(uv.y,low,high)),0.);
    let area=1.+h*(field.z+h*field.w);
    // The solar disc and unresolved capillary waves give a finite
    // footprint to the fold even where the signed area goes to zero.
    let intensity=inverseSqrt(area*area+0.013+0.0096*h*h);
    let foot=st-h*field.xy;
    return vec4f(foot,beamFocus(st,h,intensity),h);
}
fn waveBundle(p:vec3f)->vec4f{
    let h=max(0.,-p.y);
    let broad=incident(p.xz,h,false);
    let offset=abs(broad.xy-g.eye.xz);
    let near=ramp(1.86,1.14,max(offset.x,offset.y));
    if(near==0.){return broad;}
    let local=incident(p.xz,h,true);
    return mix(broad,local,near*(0.78-0.43*ramp(0.44,2.45,h)));
}
fn channelState(st:vec2f)->vec4f{
    let s=vec2f(st.x+3.5,min(st.y-7.,12.96875));
    let px=clamp(s*16.,vec2f(0.5),vec2f(111.5,207.5));
    return textureSampleLevel(torrent,linearClamp,px/vec2f(textureDimensions(torrent)),0.);
}
fn channelShore(st:vec2f)->vec4f{
    let s=vec2f(st.x+3.5,st.y-7.);
    let px=clamp(s*16.,vec2f(0.5),vec2f(111.5,207.5));
    return textureSampleLevel(torrent,linearClamp,(px+vec2f(256.,272.))/vec2f(textureDimensions(torrent)),0.);
}
// Surface transport on the boulder steps. The long axis of this
// 12 m reach is stored along x to fit below the splash records.
const riffleOrigin=vec2f(-2.8,7.28);
const riffleScale=40.;
struct SprayDrop{
    p:vec3f, age:f32,
    v:vec3f, radius:f32,
    previous:vec3f, opacity:f32,
}
fn riffleFilm(st:vec2f)->vec4f{
    let cell=(st-riffleOrigin).yx*riffleScale;
    let px=clamp(cell,vec2f(0.5),vec2f(479.5,223.5));
    return textureSampleLevel(torrent,linearClamp,(px+vec2f(0.,1680.))/vec2f(textureDimensions(torrent)),0.);
}
fn feederState(st:vec2f)->vec4f{
    let s=vec2f(st.x+5.,13.125+max(-0.09375,g.brink.y-st.y));
    let px=clamp(s*16.,vec2f(0.5,208.5),vec2f(111.5,271.5));
    let f=textureSampleLevel(torrent,linearClamp,px/vec2f(textureDimensions(torrent)),0.);
    return vec4f(f.xy,-f.z,f.w);
}
fn feederWaves(st:vec2f)->vec4f{
    let coord=(st+vec2f(3.,29.03))*64.;
    let px=clamp(coord,vec2f(0.5),vec2f(191.5,255.5));
    return textureSampleLevel(torrent,linearClamp,(px+vec2f(256.,0.))/vec2f(textureDimensions(torrent)),0.);
}
fn plungeState(st:vec2f)->vec4f{
    let px=clamp((st+vec2f(4.25,25.75))*40.,vec2f(0.5),vec2f(255.5));
    return textureSampleLevel(torrent,linearClamp,(px+vec2f(0.,272.))/vec2f(textureDimensions(torrent)),0.);
}
fn impactFlux(st:vec2f)->vec4f{
    let cell=clamp(32.+25.*(st-g.impact),vec2f(0.5),vec2f(63.5));
    return textureSampleLevel(torrent,linearClamp,(cell+vec2f(384.,272.))/vec2f(textureDimensions(torrent)),0.);
}
fn foamState(st:vec2f)->vec4f{
    let cell=clamp(48.*(st+vec2f(4.25,25.75)),vec2f(0.5),vec2f(383.5,767.5));
    return textureSampleLevel(torrent,linearClamp,(cell+vec2f(0.,528.))/vec2f(textureDimensions(torrent)),0.);
}
// Three adjacent 256 sample/metre fields below the radiance strips.
// The same layout transforms droplet landings and surface samples.
struct WavePool{
    origin:vec2f,
    span:vec2f,
    offset:vec2f,
}
fn wavePool(z:f32)->WavePool{
    if(z< -10.){return WavePool(vec2f(-4.5,-25.),vec2f(6.,5.),vec2f(0.));}
    if(z<0.){return WavePool(vec2f(-3.,-7.5),vec2f(3.,4.),vec2f(0.,5.));}
    return WavePool(vec2f(-3.,3.5),vec2f(3.,4.),vec2f(3.,5.));
}
fn ringWaves(st:vec2f)->vec4f{
    let pool=wavePool(st.y);
    let d=st-pool.origin;
    let margin=min(d,pool.span-d);
    let mask=ramp(0.003,0.141,min(margin.x,margin.y));
    if(mask==0.){return vec4f(0.);}
    let point=vec2f(512.,768.)+(d+pool.offset)*256.;
    return textureSampleLevel(torrent,linearClamp,point/vec2f(textureDimensions(torrent)),0.)*mask;
}
fn riverHeight(st:vec2f)->f32{
    if(st.y<=7.2){return 0.;}
    let a=channelState(st);
    return a.x*ramp(7.21,8.29,st.y);
}
// The last wet cross section fixes elevation, transverse and forward
// momentum, and entrained air at every point along the lip. Sample the
// incident turbulence in the birth coordinates of a parcel. Its launch
// velocity then stays constant for the entire ballistic trajectory.
struct Spill{
    water:vec4f,
    rate:f32, // m³/s per metre of sill
}
fn launch(x:f32,born:f32)->Spill{
    let lateral=clamp(g.lipWidth*x,-0.488,0.465);
    let elapsed=max(0.,g.eye.w-born);
    let row=clamp(240.*elapsed-0.5,0.5,255.5);
    let px=vec2f(112.+(g.brink.x+5.+lateral)*16.,row);
    let record=textureSampleLevel(torrent,linearClamp,px/vec2f(textureDimensions(torrent)),0.);
    let gauge=textureSampleLevel(torrent,linearClamp,(px+vec2f(42.,0.))/vec2f(textureDimensions(torrent)),0.);
    let momentum=gauge.zw/max(0.021,gauge.x);
    let stream=vec4f(record.x,momentum,record.w);
    let roll=lod(vec2f(x*0.51,-0.39*born),0,3.8).rgb-0.5;
    let surge=lod(vec2f(x*0.73,-0.57*born),4,4.14).rgb-0.5;
    let rim=vec2f(480.+lateral*64.,min(120.*elapsed+0.5,255.5));
    let crest=textureSampleLevel(torrent,linearClamp,rim/vec2f(textureDimensions(torrent)),0.);
    let vertical=crest.x+0.61*elapsed*clamp(crest.y,-0.244,0.244);
    let level=clamp(stream.x,4.59,4.773)+0.064*roll.r+0.038*surge.b+vertical;
    // The last fraction of a cell represents the convergent sides of
    // the notch. Their inward momentum narrows the free jet below it.
    // Keep the incoming momentum of the resolved cells. The missing
    // fraction turns along the tangent of the curving rock lip.
    let sweep=0.312*clamp(stream.z,1.19,1.976);
    let tangent=mix(sweep,clamp(stream.y,-0.37,0.43),0.279);
    let jetRoll=lod(vec2f(0.253*x+1.79,-0.261*born),0,4.52).rgb-0.5;
    let lateralSpeed=tangent+0.22*roll.g+0.098*surge.y-0.372*x+0.026+jetRoll.x*0.49;
    let axial=clamp(stream.z,1.19,1.976)+0.078+0.231*roll.r+0.139*surge.z+jetRoll.y*0.49;
    let bubbles=clamp(stream.w*0.81+0.26*crest.z+0.43*crest.w,0.,0.91);
    let rate=max(0.009,gauge.x+clamp(crest.x,-0.72*gauge.y,0.72*gauge.y)*stream.z);
    return Spill(vec4f(level,lateralSpeed,axial,bubbles),rate);
}
// Mean trajectory for optical sampling between the two solved sections.
fn jetAxis(age:f32)->vec2f{return mix(g.brink,g.impact,age/g.flightTime);}
// The last composite and the following particle draws write to these
// attachments together. Keep the two depths separate at thin edges.
struct Composite{
    @location(0) light:vec4f,
    @location(1) particles:vec4f,
}
@group(2) @binding(0) var scene:texture_2d<f32>;
@group(2) @binding(1) var depth:texture_depth_2d;
@group(2) @binding(2) var reflection:texture_2d<f32>;
@group(2) @binding(3) var rays:texture_2d<f32>;
@group(2) @binding(4) var image:texture_2d<f32>;
@group(2) @binding(5) var history:texture_2d<f32>;

@group(2) @binding(6) var surfaces:texture_2d_array<f32>;
fn poolAt(pixel:vec2i)->vec4f{return textureLoad(surfaces,pixel,0,0);}
fn jetAt(pixel:vec2i)->vec4f{return textureLoad(surfaces,pixel,1,0);}
fn inletAt(pixel:vec2i)->vec4f{return textureLoad(surfaces,pixel,4,0);}
fn interfaceAt(pixel:vec2i)->vec4f{
    let pool=poolAt(pixel);
    let jet=jetAt(pixel);
    return select(pool,jet,jet.w>0.065 && (pool.w<=0.065 || jet.w<pool.w));
}

fn read(t:texture_2d<f32>,uv:vec2f)->vec4f{return textureSampleLevel(t,linearClamp,uv,0.);}
fn zAt(uv:vec2f)->f32{
    return textureLoad(depth,vec2i(clamp(uv*g.res.xy,vec2f(0.),g.res.xy-1.)),0);
}
fn position(uv:vec2f)->vec3f{return unproject(uv,zAt(uv));}

@group(2) @binding(7) var canopy:texture_2d<f32>;

// For a flat interface, solve for the horizontal distance travelled in
// air. The remainder is the submerged part of the ray. Starting at the
// critical-angle bound makes Newton's method monotone even at the shore.
fn airLeg(radius:f32,h:f32,depth:f32)->f32{
    let eta=0.75019;
    let k=1.-eta*eta;
    var l=max(0.,radius-depth*1.1347);
    for(var i=0;i<4;i++){
        let inv=inverseSqrt(h*h+k*l*l);
        let q=depth*eta*inv;
        l-=(l*(1.+q)-radius)/(1.+q*h*h*inv*inv);
    }
    return l;
}
// On the upward view the specular direction is set by the segment
// from the surface to the sample. The underwater segment bends toward
// the normal and should not affect the glint on an exposed wet leaf.
fn surfaceObserver(p:vec3f)->vec3f{
    let eye=g.eye.xyz-p;
    if(g.light.w!=4. || p.y<=0.){return normalize(eye);}
    let h=max(0.024,p.y);
    let r=max(0.0001,length(eye.xz));
    let s=airLeg(r,h,max(0.,-g.eye.y))/r;
    return normalize(vec3f(eye.x*s,-h,eye.z*s));
}
// Stereographic view of the entire hemisphere above the pool. Refracted
// light from outside the display can enter the viewing cone of a diver.
fn windowClip(p:vec3f)->vec4f{
    let offset=p-g.eye.xyz;
    let r=max(0.0001,length(offset.xz));
    let h=max(0.024,p.y);
    let s=airLeg(r,h,max(0.,-g.eye.y));
    // At a steep bank the waterline can be closer than the furthest
    // exit point for a flat surface. Extend the submerged side of the
    // boundary to the horizon, sealing grazing directions on wavy water.
    let rim=ramp(0.,-0.096,p.y);
    let xy=offset.xz/r*mix(s/(sqrt(h*h+s*s)+h),1.032,rim);
    let z=max(0.009,length(offset));
    return vec4f(xy*z,z-0.01,z);
}
fn windowUV(air:vec3f)->vec2f{
    let proj=air.xz/(1.+max(0.,air.y));
    return 0.5+proj*vec2f(0.5,-0.5);
}
fn windowDir(uv:vec2f)->vec3f{
    let p=(uv-0.5)*vec2f(2.,-2.);
    let r=dot(p,p);
    return vec3f(2.*p.x,1.-r,2.*p.y)/(1.+r);
}
const poolAbsorption=vec3f(0.424,0.194,0.229);
// Scattering over a path of length t and mean depth h. Use the same
// medium for the bed, internal reflections, suspended silt and bubbles.
fn waterPath(c:vec3f,t:f32,h:f32)->vec3f{
    let trans=exp(-t*poolAbsorption);
    let shadow=ramp(0.04,3.8,h);
    let fog=mix(vec3f(0.017,0.096,0.076),vec3f(0.003,0.041,0.051),shadow);
    return c*trans+fog*(1.-trans);
}

// Splashing sheets and the drops shed by their rims share a launch
// position, a time of impact and a velocity field. Each pulse breaks
// differently depending on the returning wave at that point.
struct Ejection {
    p:vec3f,
    velocity:vec3f,
    turbulence:f32,
    age:f32,
    power:f32,
    radius:f32,
    finger:f32,
}
fn splashClock(seed:f32)->vec2f{
    let phase=hash(vec2f(seed,0.247));
    let period=0.58+0.717*hash(vec2f(seed,0.17));
    let event=g.eye.w/period+phase;
    return vec2f(floor(event),period*fract(event));
}
fn freeFan(seed:f32,u:f32,r:f32)->Ejection{
    let clock=splashClock(seed);
    let site=vec2i(384+i32(seed),336);
    let foot=textureLoad(torrent,site,0);
    let launch=textureLoad(torrent,site+vec2i(0,1),0).xyz;
    let key=vec2f(seed*0.273,clock.x);
    let angle=hash(key+1.89);
    let threshold=hash(key+4.91);
    let local=vec2f(u*0.14,r*0.26)+key.yx*0.17;
    let noise=lod(local,5,3.54);
    // Corrugation at the free rim grows as the sheet is stretched.
    // Use the same coordinates on each finger for film and shed drops.
    let capillary=lod(vec2f(0.152*u,0.061*r)+key*0.17,0,3.44);
    let wrinkled=lod(vec2f(0.472*u,0.34*r)+vec2f(1.37,2.14)*key,4,4.07);
    let border=ramp(0.87,0.01,r);
    let edge=(capillary.g-0.5+0.29*(wrinkled.g-0.5))*border;
    let launchTime=r*(0.104+0.101*threshold)+0.038*sq(u)+0.033*(noise.g-0.5)-0.043*edge;
    let elapsed=clock.y-launchTime;
    let age=max(0.,elapsed);
    let scatter=0.329*(noise.y-0.5)+0.334*(noise.x-0.5)+0.71*edge;
    let tilt=(angle-0.5)*u;
    let up=launch.y*clamp(0.96+scatter+0.33*tilt-0.271*u*u-0.39*r,0.11,1.27);
    let axis=normalize(launch.xz+vec2f(0.0001,0.));
    let across=vec2f(-axis.y,axis.x);
    let outflow=launch.xz*(1.+0.73*scatter-0.18*u*u-0.26*r+0.184*border*(wrinkled.x-0.5));
    let width=0.049+0.117*angle;
    let start=foot.xz+across*u*width;
    let drift=outflow+across*(0.67*u+0.59*scatter+0.31*border*(wrinkled.y-0.5));
    // A free sheet retracts at sqrt(2*sigma/(rho*h)). As the
    // curtain stretches, the thinner valleys draw back first, feeding
    // the thicker fingers at their ends. Use a material wavelength
    // set by the source width, not by the camera or the current time.
    let spacing=0.0026+0.0029*hash(vec2f(seed,clock.x)+12.77);
    let wave=2.*pi*(0.177*u/(9.*spacing)+0.34*seed+0.49*scatter);
    let finger=0.25+0.47*sin(wave)+0.31*sin(1.93*wave+seed);
    let film=(0.00103+0.00237*sat(finger))/(1.+5.7*age);
    let speed=sqrt(0.144/(998.*film));
    let retract=ramp(0.47,0.,r)*speed*0.47*(1.-ramp(0.13,0.78,finger));
    let develop=ramp(0.,0.067,age);
    let amount=retract*age*develop;
    let f=sat(age/0.067);
    let draw=retract*((1.+2.85*age/(1.+5.7*age))*develop+6.*f*f*(1.-f));
    let radial=normalize(vec3f(drift.x,up,drift.y));
    let xz=start+age*drift-amount*radial.xz;
    let pressure=plungeState(start);
    let base=mix(pressure.r,foot.y,ramp(0.,0.046,age));
    let y=base+elapsed*(up-4.905*age)+0.018*scatter-amount*radial.y;
    let p=vec3f(xz.x,y,xz.y);
    let fade=ramp(0.,0.019,elapsed)*ramp(0.578,0.473,clock.y);
    return Ejection(p,vec3f(drift.x,up-9.81*age,drift.y)-draw*radial,scatter,age,foot.w*fade,spacing,finger);
}

// The sheet, its shadow and the drops it sheds all follow the solved
// rim. Tension at the boundary reaches a short distance into the fan.
const rimRow=1296;
fn ejection(seed:f32,u:f32,r:f32)->Ejection{
    var sheet=freeFan(seed,u,r);
    let pull=ramp(0.281,0.,r)*ramp(1.042,0.98,abs(u));
    if(pull>0.){
        let px=vec2f(0.5+255.*sat(0.5+0.5*u),f32(rimRow)+128.5+seed);
        let step=1./vec2f(textureDimensions(torrent));
        let dp=textureSampleLevel(torrent,linearClamp,px*step,0.);
        let dv=textureSampleLevel(torrent,linearClamp,(px+vec2f(256.,0.))*step,0.);
        sheet.p+=pull*dp.xyz;
        sheet.velocity+=pull*dv.xyz;
        sheet.power*=mix(1.,dp.w,pull);
    }
    return sheet;
}
