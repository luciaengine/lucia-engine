@group(1) @binding(6) var probes:texture_3d<f32>;
@group(1) @binding(8) var alluvium:texture_2d<f32>;
struct Vertex{
    @location(0) p:vec3f,
    @location(1) n:vec4f,
    @location(2) tint:vec4f,
    @location(3) uv:vec2f,
}
struct Varying{
    @builtin(position) pos:vec4f,
    @location(0) p:vec3f,
    @location(1) n:vec3f,
    @location(2) tint:vec4f,
    @location(3) uv:vec2f,
    @location(4) previous:vec3f,
    @location(5) shift:vec3f,
}
@vertex fn shadow(a:Vertex)->@builtin(position) vec4f{
    var p=a.p;
    if(g.light.w==2.){
        p=solarPoint(p+branch(p,round(a.tint.a*255.)).shift);
    }
    return g.vp*vec4f(p,1.);
}
@vertex fn shadowLeaves(a:Vertex)->@builtin(position) vec4f{
    var p=a.p;
    if(g.light.w==2.){
        let code=u32(round(a.tint.a*255.));
        p=solarPoint(p+blade(p,a.n.w,code).shift);
    }
    return g.vp*vec4f(p,1.);
}
// Look through the unperturbed interface first. This lifts the apparent
// bed by the amount implied by Snell's law, even at grazing incidence.
// The moving facets add their own angular correction in the composite.
fn projectPoint(p:vec3f)->vec4f{
    if(g.light.w==4.){return windowClip(p);}
    var q=p;
    if(g.light.w==0. && p.y<0. && g.eye.y>0.041 && p.z<10.){
        let h=g.eye.y;
        let r=distance(p.xz,g.eye.xz);
        let l=airLeg(r,h,-p.y);
        let apparent=0.75019*h*inverseSqrt(h*h+0.43722*l*l);
        let k=ramp(0.04,0.32,h)*ramp(10.,8.34,p.z);
        q.y=mix(p.y,apparent*p.y,k);
    }
    return g.vp*vec4f(q,1.);
}
@vertex fn solid(a:Vertex)->Varying{
    // The fractional part of the pebble code carries its bedding
    // direction in the seven bits available in the half-float target.
    let id=round(a.tint.a*255.);
    // Limestone shares one channel between overhead shelter and
    // contact with plants. This leaves room for the spray deposition.
    let rock=vec3f(a.tint.r*a.tint.b,a.tint.g,a.uv.x);
    var tint=vec4f(select(a.tint.rgb,rock,id==0.),id+select(0.,a.uv.x,id==9.));
    // The stone carries the opening of its nearest joint in the
    // normal's spare component. Preserve it in the material fraction.
    if(id==0.){tint.a=0.468*a.n.w;}
    if(id==4.){
        tint=vec4f(a.uv,a.n.w,id+min(0.94,a.tint.r*5.28));
    }
    var aux=a.uv;
    if(id==7.){
        let coherence=select(1.,0.071,a.n.w<0.);
        tint=vec4f(dir(a.uv.x*6.2831853)*coherence,a.uv.y*32.,7.+0.94*abs(a.n.w));
        aux.y=sat(a.tint.r*4.63);
    }
    if(id==10.){
        tint=vec4f(a.uv*2.-1.,a.tint.r,8.);
        aux.y=sq(a.n.w);
    }
    let movement=branch(a.p,id);
    let p=a.p+movement.shift;
    return Varying(projectPoint(p),p,a.n.xyz,tint,aux,movement.previous,movement.shift);
}
// A floating leaf bends with the long waves. The smallest ripples
// slide underneath, occasionally wetting the margin.
@vertex fn drift(a:Vertex,@builtin(vertex_index) i:u32)->Varying{
    let code=u32(round(255.*a.tint.a));
    let leaf=leafFrame(a.p.xz,a.n.xz,a.p.y,a.uv,f32(code>>3u)/31.);
    let k=i%6u;
    let j=i/6u;
    let right=array(0u,1u,1u,1u,0u,0u)[k];
    let high=array(0u,0u,1u,1u,1u,0u)[k];
    if(j>=400u){
        let t=f32((j-400u)/6u+high)/6.;
        let angle=f32(j%6u+right)*(pi/3.);
        let y=cos(angle);
        let x=sin(angle);
        let r=leaf.span*(0.012-0.0062*t);
        let side=leafSide(leaf);
        let length=leaf.span*(0.106+0.107*leaf.curl);
        let st=leaf.root-leaf.axis*(leaf.span*0.5+length*t)+side*(x*r+length*0.17*t*t);
        let lift=layLeaf(leaf,0.,0.).y;
        let h=surfaceHeight(st)+r*y+mix(lift,0.0002,t)+0.041*length*sin(t*pi);
        let normal=normalize(vec3f(side.x*x,y,side.y*x));
        let p=vec3f(st.x,h,st.y);
        let color=a.tint.rgb*vec3f(0.371,0.33,0.263);
        return Varying(g.vp*vec4f(p,1.),p,normal,vec4f(color,f32(code)+512.),vec2f(x*0.35+0.5,t),vec3f(0.),vec3f(0.));
    }
    let raw=f32(j%10u+right)*0.2-1.;
    let u=raw*(0.32+0.68*abs(raw));
    let t=f32(j/10u+high)/40.;
    let q=layLeaf(leaf,t,u);
    let dx=layLeaf(leaf,t,u+0.038)-layLeaf(leaf,t,u-0.038);
    let dt=layLeaf(leaf,min(1.,t+0.016),u)-layLeaf(leaf,max(0.,t-0.016),u);
    let h=surfaceHeight(q.xz);
    let span=0.193*leaf.span+0.006;
    let a0=surfaceHeight(q.xz+leaf.axis*span);
    let b0=surfaceHeight(q.xz+leafSide(leaf)*span);
    let g1=(leaf.axis*(a0-h)+leafSide(leaf)*(b0-h))/span;
    let n=normalize(normalize(cross(dx,dt))-vec3f(g1.x,0.,g1.y));
    let p=vec3f(q.x,h+q.y,q.z);
    let tint=vec4f(a.tint.rgb,f32(code)+256.);
    return Varying(g.vp*vec4f(p,1.),p,n,tint,vec2f(0.5+0.5*u,t),vec3f(0.),vec3f(0.));
}
@vertex fn geometry(a:Vertex)->Varying{
    let mat=round(a.tint.a*255.);
    let movement=blade(a.p,a.n.w,u32(mat));
    let p=a.p+movement.shift;
    let n=normalize(a.n.xyz+cross(movement.turn,a.n.xyz));
    return Varying(projectPoint(p),p,n,vec4f(a.tint.rgb,mat),a.uv,movement.previous,movement.shift);
}
@fragment fn sky(a:Quad)->@location(0) vec4f{
    if(g.light.w==4.){
        let d=windowDir(a.uv);
        let horizon=vec3f(0.026,0.043,0.021);
        return vec4f(mix(horizon,daylight(d),ramp(0.137,0.417,d.y)),0.);
    }
    let d=ray(a.uv);
    if(g.light.w==8.){
        return vec4f(mix(vec3f(0.013,0.02,0.008),daylight(d),ramp(0.012,0.243,d.y)),0.);
    }
    if(g.light.w==1.){
        if(g.eye.y>0.087 || (abs(g.eye.y)<=0.087 && d.y<0.)){return vec4f(0.006,0.041,0.034,0.);}
        // A facet sloping away from the sky reflects the opposite bank.
        return vec4f(mix(vec3f(0.016,0.038,0.018),daylight(d),ramp(0.06,0.37,d.y)),0.);
    }
    return vec4f(daylight(d),1.);
}

const beam=vec3f(4.14,3.74,2.79);
fn exposure(p:vec3f)->vec4f{
    return textureSampleLevel(probes,linearClamp,probeUV(p),0.);
}
fn angular(p:vec3f)->vec4f{
    let field=textureSampleLevel(probes,linearClamp,probeUV(p)+vec3f(1./6.,0.,0.),0.);
    let aperture=sat(sqrt(max(0.,field.a))*1.18);
    let shape=(field.xyz*2.-1.)*(0.401+0.414*aperture);
    return vec4f(shape,aperture);
}
// The dense sunlit part of a shaft returns light into the gorge.
// Integrate over its apparent width. A depth map from the centre of
// each shaft keeps this contribution behind its local rock horizon.
fn shaftLight(p:vec3f,n:vec3f,id:i32)->vec4f{
    let spur=abs(p.z+1.07);
    let source=g.sources[id];
    let span=source.xyz-p;
    let dist=length(span);
    let toward=span/max(0.001,dist);
    let clip=g.windows[id]*vec4f(p+n*sign(dot(toward,n))*0.017,1.);
    let far=ramp(13.31,6.17,dist);
    if(clip.w<=0.37 || far<=0. || p.y>9.2){return vec4f(toward,0.);}
    let uv=uvOf(clip);
    let scale=select(vec2f(2.47,1.08),vec2f(3.76,3.967),id==2);
    let coneWidth=select(scale,vec2f(1.793,4.545),id==3);
    let aperture=(uv-0.5)*select(coneWidth,vec2f(1.032,2.16),id>=4);
    let edge=select(ramp(3.36,3.98,spur),ramp(3.36,2.41,spur),id==2);
    let cone=ramp(0.162,0.018,dot(aperture,aperture))*select(edge,1.,id>=3);
    let edgeLight=ramp(-0.74,0.07,p.y)*ramp(1.193,0.381,p.y)
        *ramp(4.98,3.682,abs(p.z+6.431))*ramp(-1.,1.43,p.x);
    let height=select(ramp(-0.07,0.13,p.y),1.276*edgeLight,id==3);
    let terrace=ramp(-1.26,-1.794,p.x)*ramp(-0.664,-2.36,p.z)*ramp(-4.84,-2.76,p.z);
    let shore=ramp(1.24,-1.34,p.x)*ramp(0.52,1.49,p.z)*ramp(11.3,9.3,p.z);
    let opposite=ramp(-1.,-1.39,p.x)*ramp(-0.63,-3.15,p.z)*ramp(-12.2,-8.8,p.z);
    let cosine=sat(dot(-toward,normalize(vec3f(-0.018,1.,0.042))));
    let beach=select(shore*(1.-0.51*ramp(1.49,2.598,p.y))+terrace*cosine*1.986,opposite*3.92*cosine,id==5);
    let wet=select(height,beach*ramp(-0.57,0.451,p.y),id>=4);
    let energy=source.w*cone*far*wet*ramp(0.43,3.98,dist)/(0.41+0.0132*sq(dist));
    if(energy<0.003){return vec4f(toward,0.);}
    let z=clip.z/clip.w-0.0033/sq(clip.w);
    var disk=vec2f(0.003263,0.002958)*select(1.,1.76,id==3);
    if(id>=4){
        // A wide patch of sand emits through the gaps between branches.
        // Estimate the blocker distance to keep the shadow narrow at contact.
        var separation=0.;
        let pattern=vec2f(0.016,0.0071);
        for(var j=0;j<8;j++){
            let a=2.39996323*f32(j);
            let xy=uv+pattern*vec2f(cos(a),sin(a));
            let pixel=vec2i(clamp(xy,vec2f(0.),vec2f(1.))*vec2f(textureDimensions(skyMap)-1u));
            let depth=textureLoad(skyMap,pixel,id+1,0);
            separation+=max(0.,z-depth);
        }
        disk=vec2f(0.0047,0.0027)+vec2f(0.079,0.033)*sat(separation*1.41);
    }
    var sum=0.;
    for(var i=0;i<22;i++){
        let offset=disk*sqrt((f32(i)+0.5)/22.);
        sum+=textureSampleCompareLevel(skyMap,pcf,uv+offset,id+1,z);
        disk=vec2f(disk.x*-0.73737-disk.y*0.67549,disk.x*0.67549-disk.y*0.73737);
    }
    let transmission=sum/22.;
    return vec4f(toward,energy*transmission);
}
// Approximate the combined incident direction by its first moment.
fn windowLight(p:vec3f,n:vec3f)->vec4f{
    if(p.y< -0.93 || abs(p.z)>18.2){return vec4f(0.);}
    let id=select(select(0,1,p.z>0.),2,abs(p.z+1.07)<3.36);
    let main=shaftLight(p,n,id);
    let beach=p.z< -1. && p.z> -11.9 && p.x>= -1. && p.y<=5.39;
    let sand=p.z>0.52 && p.z<11.3 && p.x<1.24;
    let west=p.x< -1. && p.z< -0.63 && p.z> -12.2;
    if(!beach && !sand && !west){return main;}
    var local=shaftLight(p,n,select(select(3,4,sand),5,west));
    if(west && p.z> -4.84 && p.x< -1.26){
        let bounce=shaftLight(p,n,4);
        let source=local.xyz*local.w+bounce.xyz*bounce.w;
        if(bounce.w>0.){local=vec4f(normalize(source),local.w+bounce.w);}
    }
    let total=main.w+local.w;
    if(local.w<=0.){return main;}
    let moment=main.xyz*main.w+local.xyz*local.w;
    return vec4f(normalize(moment),total);
}
// Convolve the directional sky measurements with a clamped cosine.
// The second order term records the narrow opening along the river
// separately from the much shorter horizon between the banks.
fn angularField(st:vec3f,i:f32)->vec4f{
    return textureSampleLevel(probes,linearClamp,st+vec3f(i/6.,0.,0.),0.);
}
fn ambient(p:vec3f,n:vec3f,sky:f32,lobe:vec4f)->vec3f{
    let st=probeUV(p+n*0.204);
    let probe=angularField(st,0.);
    let direction=angularField(st,1.);
    let x=angularField(st,2.);
    let y=angularField(st,3.);
    let z=angularField(st,4.);
    let span=angularField(st,5.);
    let opening=direction.xyz*2.-1.;
    let square=dot(n*n,span.xyz)+dot(n.xxy*n.yzz,vec3f(x.a,y.a,z.a));
    let irradiance=span.w*(0.375+2.*dot(n,opening))+1.875*square;
    let visible=max(0.068*span.w,irradiance)/(1.+0.86*max(0.,irradiance));
    // Split the broad local visibility from rays that see all the way
    // through the canopy. The former still receives scattered skylight.
    let near=sat((probe.a-0.6*direction.a)*2.5);
    let dome=0.5+0.5*n.y;
    let overhead=0.43+0.57*dome;
    let doorway=0.49*dome+0.51*sat(0.22+dot(n,lobe.xyz));
    let shaft=lod(p.xz*0.18+p.y*0.079,0,1.8);
    let dapple=0.61+0.87*ramp(0.33,0.7,shaft.x*0.71+shaft.y*0.29);
    let window=visible*vec3f(2.95,3.61,4.17)*(0.71+0.29*dapple);
    let haze=vec3f(0.34,0.391,0.331)*near*(0.11+0.89*doorway)*dapple;
    let diffuseSky=vec3f(0.36,0.41,0.43)*clearing(p)*(0.14+0.86*dome)*near;
    let gap=vec3f(0.121,0.128,0.141)*overhead*sky;
    // The vector moments have independent colour, so light from
    // sunlit sand and light from leaves arrive on different faces.
    let moment=x.rgb*n.x+y.rgb*n.y+z.rgb*n.z;
    let bounce=max(probe.rgb*0.116,probe.rgb+1.79*moment);
    let skylight=window+haze+diffuseSky+gap;
    let escape=0.816+0.184*ramp(0.139,0.63,near);
    let understory=ramp(-0.16,0.54,p.y)*ramp(6.41,2.38,p.y);
    // Warm indirect light reflected under the new overhanging growth.
    let fill=understory*(0.538+0.462*(1.-n.y))*escape;
    let indirect=bounce*(1.31+vec3f(0.876,0.613,0.671)*fill);
    let shafts=skylight*(1.46+0.796*ramp(1.81,5.61,p.y)+0.29*fill);
    return indirect*escape+shafts+vec3f(0.009,0.012,0.009)*(1.+fill*0.49);
}
fn specular(n:vec3f,l:vec3f,v:vec3f,r:f32)->f32{
    let h=normalize(l+v);
    let a2=sq(r*r);
    let d=sq(max(dot(n,h),0.))*(a2-1.)+1.;
    let f=0.026+0.974*pow(1.-sat(dot(h,v)),5.);
    return min(1.7,f*a2/(4.*d*d*max(0.15,dot(n,v))));
}
// A derivative across two depth layers would overfilter the edge of a
// pebble or twig. Project a pixel cone onto the local tangent plane
// instead. All layers share a footprint. Use the two least oblique
// projections, with common weights for the pigment and the relief.
struct Footprint{
    omitX:bool,
    omitY:bool,
    weight:f32,
    level:f32,
}
fn axes(n:vec3f,level:f32)->Footprint{
    let q=n*n*n*n;
    let skipX=q.x<=q.y && q.x<=q.z;
    let skipY=(!skipX && q.y<=q.z);
    // As two weights cross, fade the departing axis to zero before
    // choosing a new one. The dominant axis then carries the full value.
    let cut=min(q.x,min(q.y,q.z));
    let u=select(q.x,q.z,skipX)-cut;
    let w=select(q.y,q.z,skipY)-cut;
    let weight=u/max(0.000001,u+w);
    return Footprint(skipX,skipY,weight,level);
}
fn footprint(p:vec3f,n:vec3f,v:vec3f)->Footprint{
    let depth=abs((g.vp*vec4f(p,1.)).w);
    let radius=depth*1.1547/g.res.y*select(1.,2.44,g.light.w==1.);
    let oblique=pow(max(0.11,abs(dot(n,v))),-0.38);
    return axes(n,log2(max(0.001,1024.*radius*oblique))-0.66);
}
fn biplanar(p:vec3f,f:Footprint,scale:f32,i:i32)->vec4f{
    let l=f.level+log2(scale);
    let x=lod(select(p.zy,p.xy,f.omitX),i,l);
    let y=lod(select(p.xz,p.xy,f.omitY),i,l);
    return mix(y,x,f.weight);
}
// The gradient pages follow the pigment layers in the cache.
const rockSlopes=15;
const soilSlopes=16;
const gravelSlopes=17;
const leafSlopes=18;
const cobbleSlopes=19;
fn materialSlope(p:vec3f,f:Footprint,scale:f32,page:i32,second:bool)->vec3f{
    let l=f.level+log2(scale);
    let x=lod(select(p.zy,p.xy,f.omitX),page,l)-0.5;
    let y=lod(select(p.xz,p.xy,f.omitY),page,l)-0.5;
    let dx=select(x.xy,x.zw,second);
    let dy=select(y.xy,y.zw,second);
    let u=select(vec3f(0.,dx.yx),vec3f(dx,0.),f.omitX);
    let w=select(vec3f(dy.x,0.,dy.y),vec3f(dy,0.),f.omitY);
    return mix(w,u,f.weight);
}

