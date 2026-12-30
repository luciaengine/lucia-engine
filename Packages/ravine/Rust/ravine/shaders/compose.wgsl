// Integrate single scattering through the canopy in a reduced-resolution buffer.
struct Beam{
    @location(0) light:vec4f,
    @location(1) medium:vec4f,
}
@fragment fn volume(a:Quad)->Beam{
    let d=ray(a.uv);
    let p=position(a.uv);
    var t=min(distance(g.eye.xyz,p),42.);
    let boundary=mediumBoundary(d);
    // Prefer the actual rippled interface. Near the pool, a horizontal
    // plane clips some paths short and scatters light through others.
    let surface=interfaceAt(vec2i(a.uv*g.res.xy));
    if(g.skyMode.x<0.5 && boundary>=0. && !(surface.w>0.065) && distance(g.eye.xyz,p)>=100.){
        return Beam(vec4f(0.,0.,0.,105.),vec4f(0.,0.,0.,0.));
    }
    if(surface.w>0.065){
        t=min(t,surface.w);
    }else if(d.y*boundary<0.){
        let port=select(0.,0.067,abs(g.eye.y)<0.31);
        t=min(t,port+abs(boundary/d.y));
    }
    let step=t/48.;
    // Interleaving the first integration sample over neighbouring
    // pixels gives thin beams better coverage within one frame.
    let pattern=fract(52.982*fract(dot(a.pos.xy,vec2f(0.06711056,0.00583715))));
    let start=fract(pattern+0.618034*g.res.z);
    var sum=0.;
    let forward=pow(sat(dot(g.light.xyz,d)),4.);
    if(boundary<0.){
        // Integrate light focused by the ripples along the refracted sun
        // direction. A tighter interval resolves shafts close to the eye.
        // Draw distances from the exponential transmittance along
        // the ray. Its inverse density cancels the eye-path extinction.
        let k=0.39-0.31*d.y;
        let mass=1.-exp(-k*min(t,10.));
        let length=mass/(24.*k);
        for(var i=0;i<24;i++){
            let s=-log(1.-mass*((f32(i)+start)/24.))/k;
            let x=g.eye.xyz+s*d;
            let bundle=incident(x.xz,max(0.,-x.y),false);
            let surf=vec3f(bundle.x,0.037,bundle.y);
            let focus=0.11+1.14*bundle.z/(1.+0.19*bundle.z);
            sum+=sunVisibility(surf)*focus*exp(s*d.y*0.10);
        }
        sum*=length*exp(0.41*g.eye.y);
        let sun=-refract(-g.light.xyz,vec3f(0.,1.,0.),0.75019);
        let mu=dot(d,sun);
        let scatter=0.075/pow(1.171-0.826*mu,1.5);
        return Beam(vec4f(vec3f(sum*(0.016+scatter)),t),vec4f(0.));
    }
    // Project the two narrow crown openings along the same solar
    // direction used for shadow mapping. Each shaft is broken up by the
    // actual leaf and branch depths as well as local humidity.
    var veil=vec3f(0.);
    var tau=0.;
    var moments=vec2f(0.);
    let rayleigh=vec3f(0.59,0.796,0.93);
    let white=vec3f(1.,0.971,0.914);
    let slope=g.light.xz/g.light.y;
    for(var i=0;i<48;i++){
        let u=(f32(i)+start)/48.;
        let s=t*u;
        let x=g.eye.xyz+s*d;
        let foot=x.xz-slope*x.y;
        let lit=sunVisibility(x);
        let h=ramp(0.554,4.87,x.y)*ramp(15.,7.,x.y);
        let low=ramp(0.12,3.71,x.y);
        let upstream=ramp(4.5,17.,-x.z);
        let downstream=ramp(4.2,15.,x.z);
        let humidity=0.07+upstream*(0.68+0.53*h)+downstream*(0.575+0.34*h);
        let shade=0.046+0.954*lit;
        let clearingFoot=(foot-vec2f(1.914,-14.141))*vec2f(1.75,0.486);
        let gap=exp(-dot(clearingFoot,clearingFoot));
        let finger=exp(-sq((foot.x-0.61)*5.63)-sq((foot.y+14.31)*0.48));
        let other=(foot-vec2f(1.144,14.111))*vec2f(1.678,0.418);
        let flank=(foot-vec2f(2.42,17.89))*vec2f(2.213,0.671);
        let trunk=(foot-vec2f(1.517,18.75))*vec2f(1.927,0.804);
        let gapRays=exp(-dot(other,other))*0.73+exp(-dot(flank,flank))+exp(-dot(trunk,trunk));
        let high=ramp(1.79,7.68,x.y)*ramp(14.1,10.48,x.y);
        let wisp=lod(x.xz*0.076+x.y*vec2f(0.019,0.014)+g.eye.w*vec2f(0.004,0.001),0,1.87).r;
        let edge=pow(sat(abs(x.x)*0.21),2.);
        let ambient=humidity*(0.13+0.87*low)*(0.0011+0.0013*h)*(1.-0.291*upstream);
        // Finer spray spreads along the sheltered undercut. At the edge
        // of the sunlight shaft it stays luminous below the canopy.
        let lee=(x-vec3f(1.389,1.06,-16.67))*vec3f(0.526,0.561,0.269);
        let vapor=exp(-dot(lee,lee))*(0.00546+0.00682*lit);
        // Fine droplets above the boulder train. Follow the local
        // flow and agitation and disperse the plume as it drifts.
        var spray=vec3f(0.);
        if(x.z>9. && x.z<23. && x.y<5.7){
            let centre=vec2f(0.094*sin(2.51*x.z)-0.07,x.z+0.283);
            let turbulent=channelState(centre);
            let flow=sat(0.23*length(turbulent.yz)+turbulent.w);
            let elevation=x.y-0.123*max(0.,x.z-10.);
            let high=0.66+0.17*(x.z-10.);
            let bloom=vec2f(x.x*0.571,(elevation-0.518)/high);
            let cloud=exp(-dot(bloom,bloom))*ramp(9.03,14.73,x.z)*ramp(23.,19.91,x.z);
            let glow=vec3f(0.69,0.834,0.877)*(0.00243+0.0031*flow)+vec3f(1.0,0.91,0.72)*lit*0.0061;
            spray=cloud*glow;
        }
        let shafts=(shade*0.87+0.13)*(0.089+1.49*h)*(gap*0.066+finger*0.019)
            +(0.061+lit*0.939)*gapRays*(0.0021+0.0437*high);
        let crown=(shade*0.44+0.56)*clearing(x)*h*0.0026*(1.-0.49*downstream);
        let light=humidity*(0.061+0.939*low)*lit*(0.0026+0.0083*forward)*(1.-0.213*upstream);
        // Diffuse shafts over the stand, where sun reaches suspended
        // droplets between the canes. Sample in light space so the haze
        // moves behind nearer leaves and disappears into the cliff.
        let hole=select(vec2f(3.491,-3.067),vec2f(3.911,6.097),foot.y>0.);
        let near=(foot-hole)*vec2f(0.877,0.896);
        let stand=ramp(2.62,4.914,x.y)*ramp(9.5,6.9,x.y)*exp(-dot(near,near));
        let local=stand*(0.0092*vec3f(0.574,0.763,0.556) + vec3f(1.,1.014,0.719)*lit*(0.0162+0.009*forward));
        // Moisture accumulates in the still air below the high palm.
        // This is a given density of droplets, even where leaves shadow
        // them. Their brightness, in contrast, depends on the incident sky.
        let hollow=(foot-vec2f(3.162,-6.075))*vec2f(0.879,0.706);
        let arch=exp(-dot(hollow,hollow))*ramp(1.61,4.237,x.y)*ramp(10.24,6.937,x.y);
        let blue=arch*(vec3f(0.0032,0.0059,0.0071)+lit*vec3f(0.0097,0.0138,0.0121));
        let cleft=ramp(-1.05,1.52,x.x+0.053*x.y)*upstream;
        let shelter=1.-0.848*upstream*(1.-ramp(-0.941,0.821,x.x+0.071*x.y))*ramp(8.81,4.41,x.y);
        let ambientLight=rayleigh*(ambient+cleft*0.0031*h);
        let side=(foot-vec2f(0.581,-13.373))*vec2f(1.948,0.45);
        let sideLight=exp(-dot(side,side))*ramp(2.84,8.35,x.y)*ramp(16.7,10.4,x.y);
        let inlet=sideLight*(vec3f(0.0028,0.0038,0.0047)+vec3f(0.122,0.139,0.114)*lit);
        let scatter=inlet+blue+local+spray+vec3f(0.76,0.819,0.873)*vapor+white*(shafts+crown)
            +(ambientLight+white*(light+0.0017*edge*h))*shelter;
        let density=step*(0.43+wisp*1.11);
        let damp=(0.12+0.88*low)*humidity*(0.0019+0.0083*h);
        let plume=(gap+0.37*finger)*(0.017+0.199*h)+gapRays*(0.012+0.103*high);
        let droplets=0.055*sideLight+0.052*stand+0.224*arch+0.028*exp(-dot(lee,lee))+spray.y*4.6;
        // Front-to-back radiance. Integrate the homogeneous part of
        // each sample interval with Beer extinction instead of applying
        // the transmission of the whole path to the scattered light.
        let depth=density*(damp+plume+droplets);
        let lightPath=density*exp(-tau-0.5*depth)*(1.+sq(depth)/24.);
        let contribution=lightPath*scatter;
        veil+=contribution;
        moments+=contribution.g*vec2f(u,u*u);
        tau+=depth;
    }
    return Beam(vec4f(veil,t),vec4f(tau,moments/max(1e-8,veil.g),1.));
}
fn ambientOcclusion(uv:vec2f,p:vec3f,t:f32)->f32{
    let px=1./g.res.xy;
    let a=position(uv+vec2f(px.x,0.))-p;
    let b=p-position(uv-vec2f(px.x,0.));
    let c=position(uv+vec2f(0.,px.y))-p;
    let e=p-position(uv-vec2f(0.,px.y));
    let n=normalize(cross(select(c,e,dot(e,e)<dot(c,c)),select(a,b,dot(b,b)<dot(a,a))));
    let theta=hash(uv*g.res.xy)*6.283+g.res.z*gold;
    var occlusion=0.;
    let rad=min(0.52,t*0.085);
    for(var i=0;i<9;i++){
        let u=(f32(i)+0.4)/9.;
        let q=uv+dir(theta+gold*f32(i))*px*max(2.,g.res.y*rad*u*u/t);
        let v=position(q)-p;
        let d2=dot(v,v)+0.00001;
        occlusion+=sat((dot(v,n)-0.00094)*inverseSqrt(d2)-0.054)*sat(1.-d2/(rad*rad));
    }
    return exp(-0.381*occlusion);
}
// Fine particles settle in the eddy under the western ledge.
// The vertical profile follows the shallow pocket and tapers into
// clear water below its lip. Sample the same layer from either side.
fn suspension(p:vec3f)->f32{
    return ramp(-0.334,-1.526,p.x)*ramp(1.812,3.83,p.z)
           *ramp(8.845,6.392,p.z)*ramp(-0.837,-0.23,p.y);
}
const coveExtinction=vec3f(0.526,0.249,0.373);
const coveScatter=vec3f(0.001,0.024,0.0026);
// Single scattering on the refracted view segment. The cone around
// the sun is projected through the same facets as the caustic map.
fn inWater(c:vec3f,t:f32,h:f32,st:vec2f,sky:f32,d:vec3f)->vec3f{
    // The amber return comes from fine sediment at the eastern sand
    // margin. Clear water above an equally shallow shelf on the dark bank
    // still receives the jade backscatter of the pool.
    let delta=(st-vec2f(0.87,5.81))*vec2f(0.976,0.471);
    let shoal=exp(-dot(delta,delta));
    let fan=ramp(0.64,1.98,st.x+shoal*0.83)*ramp(16.6,10.87,-st.y)*ramp(10.31,7.23,st.y);
    let silt=fan*ramp(1.64-0.329*shoal,0.026,h);
    let shoalLight=clearing(vec3f(st.x,0.,st.y));
    let bank=ramp(0.18,1.24,st.x);
    let load=bank*ramp(0.28,1.08,h)*(1.-shoalLight);
    let origin=vec3f(st.x,0.,st.y);
    let eddy=0.5*(suspension(origin+d*(0.211*t))+suspension(origin+d*(0.789*t)));
    let extinction=vec3f(0.811,0.472,0.73)+coveExtinction*eddy+silt*vec3f(0.21,0.17,0.34)
        +vec3f(0.21,0.39,0.32)*load;
    let trans=exp(-t*(extinction+vec3f(0.217,0.431,0.268)*silt));
    let up=sq(ramp(-7.3,-17.4,st.y))*ramp(-24.,-19.,st.y);
    let glare=0.65*up+1.36*shoalLight;
    let ambient=vec3f(0.009,0.064,0.010)*(0.86+0.29*sky)
        +vec3f(0.014,0.043,0.038)*glare;
    let sandLight=vec3f(0.077,0.091,0.006)+vec3f(0.107,0.027,0.003)*shoal;
    let deltaPath=min(t,4.81)/10.;
    let start=0.47+0.29*(hash(st*37.19)-0.5);
    var energy=vec3f(0.);
    var diffuse=vec3f(0.);
    let fraction=1.-exp(-extinction*deltaPath);
    for(var i=0;i<10;i++){
        let at=(f32(i)+start)*deltaPath;
        let x=vec3f(st.x,0.,st.y)+d*at;
        let beam=incident(x.xz,max(0.,-x.y),false);
        let sun=sunVisibility(vec3f(beam.x,0.036,beam.y));
        let focus=0.217+0.946*beam.z/(1.+0.19*beam.z);
        let attenuation=exp(-extinction*(at-0.77*x.y));
        energy+=sun*focus*attenuation;
        let light=textureSampleLevel(waterVolume,linearClamp,probeUV(x),0.);
        let flux=max(vec3f(0.),light.rgb);
        let incidentLight=flux/(1.+max(0.,flux.g-0.134)*3.58);
        let source=vec3f(0.113,0.509,0.294)*incidentLight+light.a*vec3f(0.004,0.021,0.016);
        let stripe=exp(-extinction*f32(i)*deltaPath)*fraction;
        diffuse+=source*stripe;
    }
    let sun=-refract(-g.light.xyz,vec3f(0.,1.,0.),0.75019);
    let mu=dot(d,sun);
    let phase=0.391/pow(1.13-0.73*mu,1.5)+0.29*(1.+mu*mu);
    let shaft=energy*deltaPath*phase;
    let beam=mix(vec3f(0.023,0.051,0.019),vec3f(0.083,0.069,0.013),silt);
    let soft=(1.-silt)*ramp(0.36,1.83,h);
    let base=c*trans*mix(vec3f(1.),vec3f(1.064,0.86,0.583),silt);
    // Radiance divided by n² is invariant across an interface.
    // The part reflected by the bed must cross back into the air.
    let clear=mix(1.,sq(0.75019),ramp(0.0,0.051,h));
    let returns=clear*base*mix(vec3f(1.),vec3f(0.57,0.673,0.58),soft);
    // The riffles keep sediment suspended downstream. Coarser
    // ochre particles settle in the eddy behind the projecting rock.
    let reach=ramp(1.62,4.27,st.y)*ramp(9.86,7.13,st.y);
    let loadLight=diffuse+(vec3f(0.0014,0.0251,0.0015)*reach+coveScatter*eddy)*(1.-trans);
    let fines=ramp(1.46,0.057,abs(st.x-0.176))*ramp(1.749,3.257,st.y)*ramp(6.236,3.851,st.y);
    let cloud=vec3f(0.031,0.026,0.012)*fines*(0.66+0.69*sky);
    let shadowed=mix(ambient*(1.-trans),loadLight,0.817)+cloud*(1.-trans);
    // Fine particles give the shallow end of the bar a warm
    // tint. Preserve the visibility of the bed in the shadow of
    // a rock and over the deeper cut below the sandy shelf.
    let suspended=(1.-trans)*sandLight*(1.+shoal*0.306);
    let haze=mix(shadowed,suspended,silt);
    return returns+haze+shaft*beam;
}
// The brightest part of the sky seen by a ripple is the narrow gap
// between the crowns. Its reflection splits into glints as facets tilt.
fn canopyGlints(p:vec3f,r:vec3f,rough:f32)->vec3f{
    let steep=ramp(0.02,0.16,r.y);
    let aperture=p.xz+r.xz*(6.33/max(0.035,r.y));
    let upper=aperture-vec2f(1.93,-26.4);
    let lower=p.xz+r.xz*(5.514/max(0.035,r.y))-vec2f(0.078,12.223);
    let w=upper*vec2f(0.49,0.102);
    let q=vec2f(lower.x*0.702+0.026*lower.y,lower.y*0.36);
    let fleck=lod(aperture*0.051,0,3.8);
    let window=ramp(0.513,0.694,fleck.x*0.68+fleck.g*0.32+0.162*(rough-0.5));
    let branches=lod(lower*vec2f(0.098,0.063),0,3.67);
    let leaves=lod(lower*vec2f(0.265,0.148),3,3.04);
    let gap=ramp(0.486,0.701,branches.r*0.47+branches.g*0.21+leaves.g*0.32+0.274*(rough-0.5));
    let upperLight=exp(-dot(w,w))*0.119*(0.106+window*2.013);
    let skyGap=exp(-dot(q,q))*4.021*(0.043+gap*2.953)*ramp(0.366,0.534,r.y);
    let haze=exp(-dot(q*vec2f(0.743,0.657),q))*0.523*ramp(0.328,0.57,r.y);
    let lowerLight=skyGap+haze;
    let sky=vec3f(0.85,0.96,1.)*upperLight+vec3f(0.931,0.966,1.)*lowerLight;
    let halo=ramp(0.19,0.503,r.y)*exp(-dot(q*vec2f(0.24,0.184),q));
    let diffuse=halo*vec3f(0.319,0.342,0.327);
    return steep*sky+diffuse;
}
@group(1) @binding(15) var<storage> cliff:array<FaceNode>;

