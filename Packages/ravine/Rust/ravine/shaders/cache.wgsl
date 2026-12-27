// Periodic, resolution-independent fields. Each slice stores correlated
// information so that a material needs only a few filtered lookups.
@group(0) @binding(0) var page: texture_storage_2d_array<rgba8unorm,write>;

fn hash(mutSeed:vec2u)->vec2f {
    var a = mutSeed * vec2u(1597334677u,3812015801u);
    a = (a ^ a.yx) * vec2u(0x7feb352du,0x846ca68bu);
    a = (a ^ (a >> vec2u(16))) * 0x9e3779b9u;
    return vec2f(a)/4294967296.;
}
fn lattice(p:vec2i,n:i32)->vec2f {
    return hash(vec2u((p+n*8)%n));
}
fn noise(st:vec2f,n:i32)->f32{
    let p=st*f32(n);
    let i=vec2i(floor(p));
    let f=fract(p);
    let u=f*f*(3.-2.*f);
    return mix(mix(lattice(i,n).x,lattice(i+vec2i(1,0),n).x,u.x),
               mix(lattice(i+vec2i(0,1),n).x,lattice(i+vec2i(1),n).x,u.x),u.y);
}
fn fbm(p:vec2f,n:i32)->f32{
    return 0.465*noise(p,n)+0.263*noise(p,n*2)+0.147*noise(p,n*4)+0.08*noise(p,n*8)+0.045*noise(p,n*16);
}
fn cells(st:vec2f,n:i32)->vec4f{
    let p=st*f32(n);
    let i=vec2i(floor(p));
    let f=fract(p);
    var one=8.;var two=8.;
    var seed=0.; var along=0.;
    for(var y=-1;y<=1;y++){
        for(var x=-1;x<=1;x++){
            let a=vec2i(x,y);
            let u=lattice(i+a,n);
            let delta=vec2f(a)+0.1+0.8*u-f;
            let d=dot(delta,delta);
            if(d<one){two=one;one=d;seed=u.y;along=delta.y*0.8+delta.x*0.6;}
            else if(d<two){two=d;}
        }
    }
    return vec4f(sqrt(one),sqrt(two)-sqrt(one),seed,along);
}
// A power diagram packs bubbles of different sizes. At the shared film
// the two powers are equal. Interpolate the cap angle from the centre to
// this film so the microfacets round off before they touch a neighbour.
fn foamCells(st:vec2f,n:i32)->vec4f{
    let p=st*f32(n);
    let i=vec2i(floor(p));
    let f=fract(p);
    var low=5.;
    var high=6.;
    var center=vec2f(0.);
    var size=0.;
    for(var y=-1;y<=1;y++){
        for(var x=-1;x<=1;x++){
            let a=vec2i(x,y);
            let u=lattice(i+a,n);
            let span=lattice(i+a+63,n).r;
            let d=f-vec2f(a)-0.07-0.86*u;
            let r=0.22+0.41*span;
            let w=dot(d,d)-r*r;
            if(w<low){
                high=low;
                low=w;
                center=d;
                size=span;
            }else if(w<high){high=w;}
        }
    }
    let gap=high-low;
    let slope=center*inverseSqrt(0.026+dot(center,center)+0.48*gap);
    let film=1.-smoothstep(0.,0.193,gap);
    return vec4f(0.5+0.5*slope,film,size);
}
// Warp a sheet of advected eddies. Cache the slope of its ridges as
// well as the entrained air so a moving highlight follows the same fold.
fn flowField(st:vec2f)->vec3f{
    let low=vec2f(fbm(st,6),fbm(st.yx+0.38,7))-0.5;
    let q=st+0.106*low;
    let a=fbm(q,15);
    let b=fbm(q+0.52,31);
    let curl=q+0.042*vec2f(a-0.5,b-0.5);
    let c=cells(curl,17);
    let d=cells(curl,71);
    let micro=fbm(curl+0.19,86);
    let ridge=1.-smoothstep(0.,0.19,c.y);
    let filaments=1.-smoothstep(0.,0.23,d.y);
    let spray=smoothstep(0.24,0.84,0.39*a+0.56*b+0.2*low.x+0.27*(micro-0.5)+0.19*ridge+0.084*filaments);
    let h=0.41*a+0.26*b+0.124*min(0.7,c.x)+0.055*ridge+0.115*micro+0.024*filaments;
    return vec3f(h,spray,micro*0.52+0.27*filaments+0.32*ridge);
}
// A tuft is about fifteen texels wide. Offset the younger interior
// leaves azimuthally from the older whorl so the gaps admit light.
fn shoots(p:vec2f)->vec3f{
    let n=64;
    let s=p*f32(n);
    let cell=vec2i(floor(s));
    let f=fract(s);
    var top=vec3f(0.);
    for(var y=-1;y<=1;y++){
        for(var x=-1;x<=1;x++){
            let i=vec2i(x,y);
            let seed=lattice(cell+i,n);
            let kind=lattice(cell+i+13,n);
            let delta=f-vec2f(i)-0.07-0.86*seed;
            let r=length(delta)*(0.91+0.32*seed.x);
            if(r>0.981){continue;}
            let th=atan2(delta.y,delta.x)+6.28*seed.y;
            let a=cos(7.*th+2.6*r+0.333*sin(5.*th));
            let b=cos(5.*th+0.47-1.6*r);
            let fern=1.-smoothstep(0.25,0.37,r-0.134*b);
            let base=1.-smoothstep(0.55,0.69,r-0.167*a);
            let leaf=mix(a,b,fern);
            let h=(0.79+0.14*leaf+0.29*fern-0.36*r)*(0.72+0.29*kind.x)*base;
            let glow=(0.36+0.38*r+0.13*leaf+0.374*fern)*base;
            if(h>top.x){top=vec3f(h,glow,kind.y);}
        }
    }
    return top;
}
// A layer of partially buried mineral grains. Each pebble has a long
// axis, a preferred cleavage plane and its own mineral composition.
fn gravel(st:vec2f,n:i32)->vec4f{
    let u=st*f32(n);
    let cell=vec2i(floor(u));
    var closest=2.;
    var rock=vec4f(0.);
    for(var y=-1;y<=1;y++){
        for(var x=-1;x<=1;x++){
            let d=vec2i(x,y);
            let seed=lattice(cell+d,n);
            let shape=lattice(cell+d+7,n);
            let kind=lattice(cell+d+13,n);
            let center=vec2f(d)+seed*0.68+0.16;
            let offset=fract(u)-center;
            let tangent=normalize(kind-0.50001);
            let size=0.246+shape.x*0.347;
            let q=vec2f(dot(offset,tangent),dot(offset,tangent.yx*vec2f(1.,-1.)))/size;
            let side=q.y*(1.09+0.67*kind.x);
            let corner=abs(q.x*0.69+side*0.48);
            let r=max(length(vec2f(q.x,side))*(0.78+0.23*shape.y),max(corner,abs(side)));
            if(r<closest){
                closest=r;
                let stone=1.-smoothstep(0.82,1.,r);
                let height=sqrt(max(0.,1.-r*r))*stone*(0.49+0.51*shape.x);
                let quartz=(1.-smoothstep(0.023,0.12,abs(q.x*0.97-0.14*side+seed.y-0.41)))*step(0.74,kind.x);
                let shade=0.34+0.66*smoothstep(-0.02,0.61,height);
                rock=vec4f(height,shade,kind.y+0.26*quartz,stone);
            }
        }
    }
    return rock;
}