// Gravel is part of the bed at river scale. At swimming distance
// resolve the top of each grain, including the first occluding grain
// along the eye ray. The same height profile shadows the sunlight.
fn bedUV(u:vec3f)->vec2f{return u.xz*0.83+0.092*u.y;}
fn resolveGravel(uv:vec2f,n:vec3f,v:vec3f,roughness:f32,level:f32,wet:f32)->vec4f{
    let nv=dot(n,v);
    let scale=roughness*ramp(0.018,0.157,nv);
    if(scale<0.00005){return vec4f(uv,1.,1.);}
    let du=bedUV(v-n*nv)*(scale/max(0.16,nv));
    let st=uv-0.246*du;
    var high=1.;
    var low=0.;
    let dl=1./32.;
    for(var i=1;i<=32;i++){
        let h=1.-f32(i)*dl;
        let y=lod(st+h*du,8,level).x;
        if(y>=h){low=h; high=h+dl;break;}
    }
    for(var i=0;i<4;i++){
        let h=0.5*(low+high);
        let y=lod(st+h*du,8,level).x;
        if(y>=h){low=h;}else{high=h;}
    }
    let h=0.5*(low+high);
    let at=st+h*du;
    let light=normalize(g.light.xyz+vec3f(0.,0.39*wet,0.));
    let nl=dot(n,light);
    let ds=bedUV(light-n*nl)*(scale/max(0.147,nl));
    var shadow=0.;
    for(var i=1;i<=8;i++){
        let t=f32(i)*(1.-h)*0.125;
        let y=lod(at+ds*t,8,level).x;
        shadow=max(shadow,(y-h-t)/(0.042+t));
    }
    let occlude=ramp(0.00012,0.0092,scale);
    let sun=1.-0.81*occlude*ramp(0.01,0.33,shadow);
    // Estimate the sky seen between adjacent pieces of gravel.
    let x=vec2f(scale*0.357,0.);
    let horizons=vec4f(lod(at+x,8,level).x,lod(at-x,8,level).x,
        lod(at+x.yx,8,level).x,lod(at-x.yx,8,level).x);
    let sky=1.-0.159*occlude*dot(vec4f(1.),smoothstep(vec4f(0.038),vec4f(0.62),horizons-h));
    return vec4f(at,sun,sky);
}

// The volume is cyclic in all three dimensions. Sampling through
// differently oriented strata keeps the fossils and joints independent.
fn carbonate(st:vec3f,l:f32)->vec4f{
    return textureSampleLevel(structureField,tile,st,l);
}
fn crystalSlope(st:vec3f,l:f32)->vec3f{
    // Four noncoplanar height samples span the surface normal even
    // when the exposed face is parallel to an axis of the block.
    let r=0.00543*exp2(max(0.,l));
    let a=vec3f(1.,-1.,-1.);
    let b=vec3f(-1.,1.,-1.);
    let c=vec3f(-1.,-1.,1.);
    let d=vec3f(1.);
    let value=a*carbonate(st+r*a,l).r+b*carbonate(st+r*b,l).r
        +c*carbonate(st+r*c,l).r+d*carbonate(st+r*d,l).r;
    return value*inverseSqrt(0.13+dot(value,value));
}

// The last few millimetres of dissolution are smaller than the
// triangles of the cliff. Intersect the actual view ray with the
// weathered surface, in the stone's three-dimensional grain field.
fn etchedPoint(p:vec3f,n:vec3f,v:vec3f,scale:f32,level:f32)->vec3f{
    let nv=dot(n,v);
    let extent=scale*ramp(0.019,0.231,nv);
    if(extent<0.00006){return p;}
    let traceSpan=v*(extent/max(0.19,nv));
    let base=p-0.451*traceSpan;
    var low=0.;
    var high=1.;
    let dl=1./22.;
    for(var i=1;i<=22;i++){
        let h=1.-f32(i)*dl;
        let y=carbonate((base+traceSpan*h)*1.743,level-2.198).r;
        if(y>=h){low=h; high=h+dl;break;}
    }
    for(var i=0;i<4;i++){
        let h=0.5*(low+high);
        let y=carbonate((base+traceSpan*h)*1.743,level-2.198).r;
        if(y>=h){low=h;}else{high=h;}
    }
    return base+traceSpan*(0.5*(low+high));
}

// Integrate a short horizon in the four tangent directions. High
// grains can also block the direct beam even when the cliff is lit.
fn rockHorizon(st:vec3f,l:f32,n:vec3f,h:f32,radius:f32,depth:f32)->vec2f{
    let across=normalize(cross(n,select(vec3f(0.,1.,0.),vec3f(1.,0.,0.),abs(n.y)>0.84)));
    let up=cross(n,across);
    var horizon=0.;
    let spacing=radius*0.369;
    let above=n*radius*0.172;
    for(var i=0;i<4;i++){
        let step=select(across,up,i>=2)*select(1.,-1.,(i&1)==1);
        let sampleHeight=carbonate(st+spacing*step+above,l).r;
        horizon+=ramp(0.092,0.317,sampleHeight-h);
    }
    let submerged=ramp(0.,0.19,depth);
    let sunlight=normalize(g.light.xyz+vec3f(0.,0.385*submerged,0.));
    let incidence=max(0.123,dot(sunlight,n));
    let du=sunlight*radius/incidence;
    var occlusion=0.;
    for(var i=1;i<=9;i++){
        let dt=(1.-h)*f32(i)/9.;
        let top=carbonate(st+dt*du,l).r;
        occlusion=max(occlusion,(top-h-dt)/(dt+0.052));
    }
    return vec2f(1.-0.071*horizon,1.-0.821*ramp(0.011,0.182,occlusion));
}

