// Shared by the main composite and the elevated reach in the reflection.
struct FilmMap {
    a:vec2f,
    b:vec2f,
    weight:f32,
}
fn filmMap(st:vec2f)->FilmMap{
    let cell=clamp(48.*(st+vec2f(4.25,25.75)),vec2f(1.5),vec2f(382.5,766.5));
    let uv=(cell+vec2f(0.,1904.))/vec2f(textureDimensions(torrent));
    let drift=textureSampleLevel(torrent,linearClamp,uv,0.);
    let tick=textureLoad(torrent,vec2i(0,1904),0).x;
    let weight=ramp(12.,0.,abs(tick-12.));
    return FilmMap(st+drift.xy,st+drift.zw+vec2f(0.54,0.98),weight);
}
fn floating(field:FilmMap,scale:vec2f,layer:i32,level:f32)->vec4f{
    let a=lod(field.a*scale,layer,level);
    let b=lod(field.b*scale,layer,level);
    return mix(b,a,field.weight);
}
fn foamFilm(p:vec3f,n:vec3f,v:vec2f,t:f32,color:vec3f)->vec3f{
    if(t>4.1){return color;}
    let d=normalize(p-g.eye.xyz);
    let footprint=2434.*t/g.res.y;
    let mip=clamp(log2(footprint)-0.58,0.,5.);
    var layer:vec4f;
    if(p.z< -9.75){
        layer=floating(filmMap(p.xz),vec2f(2.06),10,mip);
    }else{
        layer=transport(p.xz,v*0.422,g.eye.w*2.37,vec2f(2.06),10,mip);
    }
    let normal=normalize(n+vec3f(layer.x-0.5,0.,layer.y-0.5)*1.46);
    let sky=normalize(vec3f(-0.19,1.,0.43));
    let diffuse=dot(normal-n,sky);
    let glint=pow(sat(dot(reflect(d,normal),sky)),93.);
    let scattering=0.93+0.47*layer.b+0.53*(layer.a-0.54);
    let foam=color*(scattering+0.43*diffuse)+vec3f(0.47,0.61,0.79)*glint;
    return mix(color,foam,ramp(4.1,1.29,t));
}

fn whitewater(p:vec3f,n:vec3f,d:vec3f,t:f32,color:vec3f)->vec3f{
    let st=p.xz;
    let state=channelState(st);
    let time=g.eye.w;
    let skin=riffleFilm(st);
    let coverage=ramp(0.01,0.17,skin.z);
    let velocity=mix(state.yz,skin.xy,0.89*coverage);
    let speed=length(velocity);
    let aeration=state.w;
    // Advect a coarser sheet of bubbles and the smaller lace carried
    // along its margins. Use the surface gradient and transported air
    // to separate glassy tongues from the turbulent hydraulic jumps.
    let mip=0.36+log2(max(1.,t*0.72));
    let flow=transport(st,velocity*0.49,time*2.016,vec2f(0.47,0.26),4,mip);
    let stir=0.041*(flow.rg-0.5);
    let froth=transport(st+stir,velocity*0.41,time*2.46,vec2f(1.11,0.59),5,mip);
    let film=transport(st-stir*0.7,velocity*0.37,time*2.68,vec2f(0.87,0.54),3,mip);
    let specks=transport(st,velocity*0.44,time*2.21,vec2f(1.597,1.311),5,mip);
    let boil=0.53*(flow.b-0.5)+0.87*(froth.x-0.5)+0.68*(froth.y-0.5);
    let crest=clamp((p.y-state.x)*2.71,-0.23,0.22);
    let eddy=1.-ramp(0.39,1.326,speed);
    let entrained=aeration*(0.147+0.031*eddy)+0.44*skin.z+0.46*skin.w;
    let lace=0.32*film.b+0.27*film.a+0.39*(specks.z-0.5);
    let cover=entrained+0.87*crest+boil+lace+0.018*speed;
    let moving=ramp(7.43,9.58,p.z)*ramp(3.21,2.51,abs(p.x));
    let white=ramp(0.443,0.794,cover)*sat(aeration*2.12+skin.z*1.346)*moving;
    let light=sat(dot(n,normalize(vec3f(-0.19,0.81,-0.42))));
    let sun=sunVisibility(p+0.058*n);
    let shore=channelShore(st);
    let contact=1.-0.57*ramp(0.093,-0.017,p.y-shore.y);
    let openSky=exp(-2.39*shore.z-1.11*shore.w);
    let lum=0.108+(0.127+0.34*light+0.186*skyLight(p))*openSky+0.64*sun*sat(dot(n,g.light.xyz));
    let bubbles=0.19+0.75*specks.z+0.51*froth.z+0.48*specks.w+0.17*film.a;
    let drained=0.81+0.41*skin.w;
    let foamLight=vec3f(0.531,0.636,0.706)*lum*(0.62+0.61*crest+0.77*boil)*bubbles*drained;
    let wet=ramp(0.04,0.42,aeration)*moving;
    let air=vec3f(0.046,0.117,0.112)*(0.149+0.68*light+0.36*flow.w);
    let glass=mix(color,air,wet*sat(0.46+0.58*boil+0.13*crest));
    let glint=pow(sat(dot(reflect(d,n),normalize(vec3f(-0.13,0.79,0.35)))),37.);
    let foamLighted=mix(glass,foamFilm(p,n,velocity,t,foamLight),white);
    return foamLighted*mix(1.,contact,0.64*moving)+vec3f(0.84,0.92,1.)*glint*moving*0.387*openSky;
}