// Integrate light scattered into a submerged view, including the leg
// of the ray after total internal reflection. Reuse the directional
// light volume that shades the rocks. Its short-range visibility
// suppresses skylight behind a ledge even in a deep channel.
struct Traversal {
    light:vec3f,
    transmittance:vec3f,
}
fn poolLight(origin:vec3f,d:vec3f,path:f32)->Traversal{
    let t=min(path,21.);
    var total=vec3f(0.);
    var remaining=vec3f(1.);
    var start=0.;
    // Shorten the first intervals where changes in visibility have
    // the most influence. Integrate the transmittance in each interval.
    for(var i=1;i<=28;i++){
        let u=f32(i)/28.;
        let end=t*u*(0.446+0.554*u);
        let x=origin+0.5*(start+end)*d;
        let field=textureSampleLevel(waterVolume,linearClamp,probeUV(vec3f(x.x,min(x.y,0.),x.z)),0.);
        let flux=max(vec3f(0.),field.rgb);
        let sky=vec3f(0.035,0.167,0.171)*field.a;
        let light=sky+flux*vec3f(0.092,0.37,0.407);
        let depth=exp(min(0.,x.y)*vec3f(0.422,0.246,0.159));
        let eddy=suspension(x);
        let sigma=poolAbsorption+eddy*coveExtinction;
        let trans=remaining*exp(-sigma*(end-start));
        let source=(poolAbsorption*light+eddy*coveExtinction*coveScatter)/sigma;
        total+=(remaining-trans)*depth*source;
        remaining=trans;
        start=end;
    }
    return Traversal(total,remaining*exp(-poolAbsorption*(path-t)));
}
fn submergedPath(c:vec3f,o:vec3f,d:vec3f,path:f32,h:f32)->vec3f{
    let segment=poolLight(o,d,path);
    return mix(waterPath(c,path,h),c*segment.transmittance+segment.light,0.873);
}
// A steep ripple can put a wall between the observer and the geometry
// recorded in the planar mirror. Find the first real surface, then look
// up its radiance in the two views and the local environment, in order
// of their agreement with that point.
fn cliffLight(p:vec3f,d:vec3f,far:vec3f,water:bool)->vec3f{
    let reach=1.36;
    let clip=ramp(2.98,2.01,distance(p.xz,g.impact));
    if(clip<=0. || select((d.y< -0.06),d.y>0.06,water)){return far;}
    let hit=sweepSheet(p,p+d*reach);
    if(hit.w>1.){return far;}
    let travel=hit.w*reach;
    let surface=p+d*travel;
    let q=g.vp*vec4f(surface,1.);
    let uv=uvOf(q);
    let edge=min(uv,1.-uv);
    let visible=ramp(0.007,0.055,min(edge.x,edge.y))*ramp(0.027,0.113,q.w);
    let error=distance(surface,position(uv));
    let correct=ramp(0.036+0.021*travel,0.006,error)*visible;
    let wall=read(scene,uv).rgb;
    let r=surface*vec3f(1.,-1.,1.);
    let twin=g.mirror*vec4f(r,1.);
    let st=uvOf(twin);
    let side=min(st,1.-st);
    let mirror=read(reflection,st);
    let depth=abs(mirror.a-distance(r,g.eye.xyz));
    let projected=ramp(0.002,0.03,min(side.x,side.y))*ramp(0.03,0.13,twin.w);
    let valid=ramp(0.083,0.014,depth)*projected;
    let ray=normalize(surface-g.rockPools[8].xyz);
    let probe=gorgeLight(8u,ray).rgb;
    let reflected=mix(probe,mirror.rgb,valid);
    let color=mix(reflected,wall,correct);
    let depthInWater=max(0.,-0.5*(surface.y+p.y));
    var near=color;
    if(water){near=submergedPath(color,p,d,travel,depthInWater);}
    let fade=ramp(1.34,0.86,travel)*clip;
    return mix(far,near,fade);
}
// Reflect the participating spray as well as the resolved droplets.
// Integrate from the ripple to the first solid return, bounded by the
// same box as the direct view. The density follows the moving sheet.
fn mirrorSpray(p:vec3f,d:vec3f,t:f32,far:f32,background:vec3f)->vec3f{
    if(d.y<=0. && p.y<0.){return background;}
    let inv=select(vec3f(-1.),vec3f(1.),d>=vec3f(0.))/max(vec3f(0.00001),abs(d));
    let a=(vec3f(-3.87,0.,-25.58)-p)*inv;
    let b=(vec3f(0.77,4.81,-21.17)-p)*inv;
    let lo=min(a,b);
    let hi=max(a,b);
    let start=max(max(lo.x,lo.y),max(lo.z,0.017));
    let end=min(min(hi.x,hi.y),min(hi.z,far));
    if(end<=start){return background;}
    var total=0.;
    var trans=1.;
    let span=(end-start)/28.;
    for(var i=0;i<28;i++){
        let at=start+span*(f32(i)+0.5);
        let point=p+d*at;
        let vapor=spindrift(point,t+at);
        let loss=1.-exp(-vapor.x*span);
        total+=trans*loss*vapor.y;
        trans*=1.-loss;
        if(trans<0.014){break;}
    }
    return trans*background+vec3f(0.565,0.726,0.89)*total;
}
// The foreground foam and the image behind it have different focus
// distances. Keep the unoccluded view and the fraction transmitted.
struct WaterLight {
    color:vec3f,
    behind:vec4f,
}