// The wet rind on the amphitheatre sees two large light sources. Find
// the closest point of the reflected ray on the curved, luminous jet.
// Integrate its width over the cone of directions of the water film.
fn wetWall(p:vec3f,v:vec3f,n:vec3f,rough:f32,openSky:f32)->vec3f{
    let r=reflect(-v,n);
    let along=max(0.,dot(g.impact-p.xz,r.xz)/max(0.06,dot(r.xz,r.xz)));
    let h=clamp(p.y+along*r.y,0.,4.769);
    let age=(sqrt(0.0441+19.62*(4.769-h))-0.21)*0.10194;
    let axis=jetAxis(age);
    let jet=vec3f(axis.x,h,axis.y)-p;
    let ray=max(0.,dot(jet,r));
    let offset=jet-r*ray;
    let width=0.417-0.113*age;
    let cone=sq(rough*ray)+sq(width);
    let source=exp(-dot(offset,offset)/cone)*width*inverseSqrt(cone);
    let gap=normalize(vec3f(-0.49,8.2,-20.3)-p);
    let window=pow(sat(dot(gap,r)),24.);
    let crest=ramp(2.8,4.7,h);
    let foam=vec3f(0.78,1.04,1.32)*source*(0.78+1.46*crest);
    let sky=vec3f(3.21,3.54,3.79)*window*(0.187+0.813*ramp(0.026,0.319,openSky));
    let fresnel=0.021+0.83*pow(1.-sat(dot(v,n)),5.);
    return (foam+sky)*fresnel*ramp(-0.09,0.127,dot(v,n));
}
struct Substrate {
    point:vec3f, layers:vec3f, weather:vec4f, large:vec4f,
    ridges:vec4f, micro:vec4f, breakup:vec4f,
}
fn substrate(p:vec3f,f:Footprint)->Substrate{
    let q=p+vec3f(p.z*0.3,p.x*0.135-p.z*0.087,-p.x*0.16);
    let weather=biplanar(q*0.163,f,0.163,0);
    let layers=q*vec3f(0.323,0.63,0.334);
    let large=biplanar(layers,f,0.481,1);
    let meso=q*1.14;
    let ridges=biplanar(meso,f,1.14,1);
    let details=p*1.55;
    let micro=biplanar(details,f,1.55,2);
    let breakup=biplanar(p*3.86,f,3.86,0);
    return Substrate(q,layers,weather,large,ridges,micro,breakup);
}
struct Rainfall {
    mist:f32, drips:vec4f, creek:f32, outwash:f32, wet:f32,
}
fn rainfall(p:vec3f,f:Footprint,weather:vec4f,waterline:f32)->Rainfall{
    let sprayDist=length((p.xz-g.impact)*vec2f(0.92,0.83));
    let mist=ramp(4.21,1.02,sprayDist+weather.r*0.34)*ramp(5.73,3.49,p.y);
    let drips=biplanar(vec3f(p.x*0.92,p.y*0.085,p.z*0.92),f,0.84,0);
    let tide=0.22+0.11*weather.g+0.19*(drips.r-0.5);
    let creek=ramp(6.39,11.31,p.z)*ramp(2.84,1.58,abs(p.x));
    let outwash=creek*ramp(0.86,0.047,waterline+0.27*(weather.r-0.47));
    let wet=max(max(ramp(tide,-0.038,waterline),ramp(0.24,0.83,mist+0.32*drips.r)),outwash);
    return Rainfall(mist,drips,creek,outwash,wet);
}
// Shared by the mineral surface and the roots of the individual shoots.
fn habitat(rock:Substrate,rain:Rainfall,slope:f32,moisture:f32,wet:f32,waterline:f32)->f32{
    let weather=rock.weather;
    let large=rock.large;
    let micro=rock.micro;
    let grain=rock.breakup.b-0.5;
    let potential=moisture+0.51*(weather.r-0.5)+0.43*(weather.g-0.5)
        +0.32*(large.g-0.48)+0.47*(micro.r-0.5)+0.16*(micro.g-0.51)+0.112*grain;
    let scour=rain.outwash*(0.059+0.276*ramp(0.73,0.19,slope)+0.181*rain.drips.r);
    let shear=0.13*ramp(0.34,0.74,large.g)+0.47*(rock.ridges.b-0.48);
    return ramp(0.286,0.479,potential-0.107*wet-scour-shear)
        *ramp(-0.057,0.207+0.09*rain.creek,waterline+0.078*weather.g);
}
fn shadeRock(p:vec3f,n0:vec3f,tint:vec3f,mat:f32,contact:f32,rest:vec3f)->vec3f{
    let v=surfaceObserver(p);
    let f=footprint(p,n0,v);
    // Evaluate the material at its rest position so bark, scars and
    // epiphytes travel together. Lighting follows the moving surface.
    let strataMap=substrate(rest,f);
    let q=strataMap.point;
    let weather=strataMap.weather;
    let layers=strataMap.layers;
    let large=strataMap.large;
    let meso=q*1.14;
    let ridges=strataMap.ridges;
    let details=rest*1.55;
    let micro=strataMap.micro;
    let breakup=strataMap.breakup;
    let grain=breakup.b-0.5;
    let patina=0.65*weather.r+0.35*weather.g;
    var c:vec3f;
    var gradient:vec3f;
    var rough=0.78;
    var ao=1.;
    var visibleSun=1.;
    var moss=0.;
    var waterline=p.y-riverHeight(p.xz);
    if(p.z>8.13){
        let shore=channelShore(p.xz);
        waterline=mix(waterline,p.y-shore.x,ramp(8.13,9.81,p.z));
    }
    if(p.z< -24.79 && p.y>4. && abs(p.x+1.42)<1.36){
        let current=feederState(p.xz);
        let stream=ramp(-24.79,-25.23,p.z)*ramp(1.36,0.68,abs(p.x+1.42));
        waterline=mix(waterline,p.y-current.x,sqrt(stream));
    }
    let humid=rainfall(p,f,weather,waterline);
    let mist=humid.mist;
    let drips=humid.drips;
    let creek=humid.creek;
    let outwash=humid.outwash;
    let boulder=ramp(8.81,11.31,p.z)*ramp(20.3,18.86,p.z);
    let seep=select(0.,sat(2.34*tint.b+0.54*contact),mat<0.5 && p.z> -10.);
    let fault=select(0.,sat(mat/0.468),mat<0.5);
    let joint=ramp(0.06,0.64,fault+0.138*(drips.r-0.45));
    let wick=ramp(0.062,0.384,waterline)*joint;
    let wet=max(max(humid.wet,seep),wick*(0.483+0.406*weather.g));
    if(mat>8.5){
        // Water-polished cobbles still show inclusions and calcite veins.
        let crust=biplanar(q*1.63,f,1.63,9);
        let streak=ramp(0.037,0.004,abs(0.53-large.g-0.093*micro.g));
        let silica=vec3f(0.34,0.32,0.27);
        let pebble=tint*(0.42+1.12*large.g)*(0.54+0.86*micro.g+0.29*grain);
        let color=pebble*(0.697+0.65*crust.b)*(0.34+0.66*crust.g);
        let veins=0.16*streak+0.37*crust.a;
        let algae=ramp(0.65,0.864,0.67*weather.g+0.6*micro.r+0.11*n0.y);
        let olive=vec3f(0.091,0.103,0.028)*(0.19+1.37*crust.b);
        let oxide=ramp(0.681,0.324,tint.g)*ramp(-0.49,0.066,p.y);
        c=mix(color,silica,veins*ramp(0.31,0.72,weather.r))*(1.-0.281*oxide);
        c=mix(c,olive,algae*ramp(-0.2,-1.7,p.y)*0.68);
        gradient=materialSlope(meso,f,1.14,rockSlopes,false)*0.38+materialSlope(q*1.63,f,1.63,gravelSlopes,true)*0.51;
        // Quartz grains are embedded in individual stones. Use the
        // stone's fixed orientation so a seam never runs across the
        // contact with a neighbouring cobble.
        let id=round(fract(mat)*128.);
        let key=vec3f(hash(vec2f(id,23.)),hash(vec2f(id,8.1)),hash(vec2f(id,42.)));
        let plane=normalize(key-vec3f(0.5,0.34,0.5));
        let shift=key+0.367*key.yzx;
        // Cut the worn face through the mineral volume at three scales.
        // Rotate the cut into each stone's own bedding coordinates.
        let axis=normalize(cross(plane,vec3f(0.33,1.,-0.18)));
        let basis=mat3x3f(axis,cross(plane,axis),plane);
        let point=transpose(basis)*p;
        let scale=1.747+0.894*key.b;
        let slab=point*scale+shift;
        let l=f.level+log2(scale)-3.;
        let splits=carbonate(slab,l);
        let small=18.7+12.84*key.b;
        let chip=point*small+shift.zxy;
        let gL=f.level+log2(small)-3.;
        let aggregate=carbonate(chip,gL);
        let cut=dot(p,plane)*(4.38+5.73*key.g)+0.318*splits.b+0.189*crust.r+0.044*aggregate.b;
        let sheet=abs(fract(cut)-0.5);
        let vein=ramp(0.054,0.011,sheet)*ramp(0.37,0.69,splits.r+0.12*grain);
        let veinColor=vec3f(0.463,0.409,0.344)*mix(0.69,1.2,aggregate.r);
        let labile=carbonate(point*4.741+shift.yzx,f.level-0.759);
        let abrasion=1.-ramp(0.38,0.721,labile.g);
        let limonite=vec3f(0.872,0.592,0.361)*0.46*labile.w;
        let fractures=point*1.34+vec3f(splits.r,labile.r,aggregate.r)*vec3f(0.041,0.027,0.019);
        let faultsUV=fractures.xy+fractures.z*vec2f(0.25,0.69);
        let fracture=lod(faultsUV,14,f.level+0.78);
        let filled=ramp(0.41,0.73,labile.r+0.39*key.b)*fracture.w;
        let fill=filled*0.43+ramp(0.18,0.69,key.r)*(0.664*vein+0.132*splits.a);
        let grainSize=0.54+0.46*key.b;
        let chips=0.16+1.68*aggregate.b;
        let diffuse=(0.829+0.438*splits.b)*mix(1.,chips,grainSize);
        c=mix(c*diffuse,veinColor,sat(fill+0.181*aggregate.w))*(0.472+0.588*aggregate.g);
        c=mix(c,limonite*2.83,0.27*labile.w);
        c*=1.-0.189*ramp(0.07,0.043,abs(sheet-0.041))*key.r-0.27*abrasion;
        c*=0.061+0.983*fracture.g;
        // Pebbles below the western ledge are out of the fast current.
        // Fine deposits and olive films settle on their upper surfaces.
        let lee=ramp(-0.74,-1.78,p.x)*ramp(2.17,3.71,p.z)*ramp(7.334,5.86,p.z);
        let shade=lee*ramp(-0.021,-0.146,waterline)*ramp(-0.983,-0.491,waterline);
        let organics=ramp(0.271,0.732,patina+0.131*n0.y+0.118*(splits.r-0.5));
        let deposits=olive*vec3f(0.911,0.803,0.631)*(0.442+0.933*aggregate.r);
        c=mix(c,deposits,shade*organics*0.78);
        c*=mix(vec3f(1.),vec3f(0.824,0.654,0.466),shade);
        let facet=crystalSlope(chip,gL);
        let flaws=lod(faultsUV,cobbleSlopes,f.level+0.78).zw-0.5;
        let faults=crystalSlope(slab,l)+vec3f(flaws,0.25*flaws.x+0.69*flaws.y)*1.59;
        gradient+=basis*(facet*0.318+faults*0.294);
        rough=0.51;
        ao=0.936*(0.624+0.36*splits.g)*(0.74+0.348*aggregate.g)*(1.-contact);
    }else if(mat<0.5){
        let strata=q.y+weather.r*0.21+large.g*0.056;
        let seam=1.-ramp(0.,0.067,abs(fract(strata*2.35)-0.5));
        moss=habitat(strataMap,humid,n0.y,tint.g,wet,waterline);
        let base=mix(vec3f(0.059,0.056,0.049),vec3f(0.323,0.291,0.222),ramp(0.24,0.74,patina));
        let iron=mix(vec3f(0.77,0.84,0.87),vec3f(1.15,0.97,0.78),weather.b);
        let k=0.47*large.g+0.34*ridges.g+0.19*ridges.b;
        let chalk=ramp(0.53,0.75,k+0.17*micro.g+grain*0.053);
        let rock=base*iron*(0.1+4.24*k*k)*(0.731+0.47*grain+0.538*micro.g)*(1.-0.22*seam);
        let chalkWhite=vec3f(0.389,0.351,0.283)*(0.31+1.23*micro.g);
        // Calcite follows closed joints. Fresh breaks are pale along
        // their edges, whereas the more porous matrix weathers brown.
        let mineralUV=q*vec3f(0.423,0.927,0.476);
        let deposition=biplanar(mineralUV,f,0.71,9);
        let crystals=ramp(0.46,0.696,deposition.b+0.12*grain);
        let silica=0.19*chalk+0.223*crystals+0.317*deposition.a;
        let calcite=mix(rock,chalkWhite,silica)*mix(0.584,1.,deposition.g)
            *max(0.27,0.969+0.819*(deposition.r-0.5)+0.446*(ridges.b-0.5));
        // A crust forms at the evaporation front just above the seam.
        // On the adjacent projecting lip the fractured pale interior
        // is exposed where water and roots have stripped off the rind.
        let local=carbonate(q*0.326+vec3f(0.06,0.19,-0.047),f.level-4.612);
        let bedding=p.y+0.177*p.z-0.133*p.x;
        let scarp=vec3f(p.x-0.38*p.z,bedding,p.z+0.11*p.x);
        let oxide=carbonate(scarp*vec3f(0.276,0.936,0.263)+0.234,f.level-3.817);
        let crustUV=scarp*vec3f(0.567,0.91,0.58)+0.059*local.rrg+0.023*micro.rrb;
        let flaws=biplanar(crustUV,f,0.723,14);
        let porous=sat(1.09*oxide.w+0.94*flaws.w+0.51*deposition.w);
        let layer=0.36*local.r+0.28*weather.g+0.29*large.r+0.13*oxide.b;
        let ironBand=ramp(0.411,0.637,layer+0.021*grain);
        let dried=ramp(0.94,0.48,drips.b+0.314*(local.g-0.14));
        let bleed=ramp(0.079,0.3,fault)*ramp(0.72,0.331,fault);
        let tintRust=mix(vec3f(0.661,0.754,0.853),vec3f(1.268,1.19,1.027),ironBand);
        let stained=calcite*tintRust*mix(0.763,1.27,ramp(0.27,0.681,local.b+0.24*(oxide.r-0.5)));
        let stainedEdge=mix(stained,stained*vec3f(0.641,0.396,0.189),bleed*0.64*(1.-dried));
        let deposit=mix(vec3f(0.247,0.247,0.222),vec3f(0.569,0.521,0.441),deposition.b);
        let edge=bleed*dried*ramp(0.42,0.741,local.r+0.372*(flaws.r-0.446)+grain*0.21);
        let salts=sat((0.057+0.49*edge+0.381*flaws.w)*porous+0.279*edge);
        let exposedFace=mix(stainedEdge,deposit,salts)*mix(0.406,1.,flaws.g);
        // Flattened crustose lichen grows in patches on the exposed faces.
        let colony=biplanar(q*0.51,f,0.51,2).r+0.088*grain;
        let crust=ramp(0.634,0.681,colony)*ramp(0.11,0.63,weather.r);
        let lichen=vec3f(0.18,0.207,0.122)*(0.62+0.91*micro.r+0.3*grain);
        let chlorophyll=0.47*weather.g+0.31*micro.r+0.22*weather.r-0.086*wet;
        let green=mix(vec3f(0.011,0.026,0.0031),vec3f(0.087,0.151,0.015),ramp(0.32,0.71,chlorophyll));
        // The soft bed below the shoots is a second, finer layer. Offset
        // it in the local tangent plane for a few millimetres of parallax.
        let shift=(v-n0*dot(n0,v))*(micro.r-0.51)*0.027;
        let tips=biplanar((p+shift)*6.73,f,6.73,2);
        let matting=0.12+0.63*micro.r+0.77*micro.g+0.361*tips.g+0.49*grain;
        let pores=(tips.r-0.51)+0.77*(tips.a-0.51)+0.41*(tips.b-0.5)+grain*0.59;
        let shoot=ramp(0.64,0.81,0.64*micro.g+0.439*tips.g+0.22*grain);
        let tipsColor=vec3f(0.126,0.198,0.021)*(0.18+0.56*micro.b+0.91*micro.r);
        let mature=ramp(0.286,0.691,0.74*weather.g+0.26*large.r+0.212*(ridges.g-0.44));
        let basePigment=mix(vec3f(0.54,0.713,0.78),vec3f(1.16,1.08,0.95),mature);
        let shade=mix(0.97,0.416,ramp(2.314,0.631,distance(p,g.eye.xyz))*ramp(0.311,0.681,tint.g));
        let velvet=mix(green,tipsColor,0.62*shoot)*sq(matting)*max(0.224,0.782+1.466*pores)*basePigment*sqrt(shade);
        c=mix(mix(exposedFace,lichen,crust*0.786),velvet,moss);
        let sl=materialSlope(layers,f,0.481,rockSlopes,false)*vec3f(1.53,2.31,1.58);
        let grainSlope=materialSlope(mineralUV,f,0.71,gravelSlopes,true);
        let ridged=materialSlope(meso,f,1.14,rockSlopes,false);
        let fuzz=materialSlope(details,f,1.55,rockSlopes,true);
        let fine=materialSlope(p*4.71,f,4.71,rockSlopes,true);
        let grooves=materialSlope(crustUV,f,0.723,cobbleSlopes,true);
        gradient=mix(0.56*sl+0.82*ridged+0.74*grainSlope+0.34*fuzz+0.53*fine+0.66*grooves,
                     sl+0.65*ridged+1.26*fuzz+1.08*fine,moss);
        let crevice=mix(0.804,1.,large.a*ridges.a);
        ao=mix(crevice,0.51+0.43*micro.r+0.376*micro.a,moss)*tint.r;
    }else if(mat<1.5){
        // Grit in the dry alluvial fan gives way to rippled silt, then
        // darker compacted sediment down the cut bank.
        let uv=p*vec3f(2.46,2.77,2.63);
        let sand=biplanar(uv,f,2.62,6);
        let bar=0.5+0.5*sin(45.*p.x+5.*p.z+17.*weather.r+6.*ridges.g);
        let sorted=0.46*weather.r+0.3*weather.g+0.19*micro.r+0.05*bar;
        let flax=mix(vec3f(0.206,0.136,0.084),vec3f(0.412,0.275,0.164),ramp(0.26,0.75,sorted));
        let dark=ramp(0.396,0.162,sand.b);
        let grit=mix(0.32,1.61,sand.z)*sand.g*(1.-0.87*dark);
        let quartz=mix(vec3f(0.087,0.061,0.037),vec3f(0.41,0.376,0.336),sand.z);
        c=mix(flax*grit,quartz,sand.w);
        c*=1.-0.42*ramp(0.19,0.48,p.y)*ramp(0.28,0.59,weather.b);
        let packed=ramp(0.06,-0.64,waterline)*ramp(0.96,0.27,n0.y);
        let stain=ramp(0.39,0.68,0.42*weather.g+0.29*ridges.g+0.29*large.g);
        let mineral=mix(vec3f(0.22,0.185,0.137),vec3f(0.068,0.102,0.031),stain);
        c=mix(c,mineral*(0.54+micro.r+0.37*grain)*(0.37+1.42*ridges.g),packed);
        let torrentBed=ramp(7.57,9.81,p.z)*ramp(0.44,0.04,waterline);
        let shingle=mix(vec3f(0.054,0.058,0.035),vec3f(0.186,0.152,0.097),stain);
        c=mix(c,shingle*(0.39+micro.r+0.21*grain)*sq(large.g+0.47),torrentBed);
        gradient=materialSlope(uv,f,2.62,soilSlopes,false)*0.844+materialSlope(meso,f,1.14,rockSlopes,false)*(0.19+packed*1.33);
        let st=vec2f(0.5,0.)+vec2f(p.x,p.z+25.)*112./vec2f(textureDimensions(alluvium));
        let footprint=textureSampleLevel(alluvium,linearClamp,st,0.).x;
        ao=mix(1.,sqrt(footprint),ramp(0.08,0.52,n0.y))*tint.r;
        // Resolving a few particles per pixel requires a narrower filter
        // than the colour underneath. Group coarser fragments in drifts.
        let sandUV=p.xz*0.193+p.y*0.086;
        let shards=lod(sandUV,6,f.level-3.04);
        let chips=lod(p.xz*0.81+p.y*0.21,0,f.level-1.11);
        let crack=0.76*shards.b+0.24*chips.a;
        let pits=ramp(0.39,0.241,crack);
        let dry=mix(0.39,1.,ramp(-0.49,0.14,waterline));
        let flecks=(1.-0.61*pits)*max(0.32,1.+1.33*(crack-0.5)+0.431*grain);
        c*=mix(1.,flecks,dry)*(0.73+0.52*breakup.a);
        gradient+=vec3f(shards.b-0.5,0.,chips.b-0.5)*dry*0.98;
        let flow=0.54*weather.g+0.48*ridges.r+0.17*micro.r+0.15*(1.-footprint);
        let deposits=ramp(0.539,0.747,flow)*(0.338+0.514*ramp(-0.09,-0.52,waterline));
        let cover=deposits*ramp(0.61,0.847,n0.y);
        let relief=0.0197*cover*ramp(4.62,0.67,distance(p,g.eye.xyz))*mix(0.74,1.,footprint);
        let gravel=resolveGravel(bedUV(p),n0,v,relief,f.level-0.268,wet);
        let gravelUV=gravel.xy;
        let stones=lod(gravelUV,8,f.level-0.268);
        visibleSun=mix(1.,gravel.z,cover);
        ao*=mix(1.,gravel.w,cover);
        let darkSlate=vec3f(0.041,0.047,0.052);
        let ochreSlate=vec3f(0.418,0.208,0.101);
        let oxide=(1.-ramp(0.008,0.119,abs(stones.z-0.58)))*ramp(-0.02,-0.36,p.y);
        let quartzite=vec3f(0.466,0.404,0.322);
        let spar=lod(gravelUV*6.817+0.0031*stones.x,13,f.level+2.38);
        let matrix=lod(gravelUV*2.15,14,f.level+0.73);
        let edge=pow(stones.y,1.76);
        let shade=(0.27+0.922*edge)*(0.31+0.923*spar.g);
        let ore=0.479+1.06*spar.b+1.04*(matrix.b-0.473)+0.41*grain;
        let polish=ramp(0.077,0.77,stones.z);
        let variety=mix(mix(darkSlate,quartzite,polish*0.81),ochreSlate,oxide*0.61);
        let pebbles=mix(variety,quartzite,0.492*matrix.a)*shade*max(0.167,ore)*matrix.g;
        let pitsSlope=lod(gravelUV*6.817+0.0031*stones.x,cobbleSlopes,f.level+2.38).xy-0.5;
        let slopes=lod(gravelUV,gravelSlopes,f.level-0.268).xy-0.5;
        let stone=mix(c*0.86,pebbles,0.24+0.76*stones.a);
        c=mix(c,stone,cover);
        gradient=mix(gradient,vec3f(slopes.x,0.,slopes.y)*2.41+0.23*gradient+vec3f(pitsSlope.x,0.,pitsSlope.y)*0.578,cover);
        ao*=(1.-0.34*cover*(1.-stones.y))*(1.-0.28*cover*(1.-spar.y));
        // Bands of fine, dark detritus follow the high-water marks.
        // Fine grains compact and trap moisture until they have dried.
        let line=waterline+0.011*(sand.z-0.5)+0.029*(micro.r-0.49)+0.046*(weather.g-0.52);
        let salt=exp(-sq((line-0.101)*32.))*ramp(0.21,0.69,flow);
        let film=ramp(0.053,0.008,line)*ramp(-0.257,-0.113,line);
        let mud=ramp(0.36,0.048,line)*ramp(-1.78,-0.57,line);
        c*=mix(vec3f(1.),vec3f(0.881,0.821,0.693),mud)*(1.-0.319*salt);
        // The last bar collects fine ochre silt from the cascade.
        // Fine grains compact and stay damp longer than coarse gravel.
        let silt=ramp(1.69,4.76,p.z)*ramp(8.93,6.61,p.z)*ramp(-0.49,-0.01,line);
        let retained=silt*ramp(0.13,0.61,0.31*micro.g+0.66*weather.r+0.316*mud);
        let fringe=ramp(0.123,0.021,line)*ramp(-0.31,-0.113,line);
        let compact=retained*(0.62+0.38*ramp(0.31,0.053,line));
        c*=mix(vec3f(1.),vec3f(0.857,0.724,0.632),compact);
        c*=mix(vec3f(1.),vec3f(1.264,1.005,0.871),silt*ramp(0.103,0.41,line));
        c*=1.-0.398*fringe*retained;
        let alluvial=ramp(-12.,-9.83,p.z)*ramp(-2.87,-6.34,p.z)*ramp(-0.48,-0.09,line);
        let ochre=alluvial*(0.62+0.38*ramp(0.12,0.78,flow));
        c*=mix(vec3f(1.),vec3f(1.05,0.984,0.943),ochre);
        gradient*=1.-0.32*film-0.476*retained-0.18*ochre;
        rough=0.86;
    }else if(mat>=4. && mat<5.){
        let radial=2.*tint.yz-1.;
        let x=atan2(radial.y,radial.x)*0.15915494;
        let t=tint.x*1.26;
        let key=fract(mat);
        let uv=vec2f(x,t*1.36)+key*5.78;
        let slow=lod(uv,7,f.level+1.01);
        let fibre=lod(uv*vec2f(3.,1.41)+0.014*slow.xy,7,f.level+2.67);
        let cells=lod(uv*vec2f(2.,2.33)+0.021*fibre.y,2,f.level+2.23);
        let peeled=ramp(0.483,0.671,0.49*micro.g+0.376*slow.z+0.229*cells.r);
        let ray=slow.g+0.73*(fibre.r-0.46)+0.176*(cells.r-0.5);
        let timber=mix(vec3f(0.146,0.071,0.024),vec3f(0.337,0.216,0.097),peeled);
        let wood=timber*(0.43+key*1.26)*max(0.044,0.164+1.67*ray);
        let algae=ramp(0.59,0.786,0.36*slow.z+0.39*micro.g+0.383*cells.r+0.14*n0.y);
        let film=vec3f(0.109,0.122,0.032)*(0.126+1.54*cells.b+0.37*grain);
        c=mix(wood,film,algae*0.877);
        ao=0.641+0.51*slow.g+0.213*fibre.z;
        rough=0.62;
        moss=algae*0.317;
        let gradientR=lod(uv,soilSlopes,f.level+1.31).zw-0.5;
        let across=dpdy(p)*dpdx(t)-dpdx(p)*dpdy(t);
        let rib=across*inverseSqrt(max(1.e-24,dot(across,across)));
        let along=cross(n0,rib);
        gradient=(rib*gradientR.x+along*gradientR.y*0.31)*1.61
            +materialSlope(details,f,1.55,rockSlopes,true)*0.37;
    }else if(mat>7.93){
        // Exposed end grain within a wound. The rings follow its
        // irregular perimeter. The centre darkens as the wood decays.
        let width=max(0.006,contact);
        let r=length(tint.xy);
        let axis=atan2(tint.y,tint.x+0.001);
        let rings=(r+0.044*sin(2.94*axis+0.032*r)*r)*(5.2+width*111.);
        let resolve=ramp(0.58,0.12,fwidth(rings));
        let grain=cos(6.283*rings+0.91*micro.b)*resolve;
        let crack=pow(sat(0.5+0.5*sin(7.*axis+micro.r)),38.)*r*resolve;
        let raw=vec3f(1.,0.531,0.218)*tint.z;
        c=raw*(0.39+0.87*micro.g+0.22*grain+0.43*breakup.g)*(1.-0.81*crack);
        ao=(1.-0.51*ramp(0.84,1.,r))*(1.-0.37*crack);
        gradient=materialSlope(rest*13.4,f,13.4,soilSlopes,true)*0.961;
    }else if(mat>=7.){
        // A longitudinal coordinate in metres and the phase of a ring
        // travel with the growing axis. The ring is stored as a unit
        // vector so it interpolates cleanly across the wrap.
        let radius=sq(fract(mat)/0.94);
        let join=1.-ramp(0.226,0.939,length(tint.xy));
        let arc=select(tint.z,tint.z*0.531,g.light.w!=0.);
        let angle=atan2(tint.y,tint.x+0.00001)*0.15915494;
        let thickness=ramp(0.038,0.217,radius);
        let tangential=0.5/max(0.026,radius);
        let level=f.level+log2(0.52*tangential);
        let cambium=vec2f(angle,arc);
        let old=lod(cambium,7,level-1.11);
        let swell=0.031*(old.g-0.5)+0.011*(old.a-0.5);
        let crossgrain=0.019*(weather.r-0.5)+0.011*(micro.b-0.5);
        let st=vec2f(2.*angle+swell+crossgrain,2.*arc+0.017*old.b+0.017*large.g);
        let cork=lod(st,7,level);
        let flakes=lod(st*3.+vec2f(swell,0.371),7,level+1.452);
        let slope=lod(st,soilSlopes,level).zw-0.5;
        let fine=lod(st*3.+vec2f(swell,0.371),soilSlopes,level+1.452).zw-0.5;
        let furrow=ramp(0.347,0.139,cork.g+0.132*(old.g-0.5));
        let plates=ramp(0.37,0.71,0.321*old.r+0.41*cork.a+0.28*flakes.a);
        let scars=0.13+0.63*cork.g+0.43*flakes.g+0.52*old.r;
        let brown=mix(vec3f(0.106,0.067,0.041),vec3f(0.23,0.198,0.145),plates);
        let grey=mix(brown,vec3f(0.144,0.134,0.103),ramp(0.42,0.74,0.58*large.g+0.49*weather.r));
        let age=0.83+0.81*(contact-0.42);
        let lichens=0.613*large.g+0.263*micro.r+0.242*old.b+0.08*grain;
        let lace=ramp(0.648,0.696,lichens);
        let stain=ramp(0.637,0.655,lichens);
        let lichen=vec3f(0.233,0.266,0.193)*(0.31+0.61*lace+1.26*micro.r+0.23*grain);
        let scale=age*scars*(0.62+0.811*micro.r)*(1.-furrow*0.746);
        let base=mix(grey*scale,lichen,stain*0.51);
        let here=patina+0.174*n0.y+0.267*(micro.g-0.52)+0.131*grain+0.052*thickness;
        moss=ramp(0.583,0.739,here);
        let felt=vec3f(0.072,0.127,0.018)*(0.11+1.047*micro.g+0.618*old.g+0.372*grain);
        c=mix(base,felt,moss);
        ao=(1.-0.37*furrow)*(0.71+0.57*cork.g);
        // Reconstruct the local directions on a curved and even inverted
        // bough. At a junction blend back to isotropic lichen relief.
        let dx=dpdx(p);
        let dy=dpdy(p);
        let da=vec2f(dpdx(arc),dpdy(arc));
        let lateral=dx*da.y-dy*da.x;
        let across=lateral*inverseSqrt(max(1.e-23,dot(lateral,lateral)));
        let along=cross(n0,across);
        let orientation=sign(dot(dx,across)*dpdx(angle)+dot(dy,across)*dpdy(angle));
        let guide=sign(dot(dx,along)*da.x+dot(dy,along)*da.y);
        let relief=slope*(1.567+0.562*thickness)+fine*0.898;
        let bark=across*(orientation*relief.x)+along*(guide*relief.y*0.532);
        let detail=materialSlope(rest*4.38,f,4.38,rockSlopes,true);
        let collar=biplanar(rest*1.76,f,1.76,7);
        let collarColor=vec3f(0.132,0.089,0.058)*(0.18+1.19*collar.g+0.48*micro.r)*age;
        let lichenShade=mix(collarColor,lichen,0.31*ramp(0.45,0.69,collar.a));
        let joined=mix(lichenShade,vec3f(0.084,0.137,0.02)*(0.22+1.42*micro.g),moss);
        c=mix(c*(0.832+0.316*collar.g),joined,join);
        ao=mix(ao,0.56+0.617*collar.r,join);
        let flow=ramp(0.127,0.026,max(abs(da.x),abs(da.y)));
        gradient=bark*flow*(1.-join)*(1.-0.84*moss)+detail*(0.643+0.94*moss+0.52*join);
        rough=0.73+0.14*plates;
    }else{
        let uv=rest*vec3f(1.43,0.268,1.43);
        let bark=biplanar(uv,f,1.34,7);
        let stain=ramp(0.34,0.73,bark.b);
        c=tint*(0.097+1.97*bark.g)*(0.61+0.62*micro.g+0.31*grain);
        c=mix(c,vec3f(0.158,0.148,0.107)*bark.r,stain*0.69);
        if(mat==5.){
            // Fine aerial roots have a papery outer layer, with short
            // transverse lenticels breaking up the longitudinal grain.
            let strand=biplanar(rest*vec3f(9.7,1.43,9.7),f,9.7,7);
            let cork=biplanar(rest*vec3f(4.09,13.2,4.09),f,13.2,2);
            let peel=ramp(0.53,0.812,cork.r*0.48+0.46*strand.g+0.23*micro.b);
            let pores=ramp(0.576,0.834,0.67*cork.r+0.53*cork.g);
            let tissue=tint*(0.234+1.69*strand.g+0.436*strand.r);
            c=mix(tissue,vec3f(0.294,0.232,0.149)*(0.461+0.663*cork.b),peel*0.512);
            c=mix(c,vec3f(0.067,0.034,0.014),pores*0.66);
        }
        if(mat==6.){
            let fiber=biplanar(rest*vec3f(6.76,0.253,6.76),f,6.76,7);
            let wax=ramp(0.461,0.857,0.6*micro.r+0.4*fiber.g+0.12*grain);
            let skin=tint*(0.49+1.04*fiber.r+0.46*micro.b+0.27*grain);
            c=mix(skin,vec3f(0.187,0.224,0.147),0.38*wax);
            rough=0.317+0.118*wax;
        }
        let root=mat>2.5;
        let matting=patina+0.24*n0.y+0.27*(micro.g-0.5)+0.079*grain;
        moss=select(ramp(0.51,0.685,matting),ramp(0.74,0.864,matting)*0.43,root);
        if(waterline< -0.056){
            let immersion=ramp(-0.056,-0.17,waterline);
            let scale=vec3f(2.16,4.76,2.38);
            let grain=biplanar(rest*scale,f,3.8,7);
            let wetBark=c*vec3f(1.48,1.21,1.12)*(0.328+1.48*grain.g);
            let pulp=vec3f(0.26,0.213,0.134)*(0.42+1.03*grain.g);
            let tan=ramp(0.23,0.767,0.66*bark.r+0.413*large.g-0.097*n0.y);
            let algae=ramp(0.56,0.79,0.83*micro.g+0.37*grain.b+0.18*n0.y);
            c=mix(c,mix(wetBark,pulp,tan*0.84),immersion);
            moss=mix(moss,algae*0.62,immersion);
        }
        c=mix(c,vec3f(0.062,0.106,0.017)*micro.g*1.87,moss);
        gradient=materialSlope(uv,f,1.34,soilSlopes,true)*vec3f(1.48,0.39,1.48)+0.397*materialSlope(details,f,1.55,rockSlopes,true);
    }
    if(mat<1.5 && waterline<0.){
        // The sediment thins down to bedrock on steep banks. Match the
        // inclination of the limestone seams on either side of the join.
        let loose=n0.y+0.37*(micro.r-0.48)+0.41*(large.g-0.47);
        let hard=select(ramp(0.847,0.534,loose),1.,mat<0.5);
        let drowned=ramp(0.,-0.38,waterline);
        let karst=q*vec3f(0.81,1.34,0.71)+0.031*(large.rgb-0.5);
        let mantle=biplanar(karst,f,1.05,9);
        // Carbonate seams dip across the channel. Dissolution leaves
        // intermittent dark joints where the beds stand exposed.
        let cleft=carbonate(q*0.246,f.level-5.02);
        let warp=carbonate(p*1.21+0.367,f.level-2.724);
        let bedding=p.y+0.061*p.z+0.148*p.x+0.391*(weather.r-0.5)+0.18*(large.r-0.5)
            +0.128*(mantle.r-0.5)+0.269*(cleft.r-0.5)+0.116*(warp.b-0.5);
        let h=fract(1.38*bedding+0.041*grain+0.025*micro.g);
        let fault=ramp(0.051,0.005,min(h,1.-h))*ramp(0.431,0.689,weather.g+0.54*cleft.b-0.269);
        let rust=ramp(0.48,0.72,0.49*weather.g+0.28*large.b+0.39*ridges.g);
        let oxides=mix(vec3f(0.121,0.134,0.123),vec3f(0.331,0.181,0.073),rust);
        let bright=vec3f(0.436,0.393,0.291);
        let stone=mix(oxides,bright,0.11*mantle.z+0.44*mantle.a);
        let pores=clamp(0.094+1.68*mantle.r+0.74*(ridges.b-0.47)+0.31*grain,0.18,1.86);
        let cracks=mix(1.,ridges.a,0.27*ramp(0.32,0.63,weather.b+0.33*grain));
        let mineral=stone*pores*mix(0.432,1.,mantle.g)*cracks*(0.457+2.07*sq(0.77*large.g+0.23*ridges.g));
        // Sunlit ledges grow olive mats, shaded recesses collect dark
        // organic material. The exposed lip stays paler in faster water.
        let nutrient=micro.r*0.35+weather.g*0.31+0.38*large.b+0.14*n0.y;
        let exposed=ramp(0.93,0.12,n0.y)*ramp(0.22,0.68,weather.r);
        let stain=ramp(0.483,0.703,nutrient-0.093*exposed+0.106*grain);
        let algae=mix(vec3f(0.033,0.036,0.009),vec3f(0.157,0.196,0.031),ramp(0.29,0.68,patina));
        let cover=algae*max(0.14,-0.27+1.68*micro.r+0.83*micro.g+0.42*grain)*mantle.g;
        let layer=mix(mineral,cover,0.88*stain)*(1.-0.67*fault);
        let rock=mix(c,layer,select(0.949,0.73,mat<0.5));
        c=mix(c,rock,hard*drowned);
        let etch=materialSlope(karst,f,1.05,gravelSlopes,true);
        let wear=materialSlope(meso,f,1.14,rockSlopes,false);
        gradient=mix(gradient,0.88*etch+0.79*wear+0.47*gradient,0.69*hard*drowned);
        ao*=1.+hard*drowned*(select(0.031,0.191,mat<0.5)-0.25*fault);
    }
    // The eroded face consists of projecting calcite grains, an
    // iron-rich matrix and pockets where runoff has opened a joint.
    if(mat<1.5){
        let rockFace=select(ramp(0.817,0.346,n0.y)*ramp(0.032,-0.241,waterline),1.-moss,mat<0.5);
        let near=ramp(5.83,0.527,distance(g.eye.xyz,p))*rockFace;
        if(near>0.001){
            let matrix=carbonate(p*0.306+0.388,f.level-4.708);
            let wash=ramp(0.27,0.756,0.42*weather.r+0.22*weather.g+0.439*matrix.b);
            let h=(0.021+0.034*wash)*near;
            let surface=etchedPoint(p,n0,v,h,f.level);
            let block=surface*1.743;
            let l=f.level-2.198;
            let chalk=carbonate(block,l);
            let erosion=crystalSlope(block,l);
            let q1=surface*5.953+0.726;
            let q2=surface*21.431+0.183;
            let pores=carbonate(q1,f.level-0.427);
            let grit=carbonate(q2,f.level+1.421);
            let grainSize=0.218+0.396*ramp(0.291,0.61,weather.r);
            let detail=crystalSlope(q1,f.level-0.427);
            let small=crystalSlope(q2,f.level+1.421);
            let crystal=sat(chalk.w*0.52+pores.w*0.482+grit.w*0.34);
            let grain=(chalk.b-0.51)+0.76*(pores.b-0.494)+0.89*(grit.b-0.46);
            let lightCalcite=vec3f(0.326,0.306,0.267)*(0.626+0.71*grit.b);
            let coating=mix(0.034,0.64,ramp(0.34,0.091,c.g))*ramp(0.286,0.59,weather.b);
            let brown=vec3f(0.241,0.089,0.036)*chalk.b;
            let stone=mix(c,brown,coating*(1.-pores.g)*0.41);
            let iron=0.152*wash*ramp(0.44,0.723,0.39*matrix.g+0.44*pores.r+0.19*chalk.b);
            let rust=mix(stone,vec3f(0.226,0.087,0.023)*max(0.11,pores.b),iron);
            let seam=lod(vec2f(0.436*surface.z+0.623*surface.x,0.89*surface.y)+0.029*matrix.rb+0.009*pores.rb,14,f.level-0.412);
            let crack=1.-ramp(0.39,0.971,seam.g);
            let filled=sat(0.193*crystal+0.39*seam.w);
            let combined=mix(rust,lightCalcite,filled)*max(0.122,1.17+grain*grainSize)*(1.-0.42*crack);
            let protection=clamp(0.59*chalk.g+0.42*pores.g+0.129*grit.g-0.042,0.143,1.);
            c=mix(c,combined,near);
            let horizon=rockHorizon(block,l,n0,chalk.r,h*1.743,-waterline);
            visibleSun*=mix(1.,horizon.y,near);
            ao*=mix(1.,protection*horizon.x,near);
            gradient=mix(gradient,0.619*gradient+(0.26+0.34*wash)*erosion+0.214*detail+0.182*small,near);
            rough=mix(rough,0.53+0.27*pores.r,near);
        }
    }
    let submerged=ramp(0.01,-0.14,waterline);
    // The mat and its individual shoots share the same conditions on
    // the displaced wall. Mineral deposits interrupt the thinner margin.
    if(mat<0.5 && p.y< -0.046){
        let bedFilm=ramp(-0.046,-0.185,p.y);
        let habitat=tint.g+0.27*(micro.g-0.5)+0.24*(micro.r-0.52)+0.191*grain;
        let skin=biplanar(p*7.31,f,7.31,2);
        let shade=0.62*skin.g+0.38*skin.a;
        let carpet=ramp(0.221,0.816,habitat+0.39*(shade-0.51))*bedFilm;
        let filaments=vec3f(0.098,0.142,0.022)*max(0.03,0.079+0.46*large.r+1.33*shade+0.63*grain);
        let ochre=vec3f(0.198,0.121,0.054)*(0.241+1.77*shade);
        let biofilm=mix(filaments,ochre,ramp(0.308,0.747,weather.g));
        c=mix(c,biofilm,carpet*(0.46+0.39*skin.g));
        ao*=1.-0.49*carpet;
        rough=mix(rough,0.83,carpet);
    }
    let dampFace=boulder*ramp(1.13,0.254,waterline+0.153*(weather.g-0.438));
    c*=(1.-wet*(0.41-0.156*submerged))*mix(vec3f(1.),vec3f(0.237,0.263,0.309),dampFace);
    let sediment=mat>0.5 && mat<1.5;
    let dampRough=select(0.28,0.53-0.247*ramp(0.049,0.004,waterline),sediment);
    rough=mix(rough,dampRough+0.067*weather.r+0.069*moss,wet);
    let n=normalize(n0-(gradient-n0*dot(n0,gradient)));
    let skylight=skyLight(p);
    let l=g.light.xyz;
    var nl=sat(dot(n,l));
    let lobe=angular(p+n0*0.22);
    var light=ambient(p,n,skylight,lobe);
    var power:vec3f;
    if(waterline<0.){
        let flux=waveBundle(p);
        let hit=vec3f(flux.x,0.019,flux.y);
        let sunPath=exp(waterline*vec3f(0.46,0.193,0.253));
        let focusedLight=0.06+flux.z*0.97;
        let incoming=normalize(hit-p);
        let illum=sunDisk(p,n0,hit,-waterline);
        nl=sat(dot(n,incoming));
        power=beam*sunPath*illum*focusedLight;
        let scattered=vec3f(0.34,0.48,0.43)*sunPath*skylight*(0.19+0.74*flux.z);
        light=light*(0.41+0.49*sunPath)+scattered;
    }else{
        power=beam*sunLight(p,n0);
    }
    let sheenDir=reflect(-v,n);
    let portal=normalize(vec3f(-p.x*0.42,1.52,-0.63+creek*1.93)+lobe.xyz*6.8);
    let gleam=pow(sat(dot(portal,sheenDir)),5.);
    let fresnel=0.032+0.46*pow(1.-sat(dot(v,n)),4.);
    let capillary=select(1.,0.769+0.93*ramp(0.081,0.016,waterline),sediment);
    let damp=max(0.082,wet)*(1.-submerged)*(1.-moss*0.81)*capillary;
    let waterSky=pow(sat(dot(normalize(vec3f(-0.22,0.69,0.77)),sheenDir)),17.);
    let window=pow(sat(dot(portal,sheenDir)),23.)*(0.43+7.61*lobe.w);
    let sheen=fresnel*(vec3f(0.61,0.73,0.83)*(gleam*(0.48+skylight)+window+4.71*waterSky*outwash)+vec3f(0.04,0.073,0.043));
    let spec=specular(n,l,v,rough)*(1.-0.89*moss)*(1.-0.87*submerged)*(1.-0.648*dampFace);
    let opening=windowLight(p,n0);
    // Diffuse sky colours the exposed rock above each step.
    let aperture=ramp(11.714,14.63,p.z)*ramp(19.73,17.92,p.z)*ramp(2.03,0.774,abs(p.x));
    light+=vec3f(0.63,0.716,0.781)*aperture*ramp(-0.15,0.37,waterline)*sat(0.27+0.73*n.y);
    let fiber=pow(1.-sat(dot(v,n0)),3.)*moss;
    let backscatter=fiber*(vec3f(0.029,0.039,0.012)+vec3f(0.154,0.169,0.071)*opening.w);
    // The local horizon attenuates diffuse sky. A visible solar ray
    // already accounts for the direction of occlusion.
    let mossFace=select(0.,moss,mat<0.5);
    let occlusion=mix(ao*ao,ao,0.19+0.524*mossFace)*(1.-moss*0.021);
    let incidence=sat(dot(n,opening.xyz));
    let flux=mix(vec3f(1.0,0.884,0.523),vec3f(1.29,1.24,1.13),ramp(5.78,3.68,abs(p.z)))*opening.w;
    let gloss=specular(n,opening.xyz,v,max(0.41,rough))*(1.-moss*0.89)*(1.-0.421*dampFace);
    let skyTint=ramp(-10.61,-7.296,p.z)*ramp(-3.03,-4.51,p.z)*ramp(-1.39,0.,p.x);
    let returns=flux*vec3f(1.,1.-0.043*skyTint,1.+0.467*skyTint)*incidence*(c+gloss);
    let sunlight=(power*nl*(c+spec)*1.13*visibleSun+returns)*mix(ao,1.,0.36);
    let scattering=mix(vec3f(1.),vec3f(2.73,1.793,1.76),mossFace);
    var radiance=light*c*occlusion*scattering+sunlight+(sheen*damp+backscatter)*0.943*ao;
    if(max(mist,seep)>0.005 && waterline>0. && mat<0.5){
        // Flow follows the drainage field on the actual cliff. The
        // detached spray also wets small ledges that face the stream.
        let supply=tint.b;
        let drain=contact;
        let porous=0.51*drips.r+0.57*drips.g+0.32*(micro.r-0.5)+0.26*grain;
        let clinging=sat(0.42*mist+0.89*supply)*(1.-0.81*moss)*ramp(0.,0.07,waterline);
        let stream=ramp(0.44,0.835,drain+0.29*(porous-0.498));
        let flow=sat(clinging*(0.31+0.73*stream+0.38*ramp(0.39,0.661,porous)));
        let along=normalize(vec3f(-n0.z,0.,n0.x)+vec3f(0.001,0.,0.));
        let gravity=cross(n0,along);
        let u=dot(p,vec3f(0.631,0.,0.738));
        let st=vec2f(2.46*u+0.087*drips.g,p.y*0.52+g.eye.w*0.178);
        let ripple=lod(st,4,f.level+0.28).xy-0.5;
        let wash=lod(2.53*st+vec2f(0.,g.eye.w*0.083),4,f.level+1.079).rg-0.5;
        let across=along*(0.529*ripple.x+0.281*wash.x);
        let down=gravity*(0.219*ripple.y+0.246*wash.y);
        let film=normalize(mix(n,n0,0.32+0.371*stream)+(across+down)*(0.43+0.79*stream));
        let reflected=wetWall(p,v,film,0.218-0.151*flow,lobe.w);
        let specularFilm=specular(film,l,v,0.224-0.113*stream)*sat(dot(film,l));
        radiance=radiance*(1.-0.446*flow)+flow*(reflected*ao*2.81+power*specularFilm*visibleSun);
    }
    return radiance;
}
@fragment fn mirroredTerrain(a:Varying)->@location(0) vec4f{
    let dual=abs(g.eye.y)<=0.087 && g.light.w==1.;
    let underwater=select(g.eye.y>=0.,a.p.y<0.,dual) && g.light.w==1.;
    let low=select(-0.019,-0.23,g.light.w==4.);
    if(select((a.p.y<low),a.p.y>0.019,underwater)){discard;}
    let n=normalize(a.n);
    let distanceToEye=distance(a.p,g.eye.xyz);
    if(underwater || g.light.w==4. || g.light.w==1.){
        let lit=shadeRock(a.p,n,a.tint.rgb,a.tint.a,a.uv.y,a.p-a.shift);
        return vec4f(select(haze(lit,a.p),lit,underwater),distanceToEye);
    }
    let moss=tex(a.p.xz*0.78+a.p.y*0.14,2);
    var base=mix(vec3f(0.128,0.107,0.081),vec3f(0.051,0.097,0.018),sat(1.47*a.tint.g+moss.x-0.49))*sq(a.tint.r);
    if(a.tint.a>0.5){base=select(a.tint.rgb,vec3f(0.358,0.213,0.106),a.tint.a<1.5);}
    if(a.tint.a>=7. && a.tint.a<8.5){
        base=vec3f(0.129,0.089,0.052)*(0.59+0.79*a.uv.y);
    }
    let probe=exposure(a.p+n*0.21);
    let light=vec3f(0.076,0.081,0.057)+probe.rgb+probe.a*(0.39+0.35*n.y)
        +sunVisibility(a.p+n*0.018)*sat(dot(n,g.light.xyz))*beam;
    return vec4f(haze(base*light*(moss.x+0.51),a.p),distanceToEye);
}
// Shade the visible surface once even when many subpixel pebbles or
// branches overlap a pixel. Leaves and sky keep their forward colour,
// signalled by a zero material code.
struct Opaque{
    @location(0) data:vec4f,
    @location(1) pigment:vec4f,
    @location(2) displacement:vec4f,
    @location(3) shift:vec4f,
}
@fragment fn terrain(a:Varying)->Opaque{
    // Normal length stores the additional scalar after interpolation.
    // On cobbles it is sky loss, on the cliff it is accumulated runoff.
    let n=select(a.n,normalize(a.n)*(1.+a.uv.y),a.tint.a>=7. || a.tint.a<0.5);
    var rgb=a.tint.rgb;
    // Wrap after interpolation, before the half-float colour target
    // discards precision on long limbs high in the crown.
    if(a.tint.a>=7. && a.tint.a<8.){rgb.z=fract(rgb.z*0.531+0.5)-0.5;}
    return Opaque(vec4f(n,a.p.y),vec4f(rgb,a.tint.a+1.),vec4f(a.previous,0.),vec4f(a.shift,0.));
}
@fragment fn opening(a:Quad)->Opaque{
    let skyRgb=select(vec3f(0.),daylight(ray(a.uv)),g.skyMode.x>0.5);
    return Opaque(vec4f(skyRgb,1.),vec4f(0.),vec4f(0.),vec4f(0.));
}
@group(2) @binding(0) var visibleSurface:texture_2d<f32>;
@group(2) @binding(1) var visibleDepth:texture_depth_2d;
@group(2) @binding(2) var visibleTint:texture_2d<f32>;
@fragment fn geology(a:Quad)->@location(0) vec4f{
    let pixel=vec2i(a.pos.xy);
    let surface=textureLoad(visibleSurface,pixel,0);
    let material=textureLoad(visibleTint,pixel,0);
    let xyz=unproject(a.uv,textureLoad(visibleDepth,pixel,0));
    if(material.a<0.5){return surface;}
    // Only refracted vertices need to recover the true bed height.
    let refracted=g.eye.y>0.041 && surface.a<0. && xyz.z<10.;
    let p=vec3f(xyz.x,select(xyz.y,surface.a,refracted),xyz.z);
    let rest=p-textureLoad(rays,pixel,0).xyz;
    let c=shadeRock(p,normalize(surface.xyz),material.rgb,material.a-1.,sat(length(surface.xyz)-1.),rest);
    return vec4f(haze(c,p),p.y);
}