@compute @workgroup_size(8,8,1)
fn main(@builtin(global_invocation_id) id:vec3u){
    let st=(vec2f(id.xy)+0.5)/1024.;
    var o:vec4f;
    if(id.z==0u){
        o=vec4f(fbm(st,6),fbm(st.yx+0.31,23),noise(st,107),hash(id.xy).x);
    }else if(id.z==1u){
        let coarse=fbm(st,6);
        let medium=fbm(st+0.21,29);
        let grit=fbm(st,114);
        let warp=vec2f(fbm(st+0.17,8),coarse)-0.5;
        let p=st+warp*0.082+vec2f(grit,medium)*0.007;
        let fissure=cells(p,6);
        let grain=cells(p+0.41,23);
        let silt=cells(st+warp*0.028,79);
        let fracture=smoothstep(0.33,0.65,medium+0.61*warp.x);
        let split=mix(1.,smoothstep(0.001,0.053,fissure.y),fracture);
        let crust=mix(1.,smoothstep(0.,0.141,grain.y),smoothstep(0.39,0.74,coarse));
        let pock=(1.-smoothstep(0.12,0.27,silt.x))*smoothstep(0.34,0.75,silt.z);
        let fine=fbm(st.yx+0.34,182);
        let flakes=0.24*smoothstep(0.04,0.37,silt.y)+silt.z*0.34+grit*0.28+0.14*fine;
        let height=0.15*split+0.078*crust+0.341*medium+0.213*coarse+0.085*grain.z+0.131*flakes-0.058*pock;
        let value=0.485+0.52*(coarse-0.5)+0.41*(medium-0.5)+0.25*(fissure.z-0.5)+0.28*(flakes-0.5);
        let shadow=split*crust*(1.-0.68*pock);
        o=vec4f(height,value*(0.39+0.61*shadow),flakes,shadow);
    }else if(id.z==2u){
        // Domed cushions support tightly packed radial leaf rosettes.
        // Erode the older cushions at their perimeter, where coverage
        // changes over a few millimetres and the wet mat shows through.
        let broad=fbm(st,6);
        let colony=fbm(st+0.19,21);
        let fine=fbm(st,164);
        let warp=vec2f(colony,fbm(st.yx,14))-0.5;
        let cushion=cells(st+0.066*warp+0.007*fine,16);
        let crown=shoots(st+warp*0.021+0.0019*(fine-0.5));
        let taper=smoothstep(0.034,0.27,cushion.y+0.29*warp.x);
        let pulse=0.36*cushion.z+0.37*colony+0.27*broad;
        let island=0.47*colony+0.27*taper+0.13*broad+0.13*cushion.z;
        let bed=0.47*island+0.19*pulse+0.091*fine+0.126*crown.r+0.11*crown.b;
        let tips=0.53*crown.g+0.079*crown.r+0.19*fine+0.093*taper;
        let freshness=0.41*pulse+0.16*fine+0.28*crown.z+0.15*(1.-crown.r);
        o=vec4f(bed,tips,freshness,island);
    }else if(id.z==3u){
        let p=st+0.028*(vec2f(fbm(st,8),fbm(st+0.21,9))-0.5);
        let f=cells(p,15);
        let g=cells(p,71);
        let h=fbm(p,21);
        o=vec4f(h,fbm(st+0.12,53),1.-smoothstep(0.,0.164,f.y),1.-smoothstep(0.,0.28,g.y));
    }else if(id.z==4u){
        let e=vec2f(1./1024.,0.);
        let h=flowField(st);
        let grad=vec2f(flowField(st+e).x,flowField(st+e.yx).x)-h.xx;
        o=vec4f(0.5+grad*7.7,h.yz);
    }else if(id.z==5u){
        // Film between bubbles is brighter than the hollow air pockets.
        // A second size class fills the interstices of the large cells.
        let broad=fbm(st,7);
        let q=st+0.037*(vec2f(broad,fbm(st+0.47,11))-0.5);
        let body=fbm(q,24);
        let primary=cells(q+0.006*body,39);
        let small=cells(st+0.003*broad,117);
        let ring=1.-smoothstep(0.,0.136,primary.y);
        let pin=1.-smoothstep(0.,0.165,small.y);
        let bubbles=mix(0.12+0.68*primary.x+0.25*ring,0.31+0.48*small.x+0.34*pin,smoothstep(0.26,0.59,body));
        let grain=fbm(st,89);
        o=vec4f(broad,body,bubbles,0.38*small.z+0.42*grain+0.2*hash(id.xy).y);
    }else if(id.z==6u){
        // Coarse quartz and mineral fragments in a matrix of smaller grains.
        let drift=fbm(st,9);
        let s=st+0.003*vec2f(fbm(st,87),fbm(st.yx+0.2,97));
        let clast=cells(s,42);
        let sand=cells(s,176);
        let chip=cells(s+0.096,86);
        let grain=hash(id.xy).y;
        let layer=fbm(st+0.41,23);
        let shale=smoothstep(0.47,0.93,clast.z)*smoothstep(0.38,0.67,drift);
        let r=clast.x/(0.27+0.38*clast.z);
        let lump=(1.-smoothstep(0.4,0.92,r))*smoothstep(0.,0.22,clast.y)*shale;
        let flakes=smoothstep(0.04,0.18,chip.y)*(1.-smoothstep(0.27,0.62,chip.x))*smoothstep(0.45,0.87,chip.z);
        let body=0.13*layer+0.14*grain+0.19*sand.z+0.22*flakes+0.31*lump;
        let shade=0.83+0.17*smoothstep(0.,0.24,sand.y)-0.42*shale*exp(-16.*(r-0.76)*(r-0.76));
        let tint=mix(0.38*sand.z+0.38*grain+0.24*layer,chip.z,flakes);
        o=vec4f(body,shade,tint,lump);
    }else if(id.z==7u){
        // Fibrous timber. Thin fissures terminate at knots and occur in
        // groups rather than as uninterrupted stripes around the trunk.
        let rough=fbm(st,41);
        let knot=fbm(st+0.275,8);
        let q=st+vec2f(0.032*knot+0.011*rough,0.018*rough);
        let fibre=fbm(q,25);
        let grain=fbm(q.yx+0.53,79);
        let cracks=cells(q,14);
        let torn=(1.-smoothstep(0.018,0.11,cracks.y))*smoothstep(0.16,0.6,fibre);
        let groove=0.27*fibre+0.29*rough+0.13*cracks.z+0.19*grain+0.12*knot-0.12*torn;
        let aged=0.65*fbm(st,11)+0.35*fbm(st+0.065,49);
        o=vec4f(groove,(0.32*grain+0.51*fibre+0.17*knot)*(1.-0.79*torn),aged,cracks.z);
    }else if(id.z==8u){
        let warp=vec2f(fbm(st,62),fbm(st.yx,41))-0.5;
        let shingle=gravel(st+0.0067*warp,27);
        let coarse=gravel(st+0.0026*warp.yx,63);
        let grains=gravel(st+0.0016*warp,137);
        let bed=mix(grains*vec4f(0.24,0.78,1.,1.),coarse*vec4f(0.56,0.9,1.,1.),coarse.a);
        let rock=mix(bed,shingle,shingle.a);
        let salt=hash(id.xy).x;
        let color=mix(0.19+0.47*salt,rock.b,rock.a);
        o=vec4f(rock.r+0.07*warp.y,rock.g,color,rock.a);
    }else if(id.z==10u){
        let q=st+0.0031*vec2f(noise(st,31),noise(st.yx,49));
        let large=foamCells(q,48);
        let small=foamCells(st,122);
        let dense=smoothstep(0.36,0.64,fbm(st+0.19,7)+0.143*large.z);
        o=mix(large,small,dense);
    }else if(id.z==11u){
        // Areoles enclosed by veinlets. The finest vascular loops
        // become less distinct as they approach a larger vein.
        let growth=fbm(st,12);
        let pulp=fbm(st,46);
        let q=st+0.023*vec2f(growth,fbm(st.yx,14))+0.006*pulp;
        let a=cells(q,37);
        let b=cells(q+0.002*growth,93);
        let capillary=1.-smoothstep(0.008,0.119,a.y);
        let fineLoop=(1.-smoothstep(0.013,0.157,b.y))*smoothstep(0.012,0.22,a.y);
        let vein=capillary+0.533*fineLoop;
        let pigment=0.28*growth+0.32*pulp+0.204*a.z+0.116*b.z+0.08*hash(id.xy).y;
        let relief=0.27*pulp+0.061*b.z+0.327*(1.-a.x)+0.35*growth+0.105*vein;
        o=vec4f(relief,vein,pigment,a.y);
    }else if(id.z==12u){
        // Water beads are pinned to irregular patches on the cuticle.
        // The last two channels store the local thinning around a
        // lesion and the broken rim of the dry tissue on its perimeter.
        let film=fbm(st,9);
        let pattern=fbm(st+0.33,29);
        let q=st+0.005*vec2f(noise(st,38),noise(st.yx,31));
        let bead=cells(q,21);
        let fine=cells(q,59);
        let radius=0.067+0.169*pow(bead.z,3.);
        let drop=sqrt(max(0.,1.-bead.x*bead.x/(radius*radius)));
        let dew=sqrt(max(0.,1.-fine.x*fine.x/(0.005+0.034*fine.z)));
        let wet=smoothstep(0.38,0.67,film+0.23*(pattern-0.44));
        let height=max(drop*smoothstep(0.21,0.48,bead.z),0.473*dew*wet);
        let pore=cells(q+0.015*vec2f(pattern,film),18);
        let size=pore.x+0.163*(pattern-0.5)+0.074*(noise(st,89)-0.5);
        let lesion=(1.-smoothstep(0.021,0.209,size))*smoothstep(0.846,0.972,pore.z);
        o=vec4f(height*wet,wet,lesion,pattern);
    }else if(id.z==13u){
        // Crystal aggregate. Weathering dissolves the soft cement
        // between grains first, then pits the less resistant grains.
        let salt=hash(id.xy);
        let grit=fbm(st+0.714,117);
        let rock=fbm(st,12);
        let p=st+0.011*vec2f(rock,fbm(st.yx,23))+0.0019*grit;
        let clast=cells(p,83);
        let sand=cells(p+0.0017*vec2f(grit,rock),187);
        let coarse=smoothstep(0.39,0.642,rock+0.18*(grit-0.53));
        let chip=mix(sand,clast,coarse);
        let matrix=smoothstep(0.008,0.114,chip.y);
        let quartz=smoothstep(0.716,0.89,chip.z)*matrix;
        let pore=(1.-smoothstep(0.15,0.43,chip.x))*(1.-smoothstep(0.064,0.244,chip.z));
        let edge=1.-matrix;
        let relief=0.36*grit+0.32*chip.z+0.16*rock+0.14*salt.r-0.47*pore-0.16*edge;
        let shade=1.-0.66*pore-0.25*edge-0.16*(1.-grit);
        let grain=0.46*chip.z+0.21*sand.z+0.19*salt.g+0.14*grit;
        o=vec4f(relief,shade,grain,quartz);
    }else if(id.z==14u){
        // A crack can be partially filled with lighter calcite. The
        // vein stands proud of the softer matrix after abrasion.
        let broad=fbm(st,7);
        let fine=fbm(st+0.567,39);
        let q=st+0.067*vec2f(fbm(st.yx,11),broad)+0.01*fine;
        let blocks=cells(q,12);
        let broken=cells(q+0.016*vec2f(fine,broad),32);
        let film=0.63*broad+0.37*fine;
        let width=0.004+0.051*smoothstep(0.28,0.73,film);
        let opening=1.-smoothstep(0.,width,blocks.y);
        let cracks=(1.-smoothstep(0.,0.042,broken.y))*smoothstep(0.53,0.833,blocks.z);
        let fracture=smoothstep(0.23,0.74,film+0.31*blocks.z)*(opening+0.56*cracks);
        let filled=smoothstep(0.416,0.572,0.731*fbm(st.yx+0.17,4)+0.269*fine);
        let vein=fracture*filled;
        let joint=fracture*(1.-filled);
        let deposit=0.363*film+0.21*blocks.z+0.09*broken.z+0.32*fbm(q,31);
        o=vec4f(deposit+0.18*vein-0.26*joint,1.-0.74*joint,deposit,vein);
    }else{
        // Solution pits in limestone. Iron bands and carbonate seams
        // meander around the large inclusions and intersect small ones.
        let shape=fbm(st,6);
        let fine=fbm(st+0.7,62);
        let p=st+0.11*vec2f(fbm(st+0.189,12),shape)+0.011*fine;
        let pores=cells(p,44);
        let bubbles=cells(st+0.0011*fine,121);
        let body=fbm(p,19);
        let filament=sin(31.41593*(p.y+p.x)+shape*11.74+1.23*body);
        let narrow=1.-smoothstep(0.022,0.123,abs(filament));
        let pin=1.-smoothstep(0.08,0.24,bubbles.x);
        let karst=(1.-smoothstep(0.11,0.37,pores.x))*smoothstep(0.56,0.78,pores.z);
        let pits=(karst*0.46+pin*0.24)*smoothstep(0.33,0.81,shape);
        let vein=narrow*smoothstep(0.31,0.72,body);
        let mantle=0.29*shape+0.34*body+0.27*fine+0.14*bubbles.z;
        o=vec4f(mantle-pits+0.07*vein,1.-1.55*pits,mantle,vein);
    }
    textureStore(page,vec2i(id.xy),i32(id.z),o);
}