// Reflected rays close to the leaf can meet its underside before
// reaching the distant image in the planar reflection. Trace through
// the bounding volume of each nearby lamina in its own coordinates.
fn leafImage(st:vec2f,dir:vec3f,t:f32)->vec4f{
    var hit=vec4f(0.);
    if(dir.y< -0.07 || t>5.){return hit;}
    var link=leafBin(st+dir.xz*0.025);
    while(link!=0u){
        let item=afloat.links[link-1u];
        link=item.y;
        let instance=afloat.leaves[item.x];
        let leaf=readLeaf(instance);
        let point=leafCoord(leaf,st-leaf.root);
        let direction=leafCoord(leaf,dir.xz*leaf.span);
        let dy=max(0.021,dir.y);
        let l2=dot(direction,direction)+sq(dy);
        // The petiole is a slender tapered cylinder whose centre line
        // bends slightly at its submerged end. Test each half directly.
        let span=0.106+0.107*leaf.curl;
        let origin=vec3f(point.x,0.,point.y);
        let ray=vec3f(direction.x,dy,direction.y);
        let lift=layLeaf(leaf,0.,0.).y/leaf.span;
        var a=vec3f(-0.5,lift,0.);
        for(var j=1;j<=2;j++){
            let u=0.5*f32(j);
            let z=0.17*span*u*u;
            let y=mix(lift,0.0002/leaf.span,u)+0.041*span*sin(u*pi);
            let b=vec3f(-0.5-u*span,y,z);
            let ax=b-a;
            let r0=origin-a;
            let lr=dot(ax,ray);
            let denom=max(1.e-9,dot(ax,ax)*l2-lr*lr);
            let f=sat((dot(r0,ax)*l2-lr*dot(r0,ray))/denom);
            let diff=ax*f-r0;
            let along=max(0.,dot(diff,ray)/l2);
            let radius=0.012-0.0062*(u-0.5+f*0.5);
            let soft=min(0.031,0.003+t*0.00078/leaf.span);
            let coverage=ramp(radius+soft,radius-soft,length(diff-ray*along));
            let amount=coverage*ramp(0.069,0.016,along*leaf.span)*ramp(3.1,1.3,t);
            if(amount>hit.w){
                let bark=unpack4x8unorm(instance.tint).rgb*vec3f(0.16,0.112,0.084);
                hit=vec4f(bark+vec3f(0.004),amount);
            }
            a=b;
        }
        let nearest=-dot(point,direction)/l2;
        let radial=dot(point,point)-sq(nearest)*l2;
        let r2=0.299-radial;
        if(r2<0.){continue;}
        let halfWidth=sqrt(r2/l2);
        let start=max(0.,nearest-halfWidth);
        let end=min(nearest+halfWidth,min(0.212/dy,0.076/leaf.span));
        if(start>=end){continue;}
        let w=(end-start)/23.;
        var weight=0.;
        var brightness=0.;
        var previous=0.;
        var overlap=0.;
        // Bracket the change of side between adjacent steps. This
        // keeps a smooth reflected silhouette on steep folded edges.
        for(var i=0;i<24;i++){
            let s=start+w*f32(i);
            let xy=point+direction*s;
            let x=sat(xy.x+0.5);
            let y=xy.y-rachis(leaf,x);
            let reach=leafMargin(leaf,x,sign(y));
            let penalty=max(abs(xy.x)-0.5,abs(y)-reach);
            if(penalty>0.017){overlap=0.;continue;}
            let edge=abs(y)/max(0.001,reach);
            let wet=layLeaf(leaf,x,clamp(y/max(0.001,reach),-1.,1.)).y;
            let dist=s*dy-wet/leaf.span;
            let thick=0.008+0.22*w*(dy+0.3);
            let inside=ramp(0.014,-0.004,penalty);
            let root=select(0.,min(inside,overlap),previous*dist<=0.);
            let amount=max(root,ramp(thick,0.,abs(dist))*inside);
            let loss=ramp(0.074,0.029,s*leaf.span)*ramp(4.93,2.1,t);
            if(amount*loss>weight){
                weight=amount*loss;
                brightness=0.396-0.204*sat(edge);
            }
            previous=dist;
            overlap=inside;
            if(weight>0.989){break;}
        }
        let color=unpack4x8unorm(instance.tint).rgb*brightness+vec3f(0.011,0.007,0.004);
        if(weight>hit.w){hit=vec4f(color,weight);}
    }
    return hit;
}