@fragment fn mirroredBotany(a:Varying)->@location(0) vec4f{
    let p=a.p;
    let dual=abs(g.eye.y)<=0.087 && g.light.w==1.;
    if(!dual && select((p.y< -0.02),p.y>0.02,g.eye.y>=0. && g.light.w==1.)){discard;}
    let n=normalize(a.n);
    if(g.light.w==4. || g.light.w==1.){
        return vec4f(leafColor(a).rgb,distance(p,g.eye.xyz));
    }
    let probe=exposure(p+0.15*n);
    let power=0.097+0.58*probe.a+3.24*abs(dot(n,g.light.xyz))*sunVisibility(p+0.013*n);
    return vec4f(haze(a.tint.rgb*(power+probe.rgb),p),distance(p,g.eye.xyz));
}
// The pinnae of a palm have a smooth longitudinal grain and a much
// broader distribution of normals across their folded width. Integrate
// that distribution under the elongated opening above the channel.
fn cuticle(p:vec3f,n:vec3f,v:vec3f,fiber:vec3f)->f32{
    let tangent=fiber-n*dot(n,fiber);
    let t=tangent*inverseSqrt(max(1.e-15,dot(tangent,tangent)));
    let b=cross(n,t);
    let sky=vec3f(-p.x*0.91,max(3.44,7.88-p.y),-0.64);
    var radiance=0.;
    for(var i=0;i<3;i++){
        let l=normalize(sky+vec3f(0.,0.,(f32(i)-1.)*4.68));
        let h=normalize(l+v);
        let nh=sat(dot(n,h));
        let a=vec2f(dot(h,t)*4.46,dot(h,b)*1.734);
        let power=exp(-dot(a,a)/max(0.002,nh*nh));
        let fresnel=0.052+0.76*pow(1.-sat(dot(v,h)),5.);
        radiance+=power*fresnel*ramp(-0.15,0.43,dot(n,l));
    }
    return radiance;
}