// The fine layer below the resolved caps contains mostly millimetre
// bubbles. Resolve their sky reflections only at close range. At a
// distance the distribution filters back to a diffuse response.
// Voids open between bubbles as the current spreads. Stretched foam
// survives in sheltered eddies after the turbulent front has passed.
fn surfaceFoam(p:vec3f,n:vec3f,t:f32,color:vec3f,below:bool)->vec4f{
    let st=p.xz;
    let surge=plungeState(st);
    let raft=foamState(st);
    let impact=impactFlux(st);
    let flow=raft.xy;
    let field=filmMap(st);
    let front=floating(field,vec2f(0.87),5,1.5);
    let level=clamp(0.49+log2(max(1.,t*1.14)),0.24,4.3);
    let lace=floating(field,vec2f(0.74,0.62),3,level);
    let water=floating(field,vec2f(1.47,1.38),5,level);
    let grain=floating(field,vec2f(2.68),5,level);
    // The camera sees more of a rising bubble raft at grazing incidence.
    // Newly aerated water is dense and diffuse. Most of the older sheet
    // has drained down to films along the borders of the cells.
    let crest=(p.y+0.013)*1.69;
    let entry=1.-exp(-1.6*impact.x);
    let wet=sat(raft.w/max(0.001,raft.z));
    let body=(0.44+0.34*wet)*raft.z+0.833*raft.w+0.124*surge.b+0.23*entry;
    let films=0.31*lace.z+0.23*lace.w+0.42*(water.b-0.42)+0.29*(grain.b-0.5);
    let eddy=0.63*(front.g-0.5)+0.78*(lace.r-0.5)+0.93*(water.r-0.5)+0.71*(water.g-0.5);
    let fraction=body+0.32*crest+0.77*eddy+films+0.27*sq(sat(surge.b))+0.057*clamp(surge.y,-1.,1.);
    // Sparse bubbles expose the water between them. The gas fraction
    // of a dense, freshly entrained core rapidly reaches optical depth.
    let gap=ramp(0.067,0.396,body);
    let coverage=ramp(0.618,1.084,fraction)*gap;
    let scatter=ramp(0.191,1.069,fraction)*gap;
    let diffuse=sat(dot(n,normalize(vec3f(-0.15,0.92,0.22))));
    let fall=jetField(p+vec3f(0.,0.081,0.));
    let incident=0.213+0.28*fall.x+0.39*raft.w+0.256*skyLight(p+n*0.19)+0.25*sq(surge.b);
    let ambient=(0.219+0.534*diffuse+0.283*sat(crest))*incident*(0.593+0.789*wet);
    let bubbles=0.33+0.37*water.z+0.72*grain.z+0.37*grain.a+0.21*lace.z;
    let shadow=clamp(0.648+1.38*eddy+0.87*crest,0.16,1.31);
    let lit=ambient*shadow*bubbles*(0.61+0.81*sunVisibility(p+0.17*n))*(1.+0.34*sq(grain.b)-0.44*sq(sat(surge.b))*ramp(0.93,0.,n.y));
    let pour=splashField(p);
    let foamLight=(0.317+0.68*pour.x+0.047*pour.y)*select(vec3f(0.61,0.762,0.91),vec3f(0.28,0.52,0.59),below)*lit;
    let submerged=vec3f(0.061,0.162,0.139)*(0.42+0.89*diffuse);
    let glass=mix(color,submerged,scatter*0.49);
    var radiance=foamLight;
    if(!below){radiance=foamFilm(p,n,flow.xy,t,foamLight);}
    let thin=ramp(0.036,0.274,body)*(1.-coverage);
    let flecks=ramp(0.516,0.808,films+0.81*eddy+0.14*front.r+0.42*body+0.291*(grain.w-0.58));
    let stacks=1.96*body*body+1.23*raft.w*raft.w+0.93*sq(surge.b)+0.122*wet;
    let layer=sat(coverage+thin*flecks)*(1.-exp(-stacks));
    return vec4f(mix(glass,radiance,layer),(1.-layer)*(1.-scatter*0.49));
}