fn river(uv:vec2f,p:vec3f,d:vec3f,t:f32,bed:vec3f,face:vec3f)->WaterLight{
    let anchor=read(scene,uv);
    let depth=max(0.,p.y-anchor.a);
    let tangent=cross(dpdx(bed),dpdy(bed));
    let bankSlope=abs(tangent.y)*inverseSqrt(1.e-19+dot(tangent,tangent));
    // Ripple slope is lost to bed friction in the last few centimetres.
    // The shallow wedge can still catch light at grazing angles.
    let margin=ramp(-17.8,-14.,p.z)*ramp(8.13,7.23,p.z);
    let riffle=ramp(1.2,5.78,p.z);
    let scarp=margin*ramp(-0.37,-1.36,p.x)*ramp(1.8,3.6,p.z);
    let shore=margin*ramp(mix(1.43,0.39,riffle),0.018,depth)*(1.-scarp*0.624);
    let current=ramp(17.91,21.8,-p.z)+ramp(6.7,8.94,p.z);
    let sheltered=0.071+0.271*ramp(0.24,2.1,p.x);
    let loss=mix(sheltered*(1.-0.78*riffle),0.,current);
    let n=normalize(mix(face,vec3f(0.,1.,0.),max(loss,0.67*shore)));
    let view=sat(dot(n,-d));
    let flat=refract(d,vec3f(0.,1.,0.),0.75019);
    let through=refract(d,n,0.75019);
    let displacement=through/max(0.21,-through.y)-flat/max(0.29,-flat.y);
    let bentUV=uvOf(g.vp*vec4f(bed+displacement*depth,1.));
    let q=clamp(uv+clamp(bentUV-uv,vec2f(-0.09),vec2f(0.09)),vec2f(0.002),vec2f(0.998));
    let floor=read(scene,q);
    let valid=ramp(-0.012,0.013,p.y-floor.a)*ramp(-0.04,0.03,distance(position(q),g.eye.xyz)-t);
    let sample=mix(anchor,floor,valid);
    let h=max(0.,p.y-sample.a);
    let path=h/max(0.43,-through.y);
    let cloud=tex(p.xz*0.17,0).r;
    let canopySky=skyLight(p);
    let transmission=inWater(sample.rgb,path,h,p.xz,canopySky,through);
    let shade=sat(-poolAt(vec2i(uv*g.res.xy)).z);
    let transmitted=transmission*(0.86+0.23*cloud+0.241*clearing(p))*(1.-0.502*shade);
    let fresnel=dielectric(view,0.75019);
    let outgoing=reflect(d,n);
    let mirror=mirrorRay(p,t,outgoing);
    let visible=ramp(-0.048,0.062,outgoing.y)*ramp(-0.026,0.078,h);
    let grain=tex(p.xz*vec2f(0.36,0.57)+g.eye.w*vec2f(-0.011,0.076),5);
    let lim=select(27.,max(0.,mirror.a-t),mirror.a>0.01);
    let skyReflect=canopyGlints(p,outgoing,grain.b)*ramp(0.021,1.396,outgoing.y*lim);
    // The reflected ray also crosses mist above the plunge pool.
    // Approximate the integral of a Gaussian volume at closest approach,
    // respecting the reflected geometry in front of it.
    let up=vec3f(g.impact.x,0.92,g.impact.y)-p;
    let near=clamp(dot(up,outgoing),0.,lim);
    let span=(near*outgoing-up)*vec3f(0.54,0.79,0.52);
    let mist=exp(-dot(span,span))*(1.-exp(-0.41*near));
    // The brow of each cascade reflects the bright haze above it.
    // Closest approach in the stretched metric of the mist volume
    // keeps the reflection anchored when the camera rises.
    let center=vec3f(0.128,2.073,15.87)-p;
    let size=vec3f(0.769,0.826,0.277);
    let tangentRay=outgoing*size;
    let closest=clamp(dot(tangentRay,center*size)/dot(tangentRay,tangentRay),0.,lim);
    let delta=(closest*outgoing-center)*size;
    let vapor=exp(-dot(delta,delta))*(1.-exp(-0.49*closest));
    let bankLight=vec3f(0.139,0.187,0.206)*vapor;
    let veil=vec3f(0.062,0.082,0.086)*mist+bankLight*0.901;
    // The open corridor above the stream is a bright, warm sky source.
    // Fraction of the reflected ray passing through the illuminated air.
    let gap=ramp(0.031,0.257,outgoing.y)*ramp(0.536,0.299,outgoing.y);
    let slope=vec2f(0.234,0.384);
    let axis=outgoing.xz+slope*outgoing.y;
    let foot=p.xz+slope*p.y-vec2f(1.831,-13.98);
    let hit=clamp(-dot(foot,axis)/max(0.001,dot(axis,axis)),0.,lim);
    let qlight=(foot+axis*hit+vec2f(-0.12,0.07))*vec2f(3.19,0.617);
    let golden=exp(-dot(qlight,qlight))*ramp(0.39,3.81,hit*outgoing.y);
    let rayLight=vec3f(1.63,1.42,0.142)*golden*gap;
    let reflectedLight=mirrorSpray(p,outgoing,t,lim,min(vec3f(2.74),mirror.rgb));
    let mirrorColor=reflectedLight+skyReflect*2.48+veil+rayLight;
    let attached=leafImage(p.xz,outgoing,t);
    let far=cliffLight(p,outgoing,mirrorColor,false);
    let reflected=mix(transmitted,mix(far,attached.rgb,attached.w),visible);
    let sun=sunVisibility(p+vec3f(0.,0.06,0.));
    let glint=pow(sat(dot(outgoing,g.light.xyz)),1430.);
    let sky=normalize(vec3f(-0.19-p.x*0.16,0.97,-0.38));
    let sheen=pow(sat(dot(sky,outgoing)),31.)*canopySky;
    let sunlit=(glint*sun*21.+0.134*sheen)*ramp(0.001,0.078,h);
    let specks=ramp(0.819,0.93,grain.a*0.58+grain.g*0.25+grain.r*0.32)*ramp(0.21,0.97,h);
    let c=mix(transmitted,reflected,fresnel*0.944)+vec3f(1.,0.95,0.769)*sunlit
        +vec3f(0.37,0.46,0.42)*specks;
    if(p.z>7.24){
        let speed=length(channelState(p.xz).yz);
        let nearRock=ramp(0.013,0.144,h)*ramp(0.03,0.43,speed);
        let ground=mix(transmitted,c,max(ramp(0.023,0.16,h),nearRock));
        // The last reach runs through the spring under a limestone
        // roof. Only the part of its reflection that clears the lip
        // can see the sky. A horizontal mirror misses the low ceiling.
        let opening=ramp(17.91,19.77,p.z+0.24*p.x);
        let rockLight=streamReflection(p,outgoing);
        let grazing=ramp(-0.21,0.173,outgoing.y)*ramp(0.024,0.18,h);
        let localMirror=mix(transmitted,(min(vec3f(3.41),rockLight)+bankLight),grazing*fresnel);
        let mirrored=localMirror+vec3f(1.,0.967,0.86)*sunlit;
        let pools=mix(c,mirrored,ramp(8.81,10.96,p.z));
        let shade=exp(-0.74*opening);
        let under=mix(pools,mirrored,opening);
        let stream=whitewater(p,n,d,t,under)*shade;
        return WaterLight(mix(ground,stream,ramp(0.019,0.14,h+0.218*speed)),vec4f(0.));
    }
    if(p.z< -9.75){
        let foam=surfaceFoam(p,n,t,c,false);
        return WaterLight(foam.rgb,vec4f(c,foam.a));
    }
    if(depth>0.055 || margin<0.01){return WaterLight(c,vec4f(c,1.));}
    // A capillary meniscus and streaks of trapped air at the strand line.
    // Use vertical clearance to follow the actual, animated intersection.
    let tiny=tex(p.xz*1.03+grain.rg*0.022+0.009*g.eye.w,5);
    let waterEdge=ramp(0.71,0.971,bankSlope)*ramp(0.017,0.123,-d.y);
    let width=0.00134+waterEdge*(0.0023+0.0011*sat(t*0.12)+0.005*ramp(0.39,0.64,grain.r));
    let rim=exp(-sq((depth-0.002)/width)*1.32);
    let spray=ramp(0.537,0.698,tiny.a*0.43+tiny.b*0.31+grain.b*0.26);
    let glass=ramp(0.24,0.81,tiny.x*0.58+grain.g*0.31+grain.a*0.16);
    let lace=rim*(0.016+1.432*spray+0.531*glass*glass)*(0.097+0.957*waterEdge);
    let wet=vec3f(1.,0.915,0.773)*(1.36*sun+0.061*canopySky+0.024);
    return WaterLight(c+margin*lace*wet*(0.52+1.34*fresnel),vec4f(c,1.));
}
fn mirrorRay(p:vec3f,t:f32,d:vec3f)->vec4f{
    // First project just the direction. The stored distance gives an
    // estimate of the hit in world space, including parallax when the
    // reflection was last rendered from a slightly different position.
    let start=uvOf(g.mirror*vec4f(p-g.eye.xyz,0.));
    let straight=read(reflection,start);
    let path=select(13.,max(0.04,straight.a-t),straight.a>0.01);
    let ray=d*vec3f(1.,-1.,1.);
    let clip=g.mirror*vec4f(p+ray*path,1.);
    let end=uvOf(clip);
    let q=start+clamp(end-start,vec2f(-0.25),vec2f(0.25));
    // Integrate unresolved slopes over the reflected footprint. Its angular
    // extent grows with the fraction of the path beyond the water surface.
    var reflected=read(reflection,q);
    if(g.eye.y>=0.){
        let spread=(0.0024+0.0043*ramp(2.8,13.2,t))*path/(path+t);
        let x=vec2f(spread*g.res.y/g.res.x,0.);
        let y=vec2f(0.,spread);
        let sides=read(reflection,q+x).rgb+read(reflection,q-x).rgb;
        let vertical=read(reflection,q+y).rgb+read(reflection,q-y).rgb;
        reflected=vec4f(reflected.rgb*0.38+0.155*(sides+vertical),reflected.a);
    }
    let edge=min(q,1.-q);
    let valid=ramp(-0.01,0.046,min(edge.x,edge.y))*ramp(0.,0.14,clip.w);
    return mix(straight,reflected,valid);
}
fn visibleSun(ray:vec3f,p:vec3f)->f32{
    let cosine=sat(dot(ray,g.light.xyz));
    if(cosine<0.961){return 0.;}
    let disk=pow(cosine,893.);
    let glow=pow(cosine,108.);
    let center=g.sun*vec4f(p+0.043*g.light.xyz,1.);
    let uv=uvOf(center);
    let spread=vec2f(0.045/32.,0.045/56.);
    var coverage=0.;
    for(var i=0;i<14;i++){
        let r=sqrt((f32(i)+0.4)/14.);
        let offset=spread*r*dir(f32(i)*gold+g.res.z*0.68);
        coverage+=textureSampleCompareLevel(sunMap,pcf,uv+offset,center.z-0.00006);
    }
    return (0.32*glow+1.6*disk)*coverage/14.;
}
// The canopy buffer carries range from the previous eye. Intersect
// the current refracted ray with that range sphere, then solve for
// the angle under which the old hemisphere recorded this surface.
fn transmittedLight(air:vec3f)->vec3f{
    let sample=read(canopy,windowUV(air));
    if(g.domeShift.w<1.e-7){return sample.rgb;}
    let depth=max(0.,-g.eye.y);
    let tangent=air.xz*inverseSqrt(0.777+air.y*air.y);
    let leg=depth*vec3f(tangent.x,1.,tangent.y)+g.domeShift.xyz;
    let along=dot(leg,air);
    let range=select(sample.a,13.4,sample.a<0.17);
    let delta=sq(range)+sq(along)-dot(leg,leg);
    let path=sqrt(max(0.,delta))-along;
    let offset=leg.xz+path*air.xz;
    let radius=max(0.0001,length(offset));
    let height=max(0.024,path*air.y);
    let oldDepth=max(0.,g.domeShift.y-g.eye.y);
    let s=airLeg(radius,height,oldDepth);
    let direction=normalize(vec3f(offset.x*s/radius,height,offset.y*s/radius));
    let revised=read(canopy,windowUV(direction));
    let valid=ramp(0.018,0.21,path);
    return mix(sample.rgb,revised.rgb,valid);
}
// A wave can intersect rock several centimetres above or below the
// flat reflection plane. Before using a distant environment sample,
// trace the short leg through the surface against the camera depth.
fn nearBank(p:vec3f,d:vec3f,far:vec3f,water:bool,gap:f32)->vec3f{
    if(gap>0.71){return far;}
    var s=0.;
    var travel=0.005;
    for(var i=0;i<11;i++){
        let hit=p+d*travel;
        let clip=g.vp*vec4f(hit,1.);
        if(clip.w<0.042){break;}
        let uv=uvOf(clip);
        let edge=min(uv,1.-uv);
        if(min(edge.x,edge.y)<0.001){break;}
        let z=zAt(uv);
        if(z*clip.w<clip.z){
            // Bisect to keep the final colour and range on the near
            // side of a discontinuity. Reject foreground silhouettes.
            var hi=travel;
            var lo=s;
            for(var k=0;k<4;k++){
                let f=0.5*(lo+hi);
                let tmp=g.vp*vec4f(p+d*f,1.);
                if(zAt(uvOf(tmp))*tmp.w<tmp.z){hi=f;}else{lo=f;}
            }
            let point=p+d*hi;
            let q=uvOf(g.vp*vec4f(point,1.));
            let error=distance(point,position(q));
            let valid=ramp(0.034+0.071*hi,0.008,error)*ramp(0.71,0.28,gap)
                     *ramp(0.88,0.48,hi)*ramp(0.,0.009,min(edge.x,edge.y));
            let wall=read(scene,q).rgb;
            var light=wall;
            if(water){light=submergedPath(wall,p,d,hi,max(0.,-point.y*0.49));}
            return mix(far,light,valid);
        }
        s=travel;
        travel*=1.686;
    }
    return far;
}
// A wetted patch of the blade displaces the air gap. It remains
// visible under the surface even outside Snell's window. Match the
// depth of the opaque leaf before accepting the contact, so it cannot
// stain the image where the wave stretches away below a curled margin.
fn wetUnderside(st:vec2f,gap:f32,dir:vec3f)->f32{
    if(gap>0.042 || dir.y<0.042){return 0.;}
    var link=leafBin(st);
    var wet=0.;
    let pt=st+dir.xz*gap;
    while(link!=0u){
        let item=afloat.links[link-1u];
        link=item.y;
        let leaf=readLeaf(afloat.leaves[item.x]);
        let xy=leafCoord(leaf,pt-leaf.root);
        let x=xy.x+0.5;
        if(x<0. || x>1.){continue;}
        let y=xy.y-rachis(leaf,x);
        let w=leafMargin(leaf,x,sign(y));
        if(abs(y)>w+0.018){continue;}
        let u=clamp(y/max(0.001,w),-1.,1.);
        let h=layLeaf(leaf,x,u).y;
        let incidence=ramp(0.024,0.154,dir.y);
        let matchHeight=ramp(0.0048,0.0012,abs(h-gap*dir.y));
        wet=max(wet,incidence*matchHeight*ramp(0.0024,0.00058,h));
    }
    return wet;
}

