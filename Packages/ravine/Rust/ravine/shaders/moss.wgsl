struct Whorl{
    @builtin(position) pos:vec4f,
    @location(0) p:vec3f,
    @location(1) n:vec3f,
    @location(2) axis:vec3f,
    @location(3) tint:vec3f,
    @location(4) st:vec2f,
    @location(5) previous:vec3f,
}
// Relative to the foot of the stem, the first fraction of a shoot
// barely moves. Longer capsules respond more than the low rosettes.
fn mossWind(root:vec3f,p:vec3f,normal:vec3f,n:vec3f,c:vec3f,st:vec2f,flex:f32)->Whorl{
    let uvw=windUVW(root,false);
    let at=windSample(uvw);
    let tip=vec3f(0.041,0.011,0.057)*flex;
    let q=p+at.xyz+tip*at.w;
    var delta=vec3f(0.);
    if(trackWind()){
        let old=lastWind(uvw);
        delta=(old.xyz-at.xyz)+tip*(old.w-at.w);
    }
    return Whorl(projectPoint(q),q,normal,n,c,st,delta);
}
// The root frame is fixed in world space. A feathered shoot has a
// tapered rachis with opposing pairs of leaves, all rooted on its
// actual rings. The long shoots fall away from vertical faces.
fn feather(a:Vertex,i:u32,size:f32,n:vec3f,right:vec3f,up:vec3f)->Whorl {
    let seed=a.uv.x;
    let height=(0.019+0.062*a.uv.y)*size;
    let angle=dir(6.283185*seed);
    let tangent=right*angle.x+up*angle.y;
    let down=vec3f(0.,-1.,0.)+n*n.y;
    let trail=normalize(tangent+down*0.84);
    let u=cross(trail,n);
    let sway=fract(seed*59.247)-0.5;
    let curve=fract(seed*146.712);
    let base=n*(0.78+0.44*curve)+trail*(0.43+0.22*sway);
    let fall=(trail*0.24+u*sway*0.42)-n*(0.36+0.39*curve)+vec3f(0.,-0.326,0.);
    let central=i<39u;
    let h=max(i,39u)-39u;
    let j=h/8u;
    let ring=select(j/2u+1u,i/3u,central);
    let s=f32(ring)/12.;
    let axis=normalize(base+2.*s*fall);
    let side=normalize(cross(axis,cross(u,axis)));
    let twist=dir(sway*2.519*s+0.586*curve+0.28);
    let lateral=side*twist.x+cross(axis,side)*twist.y;
    let outward=cross(lateral,axis);
    let center=a.p+height*(base*s+fall*sq(s))-n*0.00057;
    if(central){
        let xy=dir(f32(i%3u)*2.0943951);
        let normal=lateral*xy.x+outward*xy.y;
        let p=center+height*(0.011-0.006*s)*normal;
        let c=a.tint.rgb*vec3f(0.674,0.567,0.339)*(0.26+0.71*s);
        return mossWind(a.p,p,normal,n,c,vec2f(0.,s),height*sq(s));
    }
    let k=h%8u;
    let row=(k+1u)/2u;
    let t=f32(row)*0.25;
    let across=select(select(1.,-1.,k%2u==1u),0.,k==0u || k==7u);
    let flip=select(1.,-1.,j%2u==1u);
    let salt=fract(seed*135.273+f32(j)*0.61803);
    let width=array(0.,0.989,0.836,0.52,0.)[row];
    let span=(0.241-0.148*s+0.069*sin(s*pi))*(0.81+0.367*salt);
    let along=lateral*flip;
    let arch=along*(0.796-0.416*s)+axis*(0.337+0.494*s);
    let bend=outward*(0.283-0.414*salt)+axis*0.378-along*0.186;
    let rib=normalize(cross(arch,outward));
    let p=center+height*span*(arch*t+bend*sq(t)+width*(rib*across*0.128+outward*0.069));
    let normal=normalize(cross(rib,arch+bend*2.*t)+rib*across*0.539);
    let young=0.27+0.669*s;
    let c=a.tint.rgb*mix(vec3f(0.241,0.445,0.528),vec3f(0.818,0.942,0.712),young)
          *(0.443+0.472*t)*(0.727+0.539*salt);
    return mossWind(a.p,p,normal,n,c,vec2f(across,t),height*sq(s));
}