// Unpolarized dielectric reflectance. k is the transmitted cosine
// squared, including the total internal reflection limit.
fn dielectric(i:f32,eta:f32)->f32{
    let k=1.-eta*eta*(1.-i*i);
    let r=sqrt(max(0.,k));
    let s=(eta*i-r)/max(0.00001,eta*i+r);
    let p=(i-eta*r)/max(0.00001,i+eta*r);
    return select(1.,0.5*(s*s+p*p),k>0.);
}

// The upper reach has a short line of sight under a limestone roof.
// Twelve cube probes occupy two columns of six in the flow atlas.
// RGB is radiance, alpha the range to the first surface, or zero for sky.
fn gorgeLight(index:u32,d:vec3f)->vec4f{
    let a=abs(d);
    var face:f32;
    var uv:vec2f;
    if(a.x>max(a.y,a.z)){
        face=select(1.,0.,d.x>0.);
        uv=vec2f(d.z*sign(d.x),-d.y)/a.x;
    }else if(a.y>a.z){
        face=select(3.,2.,d.y>0.);
        uv=vec2f(d.x*sign(d.y),-d.z)/a.y;
    }else{
        face=select(5.,4.,d.z>0.);
        uv=vec2f(-d.x*sign(d.z),-d.y)/a.z;
    }
    let col=face+6.*f32(index/6u);
    let texel=vec2f(512.,0.)+128.*vec2f(col,f32(index%6u))+64.+63.*uv;
    return textureSampleLevel(torrent,linearClamp,texel/vec2f(textureDimensions(torrent)),0.);
}
fn incidentLight(index:u32,p:vec3f,ray:vec3f)->vec3f{
    let shift=p-g.rockPools[index].xyz;
    let first=gorgeLight(index,ray);
    let tangent=shift-ray*dot(ray,shift);
    // Reproject the hit along the reflected ray from the actual
    // surface. Limit parallax close to discontinuities in range.
    let radius=select(9.,max(0.26,first.a),first.a>0.001);
    let forward=sqrt(max(0.52*sq(radius),sq(radius)-dot(tangent,tangent)));
    return gorgeLight(index,ray*forward+tangent).rgb;
}
fn streamReflection(p:vec3f,r:vec3f)->vec3f{
    let first=select(0u,4u,p.z>0.);
    let step=g.rockPools[first+1u].z-g.rockPools[first].z;
    let line=clamp((p.z-g.rockPools[first].z)/step,0.,3.);
    let k=first+min(2u,u32(line));
    let a=incidentLight(k,p,r);
    let b=incidentLight(k+1u,p,r);
    return mix(a,b,ramp(0.,1.,line-f32(k-first)));
}

// Probes follow the trajectory of the falling water. Correct their
// parallax from recorded hit ranges, then blend along the flight.
fn plungeLight(p:vec3f,r:vec3f)->vec3f{
    let line=clamp((p.y-g.rockPools[8].y)/(g.rockPools[9].y-g.rockPools[8].y),0.,3.);
    let row=min(2u,u32(line));
    let a=incidentLight(8u+row,p,r);
    let b=incidentLight(9u+row,p,r);
    let c=mix(a,b,ramp(0.,1.,line-f32(row)));
    if(r.y>=0. || p.y<=0.){return c;}
    // Static probes see the bed. Account for the moving foam rafts
    // between a drop and a downward hit in the plunge pool.
    let h=p.xz-r.xz*p.y/r.y;
    let wet=ramp(2.23,1.36,length(h-g.impact));
    let coverage=foamState(h).zw;
    let foam=ramp(0.024,0.763,coverage.x+coverage.y);
    return mix(c,vec3f(0.013,0.048,0.029)+vec3f(0.28,0.346,0.394)*foam,wet);
}