fn under(uv:vec2f,dir:vec3f,p:vec3f,t:f32,surface:bool,sceneColor:vec3f,n:vec3f)->WaterLight{
    var c=sceneColor;
    var behind=vec4f(0.);
    if(surface){
        let eta=1.333;
        let r=sat(dot(n,dir));
        let fresnel=dielectric(r,eta);
        let reflected=reflect(dir,-n);
        let mirror=mirrorRay(p,t,reflected);
        let path=select(9.,max(0.,mirror.a-t),mirror.a>0.03);
        let h=sat(-reflected.y)*path;
        let gap=max(0.,distance(position(uv),g.eye.xyz)-t);
        let far=submergedPath(mirror.rgb,p,reflected,path,h*0.49);
        c=nearBank(p,reflected,cliffLight(p,reflected,far,true),true,gap);
        let still= ramp(-18.9,-17.9,g.eye.z)*ramp(4.5,3.7,g.eye.z);
        let visible=mix(ramp(-0.08,0.12,dir.y),ramp(0.528,0.589,dir.y),still);
        if(fresnel<1. && visible>0.){
            let bent=refract(dir,-n,eta);
            let transmitted=transmittedLight(bent);
            let sun=visibleSun(bent,p);
            let background=transmitted.rgb+vec3f(2.71,2.38,1.76)*sun;
            let occluded=cliffLight(p,bent,background,false);
            let through=nearBank(p,bent,occluded,false,gap);
            c=mix(c,through,visible*0.88*(1.-fresnel)*ramp(-0.073,0.051,bent.y));
        }
        let wet=wetUnderside(p.xz,gap,dir);
        c=mix(c,sceneColor,wet*0.948);
        behind=vec4f(c,1.);
        if(p.z< -9.75){
            let foam=surfaceFoam(p,n,t,c,true);
            behind.a=foam.a;
            c=foam.rgb;
        }
    }
    // Resolve neighbouring beam samples together, rejecting geometry
    // on the far side of the silhouette of a nearby leaf or ledge.
    let tap=0.78/vec2f(textureDimensions(rays));
    let center=read(rays,uv);
    var radiance=center.r*1.35;
    var weight=1.35;
    for(var i=0;i<4;i++){
        let sign=vec2f(select(-1.,1.,i%2==0),select(-1.,1.,i<2));
        let light=read(rays,uv+sign*tap);
        let w=1./(1.+sq((light.a-center.a)/(0.29+0.14*t)));
        radiance+=w*light.r;
        weight+=w;
    }
    let shaft=radiance/weight*min(1.,t/max(0.031,center.a));
    let h=max(0.,-g.eye.y-t*dir.y*0.39);
    let attenuated=submergedPath(c,g.eye.xyz,dir,t,h);
    let dye=vec3f(1.05,1.1,1.278);
    let light=vec3f(0.29,0.81,0.71)*shaft;
    let bare=(attenuated+(behind.rgb-c)*exp(-poolAbsorption*t))*dye+light;
    return WaterLight(attenuated*dye+light,vec4f(bare,behind.a));
}
fn feederColor(uv:vec2f,p:vec3f,d:vec3f,t:f32,n:vec3f,gas:f32)->vec3f{
    let state=feederState(p.xz);
    let velocity=state.yz;
    let speed=length(velocity);
    let refracted=refract(d,n,0.75019);
    // Trace into the shallow cut channel. Reject samples that reach
    // across a bank or a partially submerged boulder.
    let bed=read(scene,uv);
    let path=clamp((p.y-bed.a)/max(0.23,-refracted.y),0.053,0.46);
    let q=uvOf(g.vp*vec4f(p+refracted*path,1.));
    let hit=read(scene,q);
    let validBed=ramp(0.012,0.076,p.y-hit.a)*ramp(0.,0.07,distance(position(q),g.eye.xyz)-t);
    let transmitted=mix(bed.rgb,hit.rgb,validBed);
    let glass=transmitted*exp(-vec3f(2.94,1.86,2.41)*path)+vec3f(0.003,0.012,0.008)*path;
    let r=reflect(d,n);
    let fresnel=dielectric(sat(dot(n,-d)),0.75019);
    let mirror=streamReflection(p,r);
    let forward=pow(sat(dot(r,normalize(vec3f(0.15,0.76,0.24)))),15.);
    let light=sunVisibility(p+n*0.04);
    let sun=pow(sat(dot(r,g.light.xyz)),249.);
    let wind=transport(p.xz,velocity*0.337,2.92*g.eye.w,vec2f(2.07,1.08),4,0.94+t*0.134);
    let wavelets=wind.xy-vec2f(0.5);
    let facet=normalize(n+vec3f(wavelets.x,0.,wavelets.y)*(1.26+0.97*gas));
    let wrinkle=reflect(d,facet);
    let reflected=streamReflection(p,wrinkle);
    let shine=dielectric(sat(dot(facet,-d)),0.75019);
    let frost=mix(0.021,0.196,ramp(0.33,0.68,wind.z));
    let spec=vec3f(0.76,0.91,1.)*forward*0.062+vec3f(2.47,2.17,1.73)*sun*(0.063+light);
    let polished=mix(glass,mirror,fresnel);
    let stream=mix(polished,mix(glass,reflected,shine),0.38)+frost*max(reflected,mirror);
    // Air fraction from the jump solver persists in ribbons carried by
    // the local current. Use the surface gradient for foam on crests.
    let foam=transport(p.xz,velocity*0.57,g.eye.w*1.72,vec2f(1.04,0.54),5,0.59+t*0.093);
    let boil=transport(p.xz,velocity*0.32,g.eye.w*3.13,vec2f(1.76,1.29),5,1.14+t*0.061);
    let caps=feederWaves(p.xz);
    let skin=transport(p.xz,velocity*0.43,g.eye.w*2.28,vec2f(1.37,0.93),10,0.32+t*0.127);
    let crest=clamp(3.21*(p.y-state.x)+0.29*caps.y,-0.23,0.24);
    let patchiness=transport(p.xz,velocity*0.61,g.eye.w*1.632,vec2f(0.419,0.221),5,1.14);
    let coat=0.66*patchiness.x+0.29*patchiness.y+0.53*(foam.r-0.5);
    let strength=0.41+0.81*ramp(0.276,0.704,coat);
    let aged=0.625*caps.z+0.27*state.w;
    let fresh=0.41*caps.a+0.298*gas;
    let edge=(aged+fresh)*strength+0.26*(foam.r-0.5)+0.37*(foam.y-0.5)
            +0.41*(boil.z-0.5)+0.158*skin.z+crest;
    let cover=ramp(0.115,0.679,edge)*ramp(0.072,0.624,speed);
    let agitation=ramp(0.073,0.736,aged+fresh+0.14*(foam.g-0.5)+0.072*speed);
    let nl=sat(dot(n,normalize(vec3f(0.31,1.,0.74))));
    let glow=vec3f(0.058,0.129,0.133)*(0.23+0.91*nl);
    let deep=mix(stream,glow,agitation*0.62);
    let scatter=vec3f(0.68,0.784,0.86)*(0.127+0.35*nl+0.19*skyLight(p)+0.67*light);
    let flakes=(0.24+0.53*boil.b+0.52*foam.b+crest)*(0.53+0.44*boil.a+0.36*foam.g+0.14*skin.a+0.41*fresh+0.37*(coat-0.5));
    let lightWell=0.081+0.919*ramp(-29.35,-28.08,p.z);
    return lightWell*(mix(deep,scatter*flakes,cover)+spec*(1.-0.81*cover));
}
// The dense jet has a Fresnel surface above a scattering interior.
fn fallingWater(uv:vec2f,p:vec3f,d:vec3f,t:f32,n0:vec3f,gas:f32,background:vec3f)->vec3f{
    let n=select(-n0,n0,dot(n0,d)<0.);
    let refracted=refract(d,n,0.75);
    let q=uvOf(g.vp*vec4f(p+refracted*0.43,1.));
    let bent=clamp(uv+clamp(q-uv,vec2f(-0.15),vec2f(0.15)),vec2f(0.001),vec2f(0.999));
    let floor=position(bent);
    let far=distance(floor,g.eye.xyz);
    let pool=poolAt(vec2i(bent*g.res.xy));
    var behind=select(background,read(scene,bent).rgb,far>t);
    if(pool.w>0.065 && pool.w<far){
        let out=normalize(floor-g.eye.xyz);
        let hit=g.eye.xyz+out*pool.w;
        let color=river(bent,hit,out,pool.w,floor,unpackNormal(pool.xy));
        behind=mix(background,color.color,ramp(-0.02,0.07,pool.w-t));
    }
    let inlet=inletAt(vec2i(uv*g.res.xy));
    let light=jetRadiance(p,d,n,gas,behind,inlet);
    var result=light.rgb;
    if(p.z< -24.59){
        result=mix(result,feederColor(uv,p,d,t,n,gas),ramp(-24.756,-25.341,p.z+0.183*(light.a-0.5)));
    }
    return haze(result,p);
}