// Curved opaque leaves let the GPU cull hidden layers of dense foliage
// before evaluating veins and transmission.
// A spiral of lanceolate leaves emerges from a common stem. Older
// leaves form a spreading skirt, the new ones curl over the growing tip.
@fragment fn botany(a:Varying)->Opaque{
    return Opaque(leafColor(a),vec4f(0.),vec4f(a.previous,1.),vec4f(0.));
}
fn leafColor(a:Varying)->vec4f{
    let p=a.p;
    let code=u32(round(a.tint.a))&255u;
    let bamboo=(code&135u)==129u;
    let mat=select(code&7u,4u,bamboo);
    let seed=select(f32(code>>3u)/31.,f32((code>>3u)&15u)/15.,(code&7u)==1u || mat==2u);
    let v=surfaceObserver(p);
    var n=normalize(a.n);
    if(mat==2u){
        let u=a.uv.x*2.-1.;
        let t=a.uv.y;
        let veins=tex(a.uv*vec2f(0.08,0.59)+seed,0);
        // The narrow blades have parallel fibres. The broader epiphytes
        // have a puckered lamina, with secondary veins curved towards the tip.
        let oval=(code&128u)!=0u;
        let central=ramp(0.123,0.014,abs(u));
        let phase=(8.6+seed*3.79)*(t-abs(u)*(0.174-0.113*t))+0.23*u+0.16*veins.r+0.19*sin(t*9.1+seed*3.);
        let ridge=select(sin(25.*u+t*2.7+0.62*veins.g),cos(6.283*phase),oval);
        let rim=ramp(0.69,1.,abs(u));
        let cells=tex(vec2f(u*0.08,t)*vec2f(0.93,0.82)+seed,3);
        let glaucous=vec3f(0.016,0.038,0.021)*cells.b;
        let stress=ramp(0.61,0.81,cells.g+0.036*ridge+0.079*rim);
        let albedo=(a.tint.rgb+glaucous)*(0.28+0.55*veins.g+0.47*veins.r+0.074*ridge+0.169*central+0.24*cells.r);
        let leaf=mix(albedo,albedo*vec3f(1.37,0.57,0.32),stress);
        // Tiny irregular cross veins follow the long fibres in the blade.
        // Sample their height derivatives in the actual tangent frame.
        let edge=vec3f(1.34,1.,0.8);
        let fiber=vec2f(u*(select(0.059,0.239,oval)+0.011*sin(9.*t)),0.512*t-abs(u)*0.041)
            +vec2f(seed,fract(seed*7.61));
        let tissue=tex(fiber,11);
        let relief=tex(fiber,leafSlopes).xy-0.5;
        let footprint=fwidth(a.uv);
        let nearBlade=ramp(0.237,0.038,max(footprint.x,footprint.y*4.9));
        let speck=tex(fiber*1.63+vec2f(0.18,0.53),12);
        let veinsLight=(tissue.g-0.16)*0.58+(tissue.b-0.51)*0.91;
        let fines=tex(fiber*2.347+vec2f(0.273,0.134)*seed,3);
        let dust=ramp(0.559,0.861,speck.b+0.17*rim+0.11*stress+0.15*(fines.b-0.5));
        let flecks=0.76+0.53*speck.a+0.14*veinsLight;
        let yellow=vec3f(0.179,0.086,0.014)*flecks;
        let color=mix(leaf,leaf*edge,rim);
        let mottled=mix(color*(0.74+veinsLight+0.419*tissue.a),yellow,dust*0.682);
        var pigment=mix(color,mottled,nearBlade);
        if(oval){
            let rib=ramp(0.077,0.006,abs(fract(phase+0.5)-0.5))*(1.-0.58*abs(u));
            let pulse=sin(phase*6.283)*rib;
            let turn=phase*3.79+1.251*abs(u)+0.73*fines.g;
            let forks=ramp(0.079,0.012,abs(fract(turn)-0.5));
            let dry=ramp(0.58,0.842,0.67*veins.x+0.27*seed+0.17*fines.b+0.17*rim+0.076*t);
            pigment=mix(pigment,pigment*vec3f(1.36,0.58,0.34),dry*0.51);
            pigment+=vec3f(0.051,0.049,0.009)*(0.81*central+0.569*rib+0.53*pulse+0.231*forks)*(1.-0.639*t)*nearBlade;
        }
        let dx=dpdx(p);
        let dy=dpdy(p);
        let across=dx*dpdy(t)-dy*dpdx(t);
        let along=dy*dpdx(u)-dx*dpdy(u);
        let gradient=across*inverseSqrt(max(1.e-23,dot(across,across)))*
            (0.67*relief.x+0.133*ridge+0.223*central*sign(u))
            +along*inverseSqrt(max(1.e-23,dot(along,along)))*(relief.y*0.416+select(0.,0.149*sin(6.283*phase),oval));
        n=normalize(n+nearBlade*gradient*sign(dpdx(u)*dpdy(t)-dpdx(t)*dpdy(u)));
        // Underwater the side facing the viewer sees light reflected
        // by the bed. The opposite side still transmits the focused
        // solar beam. Both pass through the vascular bundles.
        let bundle=waveBundle(p);
        let hit=vec3f(bundle.x,0.019,bundle.y);
        let toward=normalize(hit-p);
        let sky=skyLight(p);
        let light=exp(min(0.,p.y)*vec3f(0.46,0.193,0.253));
        let facing=select(-n,n,dot(n,v)>0.);
        let towardSun=select(-n,n,dot(n,toward)>0.);
        let sun=sunDisk(p,towardSun,hit,-p.y);
        let nl=dot(toward,facing);
        let forward=pow(sat(dot(-v,toward)),5.);
        let back=vec3f(0.82,0.74,0.481)*(1.-central*0.461-0.18*stress);
        let through=back*(max(0.,-nl)+0.31*forward);
        let rho=mix(0.413,0.253,sat(0.7*veins.b+0.473*fines.y));
        let spec=0.399*specular(facing,toward,v,rho)*sat(nl);
        let scatter=pigment*(max(0.,nl)+through+0.074)+spec;
        let direct=beam*sun*(0.06+bundle.z*0.97);
        let near=ambient(p,facing,sky,angular(p+0.17*facing));
        let far=ambient(p,-facing,sky,angular(p-0.17*facing));
        let opening=windowLight(p,n);
        let mu=dot(facing,opening.xyz);
        let fill=vec3f(1.,0.915,0.634)*opening.w*(sat(mu)+sat(-mu)*back);
        let broad=vec3f(0.34,0.48,0.43)*sky*(0.19+0.74*bundle.z);
        let diffuse=0.749*(near+back*far)+broad+fill;
        let canopy=0.46+0.54*sky;
        let tissueLight=mix(vec3f(0.731,0.671,0.692),vec3f(0.968,0.94,1.),t);
        // Soft reflections of the bright cone above the pool, strongest
        // on foreshortened leaves. Self-shadowing still colours the underside.
        let glint=reflect(-v,facing);
        let grazing=0.24+0.76*pow(1.-sat(dot(v,facing)),4.);
        let gloss=ramp(0.61,0.935,glint.y+0.11*(fines.r-0.5))*grazing;
        let indirect=sky*vec3f(0.049,0.072,0.077)*gloss*(0.34+0.71*t);
        let c=light*(pigment*diffuse+direct*scatter*(0.62+0.38*canopy)+indirect)*tissueLight;
        return vec4f(c,p.y);
    }
    let l=g.light.xyz;
    let u=2.*a.uv.x-1.;
    let t=a.uv.y;
    let line=abs(u);
    let uv=a.uv*vec2f(0.28,0.6)+vec2f(seed,fract(6.72*seed));
    let fern=mat==5u;
    let leaf=mat<=5u;
    let palm=mat==0u;
    let parallelVeins=palm || mat==4u;
    let wax=leaf || mat==6u;
    var base=a.tint.rgb;
    var thickness=0.51;
    var rough=0.394;
    var moisture=0.;
    var drops=0.;
    var absorbed=vec3f(1.);
    let footprint=fwidth(a.uv);
    let near=ramp(0.126,0.01,max(footprint.y,0.28*footprint.x));
    if(mat==6u){
        let tissue=tex(uv,2);
        let radial=0.5+0.5*sin(33.*u+4.*t+7.*tissue.r+2.6*tissue.b);
        let folds=sq(sq(radial))*(1.-ramp(0.31,0.84,t));
        let spot=ramp(0.72,0.81,tissue.g+0.27*(tissue.r-0.5));
        let wine=vec3f(0.45,0.043,0.17);
        let light=vec3f(0.93,0.73,0.81);
        base=mix(base,wine,(0.32*folds+0.96*spot)*(1.-t));
        base=mix(base,light,0.48*ramp(0.72,0.98,t)*tissue.b);
        base*=0.81+0.32*tissue.r;
        rough=0.48;
        thickness=0.34;
    }else if(near>0.0){
        let veins=tex(uv,0);
        let edge=tex(uv*1.41,3);
        // Secondary veins grow in alternating pairs. Unequal spacing and
        // small anastomoses between pairs break up the ribbed surface.
        let rib=1.-ramp(0.006,0.045-0.017*t,line);
        let age=fract(seed*7.07);
        let count=select(7.5+seed*4.3,17.1+3.1*age,parallelVeins);
        let stage=t-line*(0.113+age*0.082)*(1.-0.54*t)+0.018*line*line;
        let tropical=8.5*(t-line*0.25*(1.-0.65*t))+0.11*u+0.5;
        let standard=select(stage*count+0.19*u+0.16*veins.x+0.27*sin(t*8.+seed*6.),tropical,mat==1u);
        // Asplenium has a leathery blade and slender forked veins
        // running obliquely from the stout midrib towards the edge.
        let fan=t-(0.076+0.033*age)*(line-0.18*line*line)*(1.07-0.341*t);
        let branches=(41.4+19.2*seed)*fan+0.346*veins.x+0.23*u+0.23*sin(t*21.+seed*5.);
        let phase=select(standard,branches,fern);
        let parallel=line*6.8+0.18*veins.x+0.23*sin(7.*t+seed*3.1);
        let x=fract(select(phase,parallel,parallelVeins))-0.5;
        let branch=1.-ramp(0.006,0.061,abs(x));
        let veins2=1.-ramp(0.02,0.091,abs(fract(phase*3.+line*2.7+veins.g*0.53)-0.5));
        let capillary=0.27*veins2+0.36*edge.a+0.37*edge.b;
        let vein=(0.89*rib+0.57*branch+0.32*capillary)*(1.-0.56*line)*(1.-0.47*t);
        let serrate=0.017*sin(t*132.+veins.r*3.)+0.12*ramp(0.59,0.93,veins.y);
        let rim=ramp(0.91,1.023,line+serrate);
        let dry=ramp(0.39,0.76,veins.r+0.29*age)*rim;
        let spots=ramp(0.742,0.86,0.87*veins.g+0.21*veins.z+0.2*age-0.075);
        let pigment=0.048+veins.r*0.84+veins.g*0.56+veins.b*0.218+0.24*vein+capillary*0.146;
        let edges=vec3f(0.22,0.137,0.027)*(0.55+0.44*edge.r);
        let blemish=mix(edges,vec3f(0.054,0.021,0.007),ramp(0.46,0.83,spots));
        let pattern=mix(base*pigment,blemish,sat(spots*0.86+dry*0.62+0.08*rim));
        let veinColor=vein*vec3f(0.069,0.066,0.013);
        base=mix(base,pattern+veinColor,near);
        if(palm){
            // Chlorophyll loss follows the parallel veins. The thinner
            // leaf tips dry out before the midrib.
            let wilt=ramp(0.88,1.31,a.tint.r/max(0.01,a.tint.g));
            let stripes=tex(vec2f(0.48*u+seed,0.139*t+0.714*seed),3);
            let dryTip=ramp(0.83,1.275,t+0.286*stripes.r+0.17*age);
            let stain=ramp(0.34,0.932,0.591*stripes.r+0.407*stripes.b+0.14*dryTip);
            let ochre=vec3f(0.313,0.167,0.052)*(0.27+0.821*stain);
            base=mix(base,ochre,0.564*dryTip*near)*(1.+near*wilt*(stain-0.42)*1.038);
        }
        thickness=mix(thickness,0.29+0.47*veins.r+0.39*vein,near);
        rough+=near*(0.18*(veins.g-0.5)+0.3*spots+0.12*dry-0.064);
        // Map the corrugation of each side of the leaf onto its own
        // transported frame. The determinant also handles the underside.
        let dx=dpdx(a.uv);
        let dy=dpdy(a.uv);
        let tx=dpdx(p)*dy.y-dpdy(p)*dx.y;
        let ty=dpdy(p)*dx.x-dpdx(p)*dy.x;
        let hand=sign(dx.x*dy.y-dx.y*dy.x);
        let across=tx*inverseSqrt(max(1.e-19,dot(tx,tx)));
        let along=ty*inverseSqrt(max(1.e-19,dot(ty,ty)));
        let fold=cos(x*6.28+1.57);
        let ripple=select(0.154,0.048,parallelVeins)*fold+0.31*branch*x*19.+0.34*(veins.g-0.5);
        let wave=select(ripple,0.,fern);
        let grain=0.163*(edge.x+veins.z-1.);
        var slope=across*(0.316*rib*sign(u)+grain-0.48*wave*sign(u))+along*(wave+grain);
        if(palm){
            // A folded blade drains lengthwise. Moisture lingers on
            // either side of the ridge until the margins turn brittle.
            let brittle=ramp(0.73,1.28,a.tint.r/max(0.016,a.tint.g));
            let rolled=vec2f(0.073*u,t*1.169)+vec2f(fract(7.79*seed),seed);
            let mottling=tex(rolled,11);
            let dew=tex(rolled,12);
            let relief=tex(rolled,leafSlopes)-0.5;
            let resolved=ramp(0.027,0.008,footprint.y+0.062*footprint.x);
            let flank=ramp(0.36,0.074,line)*ramp(0.012,0.063,line);
            let mid=ramp(0.056,0.019,line+0.023*t);
            let stripe=tex(vec2f(0.417*u,0.496*t)+seed,3);
            let drying=ramp(0.54,0.857,0.691*stripe.b+0.321*mottling.b+0.179*line+0.077*t);
            let keel=vec3f(0.221,0.272,0.077)*(0.86+0.37*stripe.r-0.311*t);
            let hard=vec3f(0.168,0.113,0.041)*(0.84+0.81*stripe.r);
            base=mix(base,mix(keel,hard,brittle),mid*resolved);
            base=mix(base,hard,drying*(0.41+0.424*brittle)*resolved);
            let channels=(mottling.g-0.18)*0.41+0.613*(mottling.b-0.5);
            base*=1.+resolved*(channels-0.185*flank-0.316*dew.b);
            moisture=dew.g*resolved*(1.-brittle)*(1.-drying)*ramp(1.043,0.73,t)*(0.15+0.49*sat(n.y)+0.318*flank);
            drops=moisture*ramp(0.071,0.49,dew.r);
            rough+=0.127*brittle+0.053*drying-0.093*moisture;
            thickness+=0.223*mid+0.115*brittle;
            let field=0.36*relief.xy+1.42*drops*relief.zw;
            slope+=across*((0.149*flank-0.113*mid)*sign(u)-resolved*field.x)
                  -along*resolved*field.y;
        }
        if(mat==1u || mat==3u || fern){
            // Bend the vascular network into the secondary veins. The
            // central rib and each thinner branch cast a slight shadow
            // through the tissue when viewed from the underside.
            let contour=1.-0.51*sq(2.*t-1.);
            let pos=vec2f(0.191*u*contour,0.863*t-0.073*line+0.026*line*t)
                    +vec2f(seed,fract(3.71*seed));
            let detail=tex(pos,11);
            let coat=tex(pos,12);
            let relief=tex(pos,leafSlopes)-0.5;
            let fade=near*ramp(0.081,0.008,max(footprint.y,0.38*footprint.x));
            let ribs=(0.57*rib+0.35*branch*(1.-line*0.52)*(1.-t*0.54))*select(1.,1.36,mat==1u);
            let drySpot=ramp(0.12,0.75,coat.z+0.21*(age-0.5));
            let necrosis=drySpot+0.39*spots;
            let depth=1.27*(detail.b-0.5);
            let network=detail.g-0.16;
            moisture=fade*coat.g*sat(0.21+n.y*0.74+0.68*age-1.42*necrosis);
            drops=moisture*ramp(0.043,0.47,coat.r);
            let wall=0.187*network+0.72*ribs+0.34*depth-0.094*drySpot;
            thickness+=fade*wall;
            rough+=fade*0.136*(coat.a-0.45)-0.091*moisture-0.123*drops;
            let hue=vec3f(1.+0.41*depth,1.+0.27*depth,1.12-0.31*depth);
            let pin=vec3f(0.057,0.046,0.013)*sat(0.39*network+0.57*ribs);
            let pigment=base*hue*(1.+0.54*depth+0.283*network+0.091*(detail.a-0.32))
                        +pin;
            let edgeColor=mix(vec3f(0.294,0.166,0.043),vec3f(0.041,0.016,0.009),drySpot);
            base=mix(base,mix(pigment,edgeColor,sat(1.43*drySpot)),fade);
            base*=1.-0.117*moisture-0.183*drops;
            absorbed=exp2(-vec3f(1.43,0.787,1.52)*(wall+0.32*necrosis)*fade);
            let tissue=0.43*relief.xy+1.61*drops*relief.zw;
            slope-=across*tissue.x+along*tissue.y;
            if(fern){
                let resolved=ramp(0.024,0.006,footprint.y+0.052*footprint.x);
                let fork=fract(phase*2.+0.204*line+0.281*detail.r)-0.5;
                let ramus=ramp(0.131,0.039,abs(fork))*ramp(0.27,0.54,line);
                let reliefScale=resolved*(0.133+0.389*detail.b+0.081*edge.r);
                let crossVein=(branch*0.91+0.67*ramus)*reliefScale;
                let ridge=ramp(0.063,0.014,line+0.034*t);
                let back=ramp(0.,-0.168,dot(n,v));
                let heart=mix(vec3f(0.042,0.027,0.008),vec3f(0.149,0.187,0.043),back);
                // Mature fronds bear elongated rows of spore cases on
                // their lower face. They follow the secondary veins.
                let fertile=back*ramp(0.44,0.671,age)*ramp(0.22,0.42,t)*ramp(0.96,0.83,t);
                let sori=ramp(0.069,0.173,line)*ramp(0.731,0.476,line+0.17*detail.b);
                let spores=resolved*fertile*sori*ramp(0.219,0.087,abs(x))*ramp(0.19,0.61,coat.a);
                let tissue=mix(base,a.tint.rgb,0.371)*(0.829+0.261*veins.g+0.19*crossVein);
                base=mix(tissue,heart*(0.39+0.67*veins.r),ridge*0.919);
                base=mix(base,vec3f(0.231,0.106,0.022)*(0.38+0.948*edge.r),spores);
                base+=vec3f(0.052,0.084,0.016)*crossVein*(1.-spores);
                rough+=0.19*spores-0.083+0.093*back;
                thickness+=0.357*ridge+0.29*spores;
                let flute=fold*reliefScale;
                slope+=across*(0.26*ridge*sign(u)-0.072*flute)+along*0.217*flute;
                slope+=0.258*reliefScale*ripple*(along-across*sign(u));
            }
            // Tilt the normal as the tip sweeps past the lens. Project
            // the blade axis into the tangent plane first, to retain a
            // smooth specular lobe across neighbouring mesh triangles.
            let axis=cross(n,across);
            let dir=axis*sign(dot(axis,along))*hand;
            let away=p-observer();
            let contact=ramp(0.691,0.07,length(away));
            let push=contact*vec3f(1.58*away.x,away.y-0.569,1.58*away.z);
            n=normalize(n-dir*clamp(0.832*dot(n,push),-0.59,0.59));
        }
        n=normalize(n+hand*near*slope);
    }
    if(a.tint.a>255.){
        // Tannins darken the soaked tissue first at the cut edge and
        // down the soft tissue between veins. A narrow central rib and
        // branching capillaries hold the last pale pigment.
        let stem=a.tint.a>511.;
        let tissue=tex(a.uv*vec2f(0.255,0.489)+seed,11);
        let spot=tex(a.uv*vec2f(0.314,0.547)+vec2f(seed,0.139),12);
        let mottled=tex(a.uv*vec2f(0.431,0.836)+seed,0);
        let old=ramp(0.579,0.723,0.481*spot.r+0.425*spot.a+0.27*mottled.g);
        let brown=ramp(0.397,0.748,0.56*mottled.r+0.293*tissue.a+0.184*line);
        let edge=ramp(0.79,1.04,line+0.21*(0.5-spot.g));
        let waterlogged=sat(0.151+0.38*edge+0.41*old+0.539*brown);
        let stain=mix(vec3f(0.213,0.069,0.019),vec3f(0.026,0.009,0.0024),waterlogged);
        let pale=(1.-ramp(0.014,0.061,line))*(1.-t*0.68)+0.459*tissue.b;
        let tissueColor=mix(base,stain,waterlogged*0.73);
        let rot=mix(vec3f(1.),vec3f(0.46,0.264,0.141),old*near);
        let abrasion=0.731+0.389*tissue.g+0.46*(mottled.g-0.44);
        let tint=mix(vec3f(1.11,0.831,0.621),vec3f(1.24,0.921,0.61),seed);
        let leaf=(tissueColor*tint*abrasion+vec3f(0.041,0.023,0.004)*pale)*rot;
        base=select(leaf,base*0.596,stem);
        let tangent=dpdx(p)*dpdy(t)-dpdy(p)*dpdx(t);
        let fiber=tangent*inverseSqrt(max(1.e-23,dot(tangent,tangent)));
        let secondary=cross(fiber,n);
        let bump=tex(a.uv*vec2f(0.255,0.489)+seed,leafSlopes).xy-0.5;
        n=normalize(n-(fiber*bump.x+secondary*bump.y)*0.46*near);
        rough=0.23+0.147*waterlogged;
        thickness=0.56+0.34*waterlogged;
        moisture=0.319+0.68*waterlogged;
    }
    if(mat==7u && p.y< -0.164){
        // Saturated litter reflects the same focused light as the
        // grains supporting it. Brown veins persist under the thin
        // deposit that settles over the decaying lamina.
        let ray=waveBundle(p);
        let hit=vec3f(ray.x,0.019,ray.y);
        let towards=normalize(hit-p);
        let facing=select(-n,n,dot(n,v)>0.);
        let midrib=(1.-ramp(0.012,0.078,line))*(1.-0.64*t);
        let aging=tex(a.uv*vec2f(0.41,0.732)+seed,12);
        let rot=tex(a.uv*vec2f(0.57,0.736)+seed,11);
        let grit=tex(p.xz*4.32,8);
        let deposit=sat(0.213+0.331*(rot.a-0.389)+0.416*(grit.b-0.486)+0.437*aging.b);
        let silt=vec3f(0.199,0.167,0.113)*(0.426+0.739*grit.y);
        let oxidized=mix(base*vec3f(1.28,0.92,0.77),silt,0.672*deposit);
        let rib=vec3f(0.084,0.034,0.009)*(0.66*midrib+0.315*rot.g);
        let pigment=(oxidized+rib)*(0.487+0.731*rot.b+0.21*grit.a);
        let sky=skyLight(p);
        let light=ambient(p,facing,sky,angular(p+0.17*facing));
        let direct=sunDisk(p,facing,hit,-p.y)*beam*sat(dot(facing,towards))*(0.06+0.97*ray.z);
        let scattered=vec3f(0.34,0.48,0.43)*sky*(0.19+0.74*ray.z);
        let path=exp(p.y*vec3f(0.46,0.193,0.253));
        let fill=light*(0.41+0.49*path)+(direct+scattered)*path;
        return vec4f(pigment*fill,p.y);
    }
    // Exposed pinnae dry between showers. The waxy film persists
    // longer on those sheltered from sunlight and wind.
    if(bamboo) {
        let rib=ramp(0.134,0.019,line+0.078*t);
        let dryTip=ramp(0.864,1.429,t+0.239*seed);
        let margin=ramp(0.931,1.,line);
        let cell=tex(vec2f(u*0.19,t*0.047)+seed,3);
        base=mix(base,vec3f(0.239,0.189,0.056),near*sat(dryTip + 0.253*margin));
        base+=near*(vec3f(0.152,0.167,0.039)*rib+base*(cell.r-0.469)*0.81);
        thickness=0.276+0.19*near*rib;
        rough=0.307+0.135*seed;
    }
    let drying=select(0.,ramp(3.41,6.32,p.y),palm);
    rough=max(0.139,rough+0.127*drying);
    let facing=select(-n,n,dot(n,v)>0.);
    let towards=select(-n,n,dot(l,n)>0.);
    var vis=0.;
    if(near>0.004){
        vis=sunLight(p,towards);
    }else{
        vis=sunVisibility(p+0.013*towards);
    }
    let sky=skyLight(p);
    let nl=dot(facing,l);
    let transmission=absorbed*select(0.14,max(0.061,0.86-0.36*thickness),wax);
    let forward=pow(sat(dot(-v,l)),5.);
    let spec=specular(facing,l,v,rough)*sat(nl)*select(0.13,0.83,wax);
    // Resolve reflected and transmitted diffuse light on opposite
    // faces of the blade. Ribbing and thickness vary independently
    // of the normal ripples which move the cuticle's specular image.
    let lobe=angular(p+facing*0.17);
    let hemi=ambient(p,facing,sky,lobe)+vec3f(0.014,0.017,0.011);
    var inside=vec3f(0.);
    if(wax){
        let farSide=angular(p-facing*0.17);
        let backLight=ambient(p,-facing,sky,farSide);
        let chlorophyll=vec3f(1.31,1.11,0.61);
        let filterColor=select(chlorophyll,vec3f(1.11,0.971,1.041),mat==6u);
        inside=base*filterColor*transmission*backLight;
    }
    let r=reflect(-v,facing);
    let shine=sat(dot(r,normalize(vec3f(-p.x*0.49,2.2,-0.809)+6.53*lobe.xyz)));
    let fresnel=0.039+0.76*pow(1.-sat(dot(v,facing)),4.);
    // The opening overhead is longer than it is wide. It reads as a
    // sliver of reflected sky on the convex lobes of the waxy cuticle.
    let rim=vec2f(r.x,r.y);
    let arc=dot(rim,normalize(vec2f(-p.x,5.16)));
    let band=pow(sat(arc+0.32*r.z*r.z),21.)*ramp(0.16,0.66,r.y);
    let gloss=(pow(shine,19.)+0.19*pow(shine,3.)+0.91*band)*(0.23+0.42*sky+0.27*sat(hemi.y))
            +pow(shine,27.)*(4.23*lobe.a+0.55*dot(lobe.xyz,lobe.xyz));
    var wet=vec3f(0.71,0.83,0.97)*fresnel*gloss*select(0.028,0.99,wax);
    if(a.tint.a>255.){
        let oil=pow(sat(arc+0.31*r.z*r.z),64.)*ramp(0.16,0.66,r.y);
        wet=vec3f(0.937,0.966,1.)*fresnel*(0.83*gloss+oil*moisture)*(0.71+0.37*sky+0.46*lobe.a);
    }
    if(mat==3u || fern || palm){
        let reflected=pow(sat(arc+0.311*r.z*r.z),67.)*ramp(0.16,0.66,r.y);
        let opening=reflected+pow(shine,106.);
        wet=wet*(0.91+0.38*moisture)+vec3f(0.92,0.97,1.)*opening
           *fresnel*(0.28+sky+1.4*lobe.a)*(moisture*1.46+7.61*drops);
    }
    if(palm){
        let fiber=dpdy(p)*dpdx(u)-dpdx(p)*dpdy(u);
        let film=cuticle(p,facing,v,fiber);
        let dry=ramp(0.86,1.23,a.tint.r/max(0.01,a.tint.g));
        let visible=0.516+0.728*sky+1.511*lobe.w;
        wet+=vec3f(0.91,0.982,1.)*film*visible*(1.261+0.491*moisture-0.932*dry);
        wet*=1.-0.617*drying;
    }
    if(bamboo){
        let fiber=dpdy(p)*dpdx(u)-dpdx(p)*dpdy(u);
        let film=cuticle(p,facing,v,fiber);
        let exposure=0.381+0.96*sky+1.23*lobe.w;
        wet+=vec3f(0.941,0.992,1.)*film*exposure*(1.68+0.56*seed);
    }
    if(fern){
        let fiber=dpdy(p)*dpdx(u)-dpdx(p)*dpdy(u);
        let film=cuticle(p,facing,v,fiber);
        let visibility=0.41+0.827*sky+1.54*lobe.w;
        wet+=vec3f(0.947,1.,1.02)*film*visibility*(1.942+0.578*moisture);
    }
    var pigment=mix(vec3f(1.),vec3f(0.773,0.847,0.939),select(0.,1.,leaf));
    var soft=inside*select(0.82,0.48,palm);
    if(bamboo) {
        // Leaves in a spray shade one another. The transmitted field
        // inside the crown is greener than overhead skylight.
        let open=exposure(p-0.31*facing+0.078*g.light.xyz);
        let back=sat(0.713-facing.y);
        soft+=base*vec3f(1.076,1.052,0.792)*(0.097+0.462*open.a+0.769*open.rgb)*(0.71+back);
        soft+=inside*0.16;
    }
    if(palm){
        let probe=exposure(p-0.218*facing);
        let tint=sat(1.-1.21*a.tint.r/max(0.01,a.tint.g))*(1.-0.763*drying);
        let skyward=sat(0.33-facing.y);
        soft+=base*vec3f(1.08,1.067,0.921)*(0.054+0.318*probe.a+0.638*probe.rgb)*(0.73+skyward)*tint;
        let diffuse=pow(sat(dot(normalize(vec3f(-p.x,4.23,1.21)),r)),8.);
        wet=wet*(0.794+0.12*drying)+vec3f(1.,1.02,0.986)*(0.441+probe.a)*diffuse*fresnel;
        pigment*=vec3f(1.141,0.907,1.14);
    }
    if(fern){
        let fresh=ramp(0.116,0.29,a.tint.g);
        pigment*=mix(vec3f(0.631,0.722,0.82),vec3f(0.824,0.762,0.663),fresh);
        soft*=vec3f(1.13,1.22,0.872);
    }else if(mat==3u){
        let young=ramp(0.122,0.32,a.tint.g);
        let shade=mix(vec3f(1.043,0.836,1.27),vec3f(0.511,0.496,1.36),young);
        pigment*=shade;
    }
    let direct=base*pigment*max(0.,nl)*0.78;
    let back=vec3f(1.38,1.13,0.58)*base*transmission*(max(0.,-nl)+forward);
    let opening=windowLight(p,n);
    let incidence=dot(facing,opening.xyz);
    let far=sat(dot(-v,opening.xyz));
    let illuminated=base*(sat(incidence)+vec3f(1.57,1.31,0.66)*transmission*(sat(-incidence)+pow(far,6.)));
    let flux=vec3f(1.,0.915,0.634)*opening.w*(0.71+0.61*ramp(5.78,3.68,abs(p.z)));
    let light=soft+hemi*pigment*0.976*base+vis*beam*(direct+back+spec)+flux*illuminated;
    let submerged=ramp(0.04,-0.16,p.y);
    let tint=exp(min(0.,p.y)*vec3f(0.62,0.246,0.23));
    let color=tint*light+wet*(1.-0.97*submerged);
    return vec4f(haze(color,p),p.y);
}