// From the crest to the foot, increasing void fraction obscures the rock
// that is visible through the shallow, still connected part of the stream.
// The main view refracts the actual background. Reflections and the
// view through the pool sample the same jet against local radiance.
fn jetRadiance(p:vec3f,d:vec3f,n:vec3f,gas:f32,behind:vec3f,inlet:vec4f)->vec4f{
    let age=max(0.,inlet.y);
    let st=vec2f(inlet.x,inlet.y-g.eye.w);
    let origin=g.brink.x+inlet.x*g.lipWidth;
    let flow=lod(vec2f(0.74*origin+0.028*g.brink.y,0.409*st.y+0.031*g.brink.y),0,1.07);
    let scatter=cloud(vec3f(st.x*0.49,st.y*0.72,0.22+flow.g*0.163));
    let fold=st*vec2f(1.69,1.42)+0.029*scatter.xy;
    let fibril=lod(fold,4,0.92);
    let coat=lod(fold*vec2f(1.76,2.38)+0.013*fibril.zw,5,0.56);
    let speed=length(vec2f(g.jetSpeed,0.21+9.81*age));
    let t=distance(p,g.eye.xyz);
    let mip=clamp(log2(2130.*t/g.res.y)-0.58,0.,5.);
    let pores=lod(st*vec2f(1.28,2.53)+0.038*scatter.xy+0.006*fibril.xy,10,mip);
    let fine=ramp(5.1,1.46,t);
    let incidence=sat(dot(n,-d));
    let r=reflect(d,n);
    let inside=refract(d,n,0.75019);
    let fresnel=dielectric(incidence,0.75019);
    let thickness=0.323*inlet.z/speed;
    let path=thickness/max(0.61,dot(-n,inside));
    // At the lip the column is still coherent. Follow light through the
    // aerated volume recorded by the ballistic solver. The ratio of air
    // volume to bubble radius controls the extinction per metre.
    let tearing=ramp(0.008,0.316,age);
    let stirred=0.19*(flow.g-0.47)+0.57*(scatter.b-0.5)+0.49*(fibril.z-0.48);
    let skin=0.27*(coat.b-0.5)+0.34*(coat.a-0.5)+fine*(0.39*(pores.a-0.5)+0.27*(pores.z-0.5));
    let fraction=sat(0.84*gas+0.316*inlet.w+stirred+skin+0.18*tearing);
    let volume=0.00021+(0.005+0.013*tearing)*sq(fraction)+0.008*fraction*tearing;
    let meanRadius=mix(0.00081,0.00046,tearing);
    let k=1.5*volume/meanRadius;
    let opening=normalize(vec3f(0.23,1.,0.53));
    let sky=pow(sat(dot(opening,r)),6.);
    let light=sunVisibility(p+n*0.042);
    let sun=pow(sat(dot(r,g.light.xyz)),186.);
    let surface=jetField(p);
    var trans=1.;
    var energy=0.;
    let dx=path/6.;
    for(var i=0;i<6;i++){
        let f=(f32(i)+0.5)/6.;
        let q=p+inside*(path*f);
        let sample=jetField(q);
        let mass=0.27+0.79*sq(sample.y);
        let loss=exp(-k*mass*dx);
        let source=0.14+0.322*sample.a+0.946*sample.r+0.14*sample.b;
        energy+=source*trans*(1.-loss);
        trans*=loss;
    }
    let lip=ramp(-24.35,-25.39,p.z);
    let bounce=mix(plungeLight(p,r),streamReflection(p,r),lip);
    let through=mix(behind,vec3f(0.009,0.024,0.025),0.73*lip);
    let glass=through*exp(-vec3f(2.51,1.28,1.667)*path)+vec3f(0.005,0.017,0.021);
    let up=sat(dot(n,opening));
    let source=0.121+0.49*sat(n.y*0.68+0.54)+0.41*up+0.28*light;
    let skylight=(1.13+2.94*ramp(2.62,4.77,p.y))*(0.34+0.66*tearing);
    let pattern=clamp(0.43+0.84*flow.r+0.48*skin+0.54*stirred+0.276*scatter.r,0.26,1.51);
    let diffusion=vec3f(0.5,0.65,0.873)*source*energy*skylight*pattern;
    let reflection=bounce+vec3f(0.76,0.94,1.34)*sky;
    let glint=(0.074+0.39*fresnel)*surface.r*sky+sun*(0.13+3.16*light);
    let result=mix(diffusion+trans*glass,reflection,fresnel)+vec3f(0.83,0.94,1.)*glint;
    return vec4f(result,flow.r);
}