struct WaterView {
    @location(0) light:vec4f,
    @location(1) behind:vec4f,
}
@fragment fn continuous(a:Quad)->WaterView{
    let uv=a.uv;
    let p=position(uv);
    let d=normalize(p-g.eye.xyz);
    var t=distance(p,g.eye.xyz);
    let pixel=vec2i(a.pos.xy);
    let sample=poolAt(pixel);
    let tw=sample.w;
    let water=tw>0.065 && tw<t;
    let wp=g.eye.xyz+d*tw;
    let n=unpackNormal(sample.xy);
    let waterline=mediumBoundary(d);
    let air=waterline>=0.;
    var c=read(scene,uv).rgb;
    if(!water && t<48.){c*=ambientOcclusion(uv,p,t);}
    if(water){t=tw;}
    var behind=vec4f(0.);
    if(air){
        if(water){
            let view=river(uv,wp,d,t,p,n);
            c=view.color;
            behind=view.behind;
        }
        let jet=jetAt(pixel);
        if(jet.w>0.065 && jet.w<t){
            let phase=jetMixture(jet.z);
            let hit=g.eye.xyz+d*jet.w;
            c=mix(c,fallingWater(uv,hit,d,jet.w,unpackNormal(jet.xy),phase.x,c),phase.y);
            t=mix(t,jet.w,phase.y);
        }
    }else{
        let view=under(uv,d,wp,t,water,c,n);
        c=view.color;
        behind=view.behind;
    }
    return WaterView(vec4f(c,t),behind);
}