// A fruiting shoot tapers toward its curved neck. The urn doubles
// back on mature stems and carries a small, darker pointed lid.
fn spore(a:Vertex,i:u32,size:f32,n:vec3f,right:vec3f,up:vec3f)->Whorl{
    let seed=a.uv.x;
    let length=size*(0.024+0.061*a.uv.y);
    let angle=dir(6.283185*seed);
    let lean=right*angle.x+up*angle.y;
    let k=i/5u;
    let s=min(1.,f32(k)/6.);
    let tip=max(6u,k)-6u;
    let salt=fract(seed*31.61);
    let aging=fract(seed*91.42);
    let stem=normalize(n*0.824+vec3f(0.,1.16,0.)+lean*(0.721*salt));
    let axis=normalize(lean-dot(lean,stem)*stem);
    let side=normalize(cross(stem,axis));
    let bow=0.118+0.253*aging;
    let hook=1.145+1.141*salt;
    let phi=hook*sq(s)*sq(s)*s;
    let tangent=stem*cos(phi)+axis*sin(phi);
    let forward=cross(side,tangent);
    let spin=dir(1.256637*f32(i%5u));
    let tilt=array(0.,-0.45,-0.337,-0.12,0.131,0.45,0.71,0.94)[tip];
    let radial=side*spin.x+forward*spin.y;
    let normal=normalize(radial+tangent*tilt);
    let xy=stem*(s-0.102*sq(s)*sq(s))+axis*(bow*sq(s)-0.112*s+0.103*sq(s)*sq(s));
    let radius=array(0.0024,0.0045,0.0092,0.0134,0.0143,0.0114,0.0083,0.00037)[tip];
    let along=array(0.,0.012,0.026,0.041,0.054,0.068,0.074,0.093)[tip];
    let p=a.p+n*-0.00023+length*(xy+along*tangent+radial*(radius+0.0016*(1.-s)));
    let head=mix(vec3f(1.23,1.56,0.72),vec3f(0.638,0.509,0.433),aging);
    let stalk=vec3f(0.727,0.539,0.35)*(0.221+0.76*s);
    let c=a.tint.rgb*select(stalk,head,tip>0u)*select(1.,0.418,tip>5u);
    return mossWind(a.p,p,normal,n,c,vec2f(0.,s),1.173*length*sq(s));
}
@vertex fn shoot(a:Vertex,@builtin(vertex_index) i:u32)->Whorl {
    let range=4.*a.tint.a;
    let zEye=distance(g.eye.xyz,a.p);
    let bank=ramp(3.98,2.65,abs(a.p.z))*ramp(1.99,1.421,a.p.y)*ramp(0.04,0.37,a.p.y);
    let size=ramp(1.,0.693,zEye/range)*(1.-bank*select(0.29,0.586,i>=108u));
    if(size<0.003){
        return Whorl(vec4f(0.,0.,-1.,1.),a.p,a.n.xyz,a.n.xyz,a.tint.rgb,vec2f(0.),vec3f(0.));
    }
    let h=i%12u;
    let node=(h+1u)/2u;
    let t=f32(node)/6.;
    let u=select(select(1.,-1.,h%2u==1u),0.,h==0u || h==11u);
    let j=f32(i/12u);
    let age=(8.-j)*0.125;
    let seed=a.uv.x;
    let n=normalize(a.n.xyz);
    let z=select(vec3f(0.,0.,1.),vec3f(1.,0.,0.),abs(n.z)>0.88);
    let right=normalize(cross(n,z));
    let up=cross(n,right);
    if(i>=339u){return spore(a,i-339u,size,n,right,up);}
    if(i>=108u){return feather(a,i-108u,size,n,right,up);}
    let phase=fract(seed*137.1+j*0.461);
    let spread=fract(seed*379.73);
    let spin=dir(6.283*seed+gold*j+0.611*phase);
    let radial=right*spin.x+up*spin.y;
    let across=cross(n,radial);
    let length=(0.0032+0.0084*a.uv.y+0.0014*sat(range-0.64))*(0.753+0.488*phase);
    let axial=normalize(n+vec3f(0.,0.37,0.)+right*0.587*(seed-0.5));
    // The asymmetric lamina grows around a concave midrib. Additional
    // nodes fall on the same ruled surface where the two meshes meet.
    let detail=ramp(0.797,0.31,zEye);
    let partial=select(0.,1.-detail,node%2u==1u);
    let bend=t*t+partial/36.;
    let taper=array(0.,0.511,0.736,0.984,0.851,0.457,0.)[node];
    let simple=array(0.,0.368,0.736,0.7935,0.851,0.4255,0.)[node];
    let width=mix(simple,taper,detail);
    if(a.p.y< -0.07){
        // Filaments in each colony share a current, with a different
        // response time along each stem and a lag at the tips.
        let time=g.breeze.x;
        let flow=windSample(windUVW(a.p,true));
        let cycle=dot(a.p,vec3f(2.84,5.31,7.618))-time*2.15+0.518*flow.w;
        let sway=sin(cycle+0.93*t+0.587*phase);
        let pulse=sin(1.71*cycle+time+spread*1.72+3.46*t);
        let towards=vec3f(sway*0.16,0.47+0.143*pulse,0.82+0.237*sway)+flow.xyz;
        let tangent=normalize(n*0.496+towards);
        let fan=0.39+0.96*age;
        let arc=radial*fan*(t-0.236*bend)+tangent*(t-0.33*age*bend)
             +towards*0.94*bend+across*t*(0.187*sway-0.13+0.12*pulse);
        let tip=normalize(radial*(fan*(1.-0.472*t))+tangent*(1.-0.66*age*t)+towards*1.88*t);
        let normal=normalize(cross(across,tip)+across*(0.49*u+0.42*pulse));
        let wet=lod(a.p.xz*1.976+a.p.y*vec2f(2.73,2.1),2,2.14);
        let ageRange=ramp(0.287,0.756,wet.r+0.16*(wet.g-0.491));
        let height=(0.286+0.954*ageRange)*(0.43+0.73*spread);
        let w=width*u*(0.034+0.076*phase)*(1.08-0.76*t);
        let p=a.p+size*length*(0.49+2.24*a.uv.y)*height*(arc+across*w)-0.00072*n;
        let pigment=a.tint.rgb*mix(vec3f(0.04,0.037,0.023),vec3f(0.647,0.547,0.439),t)
            *(0.82-0.46*age+0.69*phase)*(0.617+0.547*ageRange)*mix(vec3f(1.,1.,1.),vec3f(1.36,0.74,0.736),wet.b);
        return Whorl(projectPoint(p),p,normal,n,pigment,vec2f(u,t),vec3f(0.));
    }
    let curl=(0.23+0.59*age)*(1.82*t-(0.96+0.327*phase)*bend);
    let x=(0.087+0.708*age)*(0.42*t+0.58*bend)+width*(0.034*phase-0.039);
    let y=(0.594-0.559*age)*t+curl+0.23*(1.-age)*(t-bend);
    let w=width*u*(0.032+phase*0.033+0.028*age)*(0.72+0.467*spread)*(1.276-0.688*t);
    let offset=axial*y+radial*(x+0.16*bend*(phase-0.4))+across*(w+0.369*bend*(seed-0.5)
        +0.57*(t-bend)*(phase-0.36));
    // Sample the seed bed at a fixed physical scale. Camera distance
    // affects projection and detail but a shoot keeps its own shape.
    let f=axes(n,1.52);
    let rock=substrate(a.p,f);
    let waterline=a.p.y-riverHeight(a.p.xz);
    let rain=rainfall(a.p,f,rock.weather,waterline);
    let bed=habitat(rock,rain,n.y,sq(a.n.w),rain.wet,waterline);
    let stress=rain.mist*ramp(3.21,1.23,a.p.y);
    let mature=ramp(0.286,0.691,0.74*rock.weather.g+0.26*rock.large.r+0.212*(rock.ridges.g-0.44));
    let localFlower=0.47*rock.ridges.r+0.341*rock.micro.r+0.189*rock.breakup.b;
    let group=ramp(0.293,0.721,localFlower+0.11*(spread-0.43));
    let height=mix(0.212,1.121,bed)*(1.-0.243*stress)*(1.09+0.906*group);
    let p=a.p+size*length*height*offset-0.00027*n;
    let normal=normalize(axial*(0.6+1.4*x)-radial*(1.36-1.71*t*age)
        +across*(u*0.77+0.71*(phase-0.18)-0.37*t));
    let tip=(0.062+0.941*t)*(0.91-0.54*age+0.43*phase);
    let spruce=mix(vec3f(0.268,0.568,0.617),vec3f(0.678,0.931,0.754),mature);
    let goldTip=mix(vec3f(0.26,0.53,0.451),vec3f(0.833,0.996,0.812),mature);
    let pigment=a.tint.rgb*mix(spruce,goldTip,t)*(0.814+0.353*spread);
    let soaked=mix(vec3f(1.),vec3f(0.59,0.49,0.41),stress);
    let vitality=0.259+0.759*bed;
    return mossWind(a.p,p,normal,n,pigment*tip*vitality*soaked,vec2f(u,t),size*length*height*bend);
}
@fragment fn moss(a:Whorl)->Opaque {
    let v=normalize(g.eye.xyz-a.p);
    let n=normalize(a.n);
    let axis=normalize(a.axis);
    let sky=skyLight(a.p);
    let env=angular(a.p+axis*0.126);
    let fill=ambient(a.p,normalize(axis+n*0.54),sky,env);
    let rim=pow(1.-abs(dot(n,v)),4.);
    let rib=ramp(0.238,0.03,abs(a.st.x));
    if(a.p.y< -0.052){
        let ray=waveBundle(a.p);
        let hit=vec3f(ray.x,0.019,ray.y);
        let toward=normalize(hit-a.p);
        let incident=sunDisk(a.p,axis,hit,-a.p.y)*(0.06+0.97*ray.z);
        let power=beam*incident*(0.21+0.617*abs(dot(n,toward))+0.136*rim);
        let energy=exp(a.p.y*vec3f(0.46,0.193,0.253));
        let skylight=vec3f(0.34,0.48,0.43)*sky*(0.19+0.74*ray.z);
        let color=a.tint*(0.68+0.12*rib+0.219*rim)*energy*(fill+skylight+power);
        return Opaque(vec4f(color,a.p.y),vec4f(0.),vec4f(a.previous,0.),vec4f(0.));
    }
    let skylight=0.16+0.84*sat(dot(axis,g.light.xyz));
    let incidence=0.286+0.591*abs(dot(n,g.light.xyz))+0.194*rim;
    let opening=windowLight(a.p,axis);
    let direct=beam*sunLight(a.p,axis)*skylight*incidence;
    let bounce=opening.w*vec3f(1.46,1.16,0.94)*(0.43+0.83*sat(dot(opening.xyz,axis)));
    let gloss=0.013*pow(sat(dot(normalize(v+g.light.xyz),n)),38.);
    let pore=lod(a.p.xz*4.68+a.p.y*vec2f(2.94,1.77),2,0.7);
    let coat=0.17+0.68*pore.x+0.86*pore.g;
    let wet=0.52+0.52*pow(sat(dot(normalize(v+normalize(env.xyz+vec3f(0.,0.4,0.))),n)),12.);
    let hair=vec3f(0.326,0.331,0.16)*(0.006+0.261*env.w)*wet*rim;
    let midrib=mix(vec3f(1.),vec3f(1.34,0.77,0.412),0.27*rib*(1.-a.st.y));
    // The unlit side gathers light from tips facing the sky.
    let crown=sat(0.532+0.47*axis.y);
    let density=ramp(0.318,0.742,pore.g+0.46*(pore.r-0.464));
    let parched=ramp(0.518,0.694,pore.b-0.36*(pore.g-0.42));
    let age=mix(vec3f(1.),vec3f(1.452,0.694,0.763),parched*0.536);
    let exposure=ramp(0.32,1.13,fill.y+0.64*direct.y+bounce.y);
    let diffusion=mix(vec3f(3.983,2.593,2.471),vec3f(0.966,1.174,1.238),exposure);
    let diffuse=fill*diffusion*(0.714+0.416*crown);
    let shade=0.669+0.224*density;
    let color=a.tint*midrib*age*(0.734+0.193*rib+0.436*rim)*coat*(diffuse+(direct*shade+bounce)*mix(vec3f(1.),vec3f(0.618,0.814,0.863),exposure))+gloss*direct+hair;
    return Opaque(vec4f(color,a.p.y),vec4f(0.),vec4f(a.previous,0.),vec4f(0.));
}