// A near-parallel thin sheet displaces the background a little.
// In a cylindrical ligament the exit surface turns the light again.
// For two equal incidence angles the total turn is 2*(i-j).
fn clearSpray(uv:vec2f,p:vec3f,d:vec3f,t:f32,n:vec3f,tube:f32)->vec3f{
    let ci=clamp(dot(n,-d),0.0001,1.);
    let si=sqrt(1.-ci*ci);
    let sj=0.75019*si;
    let cj=sqrt(1.-sj*sj);
    let bend=si*cj-ci*sj;
    let through=d*(1.-2.*bend*bend)-(n+ci*d)*(2.*bend*(ci*cj+si*sj)/max(si,0.0001));
    let path=normalize(mix(d,through,tube));
    let h=mix(0.0031/cj,0.0083*cj,tube);
    let exit=p+h*refract(d,n,0.75019);
    let far=read(reflection,uv).a;
    let projected=g.vp*vec4f(exit+path*clamp(far-t,0.062,1.75),1.);
    let bent=uvOf(projected);
    let border=min(bent,1.-bent);
    let sample=read(reflection,bent);
    let visible=ramp(0.,0.079,min(border.x,border.y))*ramp(0.,0.096,projected.w)
        *ramp(-0.02,0.036,sample.a-t);
    let reflected=reflect(d,n);
    let bounce=plungeLight(p,reflected);
    let ground=plungeLight(p,path);
    let transmitted=mix(ground,sample.rgb,visible);
    let R=dielectric(ci,0.75019);
    let fresnel=2.*R/(1.+R);
    return mix(transmitted,bounce,fresnel);
}

@fragment fn dispersed(a:Quad)->@location(0) vec4f{
    let uv=a.uv;
    let jets=read(image,uv);
    if(jets.a<=0.000001){return vec4f(0.);}
    let d=ray(uv);
    if(mediumBoundary(d)<0.){return vec4f(0.);}
    let depth=jets.z/jets.a;
    var emission=vec3f(0.54,0.681,0.879)*jets.y/jets.a;
    let orientation=textureLoad(surfaces,vec2i(a.pos.xy),2,0);
    let strength=length(orientation.xyz);
    let coverage=sat(strength/jets.a);
    let clear=ramp(4.67,1.06,depth)*coverage*exp(-0.41*jets.x);
    if(clear>0.013){
        let n=orientation.xyz/strength;
        let tube=sat(orientation.w/strength);
        let glass=clearSpray(uv,g.eye.xyz+d*depth,d,depth,n,tube);
        emission=mix(emission,glass,clear*0.96);
    }
    // The isolated beads have both entry and exit surfaces. Retain
    // their traced colour separately from the thin sheets.
    let bead=textureLoad(surfaces,vec2i(a.pos.xy),3,0);
    if(bead.w>0.000001){
        emission=mix(emission,bead.rgb/bead.w,sat(bead.w/jets.a));
    }
    let cover=1.-exp(-1.36*jets.x);
    return vec4f(haze(emission,g.eye.xyz+d*depth),1.)*cover;
}

// Near the port, an out-of-focus film can overlap dozens of pixels.
// Gather the premultiplied spray independently of the scene behind it.
// Each source distributes its light over its own circle of confusion.
fn sprayCircle(q:vec4f)->f32{
    return select(0.,sat((q.a/max(q.z,0.000001)-0.25)/12.1),q.a>0.000001);
}
fn apertureSpray(uv:vec2f,jets:vec4f,pixel:vec2i)->vec4f{
    let center=textureLoad(surfaces,pixel,5,0);
    if(g.eye.z> -20.6){return center;}
    let extent=vec2f(g.res.y/g.res.x,1.)*0.866*0.00256*12.1;
    let focus=ramp(0.022,0.109,sprayCircle(jets));
    let samples=88;
    var blur=vec4f(0.);
    for(var i=0;i<samples;i++){
        let u=(f32(i)+0.5)/f32(samples);
        let s=u*sqrt(u);
        let q=uv+dir(gold*f32(i))*s*extent;
        let r=sprayCircle(read(image,q));
        if(r>0.022 && s<1.17*r){
            let hit=textureSampleLevel(surfaces,linearClamp,q,5,0.);
            let weight=3.035*u*u*ramp(1.17*r,0.81*r,s)/max(0.00045,r*r);
            blur+=hit*weight*ramp(0.022,0.109,r);
        }
    }
    blur/=max(f32(samples),blur.w);
    return blur+center*(1.-focus)*(1.-blur.w);
}

// The last pass binds the medium data in the old scene slot. Gather
// adjacent paths of similar length before mixing direct and scattered
// light. Sampling the two buffers at identical texel centres keeps each
// depth paired with the right radiance at a silhouette.
fn aerialPerspective(uv:vec2f,t:f32,color:vec3f)->vec3f{
    let size=vec2i(textureDimensions(rays));
    let st=uv*vec2f(size);
    var total=vec4f(0.);
    var sum=0.;
    let end=min(42.,t);
    for(var j=-1;j<=1;j++){
        for(var i=-1;i<=1;i++){
            let pixel=clamp(vec2i(st)+vec2i(i,j),vec2i(0),size-1);
            let beam=textureLoad(rays,pixel,0);
            let medium=textureLoad(scene,pixel,0);
            let delta=vec2f(pixel)+0.5-st;
            let gap=(end-beam.a)/(0.074+0.096*end);
            let weight=medium.w*exp(-1.064*dot(delta,delta))/(1.+gap*gap);
            // Droplets or a close blade can cover just one pixel. Use
            // the first two moments of the beam to remove the part that
            // lies beyond the hit, even for a very narrow sun shaft.
            let fraction=sat(end/max(0.02,beam.a));
            let span=sqrt(max(0.0009,medium.z-sq(medium.y)));
            let x=(fraction-medium.y)/span;
            let norm=(1.-medium.y)/span;
            let portion=sat((1.+tanh(0.807*x))/(1.+tanh(0.807*norm)));
            let amount=mix(portion,fraction,ramp(0.195,0.281,span));
            total+=weight*vec4f(beam.rgb*amount,exp(-medium.x*amount));
            sum+=weight;
        }
    }
    if(sum<=1e-8){return color;}
    return (color*total.a+total.rgb)/sum;
}

@fragment fn composite(a:Quad)->Composite{
    let uv=a.uv;
    let d=ray(uv);
    let air=mediumBoundary(d)>=0.;
    // The reflection slot now holds the resolved scene up to the
    // intact water layer, including the main jet and foam.
    let background=read(reflection,uv);
    var t=background.a;
    var c=background.rgb;
    if(air){
        let jets=read(image,uv);
        let spray=apertureSpray(uv,jets,vec2i(a.pos.xy));
        if(g.skyMode.x<0.5 && t>=100. && spray.a<=0.001){
            return Composite(vec4f(0.,0.,0.,105.),vec4f(0.));
        }
        c=c*(1.-spray.a)+spray.rgb;
        if(jets.a>0.000001){t=mix(t,jets.z/jets.a,spray.a);}
        c=aerialPerspective(uv,t,c);
    }
    let veil=scatterJet(d,t,c,air,uv);
    c=veil.rgb;
    t=veil.a;
    return Composite(vec4f(c,t),vec4f(0.));
}
